#include "PhaseVocoder.h"

#include <algorithm>
#include <cmath>

namespace mv
{
namespace
{
constexpr float kPi = juce::MathConstants<float>::pi;
constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

/** Al volver a razón 1, cada trama recorta a la mitad lo que la fase de
    síntesis se aparta de la de análisis; por debajo de kSynchronised ya
    salen los bins tal cual. Saltar de golpe a la fase de análisis cancelaría
    a medias los parciales con las tramas que aún se solapan. */
constexpr float kResyncPerFrame = 0.5f;
constexpr float kSynchronised = 0.01f; // radianes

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
    synchronised = true;
}

void PhaseVocoder::process (juce::dsp::Complex<float>* bins, int numBins, float pitchRatio) noexcept
{
    analyse (bins, numBins);

    // Sin desplazamiento los bins salen tal cual, y la fase de síntesis se
    // engancha a la de análisis: cuando el tono empiece a moverse, lo hará
    // desde la fase real de la voz y no desde una acumulada aparte.
    const bool shifting = pitchRatio != 1.0f;
    if (! shifting && synchronised)
    {
        std::copy (analysisPhase.begin(), analysisPhase.begin() + numBins, synthesisPhase.begin());
        return;
    }

    std::fill (shifted.begin(), shifted.begin() + numBins, juce::dsp::Complex<float> {});
    const int numPeaks = findPeaks (numBins);
    const float resync = shifting ? 0.0f : kResyncPerFrame;
    float worstError = 0.0f;
    for (int i = 0; i < numPeaks; ++i)
    {
        const int peak = peaks[static_cast<size_t> (i)];
        const int first = i == 0 ? 0 : (peaks[static_cast<size_t> (i - 1)] + peak) / 2 + 1;
        const int last =
            i + 1 == numPeaks ? numBins : (peak + peaks[static_cast<size_t> (i + 1)]) / 2 + 1;
        worstError =
            std::max (worstError, shiftRegion (peak, first, last, numBins, pitchRatio, resync));
    }
    synchronised = ! shifting && worstError < kSynchronised;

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

float PhaseVocoder::shiftRegion (
    int peak, int first, int last, int numBins, float pitchRatio, float resync) noexcept
{
    // La región entera del pico se traslada sin estirarla: el lóbulo de la
    // ventana sigue igual de ancho, y un parcial sigue siendo un parcial. El
    // desplazamiento en bins es entero; lo que falta hasta la frecuencia
    // exacta lo pone el avance de fase.
    // Se redondea el desplazamiento, no el destino: así el lóbulo queda a
    // menos de medio bin de la frecuencia que marca la fase.
    const auto p = static_cast<size_t> (peak);
    const float target = trueFrequency[p] * pitchRatio;
    const int offset = juce::roundToInt (target - trueFrequency[p]);
    const int destination = peak + offset;
    if (destination < 0 || destination >= numBins)
        return 0.0f;
    float peakPhase =
        wrapPhase (synthesisPhase[static_cast<size_t> (destination)] + expectedAdvance * target);
    const float peakError = wrapPhase (analysisPhase[p] - peakPhase);
    peakPhase += resync * peakError;

    for (int k = std::max (first, -offset); k < std::min (last, numBins - offset); ++k)
    {
        const auto source = static_cast<size_t> (k);
        const auto j = static_cast<size_t> (k + offset);

        // Con bloqueo, cada bin conserva respecto al pico la fase que tenía en
        // la entrada (Laroche & Dolson). Sin él, cada uno acumula la suya y la
        // relación entre vecinos se pierde: la phasiness.
        float phase =
            phaseLocking ? peakPhase + analysisPhase[source] - analysisPhase[p]
                         : synthesisPhase[j] + expectedAdvance * trueFrequency[source] * pitchRatio;
        if (! phaseLocking)
            phase += resync * wrapPhase (analysisPhase[source] - phase);
        shifted[j] += std::polar (magnitude[source], phase);
    }
    return std::abs (peakError);
}

} // namespace mv
