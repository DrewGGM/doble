#pragma once

#include "IdentityStream.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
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
    convertir los atrasados (FR-35): esos ya no llegarían a sonar. El plazo
    que le da a cada conversión es el tiempo real que queda hasta que el
    audio mire su ranura, ni un bloque más: esperar de más una respuesta que
    ya no va a sonar retrasa el chunk siguiente.
*/
class ChunkWorker
{
public:
    ChunkWorker (IdentityStream& stream, Converter& converter, double sampleRate);

    /** Una vuelta. true si había trabajo (convertido o descartado). */
    bool step();

    /** Vuelve a empezar desde la posición actual del stream. */
    void restart() noexcept;

    // Medidores (FR-41), cualquier hilo.
    int getLastRoundTripMicros() const noexcept
    {
        return lastRoundTripMicros.load (std::memory_order_relaxed);
    }
    int64_t getChunksSkipped() const noexcept { return skipped.load (std::memory_order_relaxed); }

private:
    using Clock = std::chrono::steady_clock;

    /** Una observación de la posición publicada hecha justo al publicarse:
        dónde estaba la entrada y cuándo. */
    struct Anchor
    {
        int64_t written = 0;
        Clock::time_point time;
    };

    /** El trabajador mira cada milisegundo cuando no tiene nada que hacer:
        una posición nueva vista a menos de esto de la vuelta anterior es de
        este instante. */
    static constexpr std::chrono::milliseconds kFreshObservation { 3 };

    void observe (int64_t writtenNow, Clock::time_point now) noexcept;
    int millisecondsUntilDeadline (int64_t chunkIndex,
                                   int64_t writtenNow,
                                   Clock::time_point now) const noexcept;

    IdentityStream& stream;
    Converter& converter;
    double sampleRate;
    std::optional<Anchor> anchor;
    int64_t lastWritten = -1;
    Clock::time_point lastStep;
    bool positionKnown = false;
    uint32_t seenFlushes = 0;

    std::vector<float> window;
    std::vector<float> result;
    int64_t nextChunk = 0;

    std::atomic<int> lastRoundTripMicros { 0 };
    std::atomic<int64_t> skipped { 0 };
};

} // namespace mv
