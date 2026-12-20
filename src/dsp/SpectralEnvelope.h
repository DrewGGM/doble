#pragma once

#include <juce_dsp/juce_dsp.h>
#include <vector>

namespace mv
{
/**
    EL FILTRO — la envolvente espectral que impone el tracto vocal.

    Acústica, para que el código signifique algo:
    la envolvente es la forma suave del espectro, sin el peine de armónicos.
    Sus máximos son las formantes (F1, F2, F3...), y las formantes son lo que
    distingue una "a" de una "i" — y también lo que hace que una voz suene
    grande o pequeña, porque su posición depende directamente de la longitud
    del tracto vocal (≈17 cm en un hombre adulto, ≈14.5 cm en una mujer, de
    ahí que sus formantes estén ≈15-20 % más arriba).

    Cómo se estima (ADR-002): pasando al dominio cepstral y aplicando un
    filtro pasa-bajos (liftrado). El cepstrum separa la estructura fina
    —los armónicos, que varían rápido en frecuencia— de la estructura
    gruesa —la envolvente, que varía lento—. Quedarse con los primeros
    coeficientes (60 por defecto, ADR-010) deja la envolvente y descarta los
    armónicos.

    El compromiso del orden: bajo alisa demasiado y pierde formantes; alto
    empieza a capturar armónicos y contamina el residuo. 60 es el punto de
    partida, no un dogma — muévelo y escucha.

    La curva que sale es la media del espectro en escala logarítmica, no su
    contorno superior: los armónicos quedan por encima y los valles entre
    ellos por debajo. Por eso el residuo (espectro / envolvente) es un peine
    que oscila alrededor de 1.
*/
class SpectralEnvelope
{
public:
    static constexpr int kDefaultCepstralOrder = 60;

    /** El logaritmo de 0 no existe: en silencio la envolvente baja hasta
        aquí (−180 dB), nunca a −∞ ni a NaN. */
    static constexpr float kMagnitudeFloor = 1.0e-9f;

    explicit SpectralEnvelope (int fftOrder);

    /** Reserva todo. Después, estimate() no asigna. */
    void prepare();

    int getNumBins() const noexcept { return fftSize / 2 + 1; }

    /** Estima la envolvente a partir de las magnitudes de la STFT.
        magnitudes y envelopeOut tienen getNumBins() elementos. El orden se
        recorta a lo que cabe en la trama. */
    void estimate (const float* magnitudes,
                   float* envelopeOut,
                   int cepstralOrder = kDefaultCepstralOrder) noexcept;

    /** Reescala la envolvente sobre el eje de frecuencia.

        ratio > 1 sube las formantes → tracto más corto → voz "más pequeña".
        ratio < 1 las baja           → tracto más largo → voz "más grande".

        Esto es lo que hace que puedas sonar grave sin sonar hueco: el tono
        lo mueve PhaseVocoder sobre el residuo, y las formantes las mueve
        esta función sobre la envolvente. Son independientes por construcción.

        Interpolación lineal entre bins; en los extremos se extrapola con el
        último valor válido para no salirse del rango (caso borde del PRD).
        envelope y envelopeOut no pueden ser el mismo array. */
    static void warp (const float* envelope, float* envelopeOut, int numBins, float ratio) noexcept;

    /** Los primeros máximos locales de la envolvente a partir de firstBin:
        las formantes F1, F2, F3... aproximadas (FR-26). Escribe sus bins en
        peaks y devuelve cuántos encontró, como mucho maxPeaks. */
    static int
    findPeaks (const float* envelope, int numBins, int firstBin, int* peaks, int maxPeaks) noexcept;

private:
    juce::dsp::FFT fft;
    int fftSize;
    std::vector<float> cepstrum; // 2N floats: lo que exige juce::dsp::FFT
};

} // namespace mv
