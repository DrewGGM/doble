#pragma once

#include "EngineParameters.h"
#include "dsp/StftEngine.h"
#include "dsp/SafetyLimiter.h"
#include <vector>

namespace mv
{
/**
    Orquesta la cadena completa y posee todos los buffers.

    Éste es el contrato entre el núcleo DSP y JUCE (blueprint §3.6). Tres
    métodos, ni uno más. Nada de JUCE entra por aquí salvo juce_dsp, y por
    eso los tests pueden ejercitar el motor entero sin abrir una tarjeta de
    sonido.

    Flujo por trama (§3.4):

        env       = SpectralEnvelope::estimate(|spectrum|)   ← EL FILTRO
        residual  = |spectrum| / max(env, eps)               ← LA FUENTE
        residual' = PhaseVocoder::shift(residual, pitchRatio)
        env'      = SpectralEnvelope::warp(env, formantRatio)
        spectrum' = (env' · residual') · e^{jφ'}

    Las dos primeras líneas son el proyecto entero. El resto es andamiaje.
*/
class VoiceEngine
{
public:
    VoiceEngine();

    /** Reserva TODO. Después de esto, process() no asigna memoria jamás. */
    void prepare (double sampleRate, int maxBlockSize);

    void reset() noexcept;

    /** Procesa un bloque in-place. Corre en el hilo de audio: sin new,
        sin locks, sin E/S, sin excepciones (blueprint §4.1).

        params se recibe por valor a propósito — es el snapshot tomado al
        entrar en processBlock, y copiarlo garantiza que no cambie a mitad
        de trama (ADR-004). */
    void process (float* samples, int numSamples, EngineParameters params) noexcept;

    int getLatencySamples() const noexcept { return stft.getLatencySamples(); }

    /** Bandera de fallo del limitador. La UI la lee para avisar (FR-20). */
    bool hasFailed() const noexcept { return limiter.hasFailed(); }
    void clearFailure() noexcept { limiter.clearFailure(); }

    /** Último F0 detectado en Hz, o 0 si no hay tono. Sólo para la UI. */
    float getDetectedF0() const noexcept { return detectedF0; }

private:
    StftEngine    stft;
    SafetyLimiter limiter;

    std::vector<float> dryDelay;   // línea de retardo para el A/B (FR-27)
    int   dryWritePos = 0;
    float detectedF0 = 0.0f;

    // TODO(M3-M6): SpectralEnvelope, PhaseVocoder, PitchDetector,
    //              BreathGenerator entran aquí conforme se implementen.
};

} // namespace mv
