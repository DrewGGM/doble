#include <catch2/catch_test_macros.hpp>

#include "neural/SharedMemoryChannel.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace mv;

namespace
{
constexpr uint32_t kRate = 48000;
constexpr uint32_t kWindow = 4096;
constexpr uint32_t kResult = 1024;
constexpr uint32_t kInferMicros = 21000; // lo que dice tardar el proceso falso

std::wstring widen (const std::string& s) { return { s.begin(), s.end() }; }

/** El otro extremo, escrito en C++ siguiendo SharedMemoryLayout.h al pie de
    la letra: lo que doble-infer hace en Python, sin modelo. Responde con la
    cola de la ventana por dos, tras `delayMs`. */
class FakeInferProcess
{
public:
    FakeInferProcess (const std::string& name, int delayMs)
        : delay (delayMs)
    {
        mapping = OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, widen (name).c_str());
        base = static_cast<uint8_t*> (MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0));
        request = OpenEventW (EVENT_ALL_ACCESS, FALSE, widen (name + "-req").c_str());
        response = OpenEventW (EVENT_ALL_ACCESS, FALSE, widen (name + "-resp").c_str());
        worker = std::thread ([this] { loop(); });
    }

    ~FakeInferProcess()
    {
        running = false;
        SetEvent (request);
        worker.join();
        UnmapViewOfFile (base);
        for (HANDLE h : { mapping, request, response })
            CloseHandle (h);
    }

    FakeInferProcess (const FakeInferProcess&) = delete;
    FakeInferProcess& operator= (const FakeInferProcess&) = delete;

private:
    template <typename T>
    T read (size_t offset) const
    {
        T value {};
        std::memcpy (&value, base + offset, sizeof (T));
        return value;
    }

    template <typename T>
    void write (size_t offset, T value)
    {
        std::memcpy (base + offset, &value, sizeof (T));
    }

    void loop()
    {
        while (running)
        {
            WaitForSingleObject (request, 50);
            const auto seq = read<uint64_t> (shm::offset::requestSeq);
            if (seq == 0 || seq == answered)
                continue;
            answered = seq;
            Sleep (static_cast<DWORD> (delay));
            answer (seq);
        }
    }

    void answer (uint64_t seq)
    {
        const size_t in = shm::requestSlotOffset (static_cast<int> (seq % shm::kSlots), kWindow);
        const size_t out =
            shm::responseSlotOffset (static_cast<int> (seq % shm::kSlots), kWindow, kResult);
        const auto windowLength = read<uint32_t> (in + shm::offset::slotLength);
        const auto outLength = read<uint32_t> (in + shm::offset::slotOutLength);

        write<uint64_t> (out + shm::offset::slotSeq, 0);
        for (uint32_t i = 0; i < outLength; ++i)
        {
            const auto sample = read<float> (in + shm::kSlotHeaderBytes
                                             + (windowLength - outLength + i) * sizeof (float));
            write<float> (out + shm::kSlotHeaderBytes + i * sizeof (float), 2.0f * sample);
        }
        write<uint32_t> (out + shm::offset::slotLength, outLength);
        write<uint32_t> (out + shm::offset::slotInferMicros,
                         kInferMicros + static_cast<uint32_t> (seq));
        write<uint64_t> (out + shm::offset::slotSeq, seq);
        write<uint64_t> (shm::offset::responseSeq, seq);
        SetEvent (response);
    }

    int delay;
    HANDLE mapping = nullptr, request = nullptr, response = nullptr;
    uint8_t* base = nullptr;
    std::atomic<bool> running { true };
    uint64_t answered = 0;
    std::thread worker;
};

std::vector<float> ramp (size_t n)
{
    std::vector<float> v (n);
    for (size_t i = 0; i < n; ++i)
        v[i] = static_cast<float> (i) / static_cast<float> (n);
    return v;
}
} // namespace

