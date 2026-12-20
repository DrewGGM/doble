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

    Para cambiar el tono, cada pico se lleva con su región entera a su
    frecuencia nueva (el desplazamiento de picos del mismo artículo). Estirar
    el espectro bin a bin ensancharía cada parcial, que es como acortar la
    ventana: el resultado late a la frecuencia de las tramas.
*/
class PhaseVocoder
{
public:
    void prepare (int fftSize, int hopSize);
    void reset() noexcept;

    /** Desplaza el residuo por el factor dado. 1.0 = sin cambio, y entonces
        los bins salen intactos.
        Mantiene el estado de fase entre llamadas: NO es una función pura,
        y por eso reset() importa al cambiar de dispositivo. */
    void process (juce::dsp::Complex<float>* bins, int numBins, float pitchRatio) noexcept;

    /** Bloqueo de fase por picos, activo por defecto (FR-9). Apagarlo es el
        experimento A/B de M4: oír la phasiness que quita. */
    void setPhaseLocking (bool shouldLock) noexcept { phaseLocking = shouldLock; }

private:
    void analyse (const juce::dsp::Complex<float>* bins, int numBins) noexcept;
    int findPeaks (int numBins) noexcept;
    /** Devuelve lo que la fase de síntesis del pico se apartaba de la de
        análisis; resync es la fracción de eso que se corrige en esta trama. */
    float shiftRegion (
        int peak, int first, int last, int numBins, float pitchRatio, float resync) noexcept;

    float expectedAdvance = 0.0f; // 2π·H/N: lo que avanza la fase de un bin por salto
    bool phaseLocking = true;
    bool synchronised = true; // la síntesis va con la fase de análisis

    std::vector<float> lastPhase;      // fase de análisis de la trama anterior
    std::vector<float> analysisPhase;  // fase de análisis de esta trama
    std::vector<float> trueFrequency;  // frecuencia real estimada por bin, en bins
    std::vector<float> magnitude;      // del residuo que entra
    std::vector<float> synthesisPhase; // la fase que sonó en cada bin la trama anterior
    std::vector<juce::dsp::Complex<float>> shifted;
    std::vector<int> peaks;
};

} // namespace mv
