#include "PhaseVocoder.h"

#include <algorithm>
#include <cmath>

namespace mv
{
namespace
{
constexpr float kPi = juce::MathConstants<float>::pi;
constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

/** Lleva una fase al rango [-π, π]. */
float wrapPhase (float phase) noexcept
{
    return phase - kTwoPi * std::floor ((phase + kPi) / kTwoPi);
}
} // namespace

void PhaseVocoder::prepare (int fftSize, int hopSize)
{
    expectedAdvance = kTwoPi * static_cast<float> (hopSize) / static_cast<float> (fftSize);

    const auto numBins = static_cast<size_t> (fftSize / 2 + 1);
    for (auto* v : { &lastPhase, &analysisPhase, &trueFrequency, &magnitude, &synthesisPhase })
        v->assign (numBins, 0.0f);
    shifted.assign (numBins, {});
    peaks.assign (numBins, 0);
    reset();
}

void PhaseVocoder::reset() noexcept
{
    std::fill (lastPhase.begin(), lastPhase.end(), 0.0f);
    std::fill (synthesisPhase.begin(), synthesisPhase.end(), 0.0f);
}

void PhaseVocoder::process (juce::dsp::Complex<float>* bins, int numBins, float pitchRatio) noexcept
{
    analyse (bins, numBins);

    // Sin desplazamiento los bins salen tal cual, y la fase de síntesis se
    // engancha a la de análisis: cuando el tono empiece a moverse, lo hará
    // desde la fase real de la voz y no desde una acumulada aparte.
    if (pitchRatio == 1.0f)
    {
        std::copy (analysisPhase.begin(), analysisPhase.begin() + numBins, synthesisPhase.begin());
        return;
    }

    std::fill (shifted.begin(), shifted.begin() + numBins, juce::dsp::Complex<float> {});
    const int numPeaks = findPeaks (numBins);
    for (int i = 0; i < numPeaks; ++i)
    {
        const int peak = peaks[static_cast<size_t> (i)];
        const int first = i == 0 ? 0 : (peaks[static_cast<size_t> (i - 1)] + peak) / 2 + 1;
        const int last =
            i + 1 == numPeaks ? numBins : (peak + peaks[static_cast<size_t> (i + 1)]) / 2 + 1;
        shiftRegion (peak, first, last, numBins, pitchRatio);
    }

    // Lo que sonó en cada bin es de donde parte la fase en la trama siguiente.
    for (size_t j = 0; j < static_cast<size_t> (numBins); ++j)
    {
        bins[j] = shifted[j];
        if (std::norm (shifted[j]) > 0.0f)
            synthesisPhase[j] = std::arg (shifted[j]);
    }

    // DC y Nyquist son reales en el espectro de una señal real.
    bins[0] = { bins[0].real(), 0.0f };
    bins[numBins - 1] = { bins[numBins - 1].real(), 0.0f };
}

void PhaseVocoder::analyse (const juce::dsp::Complex<float>* bins, int numBins) noexcept
{
    for (int k = 0; k < numBins; ++k)
    {
        const auto at = static_cast<size_t> (k);
        const float phase = std::arg (bins[k]);
        magnitude[at] = std::abs (bins[k]);
        analysisPhase[at] = phase;

        // Lo que la fase avanzó de más o de menos respecto a lo esperado para
        // el centro del bin es lo que la frecuencia real se aparta de él.
        const float deviation =
            wrapPhase (phase - lastPhase[at] - static_cast<float> (k) * expectedAdvance);
        trueFrequency[at] = static_cast<float> (k) + deviation / expectedAdvance;
        lastPhase[at] = phase;
    }
}

int PhaseVocoder::findPeaks (int numBins) noexcept
{
    int found = 0;
    for (int k = 0; k < numBins; ++k)
    {
        const auto at = static_cast<size_t> (k);
        const float m = magnitude[at];
        if (m > 0.0f && (k == 0 || m > magnitude[at - 1])
            && (k == numBins - 1 || m >= magnitude[at + 1]))
            peaks[static_cast<size_t> (found++)] = k;
    }
    return found;
}

void PhaseVocoder::shiftRegion (
    int peak, int first, int last, int numBins, float pitchRatio) noexcept
{
    // La región entera del pico se traslada sin estirarla: el lóbulo de la
    // ventana sigue igual de ancho, y un parcial sigue siendo un parcial. El
    // desplazamiento en bins es entero; lo que falta hasta la frecuencia
    // exacta lo pone el avance de fase.
    const auto p = static_cast<size_t> (peak);
    const float target = trueFrequency[p] * pitchRatio;
    const int destination = juce::roundToInt (target);
    if (destination < 0 || destination >= numBins)
        return;
    const int offset = destination - peak;
    const float peakPhase =
        wrapPhase (synthesisPhase[static_cast<size_t> (destination)] + expectedAdvance * target);

    for (int k = std::max (first, -offset); k < std::min (last, numBins - offset); ++k)
    {
        const auto source = static_cast<size_t> (k);
        const auto j = static_cast<size_t> (k + offset);

        // Con bloqueo, cada bin conserva respecto al pico la fase que tenía en
        // la entrada (Laroche & Dolson). Sin él, cada uno acumula la suya y la
        // relación entre vecinos se pierde: la phasiness.
        const float phase =
            phaseLocking ? peakPhase + analysisPhase[source] - analysisPhase[p]
                         : synthesisPhase[j] + expectedAdvance * trueFrequency[source] * pitchRatio;
        shifted[j] += std::polar (magnitude[source], phase);
    }
}

} // namespace mv
