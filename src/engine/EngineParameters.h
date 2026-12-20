#pragma once

#include "dsp/SpectralEnvelope.h"

namespace mv
{
/**
    Snapshot de parámetros tomado UNA VEZ al entrar en processBlock.

    El resto del bloque usa esta copia, de modo que ningún parámetro
    puede cambiar a mitad de trama (blueprint ADR-004). Es un POD
    deliberadamente: se copia por valor, no asigna memoria, y hace el
    procesado determinista — mismo audio + mismo EngineParameters
    produce siempre la misma salida, que es lo que permite testearlo.
*/
struct EngineParameters
{
    /** Rampa de cualquier cambio de parámetro continuo (FR-18): sin ella,
        mover un slider produce "zipper noise", escalones audibles. */
    static constexpr double kSmoothingSeconds = 0.02;

    /** Razón de desplazamiento de tono. 1.0 = sin cambio.
        Deriva de semitonos: ratio = 2^(st/12). Actúa sobre LA FUENTE. */
    float pitchRatio = 1.0f;

    /** Razón de desplazamiento de formantes. 1.0 = sin cambio.
        Independiente de pitchRatio. Actúa sobre EL FILTRO. */
    float formantRatio = 1.0f;

    /** Coeficientes cepstrales que forman la envolvente (FR-7). No altera
        la señal mientras nada se mueva: sólo decide dónde se corta entre
        fuente y filtro. */
    int cepstralOrder = SpectralEnvelope::kDefaultCepstralOrder;

    /** Bloqueo de fase por picos en el phase vocoder (FR-9). Apagarlo es el
        experimento A/B de M4; con el tono en 0 no cambia nada. */
    bool phaseLocking = true;

    /** Mezcla de aliento, 0.0 a 1.0. Ruido conformado por la
        envolvente actual, nunca ruido blanco plano (FR-15). */
    float breath = 0.0f;

    /** Profundidad de jitter de F0, 0.0 a 1.0 → hasta ±2 % (FR-16). */
    float jitter = 0.0f;

    /** Mezcla seco/procesado, 0.0 = sólo seco, 1.0 = sólo procesado. */
    float dryWet = 1.0f;

    /** Ganancia de salida lineal, aplicada ANTES del limitador. */
    float outputGain = 1.0f;

    /** true cuando el usuario pulsa pánico: silencia la salida (FR-22). */
    bool panic = false;

    /** Qué modo suena: 0 = Cuerpo, 1 = Identidad. El cambio se cruza con
        rampa; los dos caminos se procesan siempre. */
    float identityMix = 0.0f;

    /** Bypass del host: sale el seco con la latencia del modo, sin volumen
        ni efecto. El limitador y el pánico siguen activos (§4.2). */
    bool bypass = false;

    /** true si nada en el Modo Cuerpo altera la señal. El test 2 del
        blueprint ("neutro ⇒ passthrough") se apoya en esto. */
    bool isNeutral() const noexcept
    {
        return pitchRatio == 1.0f && formantRatio == 1.0f && breath == 0.0f && jitter == 0.0f
               && dryWet == 1.0f && outputGain == 1.0f && ! panic && identityMix == 0.0f
               && ! bypass;
    }
};

} // namespace mv
