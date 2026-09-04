#pragma once

#include <juce_dsp/juce_dsp.h>
#include <vector>

namespace mv
{
/**
    LA FUENTE — desplazamiento de tono sobre el residuo de excitación.

    Acústica: el tono lo pone la frecuencia de vibración de las cuerdas
    vocales (F0). En el espectro aparece como un peine de armónicos
    espaciados exactamente F0 Hz. Subir el tono comprime o expande ese peine
    — y NADA MÁS. Si además se mueve la envolvente, sale el efecto chipmunk,
    que es precisamente lo que este proyecto existe para evitar.

    Por eso esta clase opera sobre el RESIDUO (magnitud dividida por la
    envolvente), nunca sobre el espectro completo.

    Cómo funciona un phase vocoder, en corto:
      - Entre trama y trama, cada bin avanza una fase esperada = 2π·k·H/N.
      - La diferencia entre la fase real y la esperada, desenrollada al
        rango [-π, π], da la desviación de frecuencia real de ese bin.
      - Con la frecuencia verdadera se puede resintetizar en otro bin con
        el avance de fase correcto. Ahí está el desplazamiento.

    La "phasiness": los bins vecinos que pertenecen al mismo parcial pierden
    su relación de fase y el resultado suena metálico y difuso. El remedio
    estándar es el bloqueo de fase por picos (Laroche & Dolson): se detectan
    los picos espectrales y los bins de alrededor heredan la corrección de
    fase de su pico. Lo mitiga; no lo elimina.

    NO IMPLEMENTADO TODAVÍA · M4 · T4.1-T4.3
*/
class PhaseVocoder
{
public:
    void prepare (int fftSize, int hopSize);
    void reset() noexcept;

    /** Desplaza el residuo por el factor dado. 1.0 = sin cambio.
        Mantiene el estado de fase entre llamadas: NO es una función pura,
        y por eso reset() importa al cambiar de dispositivo. */
    void process (juce::dsp::Complex<float>* bins,
                  int numBins,
                  float pitchRatio) noexcept;

    /** Activa el bloqueo de fase por picos. Déjalo en false la primera vez
        que lo implementes: escuchar la diferencia A/B es la mitad de lo
        que se aprende en M4. */
    void setPhaseLocking (bool shouldLock) noexcept { phaseLocking = shouldLock; }

private:
    int fftSize = 1024;
    int hopSize = 256;
    bool phaseLocking = false;

    std::vector<float> lastPhase;      // fase de la trama anterior
    std::vector<float> sumPhase;       // fase acumulada de síntesis
    std::vector<float> trueFrequency;  // frecuencia real estimada por bin
    std::vector<float> magnitudeOut;
};

} // namespace mv
