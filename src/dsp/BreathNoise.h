#pragma once

#include "Xorshift.h"

#include <juce_dsp/juce_dsp.h>

namespace mv
{
/**
    LA FUENTE, cuando no vibra — el aliento (FR-15).

    Acústica: en una voz soplada las cuerdas vocales no llegan a cerrar y
    parte del aire pasa por la glotis como turbulencia. Esa turbulencia es
    ruido, pero no ruido blanco: atraviesa el mismo tracto vocal que la voz y
    sale con las mismas formantes. Por eso el ruido se mezcla en el RESIDUO,
    antes de multiplicarlo por la envolvente: sale conformado por ella, como
    el aliento de verdad, y se mueve con las formantes si éstas se mueven. En
    el extremo (100 %) la fuente es sólo ruido, que es lo que es un susurro:
    no hay F0, pero la vocal se sigue entendiendo.

    El ruido tiene magnitud 1 y fase al azar en cada bin salvo DC y Nyquist,
    que se quedan sin él, y se escala para
    llevar bajo la envolvente la misma energía que la voz de esa trama. La
    mezcla es de igual potencia, √(1 − a) · voz + √a · ruido, así que subir el
    aliento no cambia el volumen. Una trama en silencio no tiene energía, y
    por tanto tampoco aliento.

    Con una salvedad que pone el overlap-add: las tramas que se solapan
    llevan la misma voz y se suman en fase, pero el ruido de cada una es
    otro y se suma en potencia. Con N/H tramas solapadas el ruido saldría
    N/H veces más flojo (−6 dB con H = N/4, medido); por eso su amplitud se
    multiplica por √(N/H).
*/
class BreathNoise
{
public:
    /** fftSize / hopSize: cuántas tramas se solapan en cada muestra. */
    void prepare (int fftSize, int hopSize) noexcept;

    /** Vuelve a la semilla inicial: el mismo audio da el mismo ruido. */
    void reset() noexcept { random.reseed (kSeed); }

    /** Mezcla aliento en el residuo, in-place. amount va de 0 (el residuo
        sale intacto) a 1 (sólo ruido). envelope es la envolvente por la que
        se va a multiplicar el residuo: la ya desplazada por las formantes. */
    void process (juce::dsp::Complex<float>* residual,
                  const float* envelope,
                  int numBins,
                  float amount) noexcept;

private:
    static constexpr uint32_t kSeed = 0x2545f491u;

    Xorshift32 random { kSeed };
    float overlapGain = 1.0f;
};

} // namespace mv
