#include "PitchDetector.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace mv
{
namespace
{
/** McLeod: el periodo es el primer máximo que llega a esta fracción del
    más alto. Con 1.0 ganarían a menudo los múltiplos del periodo. */
constexpr float kKeyMaximumFraction = 0.9f;

/** Por encima de esta tasa se analiza una muestra de cada D: la trama y su
    FFT no crecen con la tasa (a 192 kHz serían de 16384 puntos en la pila
    del hilo de audio), y para F0 basta con lo que hay por debajo de 12 kHz. */
constexpr double kAnalysisRate = 48000.0;
} // namespace

void PitchDetector::prepare (double rate)
{
    decimation = std::max (1, static_cast<int> (std::round (rate / kAnalysisRate)));
    sampleRate = rate / decimation;
    minLag = static_cast<int> (std::floor (sampleRate / kMaxF0Hz));
    maxLag = static_cast<int> (std::ceil (sampleRate / kMinF0Hz));

    // La NSDF de un retardo τ compara W − τ muestras: con W ≥ 2·τ siempre se
    // compara al menos un periodo entero.
    int order = 1;
    while ((1 << order) < 2 * maxLag + 2)
        ++order;
    frameSize = 1 << order;

    fft = std::make_unique<juce::dsp::FFT> (order + 1);
    history.assign (static_cast<size_t> (frameSize), 0.0f);
    spectrum.assign (4 * static_cast<size_t> (frameSize), 0.0f);
    nsdf.assign (static_cast<size_t> (maxLag + 2), 0.0f);
    reset();
}

void PitchDetector::reset() noexcept
{
    std::fill (history.begin(), history.end(), 0.0f);
    filled = 0;
    skip = 0;
    f0 = 0.0f;
    clarity = 0.0f;
}

void PitchDetector::process (const float* samples, int numSamples) noexcept
{
    const int hop = frameSize / 2;

    for (int i = 0; i < numSamples; ++i)
    {
        if (skip > 0)
        {
            --skip;
            continue;
        }
        skip = decimation - 1;
        history[static_cast<size_t> (frameSize - hop + filled)] = samples[i];

        if (++filled == hop)
        {
            analyse();
            std::copy (history.begin() + hop, history.end(), history.begin());
            filled = 0;
        }
    }
}

void PitchDetector::analyse() noexcept
{
    const auto w = static_cast<size_t> (frameSize);

    // Autocorrelación por FFT con ceros detrás: con 2W puntos la correlación
    // circular coincide con la lineal en todos los retardos menores que W.
    std::copy (history.begin(), history.end(), spectrum.begin());
    std::fill (spectrum.begin() + static_cast<std::ptrdiff_t> (w), spectrum.end(), 0.0f);
    fft->performRealOnlyForwardTransform (spectrum.data(), true);
    for (size_t k = 0; k <= w; ++k)
    {
        const float re = spectrum[2 * k];
        const float im = spectrum[2 * k + 1];
        spectrum[2 * k] = re * re + im * im;
        spectrum[2 * k + 1] = 0.0f;
    }
    fft->performRealOnlyInverseTransform (spectrum.data());

    // m(τ) = Σ x_j² + x_{j+τ}² sobre las W − τ parejas, de un retardo al
    // siguiente quitando las dos muestras que dejan de solaparse.
    float energy = 2.0f * spectrum[0];
    nsdf[0] = energy > 0.0f ? 1.0f : 0.0f;
    for (size_t tau = 1; tau < nsdf.size(); ++tau)
    {
        energy -= history[tau - 1] * history[tau - 1] + history[w - tau] * history[w - tau];
        nsdf[tau] = energy > 0.0f ? 2.0f * spectrum[tau] / energy : 0.0f;
    }

    const int peak = findPeriodPeak();
    if (peak < 0)
    {
        f0 = clarity = 0.0f;
        return;
    }

    // Parábola por el pico y sus vecinos: precisión de fracción de muestra.
    // Sólo si es un máximo de verdad; en el borde de la búsqueda (minLag o
    // maxLag) la curva puede seguir subiendo y la parábola se iría lejos.
    const float before = nsdf[static_cast<size_t> (peak - 1)];
    const float at = nsdf[static_cast<size_t> (peak)];
    const float after = nsdf[static_cast<size_t> (peak + 1)];
    const float curvature = before - 2.0f * at + after;
    const bool interior = at >= before && at >= after && curvature < 0.0f;
    const float shift = interior ? 0.5f * (before - after) / curvature : 0.0f;

    clarity = std::clamp (at, 0.0f, 1.0f);
    f0 = clarity >= kClarityThreshold
             ? static_cast<float> (sampleRate / (static_cast<double> (peak) + shift))
             : 0.0f;
}

int PitchDetector::findPeriodPeak() const noexcept
{
    // Se sale primero del lóbulo de τ = 0, donde la señal aún se parece a sí
    // misma sin haber completado ningún periodo.
    int start = 1;
    while (start <= maxLag && nsdf[static_cast<size_t> (start)] > 0.0f)
        ++start;
    start = std::max (start, minLag);

    float highest = 0.0f;
    for (int tau = start; tau <= maxLag; ++tau)
        highest = std::max (highest, nsdf[static_cast<size_t> (tau)]);
    if (highest <= 0.0f)
        return -1;

    // El primer tramo positivo cuyo máximo llega al umbral.
    int best = -1;
    for (int tau = start; tau <= maxLag; ++tau)
    {
        const float value = nsdf[static_cast<size_t> (tau)];
        if (value > 0.0f && (best < 0 || value > nsdf[static_cast<size_t> (best)]))
            best = tau;

        const bool regionEnds = value <= 0.0f || tau == maxLag;
        if (regionEnds && best >= 0)
        {
            if (nsdf[static_cast<size_t> (best)] >= kKeyMaximumFraction * highest)
                return best;
            best = -1;
        }
    }
    return -1;
}

} // namespace mv
