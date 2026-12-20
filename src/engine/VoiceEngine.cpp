#include "VoiceEngine.h"

#include <algorithm>
#include <cmath>

namespace mv
{
// ─────────────────────────────────────────────────────────────────────
// El motor crece milestone a milestone:
//   M1 → volumen con rampa + pánico + limitador
//   M2 → stft (passthrough por el dominio frecuencial) + dry retrasado
//   N2 → + IdentityStream (Modo Identidad) y fundido entre modos
//   M3 → + SpectralEnvelope + PitchDetector (el laboratorio)
//   M4 → + PhaseVocoder (tono)
//   M5 → + warp de envolvente (formantes independientes) ← la tesis
//   M6 → + BreathGenerator + jitter
//
// El test 2 del blueprint ("neutro ⇒ passthrough") vigila este archivo
// en cada paso: con params.isNeutral() la salida debe seguir siendo la
// entrada, por muchas etapas que se hayan añadido.
// ─────────────────────────────────────────────────────────────────────

void VoiceEngine::prepare (double sampleRate, int maxBlockSize)
{
    prepare (sampleRate, maxBlockSize,
             ChunkLayout::fromMilliseconds (sampleRate, kDefaultChunkMs, kDefaultCrossfadeMs,
                                            kDefaultContextMs, kDefaultDeadlineMs));
}

void VoiceEngine::prepare (double sampleRate,
                           int maxBlockSize,
                           const ChunkLayout& identityLayout,
                           int bodyFftOrder)
{
    body.prepare (sampleRate, bodyFftOrder);
    identity.prepare (identityLayout);
    limiter.prepare (sampleRate);
    inputFadeStep = 1000.0f / (SafetyLimiter::kFadeInMs * static_cast<float> (sampleRate));
    outputGain.reset (sampleRate, EngineParameters::kSmoothingSeconds);
    dryWet.reset (sampleRate, EngineParameters::kSmoothingSeconds);
    identityMix.reset (sampleRate, kModeCrossfadeSeconds);

    // El camino seco se retrasa exactamente la latencia del STFT, para que
    // la mezcla y el bypass A/B no salten en el tiempo (FR-27).
    dryDelay.assign (static_cast<size_t> (body.getLatencySamples()), 0.0f);
    dryScratch.assign (static_cast<size_t> (std::max (1, maxBlockSize)), 0.0f);
    identityScratch.assign (dryScratch.size(), 0.0f);
    reset();
}

void VoiceEngine::reset() noexcept
{
    resetSignalPath();
    // Las rampas arrancan en el valor del primer bloque, no en 1.0: con el
    // volumen a -24 dB no deben colarse 20 ms a 0 dB.
    primed = false;
    wasPanicking = false;
}

void VoiceEngine::resetSignalPath() noexcept
{
    body.reset();
    identity.flush();
    limiter.reset();
    inputFade = 0.0f;
    std::fill (dryDelay.begin(), dryDelay.end(), 0.0f);
    dryPosition = 0;
}

void VoiceEngine::process (float* samples, int numSamples, EngineParameters params) noexcept
{
    const int maxChunk = static_cast<int> (dryScratch.size());
    if (maxChunk == 0)
    {
        jassertfalse; // process() antes de prepare()
        std::fill (samples, samples + numSamples, 0.0f);
        return;
    }

    // El host promete no pasar de maxBlockSize, pero un bloque mayor se
    // trocea en vez de desbordar el buffer del camino seco.
    while (numSamples > maxChunk)
    {
        processChunk (samples, maxChunk, params);
        samples += maxChunk;
        numSamples -= maxChunk;
    }
    processChunk (samples, numSamples, params);
}

void VoiceEngine::processChunk (float* samples,
                                int numSamples,
                                const EngineParameters& params) noexcept
{
    if (params.panic)
    {
        std::fill (samples, samples + numSamples, 0.0f);
        wasPanicking = true;
        return;
    }

    // Al soltar el pánico se vacía lo que había antes (si el pánico fue por
    // un acople, no debe volver a sonar) y se entra con la rampa de 50 ms.
    if (wasPanicking)
    {
        resetSignalPath();
        wasPanicking = false;
    }

    // En bypass, el Modo Cuerpo sale seco y sin volumen; con rampa, para
    // que conmutar el bypass no haga click.
    const float dryWetTarget = params.bypass ? 0.0f : params.dryWet;
    const float gainTarget = params.bypass ? 1.0f : params.outputGain;

    if (! primed)
    {
        outputGain.setCurrentAndTargetValue (gainTarget);
        dryWet.setCurrentAndTargetValue (dryWetTarget);
        identityMix.setCurrentAndTargetValue (params.identityMix);
        primed = true;
    }
    outputGain.setTargetValue (gainTarget);
    dryWet.setTargetValue (dryWetTarget);
    identityMix.setTargetValue (params.identityMix);

    sanitiseInput (samples, numSamples);
    fadeInInput (samples, numSamples);

    // Los dos modos se procesan siempre: así cambiar de uno a otro es un
    // fundido y el anillo del Modo Identidad nunca se queda sin entrada.
    std::copy (samples, samples + numSamples, identityScratch.begin());
    identity.process (identityScratch.data(), numSamples, params.bypass);
    processBody (samples, numSamples, params);

    for (int i = 0; i < numSamples; ++i)
    {
        const float mix = identityMix.getNextValue();
        samples[i] += mix * (identityScratch[static_cast<size_t> (i)] - samples[i]);
    }

    outputGain.applyGain (samples, numSamples);

    // El limitador es SIEMPRE la última etapa y no es opcional (§4.2).
    limiter.process (samples, numSamples);
}

void VoiceEngine::processBody (float* samples,
                               int numSamples,
                               const EngineParameters& params) noexcept
{
    delayDry (samples, numSamples);
    body.process (samples, numSamples, params);

    for (int i = 0; i < numSamples; ++i)
    {
        const float wet = dryWet.getNextValue();
        samples[i] = wet * samples[i] + (1.0f - wet) * dryScratch[static_cast<size_t> (i)];
    }
}

void VoiceEngine::fadeInInput (float* samples, int numSamples) noexcept
{
    // La rampa del limitador se gastaría durante la latencia, mientras sale
    // silencio, y la señal entraría de golpe al llegar. Aplicada a la
    // entrada, la rampa viaja con la señal por cualquier camino.
    for (int i = 0; i < numSamples && inputFade < 1.0f; ++i)
    {
        samples[i] *= inputFade;
        inputFade = std::min (1.0f, inputFade + inputFadeStep);
    }
}

void VoiceEngine::delayDry (const float* samples, int numSamples) noexcept
{
    const auto length = dryDelay.size();
    for (size_t i = 0; i < static_cast<size_t> (numSamples); ++i)
    {
        dryScratch[i] = dryDelay[dryPosition];
        dryDelay[dryPosition] = samples[i];
        dryPosition = (dryPosition + 1) % length;
    }
}

void VoiceEngine::sanitiseInput (float* samples, int numSamples) noexcept
{
    // Un NaN o un Inf del host se queda en cero: el limitador salvaría la
    // salida, pero no el estado de la STFT ni el segundo de contexto que
    // viaja a doble-infer.
    bool clipped = false;
    for (int i = 0; i < numSamples; ++i)
    {
        if (! std::isfinite (samples[i]))
            samples[i] = 0.0f;
        else if (std::abs (samples[i]) >= kInputClipLevel)
            clipped = true;
    }
    if (clipped)
        inputClipped.store (true, std::memory_order_relaxed);
}

} // namespace mv
