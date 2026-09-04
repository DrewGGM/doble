#pragma once

#include <juce_dsp/juce_dsp.h>
#include <random>

namespace mv
{
/**
    Aliento — ruido conformado por la envolvente espectral actual.

    Acústica: en una voz con cierre glotal incompleto se escapa aire, y ese
    aire produce ruido turbulento. Pero ese ruido NO es plano: sale por el
    mismo tracto vocal que la voz, así que lo filtran las mismas formantes.
    De ahí el requisito FR-15 — el ruido se multiplica por la envolvente ya
    estimada, nunca se suma ruido blanco tal cual. Sumar ruido plano suena a
    "voz con estática encima"; conformarlo suena a persona susurrando.

    Es también la razón de que esta clase reciba la envolvente: reutiliza el
    trabajo que SpectralEnvelope ya hizo para procesar. Nada se calcula dos
    veces.

    NO IMPLEMENTADO TODAVÍA · M6 · T6.1
*/
class BreathGenerator
{
public:
    void prepare (int numBins, unsigned int seed = 20260903u);
    void reset() noexcept;

    /** Mezcla ruido conformado sobre el residuo ya procesado.
        amount 0.0 = sin aliento, 1.0 = máximo. */
    void mix (juce::dsp::Complex<float>* residual,
              const float* envelope,
              int numBins,
              float amount) noexcept;

private:
    // Generador propio en vez de rand(): rand() no es seguro en el hilo de
    // audio ni reproducible entre plataformas, y un test necesita que la
    // secuencia sea determinista.
    std::minstd_rand rng { 20260903u };
};

} // namespace mv
