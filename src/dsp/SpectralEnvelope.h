#pragma once

#include <juce_dsp/juce_dsp.h>
#include <vector>

namespace mv
{
/**
    EL FILTRO — la envolvente espectral que impone el tracto vocal.

    Acústica, para que el código signifique algo:
    la envolvente es la curva suave que envuelve los picos del espectro. Sus
    máximos son las formantes (F1, F2, F3...), y las formantes son lo que
    distingue una "a" de una "i" — y también lo que hace que una voz suene
    grande o pequeña, porque su posición depende directamente de la longitud
    del tracto vocal (≈17 cm en un hombre adulto, ≈14.5 cm en una mujer, de
    ahí que sus formantes estén ≈15-20 % más arriba).

    Cómo se estima (ADR-002): pasando al dominio cepstral y aplicando un
    filtro pasa-bajos (liftrado). El cepstrum separa la estructura fina
    —los armónicos, que varían rápido en frecuencia— de la estructura
    gruesa —la envolvente, que varía lento—. Quedarse con los primeros
    ~40 coeficientes deja la envolvente y descarta los armónicos.

    El compromiso del orden: bajo alisa demasiado y pierde formantes; alto
    empieza a capturar armónicos y contamina el residuo. 40 es el punto de
    partida, no un dogma — muévelo y escucha.

    NO IMPLEMENTADO TODAVÍA · M3 · T3.1
*/
class SpectralEnvelope
{
public:
    static constexpr int kDefaultCepstralOrder = 40;

    void prepare (int fftSize);

    /** Estima la envolvente a partir de las magnitudes de la STFT.
        magnitudes y envelopeOut tienen numBins = fftSize/2 + 1 elementos. */
    void estimate (const float* magnitudes,
                   float* envelopeOut,
                   int numBins,
                   int cepstralOrder = kDefaultCepstralOrder) noexcept;

    /** Reescala la envolvente sobre el eje de frecuencia.

        ratio > 1 sube las formantes → tracto más corto → voz "más pequeña".
        ratio < 1 las baja           → tracto más largo → voz "más grande".

        Esto es lo que hace que puedas sonar grave sin sonar hueco: el tono
        lo mueve PhaseVocoder sobre el residuo, y las formantes las mueve
        esta función sobre la envolvente. Son independientes por construcción.

        Interpolación lineal entre bins; en los extremos se extrapola con el
        último valor válido para no salirse del rango (caso borde del PRD). */
    static void warp (const float* envelope,
                      float* envelopeOut,
                      int numBins,
                      float ratio) noexcept;

private:
    std::vector<float> cepstrum;
    std::vector<juce::dsp::Complex<float>> scratch;
};

} // namespace mv
