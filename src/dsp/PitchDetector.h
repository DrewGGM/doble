#pragma once

#include <juce_dsp/juce_dsp.h>
#include <memory>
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

    El método es el de McLeod (NSDF): la autocorrelación de la trama
    dividida por la energía de los dos trozos que compara, que vale 1 cuando
    la señal se repite exactamente al cabo de τ muestras. El primer máximo
    que llega al 90 % del más alto es el periodo; quedarse con el más alto a
    secas confunde a menudo F0 con F0/2. La autocorrelación se calcula por
    FFT y la posición del pico se afina con una parábola.

    Hoy sólo alimenta la lectura de F0 de la UI (FR-25): el procesado de la
    voz no depende de él (FR-12).
*/
class PitchDetector
{
public:
    static constexpr float kMinF0Hz = 60.0f;
    static constexpr float kMaxF0Hz = 500.0f;

    /** Umbral de claridad por debajo del cual se considera que no hay
        tono (susurro, silencio, ruido). Ajústalo con tu propia voz. */
    static constexpr float kClarityThreshold = 0.35f;

    /** Reserva todo. La trama cubre al menos dos periodos de kMinF0Hz a la
        tasa de análisis (la del host, diezmada a unos 48 kHz). */
    void prepare (double sampleRate);
    void reset() noexcept;

    /** Acumula entrada y analiza cada media trama. Seguro para el hilo de
        audio. */
    void process (const float* samples, int numSamples) noexcept;

    /** F0 del último análisis en Hz, o 0 si no hay tono. Nunca NaN. */
    float getF0() const noexcept { return f0; }

    /** Claridad del último análisis, 0.0 a 1.0: cuánto se parece la trama a
        sí misma un periodo después. Por debajo de kClarityThreshold no hay F0. */
    float getClarity() const noexcept { return clarity; }

    int getFrameSize() const noexcept { return frameSize; }

private:
    void analyse() noexcept;
    int findPeriodPeak() const noexcept;

    double sampleRate = 0.0; // la de análisis, tras diezmar
    int decimation = 1;      // se analiza una muestra de cada `decimation`
    int skip = 0;            // muestras que faltan por saltar
    int frameSize = 0;
    int minLag = 0;
    int maxLag = 0;
    int filled = 0; // muestras recibidas desde el último análisis

    std::unique_ptr<juce::dsp::FFT> fft; // de 2 · frameSize: sin solape circular
    std::vector<float> history;          // la última trama, en orden
    std::vector<float> spectrum;         // 4 · frameSize floats
    std::vector<float> nsdf;

    float f0 = 0.0f;
    float clarity = 0.0f;
};

} // namespace mv
