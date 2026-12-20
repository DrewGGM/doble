#include "BreathNoise.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace mv
{
void BreathNoise::prepare (int fftSize, int hopSize) noexcept
{
    overlapGain = std::sqrt (static_cast<float> (fftSize) / static_cast<float> (hopSize));
    reset();
}

void BreathNoise::process (juce::dsp::Complex<float>* residual,
                           const float* envelope,
                           int numBins,
                           float amount) noexcept
{
    if (amount <= 0.0f || numBins < 2)
        return;
    amount = std::min (amount, 1.0f);

    // La energía de la voz y la de un ruido de magnitud 1, las dos bajo la
    // envolvente: lo que de verdad va a sonar.
    double voiceEnergy = 0.0;
    double noiseEnergy = 0.0;
    for (int k = 0; k < numBins; ++k)
    {
        const double weight = static_cast<double> (envelope[k]) * envelope[k];
        voiceEnergy += static_cast<double> (std::norm (residual[k])) * weight;
        noiseEnergy += weight;
    }
    if (voiceEnergy <= 0.0 || noiseEnergy <= 0.0)
        return;

    const auto noiseGain =
        overlapGain * static_cast<float> (std::sqrt (amount * voiceEnergy / noiseEnergy));
    const float voiceGain = std::sqrt (1.0f - amount);
    constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

    for (int k = 1; k < numBins - 1; ++k)
        residual[k] = voiceGain * residual[k] + std::polar (noiseGain, kTwoPi * random.nextUnit());

    // DC y Nyquist son reales en el espectro de una señal real: ahí el ruido
    // sólo puede elegir el signo.
    for (const int k : { 0, numBins - 1 })
    {
        const float sign = random.nextBipolar() < 0.0f ? -1.0f : 1.0f;
        residual[k] = { voiceGain * residual[k].real() + sign * noiseGain, 0.0f };
    }
}

} // namespace mv
