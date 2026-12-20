#include "VoiceEngine.h"

#include <algorithm>

namespace mv
{
// ─────────────────────────────────────────────────────────────────────
// El motor crece milestone a milestone:
//   M1 → passthrough + volumen con rampa + pánico + limitador
//   M2 → stft (passthrough seguro por el dominio frecuencial)
//   M3 → + SpectralEnvelope + PitchDetector (el laboratorio)
//   M4 → + PhaseVocoder (tono)
//   M5 → + warp de envolvente (formantes independientes) ← la tesis
//   M6 → + BreathGenerator + jitter + retardo del dry
//
// El test 2 del blueprint ("identidad ⇒ passthrough") vigila este archivo
// en cada paso: con params.isIdentity() la salida debe seguir siendo la
// entrada, por muchas etapas que se hayan añadido.
// ─────────────────────────────────────────────────────────────────────

void VoiceEngine::prepare (double sampleRate, int maxBlockSize)
{
    juce::ignoreUnused (maxBlockSize);
    limiter.prepare (sampleRate);
    outputGain.reset (sampleRate, kSmoothingSeconds);
    reset();
}

void VoiceEngine::reset() noexcept
{
    limiter.reset();
    outputGain.setCurrentAndTargetValue (1.0f);
    wasPanicking = false;
}

void VoiceEngine::process (float* samples, int numSamples, EngineParameters params) noexcept
{
    if (params.panic)
    {
        std::fill (samples, samples + numSamples, 0.0f);
        wasPanicking = true;
        return;
    }

    // Al soltar el pánico se vuelve a entrar con la rampa de 50 ms, igual
    // que al arrancar: cortar de golpe es seguro, volver de golpe no.
    if (wasPanicking)
    {
        limiter.reset();
        wasPanicking = false;
    }

    outputGain.setTargetValue (params.outputGain);
    outputGain.applyGain (samples, numSamples);

    // El limitador es SIEMPRE la última etapa y no es opcional (§4.2).
    limiter.process (samples, numSamples);
}

} // namespace mv
