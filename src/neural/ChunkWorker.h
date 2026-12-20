#pragma once

#include "IdentityStream.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace mv
{
/** Lo que convierte una ventana de audio en la voz del personaje. En el
    producto es el proceso doble-infer al otro lado de la memoria
    compartida; en los tests, un doble determinista. */
class Converter
{
public:
    virtual ~Converter() = default;

    /** Convierte la ventana y escribe en out las últimas outLength muestras
        convertidas. endPosition es la posición absoluta de la última muestra
        + 1: deja al otro lado reaprovechar lo que ya calculó de la ventana
        anterior. false si falló o si no terminó en timeoutMs. */
    virtual bool convert (const float* window,
                          int windowLength,
                          int64_t endPosition,
                          float* out,
                          int outLength,
                          int timeoutMs) = 0;
};

/**
    El hilo trabajador del Modo Identidad, sin el hilo (FR-34): cada step()
    mira si hay un chunk completo, arma su ventana con contexto, lo convierte
    y publica el resultado. Separado del hilo real para que los tests puedan
    avanzar el tiempo a mano.

    Si va tarde, salta directamente al último chunk completo en vez de
    convertir los atrasados (FR-35): esos ya no llegarían a sonar.
*/
class ChunkWorker
{
public:
    ChunkWorker (IdentityStream& stream, Converter& converter, double sampleRate, int maxBlockSize);

    /** Una vuelta. true si había trabajo (convertido o descartado). */
    bool step();

    /** Vuelve a empezar desde la posición actual del stream. */
    void restart() noexcept;

    /** El bloque del host puede cambiar sin cambiar la geometría. */
    void setBlockSize (int maxBlockSize) noexcept { blockSlack = maxBlockSize; }

    // Medidores (FR-41), cualquier hilo.
    int getLastRoundTripMicros() const noexcept
    {
        return lastRoundTripMicros.load (std::memory_order_relaxed);
    }
    int64_t getChunksSkipped() const noexcept { return skipped.load (std::memory_order_relaxed); }

private:
    int millisecondsUntilDeadline (int64_t chunkIndex, int64_t writtenNow) const noexcept;

    IdentityStream& stream;
    Converter& converter;
    double sampleRate;
    int blockSlack; // muestras: un bloque del host
    bool positionKnown = false;
    uint32_t seenFlushes = 0;

    std::vector<float> window;
    std::vector<float> result;
    int64_t nextChunk = 0;

    std::atomic<int> lastRoundTripMicros { 0 };
    std::atomic<int64_t> skipped { 0 };
};

} // namespace mv
