#pragma once

#include "ChunkWorker.h"
#include "SharedMemoryLayout.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace mv
{
/** Lo último que publicó doble-infer sobre sí mismo. */
struct InferStatus
{
    uint64_t heartbeat = 0; // 0 hasta que late el proceso lanzado el último
    shm::InferState state = shm::InferState::starting;
    shm::Provider provider = shm::Provider::unknown;
    uint32_t vramMiB = 0;
    uint32_t modelRate = 0;
    uint32_t loadedVoiceSerial = 0;
    std::string message;
};

/**
    El extremo C++ de la memoria compartida (FR-33). Lo usa SOLO el hilo
    trabajador: el hilo de audio no sabe que existe (FR-34).

    Crea la región y los dos eventos con un nombre único por instancia; el
    proceso hijo recibe ese nombre por la línea de comandos y los abre.
*/
class SharedMemoryChannel final : public Converter
{
public:
    SharedMemoryChannel() = default;
    ~SharedMemoryChannel() override;

    SharedMemoryChannel (const SharedMemoryChannel&) = delete;
    SharedMemoryChannel& operator= (const SharedMemoryChannel&) = delete;
    SharedMemoryChannel (SharedMemoryChannel&&) = delete;
    SharedMemoryChannel& operator= (SharedMemoryChannel&&) = delete;

    bool open (uint32_t hostRate, uint32_t maxWindow, uint32_t maxResult);
    void close() noexcept;
    bool isOpen() const noexcept { return base != nullptr; }

    /** Nombre base que hay que pasar a doble-infer. */
    const std::string& getName() const noexcept { return name; }

    bool convert (const float* window,
                  int windowLength,
                  int64_t endPosition,
                  float* out,
                  int outLength,
                  int timeoutMs) override;

    /** Semitonos que se aplican al F0 antes de inferir (FR-42). */
    void setPitch (float semitones) noexcept { pitch.store (semitones, std::memory_order_relaxed); }

    /** Pide a doble-infer que cargue otra voz sin cortar el audio (FR-39).
        Devuelve el número de serie que confirmará loadedVoiceSerial. */
    uint32_t requestVoice (const std::string& utf8Path);

    void requestShutdown() noexcept;

    /** Borra el estado que publicó el proceso anterior y las órdenes que ya
        no aplican, y sube la generación, antes de lanzar uno nuevo sobre la
        misma región. */
    void resetForNewProcess() noexcept;

    /** Lo que publica el proceso de la generación actual. Mientras no haya
        latido de esa generación, el estado por defecto: lo que escriba un
        intérprete anterior que aún muere no cuenta. */
    InferStatus readStatus() const;

    /** Lo que tardó la inferencia de la última respuesta aceptada, medido
        por doble-infer: sin la ida y vuelta ni la espera del evento. */
    uint32_t getReportedInferenceMicros() const noexcept
    {
        return reportedInferenceMicros.load (std::memory_order_relaxed);
    }

private:
    uint8_t* at (size_t byteOffset) const noexcept { return base + byteOffset; }
    void writeRequest (uint64_t seq,
                       const float* window,
                       int windowLength,
                       int64_t endPosition,
                       int outLength) noexcept;
    bool readResponse (uint64_t seq, float* out, int outLength) noexcept;

    std::string name;
    void* mapping = nullptr;
    void* requestEvent = nullptr;
    void* responseEvent = nullptr;
    uint8_t* base = nullptr;

    uint32_t maxWindow = 0;
    uint32_t maxResult = 0;
    uint64_t nextSeq = 1;
    std::atomic<uint32_t> reportedInferenceMicros { 0 };
    uint32_t voiceSerial = 0;
    uint32_t generation = 0;
    std::atomic<float> pitch { 0.0f };
};

} // namespace mv
