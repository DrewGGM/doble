#include "IdentityStream.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace mv
{
namespace
{
constexpr double kPi = 3.14159265358979323846;

/** El anillo de entrada guarda varias ventanas: el trabajador copia la
    suya con holgura antes de que el audio vuelva a pasar por encima. */
constexpr int kRingWindows = 4;

/** Salto del extractor de F0 y de los rasgos de RVC. */
constexpr int kFrameMs = 10;

int64_t nextPowerOfTwo (int64_t value) noexcept
{
    int64_t result = 1;
    while (result < value)
        result <<= 1;
    return result;
}

constexpr auto kRelaxed = std::memory_order_relaxed;

void clear (IdentityStream::SharedSamples& samples) noexcept
{
    for (auto& sample : samples)
        sample.store (0.0f, kRelaxed);
}
} // namespace

ChunkLayout ChunkLayout::fromMilliseconds (
    double sampleRate, int chunkMs, int crossfadeMs, int contextMs, int deadlineMs) noexcept
{
    const int frame = static_cast<int> (sampleRate) / (1000 / kFrameMs);
    const auto frames = [frame] (int ms) { return (ms / kFrameMs) * frame; };

    ChunkLayout layout;
    layout.chunk = frames (chunkMs);
    layout.crossfade = frames (crossfadeMs);
    layout.context = frames (contextMs);
    layout.deadline = frames (deadlineMs);
    return layout;
}

void IdentityStream::prepare (const ChunkLayout& newLayout)
{
    layout = newLayout;

    const int64_t capacity = nextPowerOfTwo (int64_t { kRingWindows } * layout.windowLength());
    // Un vector de atómicos no se redimensiona (no se pueden mover): se
    // construye otro, ya a cero.
    inputRing = SharedSamples (static_cast<size_t> (capacity));
    ringMask = capacity - 1;

    for (auto& slot : slots)
        slot.samples = SharedSamples (static_cast<size_t> (layout.resultLength()));

    current.assign (static_cast<size_t> (layout.resultLength()), 0.0f);
    previous.assign (static_cast<size_t> (layout.resultLength()), 0.0f);
    dryRing.assign (static_cast<size_t> (std::max (1, layout.latency())), 0.0f);

    // Medio Hann: entra suave y sale suave, y fadeIn + fadeOut = 1 en cada
    // muestra, así que dos señales iguales se cosen sin cambiar de nivel.
    fadeIn.resize (static_cast<size_t> (layout.crossfade));
    for (size_t j = 0; j < fadeIn.size(); ++j)
        fadeIn[j] = static_cast<float> (0.5
                                        - 0.5
                                              * std::cos (kPi * (static_cast<double> (j) + 0.5)
                                                          / static_cast<double> (fadeIn.size())));
    reset();
}

void IdentityStream::reset() noexcept
{
    flush();
    position = 0;
    flushedUpTo = 0;
    renderOffset = -1;
    nextChunk = 0;
    // El primer chunk empieza a sonar cuando su plazo vence: C + D.
    samplesToNextChunk = layout.chunk + layout.deadline;
    written.store (0, std::memory_order_release);
}

void IdentityStream::flush() noexcept
{
    clear (inputRing);
    std::fill (dryRing.begin(), dryRing.end(), 0.0f);
    for (auto& slot : slots)
        slot.chunkIndex.store (-1, std::memory_order_relaxed);

    currentIsWet = previousIsWet = false;
    dryPosition = 0;
    // Un resultado que ya estaba en camino se calculó con el audio de antes:
    // ningún chunk cuya ventana acabe aquí o antes vuelve a sonar.
    flushedUpTo = position;
    flushes.fetch_add (1, std::memory_order_release);
}

void IdentityStream::process (float* samples, int numSamples, bool forceDry) noexcept
{
    // El trabajador que lea una muestra de este bloque verá, como mínimo, la
    // posición publicada al final del anterior: es lo que comprueba readInput.
    std::atomic_thread_fence (std::memory_order_release);
    const auto dryLength = dryRing.size();

    for (int i = 0; i < numSamples; ++i)
    {
        const float input = samples[i];
        inputRing[static_cast<size_t> (position & ringMask)].store (input, kRelaxed);
        ++position;

        const float dry = dryRing[dryPosition];
        dryRing[dryPosition] = input;
        dryPosition = (dryPosition + 1) % dryLength;

        if (samplesToNextChunk == 0)
        {
            startChunk (nextChunk++, forceDry);
            renderOffset = 0;
            samplesToNextChunk = layout.chunk;
        }
        --samplesToNextChunk;

        samples[i] = renderOffset < 0 ? dry : renderSample (dry, renderOffset++);
    }

    written.store (position, std::memory_order_release);
}

void IdentityStream::startChunk (int64_t chunkIndex, bool forceDry) noexcept
{
    std::swap (previous, current);
    previousIsWet = currentIsWet;

    auto& slot = slots[static_cast<size_t> (chunkIndex % kResultSlots)];
    currentIsWet = false;

    if (forceDry || (chunkIndex + 1) * layout.chunk <= flushedUpTo)
        return;

    if (slot.chunkIndex.load (std::memory_order_acquire) == chunkIndex)
    {
        for (size_t j = 0; j < current.size(); ++j)
            current[j] = slot.samples[j].load (kRelaxed);

        // Si el trabajador reescribió la ranura mientras se copiaba, la copia
        // no vale: mejor seco que una mezcla de dos chunks.
        std::atomic_thread_fence (std::memory_order_acquire);
        currentIsWet = slot.chunkIndex.load (std::memory_order_relaxed) == chunkIndex;
    }

    played.fetch_add (1, std::memory_order_relaxed);
    if (! currentIsWet)
        lost.fetch_add (1, std::memory_order_relaxed);
}

float IdentityStream::renderSample (float dry, int offset) const noexcept
{
    const auto j = static_cast<size_t> (offset);
    const float now = currentIsWet ? current[j] : dry;

    if (j >= fadeIn.size())
        return now;

    // La cola del chunk anterior se modeló sobre este mismo tramo de
    // entrada: cruzarla con la cabeza del nuevo quita el click (FR-37). Si
    // alguno de los dos falta, se cruza con el seco (FR-36).
    const float before = previousIsWet ? previous[static_cast<size_t> (layout.chunk) + j] : dry;
    return before + (now - before) * fadeIn[j];
}

bool IdentityStream::readInput (int64_t end, float* destination, int length) const noexcept
{
    const int64_t start = end - length;

    for (int i = 0; i < length; ++i)
    {
        const int64_t at = start + i;
        destination[i] =
            at < 0 ? 0.0f : inputRing[static_cast<size_t> (at & ringMask)].load (kRelaxed);
    }

    // Válido sólo si el audio no ha dado la vuelta al anillo por encima de
    // lo copiado mientras se copiaba. El audio escribe un bloque antes de
    // publicarlo, así que se deja un chunk de margen (el chunk nunca es
    // menor que el bloque del host).
    std::atomic_thread_fence (std::memory_order_acquire);
    const auto capacity = ringMask + 1;
    return written.load (std::memory_order_relaxed) - std::max<int64_t> (start, 0)
           <= capacity - layout.chunk;
}

void IdentityStream::publishResult (int64_t chunkIndex, const float* result) noexcept
{
    auto& slot = slots[static_cast<size_t> (chunkIndex % kResultSlots)];

    slot.chunkIndex.store (-1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    for (size_t j = 0; j < slot.samples.size(); ++j)
        slot.samples[j].store (result[j], kRelaxed);
    slot.chunkIndex.store (chunkIndex, std::memory_order_release);
}

} // namespace mv
