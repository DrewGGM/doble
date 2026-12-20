#pragma once

#include "EngineParameters.h"
#include "dsp/SafetyLimiter.h"
#include "dsp/StftEngine.h"

#include <juce_dsp/juce_dsp.h>

#include <atomic>
#include <vector>

namespace mv
{
/**
    Orquesta la cadena del Modo Cuerpo y posee todos sus buffers.

    Éste es el contrato entre el núcleo DSP y JUCE (blueprint §3.6): prepare,
    process y reset, más indicadores atómicos de sólo lectura para la UI.
    Nada de JUCE entra por aquí salvo juce_dsp, y por eso los tests pueden
    ejercitar el motor entero sin abrir una tarjeta de sonido.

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
    /** Rampa de cualquier cambio de parámetro continuo (FR-18): sin ella,
        mover un slider produce "zipper noise", escalones audibles. */
    static constexpr double kSmoothingSeconds = 0.02;

    /** A partir de aquí la entrada se considera saturada: el aviso de clip
        se refiere al micrófono, no a la salida (caso borde del PRD). */
    static constexpr float kInputClipLevel = 0.999f;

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
    int getFailureCount() const noexcept { return limiter.getFailureCount(); }
    void clearFailure() noexcept { limiter.clearFailure(); }

    /** true si la entrada llegó a saturar desde el último clearInputClip(). */
    bool hasInputClipped() const noexcept { return inputClipped.load (std::memory_order_relaxed); }
    void clearInputClip() noexcept { inputClipped.store (false, std::memory_order_relaxed); }

private:
    void processChunk (float* samples, int numSamples, const EngineParameters& params) noexcept;
    void resetSignalPath() noexcept;
    void fadeInInput (float* samples, int numSamples) noexcept;
    void delayDry (const float* samples, int numSamples) noexcept;
    void detectInputClip (const float* samples, int numSamples) noexcept;

    StftEngine stft;
    SafetyLimiter limiter;
    juce::SmoothedValue<float> outputGain;
    juce::SmoothedValue<float> dryWet;

    std::vector<float> dryDelay;   // línea de retardo circular del camino seco
    std::vector<float> dryScratch; // el seco ya retrasado del bloque en curso
    size_t dryPosition = 0;

    std::atomic<bool> inputClipped { false };
    float inputFade = 0.0f; // rampa de entrada de 50 ms (FR-23), 0 → 1
    float inputFadeStep = 1.0f;
    bool wasPanicking = false;
    bool primed = false;
};

} // namespace mv
