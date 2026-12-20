#include "ChunkWorker.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace mv
{
namespace
{
/** Lo que el otro proceso devuelva por encima de esto (+12 dBFS) no es voz:
    es un modelo roto, y mejor suena el seco que un estallido limitado. */
constexpr float kMaxResultLevel = 4.0f;

bool isPlayable (const std::vector<float>& samples) noexcept
{
    return std::all_of (samples.begin(), samples.end(), [] (float s)
                        { return std::isfinite (s) && std::abs (s) <= kMaxResultLevel; });
}
} // namespace
ChunkWorker::ChunkWorker (IdentityStream& streamToFeed, Converter& converterToUse, double rate)
    : stream (streamToFeed),
      converter (converterToUse),
      sampleRate (rate),
      window (static_cast<size_t> (streamToFeed.getLayout().windowLength())),
      result (static_cast<size_t> (streamToFeed.getLayout().resultLength()))
{
    restart();
}

void ChunkWorker::restart() noexcept
{
    nextChunk = stream.getWrittenPosition() / stream.getLayout().chunk;
    positionKnown = false;
    seenFlushes = stream.getFlushCount();
    lastRoundTripMicros.store (0, std::memory_order_relaxed);
    anchor.reset();
    lastWritten = -1;
}

void ChunkWorker::observe (int64_t writtenNow, Clock::time_point now) noexcept
{
    // Una posición nueva vista poco después de la vuelta anterior acaba de
    // publicarse: ancla el reloj de la entrada. Vista al salir de una
    // conversión, pudo publicarse en cualquier momento de ella, y no ancla.
    const bool fresh = now - lastStep <= kFreshObservation;
    if (writtenNow != lastWritten && (fresh || ! anchor.has_value()))
        anchor = Anchor { writtenNow, now };
    lastWritten = writtenNow;
    lastStep = now;
}

bool ChunkWorker::step()
{
    const auto& layout = stream.getLayout();
    const int64_t writtenNow = stream.getWrittenPosition();
    const auto now = Clock::now();
    observe (writtenNow, now);
    const int64_t complete = writtenNow / layout.chunk;

    if (complete <= nextChunk)
        return false;

    const int64_t chunkIndex = complete - 1;
    skipped.fetch_add (chunkIndex - nextChunk, std::memory_order_relaxed);
    nextChunk = chunkIndex + 1;

    const int timeoutMs = millisecondsUntilDeadline (chunkIndex, writtenNow, now);
    const int64_t end = (chunkIndex + 1) * layout.chunk;

    if (timeoutMs <= 0 || ! stream.readInput (end, window.data(), layout.windowLength()))
    {
        skipped.fetch_add (1, std::memory_order_relaxed);
        return true;
    }

    const auto started = Clock::now();
    // 0 = posición desconocida: tras un reinicio, la caché de F0 del otro
    // lado podría ser de la línea de tiempo anterior.
    // Un pánico borró el audio, no las posiciones: tampoco vale la caché.
    if (const auto flushes = stream.getFlushCount(); flushes != seenFlushes)
    {
        seenFlushes = flushes;
        positionKnown = false;
    }
    const int64_t sentEnd = positionKnown ? end : 0;
    positionKnown = true;
    const bool converted = converter.convert (window.data(), layout.windowLength(), sentEnd,
                                              result.data(), layout.resultLength(), timeoutMs);
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::microseconds> (Clock::now() - started);
    // Un NaN de doble-infer silenciaría el bloque entero en el limitador, y
    // por la mezcla también el Modo Cuerpo: ese chunk cae a seco (FR-36).
    if (converted && isPlayable (result))
    {
        // Sólo las que llegan: un plazo vencido mediría el plazo, no la GPU.
        lastRoundTripMicros.store (static_cast<int> (elapsed.count()), std::memory_order_relaxed);
        stream.publishResult (chunkIndex, result.data());
    }
    return true;
}

int ChunkWorker::millisecondsUntilDeadline (int64_t chunkIndex,
                                            int64_t writtenNow,
                                            Clock::time_point now) const noexcept
{
    // El chunk k empieza a sonar cuando la entrada llega a (k+1)C + D: el
    // audio mira la ranura al procesar el bloque que contiene ese punto, y
    // ese bloque no llega antes de que el micrófono pase por él. Dónde está
    // la entrada ahora se estima desde el ancla, al ritmo de la tasa: lo
    // publicado va por detrás del reloj real, y tras una conversión larga,
    // muy por detrás. Nunca por delante de lo ya publicado.
    const auto& layout = stream.getLayout();
    const int64_t deadline = (chunkIndex + 1) * layout.chunk + layout.deadline;
    const std::chrono::duration<double> sinceAnchor = now - anchor->time;
    const auto inputNow = std::max (
        writtenNow, anchor->written + static_cast<int64_t> (sinceAnchor.count() * sampleRate));
    return static_cast<int> (static_cast<double> (deadline - inputNow) * 1000.0 / sampleRate);
}

} // namespace mv
