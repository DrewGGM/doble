#pragma once

#include <vector>

namespace mv
{
/**
    Estimación de F0 por autocorrelación normalizada.

    Acústica: F0 es la frecuencia de vibración de las cuerdas vocales.
    Rangos típicos — hombre adulto 85-180 Hz, mujer adulta 165-255 Hz,
    niño 250-400 Hz. El susurro NO tiene F0: las cuerdas no vibran, sólo
    pasa aire turbulento por la glotis.

    Esa última frase es un requisito, no una curiosidad: el motor NO puede
    depender de F0 para funcionar (FR-12). Si el detector no encuentra tono,
    devuelve 0 y el resto de la cadena sigue procesando la envolvente con
    normalidad. Un susurro tiene que sonar a susurro modulado, no a error.

    Se usa para dos cosas, ninguna crítica:
      · mostrar el F0 detectado y el resultante en la UI (FR-25)
      · modular el jitter (FR-16)

    NO IMPLEMENTADO TODAVÍA · M3 · T3.3
*/
class PitchDetector
{
public:
    static constexpr float kMinF0Hz = 60.0f;
    static constexpr float kMaxF0Hz = 500.0f;

    /** Umbral de claridad por debajo del cual se considera que no hay
        tono (susurro, silencio, ruido). Ajústalo con tu propia voz. */
    static constexpr float kClarityThreshold = 0.35f;

    void prepare (double sampleRate, int frameSize);

    /** Devuelve F0 en Hz, o 0.0f si no hay tono detectable.
        Nunca devuelve NaN. */
    float estimate (const float* samples, int numSamples) noexcept;

    /** Claridad del último análisis, 0.0 a 1.0. Útil para pintar en la UI
        cuánto se fía el detector de lo que dice. */
    float getClarity() const noexcept { return clarity; }

private:
    double sampleRate = 44100.0;
    float clarity = 0.0f;
    std::vector<float> correlation;
};

} // namespace mv
