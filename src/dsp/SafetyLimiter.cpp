#include "SafetyLimiter.h"

#include <algorithm>
#include <cmath>

namespace mv
{
namespace
{
bool allFinite (const float* samples, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
        if (! std::isfinite (samples[i]))
            return false;
    return true;
}

float millisecondsToSamples (float ms, double sampleRate) noexcept
{
    return static_cast<float> (sampleRate) * ms * 0.001f;
}
} // namespace

void SafetyLimiter::prepare (double sampleRate) noexcept
{
    ceiling = std::pow (10.0f, kCeilingDb / 20.0f);

    // Recuperación exponencial: tras ~kReleaseMs la ganancia ha recorrido
    // el 63 % del camino de vuelta a 1.
    releaseCoeff = std::exp (-1.0f / millisecondsToSamples (kReleaseMs, sampleRate));
    fadeStep = 1.0f / millisecondsToSamples (kFadeInMs, sampleRate);
    reset();
}

void SafetyLimiter::reset() noexcept
{
    gain = 1.0f;
    fadeGain = 0.0f;
}

void SafetyLimiter::process (float* samples, int numSamples) noexcept
{
    if (! allFinite (samples, numSamples))
    {
        std::fill (samples, samples + numSamples, 0.0f);
        failed.store (true, std::memory_order_relaxed);
        failureCount.fetch_add (1, std::memory_order_relaxed);

        // Al volver a sonar, se vuelve con rampa: el estado anterior al NaN
        // ya no es de fiar.
        fadeGain = 0.0f;
        return;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const float x = samples[i] * fadeGain;
        fadeGain = std::min (1.0f, fadeGain + fadeStep);

        // Ataque instantáneo: si la muestra supera el techo, la ganancia
        // baja en esa misma muestra a lo justo. Así el techo es una garantía
        // y no una tendencia, sin añadir latencia de lookahead. Al soltar,
        // la ganancia vuelve hacia 1 con la constante de release.
        const float magnitude = std::abs (x);
        const float needed = magnitude > ceiling ? ceiling / magnitude : 1.0f;
        gain = needed < gain ? needed : needed + (gain - needed) * releaseCoeff;

        samples[i] = x * gain;
    }
}

} // namespace mv