TEST_CASE ("SharedMemoryChannel ida y vuelta con el otro proceso", "[shm][n1]")
{
    SharedMemoryChannel channel;
    REQUIRE (channel.open (kRate, kWindow, kResult));
    FakeInferProcess other (channel.getName(), 0);

    const auto window = ramp (kWindow);
    std::vector<float> out (kResult);
    for (int round = 0; round < 10; ++round)
    {
        REQUIRE (channel.convert (window.data(), kWindow, 0, out.data(), kResult, 500));
        for (uint32_t i = 0; i < kResult; ++i)
            REQUIRE (out[i] == 2.0f * window[kWindow - kResult + i]);
        // FR-41: el tiempo que publica el otro lado es el de esta respuesta.
        REQUIRE (channel.getReportedInferenceMicros()
                 == kInferMicros + static_cast<uint32_t> (round + 1));
    }
}

// FR-35: lo que no llega en plazo es un fallo, y la respuesta tardía de una
// petición vieja no se confunde con la de la siguiente.
TEST_CASE ("SharedMemoryChannel descarta las respuestas fuera de plazo", "[shm][n2]")
{
    SharedMemoryChannel channel;
    REQUIRE (channel.open (kRate, kWindow, kResult));
    FakeInferProcess slow (channel.getName(), 120);

    const auto window = ramp (kWindow);
    std::vector<float> out (kResult, -1.0f);
    REQUIRE_FALSE (channel.convert (window.data(), kWindow, 0, out.data(), kResult, 30));

    // La siguiente, con plazo de sobra, recibe la suya y no la vieja.
    std::vector<float> second (kWindow, 0.25f);
    REQUIRE (channel.convert (second.data(), kWindow, 0, out.data(), kResult, 1000));
    REQUIRE (out.front() == 0.5f);
}

TEST_CASE ("SharedMemoryChannel sin proceso al otro lado falla sin colgarse", "[shm][n1]")
{
    SharedMemoryChannel channel;
    REQUIRE (channel.open (kRate, kWindow, kResult));

    const auto window = ramp (kWindow);
    std::vector<float> out (kResult);
    REQUIRE_FALSE (channel.convert (window.data(), kWindow, 0, out.data(), kResult, 20));
    REQUIRE_FALSE (channel.convert (window.data(), kWindow + 1, 0, out.data(), kResult, 20));
}

TEST_CASE ("La cabecera describe la region para el otro proceso", "[shm][contract]")
{
    SharedMemoryChannel channel;
    REQUIRE (channel.open (kRate, kWindow, kResult));

    HANDLE mapping = OpenFileMappingW (FILE_MAP_READ, FALSE, widen (channel.getName()).c_str());
    REQUIRE (mapping != nullptr);
    const auto* base =
        static_cast<const uint8_t*> (MapViewOfFile (mapping, FILE_MAP_READ, 0, 0, 0));

    uint32_t magic = 0, rate = 0, window = 0, result = 0;
    std::memcpy (&magic, base + shm::offset::magic, 4);
    std::memcpy (&rate, base + shm::offset::hostRate, 4);
    std::memcpy (&window, base + shm::offset::maxWindow, 4);
    std::memcpy (&result, base + shm::offset::maxResult, 4);
    CHECK (magic == shm::kMagic);
    CHECK (rate == kRate);
    CHECK (window == kWindow);
    CHECK (result == kResult);

    UnmapViewOfFile (base);
    CloseHandle (mapping);
}

