#pragma once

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
    /** Razón de desplazamiento de tono. 1.0 = sin cambio.
        Deriva de semitonos: ratio = 2^(st/12). Actúa sobre LA FUENTE. */
    float pitchRatio = 1.0f;

    /** Razón de desplazamiento de formantes. 1.0 = sin cambio.
        Independiente de pitchRatio. Actúa sobre EL FILTRO. */
    float formantRatio = 1.0f;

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

    /** Devuelve true si todos los parámetros están en identidad.
        El test 2 del blueprint ("identidad ⇒ passthrough") se apoya
        en esto, y el motor puede usarlo para saltarse trabajo. */
    bool isIdentity() const noexcept
    {
        return pitchRatio == 1.0f
            && formantRatio == 1.0f
            && breath == 0.0f
            && jitter == 0.0f
            && dryWet == 1.0f
            && outputGain == 1.0f
            && ! panic;
    }
};

} // namespace mv
