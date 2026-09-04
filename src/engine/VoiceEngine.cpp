#include "VoiceEngine.h"

#include <algorithm>

namespace mv
{
// ─────────────────────────────────────────────────────────────────────
// M2 en adelante. El motor crece milestone a milestone:
//   M2 → stft + limiter (passthrough seguro por el dominio frecuencial)
//   M3 → + SpectralEnvelope + PitchDetector (el laboratorio)
//   M4 → + PhaseVocoder (tono)
//   M5 → + warp de envolvente (formantes independientes) ← la tesis
//   M6 → + BreathGenerator + jitter + retardo del dry
//
// El test 2 del blueprint ("identidad ⇒ passthrough") vigila este archivo
// en cada paso: con params.isIdentity() la salida debe seguir siendo la
// entrada, por muchas etapas que se hayan añadido. Es el tripwire más
// barato y más útil de todo el proyecto.
// ─────────────────────────────────────────────────────────────────────

VoiceEngine::VoiceEngine() = default;

void VoiceEngine::prepare (double sampleRate, int maxBlockSize)
{
    stft.prepare (sampleRate, maxBlockSize);
    limiter.prepare (sampleRate);

    // Línea de retardo del camino seco: tiene que igualar exactamente la
    // latencia del STFT para que el bypass A/B no salte en el tiempo.
    dryDelay.assign (static_cast<size_t> (stft.getLatencySamples() + maxBlockSize), 0.0f);
    dryWritePos = 0;

    reset();
}

void VoiceEngine::reset() noexcept
{
    stft.reset();
    limiter.reset();
    detectedF0 = 0.0f;
    std::fill (dryDelay.begin(), dryDelay.end(), 0.0f);
}

void VoiceEngine::process (float* samples, int numSamples, EngineParameters params) noexcept
{
    if (params.panic)
    {
        std::fill (samples, samples + numSamples, 0.0f);
        return;
    }

    // TODO(M2): retardar el camino seco, procesar el húmedo por stft,
    //           mezclar según params.dryWet, aplicar params.outputGain.
    juce::ignoreUnused (params);

    // El limitador es SIEMPRE la última etapa y no es opcional (§4.2).
    limiter.process (samples, numSamples);
}

} // namespace mv