// Un nombre que ya existe es de otro (un doble-infer huérfano que aún tiene
// abierta la región de un proceso anterior con el mismo PID): no se reutiliza.
TEST_CASE ("SharedMemoryChannel no reutiliza una region que ya existe", "[shm][n1]")
{
    SharedMemoryChannel first;
    REQUIRE (first.open (kRate, kWindow, kResult));

    // El siguiente nombre lleva el contador siguiente.
    const auto& name = first.getName();
    const auto dash = name.find_last_of ('-');
    const auto next =
        name.substr (0, dash + 1) + std::to_string (std::stoi (name.substr (dash + 1)) + 1);
    HANDLE squatter = CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096,
                                          widen (next).c_str());
    REQUIRE (squatter != nullptr);

    SharedMemoryChannel second;
    CHECK_FALSE (second.open (kRate, kWindow, kResult));
    CHECK_FALSE (second.isOpen());
    CloseHandle (squatter);

    // Con el nombre libre, el siguiente sí abre.
    REQUIRE (second.open (kRate, kWindow, kResult));
}

// El estado y el proveedor los escribe otro proceso: un valor fuera de rango
// no se convierte en un estado válido por truncado.
TEST_CASE ("SharedMemoryChannel no acepta un estado fuera de rango", "[shm][contract]")
{
    SharedMemoryChannel channel;
    REQUIRE (channel.open (kRate, kWindow, kResult));

    HANDLE mapping =
        OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, widen (channel.getName()).c_str());
    REQUIRE (mapping != nullptr);
    auto* base = static_cast<uint8_t*> (MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0));

    // Lo escribe el proceso lanzado el último: con su latido.
    channel.resetForNewProcess();
    const uint64_t heartbeat = uint64_t { 1 } << 32 | 1;
    std::memcpy (base + shm::offset::heartbeat, &heartbeat, sizeof (heartbeat));

    // 258 truncado a uint8_t sería 2, "listo".
    const uint32_t outOfRange = 258, bogusProvider = 7;
    std::memcpy (base + shm::offset::state, &outOfRange, 4);
    std::memcpy (base + shm::offset::provider, &bogusProvider, 4);
    const auto status = channel.readStatus();
    CHECK (status.state == shm::InferState::failed);
    CHECK (status.provider == shm::Provider::unknown);

    UnmapViewOfFile (base);
    CloseHandle (mapping);
}

// La ventana del reinicio: muerto el lanzador del venv, el intérprete viejo
// aún vive unos milisegundos y puede latir sobre la región ya limpia. Ese
// latido lleva su generación y no cuenta como el arranque del nuevo, ni
// tampoco el estado que escriba.
TEST_CASE ("SharedMemoryChannel solo cuenta el latido del proceso lanzado el ultimo",
           "[shm][contract]")
{
    SharedMemoryChannel channel;
    REQUIRE (channel.open (kRate, kWindow, kResult));
    HANDLE mapping =
        OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, widen (channel.getName()).c_str());
    REQUIRE (mapping != nullptr);
    auto* base = static_cast<uint8_t*> (MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0));
    const auto beat = [base] (uint64_t generation, uint64_t count)
    {
        const uint64_t value = generation << 32 | count;
        std::memcpy (base + shm::offset::heartbeat, &value, sizeof (value));
    };
    const auto publishedGeneration = [base]
    {
        uint32_t value = 0;
        std::memcpy (&value, base + shm::offset::generation, sizeof (value));
        return value;
    };
    const uint32_t ready = static_cast<uint32_t> (shm::InferState::ready);

    channel.resetForNewProcess();
    REQUIRE (publishedGeneration() == 1);
    beat (1, 5);
    std::memcpy (base + shm::offset::state, &ready, 4);
    CHECK (channel.readStatus().heartbeat == (uint64_t { 1 } << 32 | 5));
    CHECK (channel.readStatus().state == shm::InferState::ready);

    channel.resetForNewProcess();
    REQUIRE (publishedGeneration() == 2);
    beat (1, 1);
    std::memcpy (base + shm::offset::state, &ready, 4);
    CHECK (channel.readStatus().heartbeat == 0);
    CHECK (channel.readStatus().state == shm::InferState::starting);

    beat (2, 1);
    CHECK (channel.readStatus().heartbeat == (uint64_t { 2 } << 32 | 1));

    UnmapViewOfFile (base);
    CloseHandle (mapping);
}
