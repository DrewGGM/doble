#include "ChunkWorker.h"

#include <chrono>

namespace mv
{
ChunkWorker::ChunkWorker (IdentityStream& streamToFeed,
                          Converter& converterToUse,
                          double rate,
                          int maxBlockSize)
    : stream (streamToFeed),
      converter (converterToUse),
      sampleRate (rate),
      blockSlack (maxBlockSize),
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
}

bool ChunkWorker::step()
{
    const auto& layout = stream.getLayout();
    const int64_t writtenNow = stream.getWrittenPosition();
    const int64_t complete = writtenNow / layout.chunk;

    if (complete <= nextChunk)
        return false;

    const int64_t chunkIndex = complete - 1;
    skipped.fetch_add (chunkIndex - nextChunk, std::memory_order_relaxed);
    nextChunk = chunkIndex + 1;

    const int timeoutMs = millisecondsUntilDeadline (chunkIndex, writtenNow);
    const int64_t end = (chunkIndex + 1) * layout.chunk;

    if (timeoutMs <= 0 || ! stream.readInput (end, window.data(), layout.windowLength()))
    {
        skipped.fetch_add (1, std::memory_order_relaxed);
        return true;
    }

    const auto started = std::chrono::steady_clock::now();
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
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds> (
        std::chrono::steady_clock::now() - started);
    if (converted)
    {
        // Sólo las que llegan: un plazo vencido mediría el plazo, no la GPU.
        lastRoundTripMicros.store (static_cast<int> (elapsed.count()), std::memory_order_relaxed);
        stream.publishResult (chunkIndex, result.data());
    }
    return true;
}

int ChunkWorker::millisecondsUntilDeadline (int64_t chunkIndex, int64_t writtenNow) const noexcept
{
    // El chunk k empieza a sonar cuando la entrada llega a (k+1)C + D. La
    // posición publicada va hasta un bloque por detrás del reloj real, y el
    // audio no mira la ranura hasta procesar el bloque que contiene ese
    // punto: un bloque de holgura. Publicar tarde no hace daño.
    const auto& layout = stream.getLayout();
    const int64_t deadline = (chunkIndex + 1) * layout.chunk + layout.deadline + blockSlack;
    return static_cast<int> (static_cast<double> (deadline - writtenNow) * 1000.0 / sampleRate);
}

} // namespace mv
