#include "SharedMemoryChannel.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <limits>

namespace mv
{
namespace
{
// Los campos de 64 bits se publican con orden adquirir/liberar; los de
// 32 bits son estado informativo y basta con leerlos enteros.
std::atomic<uint64_t>& seqAt (uint8_t* p) noexcept
{
    return *reinterpret_cast<std::atomic<uint64_t>*> (p);
}

uint32_t readU32 (const uint8_t* p) noexcept
{
    uint32_t value = 0;
    std::memcpy (&value, p, sizeof (value));
    return value;
}

void writeU32 (uint8_t* p, uint32_t value) noexcept { std::memcpy (p, &value, sizeof (value)); }

std::string readCString (const uint8_t* p, size_t capacity)
{
    const auto* text = reinterpret_cast<const char*> (p);
    return { text, strnlen (text, capacity) };
}

std::wstring widen (const std::string& ascii) { return { ascii.begin(), ascii.end() }; }

std::string uniqueName()
{
    static std::atomic<int> counter { 0 };
    return "Local\\Doble-" + std::to_string (GetCurrentProcessId()) + "-"
           + std::to_string (counter.fetch_add (1));
}
} // namespace

SharedMemoryChannel::~SharedMemoryChannel() { close(); }

bool SharedMemoryChannel::open (uint32_t hostRate, uint32_t windowCapacity, uint32_t resultCapacity)
{
    close();
    reportedInferenceMicros.store (0, std::memory_order_relaxed);
    name = uniqueName();
    maxWindow = windowCapacity;
    maxResult = resultCapacity;

    // Un nombre que ya existe es de otro (p. ej. un doble-infer huérfano de
    // un proceso anterior con el mismo PID): su región puede ser más pequeña
    // que ésta, y escribir en ella se saldría. Se falla en vez de reutilizar.
    bool alreadyExisted = false;
    const auto create = [&alreadyExisted] (auto make)
    {
        SetLastError (ERROR_SUCCESS);
        HANDLE handle = make();
        alreadyExisted = alreadyExisted || GetLastError() == ERROR_ALREADY_EXISTS;
        return handle;
    };

    const auto bytes = static_cast<uint64_t> (shm::totalBytes (maxWindow, maxResult));
    mapping = create (
        [&]
        {
            return CreateFileMappingW (
                INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, static_cast<DWORD> (bytes >> 32),
                static_cast<DWORD> (bytes & std::numeric_limits<DWORD>::max()),
                widen (name).c_str());
        });
    requestEvent = create (
        [&] { return CreateEventW (nullptr, FALSE, FALSE, widen (name + "-req").c_str()); });
    responseEvent = create (
        [&] { return CreateEventW (nullptr, FALSE, FALSE, widen (name + "-resp").c_str()); });

    if (mapping != nullptr && ! alreadyExisted)
        base = static_cast<uint8_t*> (MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0));

    if (base == nullptr || requestEvent == nullptr || responseEvent == nullptr)
    {
        close();
        return false;
    }

    std::memset (base, 0, static_cast<size_t> (bytes));
    writeU32 (at (shm::offset::magic), shm::kMagic);
    writeU32 (at (shm::offset::version), shm::kVersion);
    writeU32 (at (shm::offset::hostRate), hostRate);
    writeU32 (at (shm::offset::maxWindow), maxWindow);
    writeU32 (at (shm::offset::maxResult), maxResult);
    nextSeq = 1;
    voiceSerial = 0;
    generation = 0;
    return true;
}

void SharedMemoryChannel::close() noexcept
{
    if (base != nullptr)
        UnmapViewOfFile (base);
    for (void* handle : { mapping, requestEvent, responseEvent })
        if (handle != nullptr)
            CloseHandle (handle);

    base = nullptr;
    mapping = requestEvent = responseEvent = nullptr;
}

bool SharedMemoryChannel::convert (const float* window,
                                   int windowLength,
                                   int64_t endPosition,
                                   float* out,
                                   int outLength,
                                   int timeoutMs)
{
    if (! isOpen() || windowLength > static_cast<int> (maxWindow)
        || outLength > static_cast<int> (maxResult))
        return false;

    const uint64_t seq = nextSeq++;
    writeRequest (seq, window, windowLength, endPosition, outLength);
    SetEvent (requestEvent);

    // Puede llegar antes la respuesta tardía de una petición anterior: se
    // descarta y se sigue esperando la nuestra hasta el plazo (FR-35).
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (timeoutMs);
    for (;;)
    {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds> (
            deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0)
            return false;
        if (WaitForSingleObject (responseEvent, static_cast<DWORD> (left.count())) != WAIT_OBJECT_0)
            return false;
        if (seqAt (at (shm::offset::responseSeq)).load (std::memory_order_acquire) >= seq)
            return readResponse (seq, out, outLength);
    }
}

