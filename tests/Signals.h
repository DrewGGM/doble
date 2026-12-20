#pragma once

/**
    Señales de prueba del Modo Cuerpo, compartidas por los tests de la
    envolvente, del detector de F0 y del motor.
*/

#include "dsp/PitchDetector.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace mv::test
{
constexpr double kTestSampleRate = 48000.0;

inline std::vector<float>
sine (size_t numSamples, float freqHz, float amplitude = 0.3f, double sampleRate = kTestSampleRate)
{
    std::vector<float> out (numSamples);
    for (size_t i = 0; i < numSamples; ++i)
        out[i] = amplitude
                 * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * freqHz
                                                 * static_cast<double> (i) / sampleRate));
    return out;
}

/** Una "voz" de laboratorio: un tren de impulsos (la glotis, con todos sus
    armónicos) a través de resonadores de dos polos en cascada (el tracto
    vocal, un formante por resonador). */
inline std::vector<float> formantVoice (size_t numSamples,
                                        float f0Hz,
                                        std::initializer_list<float> formantsHz,
                                        float bandwidthHz = 80.0f)
{
    const double fs = kTestSampleRate;
    std::vector<double> signal (numSamples, 0.0);
    for (double pulse = 0.0; std::ceil (pulse) < static_cast<double> (numSamples);
         pulse += fs / f0Hz)
        signal[static_cast<size_t> (std::ceil (pulse))] = 1.0;

    for (const float formantHz : formantsHz)
    {
        const double r = std::exp (-juce::MathConstants<double>::pi * bandwidthHz / fs);
        const double theta = juce::MathConstants<double>::twoPi * formantHz / fs;
        const double a1 = 2.0 * r * std::cos (theta);
        const double a2 = -r * r;
        double y1 = 0.0, y2 = 0.0;
        for (auto& s : signal)
        {
            const double y = s + a1 * y1 + a2 * y2;
            y2 = y1;
            y1 = y;
            s = y;
        }
    }

    std::vector<float> out (numSamples);
    for (size_t i = 0; i < numSamples; ++i)
        out[i] = static_cast<float> (signal[i]);

    // Normalizada a 0.3 de pico, como una voz a buen nivel.
    float peak = 0.0f;
    for (const float s : out)
        peak = std::max (peak, std::abs (s));
    for (auto& s : out)
        s *= 0.3f / peak;
    return out;
}

inline std::vector<float> formantVoice (size_t numSamples, float f0Hz, float formantHz)
{
    return formantVoice (numSamples, f0Hz, { formantHz });
}

/** Magnitudes de la STFT (Hann periódica) de la trama que empieza en start. */
inline std::vector<float>
magnitudesAt (const std::vector<float>& signal, size_t start, int fftOrder)
{
    const size_t n = size_t { 1 } << fftOrder;
    juce::dsp::FFT fft (fftOrder);
    std::vector<float> data (2 * n, 0.0f);
    for (size_t i = 0; i < n; ++i)
    {
        const double w = 0.5
                         - 0.5
                               * std::cos (juce::MathConstants<double>::twoPi
                                           * static_cast<double> (i) / static_cast<double> (n));
        data[i] = signal[start + i] * static_cast<float> (w);
    }
    fft.performRealOnlyForwardTransform (data.data(), true);

    std::vector<float> magnitudes (n / 2 + 1);
    for (size_t k = 0; k < magnitudes.size(); ++k)
        magnitudes[k] = std::hypot (data[2 * k], data[2 * k + 1]);
    return magnitudes;
}

/** El F0 más alejado de `expected` entre todos los análisis del detector a
    partir de la muestra `from`: un test de tono mira cada trama, no sólo la
    última. */
inline float worstF0 (const std::vector<float>& signal, size_t from, float expected)
{
    PitchDetector detector;
    detector.prepare (kTestSampleRate);
    const auto hop = static_cast<size_t> (detector.getFrameSize() / 2);
    detector.process (signal.data(), static_cast<int> (from));

    float worst = expected;
    for (size_t pos = from; pos + hop <= signal.size(); pos += hop)
    {
        detector.process (signal.data() + pos, static_cast<int> (hop));
        if (std::abs (detector.getF0() - expected) > std::abs (worst - expected))
            worst = detector.getF0();
    }
    return worst;
}

/** Frecuencia del máximo de un espectro entre dos frecuencias. */
inline float peakHz (const std::vector<float>& bins, int fftOrder, float fromHz, float toHz)
{
    const double binHz = kTestSampleRate / static_cast<double> (1 << fftOrder);
    const auto first = static_cast<size_t> (fromHz / binHz);
    const auto last = std::min (bins.size() - 1, static_cast<size_t> (toHz / binHz));
    size_t best = first;
    for (size_t k = first; k <= last; ++k)
        if (bins[k] > bins[best])
            best = k;
    return static_cast<float> (static_cast<double> (best) * binHz);
}

} // namespace mv::test