void SharedMemoryChannel::writeRequest (uint64_t seq,
                                        const float* window,
                                        int windowLength,
                                        int64_t endPosition,
                                        int outLength) noexcept
{
    uint8_t* slot = at (shm::requestSlotOffset (static_cast<int> (seq % shm::kSlots), maxWindow));
    auto& slotSeq = seqAt (slot + shm::offset::slotSeq);

    slotSeq.store (0, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    writeU32 (slot + shm::offset::slotLength, static_cast<uint32_t> (windowLength));
    writeU32 (slot + shm::offset::slotOutLength, static_cast<uint32_t> (outLength));
    const float semitones = pitch.load (std::memory_order_relaxed);
    std::memcpy (slot + shm::offset::slotPitch, &semitones, sizeof (semitones));
    std::memcpy (slot + shm::offset::slotEndPosition, &endPosition, sizeof (endPosition));
    std::memcpy (slot + shm::kSlotHeaderBytes, window,
                 static_cast<size_t> (windowLength) * sizeof (float));
    slotSeq.store (seq, std::memory_order_release);

    seqAt (at (shm::offset::requestSeq)).store (seq, std::memory_order_release);
}

bool SharedMemoryChannel::readResponse (uint64_t seq, float* out, int outLength) noexcept
{
    uint8_t* slot =
        at (shm::responseSlotOffset (static_cast<int> (seq % shm::kSlots), maxWindow, maxResult));
    auto& slotSeq = seqAt (slot + shm::offset::slotSeq);

    if (slotSeq.load (std::memory_order_acquire) != seq
        || readU32 (slot + shm::offset::slotLength) != static_cast<uint32_t> (outLength))
        return false;

    std::memcpy (out, slot + shm::kSlotHeaderBytes,
                 static_cast<size_t> (outLength) * sizeof (float));
    const auto inferMicros = readU32 (slot + shm::offset::slotInferMicros);
    std::atomic_thread_fence (std::memory_order_acquire);
    if (slotSeq.load (std::memory_order_relaxed) != seq)
        return false;

    reportedInferenceMicros.store (inferMicros, std::memory_order_relaxed);
    return true;
}

uint32_t SharedMemoryChannel::requestVoice (const std::string& utf8Path)
{
    if (! isOpen())
        return 0;

    // Serie 0 = "escribiendo": doble-infer no acepta una ruta a medias.
    writeU32 (at (shm::offset::voiceSerial), 0);
    std::atomic_thread_fence (std::memory_order_seq_cst);
    uint8_t* field = at (shm::offset::voicePath);
    std::memset (field, 0, shm::kVoicePathBytes);
    std::memcpy (field, utf8Path.data(), std::min (utf8Path.size(), shm::kVoicePathBytes - 1));
    std::atomic_thread_fence (std::memory_order_release);
    writeU32 (at (shm::offset::voiceSerial), ++voiceSerial);
    return voiceSerial;
}

void SharedMemoryChannel::resetForNewProcess() noexcept
{
    if (! isOpen())
        return;

    for (const auto field :
         { shm::offset::requestSeq, shm::offset::responseSeq, shm::offset::heartbeat })
        seqAt (at (field)).store (0, std::memory_order_relaxed);
    for (const auto field :
         { shm::offset::state, shm::offset::provider, shm::offset::vramMiB, shm::offset::modelRate,
           shm::offset::loadedVoiceSerial, shm::offset::voiceSerial, shm::offset::shutdown })
        writeU32 (at (field), 0);
    std::memset (at (shm::offset::voicePath), 0, shm::kVoicePathBytes);
    std::memset (at (shm::offset::statusMessage), 0, shm::kStatusBytes);
    writeU32 (at (shm::offset::generation), ++generation);
    std::atomic_thread_fence (std::memory_order_release);

    nextSeq = 1;
    voiceSerial = 0;
    reportedInferenceMicros.store (0, std::memory_order_relaxed);
}

void SharedMemoryChannel::requestShutdown() noexcept
{
    if (! isOpen())
        return;
    writeU32 (at (shm::offset::shutdown), 1);
    SetEvent (requestEvent);
}

InferStatus SharedMemoryChannel::readStatus() const
{
    InferStatus status;
    if (! isOpen())
        return status;

    const auto heartbeat = seqAt (at (shm::offset::heartbeat)).load (std::memory_order_acquire);
    constexpr int kGenerationShift = 32;
    if (heartbeat == 0 || heartbeat >> kGenerationShift != generation)
        return status;
    status.heartbeat = heartbeat;
    // Lo escribe otro proceso: un valor fuera de rango no se convierte en un
    // estado válido por truncado.
    const auto state = readU32 (at (shm::offset::state));
    const auto provider = readU32 (at (shm::offset::provider));
    status.state = state <= static_cast<uint32_t> (shm::InferState::failed)
                       ? static_cast<shm::InferState> (state)
                       : shm::InferState::failed;
    status.provider = provider <= static_cast<uint32_t> (shm::Provider::cpu)
                          ? static_cast<shm::Provider> (provider)
                          : shm::Provider::unknown;
    status.vramMiB = readU32 (at (shm::offset::vramMiB));
    status.modelRate = readU32 (at (shm::offset::modelRate));
    status.loadedVoiceSerial = readU32 (at (shm::offset::loadedVoiceSerial));
    status.message = readCString (at (shm::offset::statusMessage), shm::kStatusBytes);
    return status;
}

} // namespace mv
