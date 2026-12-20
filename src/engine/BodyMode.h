#pragma once

#include "SpectrumFifo.h"
#include "dsp/PitchDetector.h"
#include "dsp/SpectralEnvelope.h"
#include "dsp/StftEngine.h"

#include <juce_dsp/juce_dsp.h>

#include <memory>
#include <vector>

namespace mv
{
/**
    El Modo Cuerpo: separa en cada trama la fuente del filtro, mueve cada
    uno por su lado y los vuelve a juntar (ADR-002, blueprint §3.4).

        env       = SpectralEnvelope::estimate(|X|)        ← EL FILTRO
        residual  = X / max(env, eps)                      ← LA FUENTE
        X'        = env · residual

    Sin nada que mover, la trama sale igual que entró (test 2). Cada trama de
    análisis sale además hacia la UI por SpectrumFifo.
*/
class BodyMode
{
public:
    /** La trama más grande que admite el motor: N = 2048 (ADR-003). */
    static constexpr int kMaxFftOrder = StftEngine::kDefaultFftOrder + 1;

    BodyMode();

    /** Reserva todo para esta tasa y este tamaño de trama. */
    void prepare (double sampleRate, int fftOrder);
    void reset() noexcept;

    /** In-place, seguro para el hilo de audio. La salida va retrasada
        getLatencySamples() respecto a la entrada. */
    void process (float* samples, int numSamples, int cepstralOrder) noexcept;

    int getLatencySamples() const noexcept { return stft->getLatencySamples(); }
    int getFftSize() const noexcept { return stft->getFftSize(); }

    /** Para la UI (sólo pullLatest). */
    SpectrumFifo& getSpectrum() noexcept { return spectrum; }

private:
    static void processFrame (juce::dsp::Complex<float>* bins, int numBins, void* self) noexcept;
    void transform (juce::dsp::Complex<float>* bins, int numBins) noexcept;

    std::unique_ptr<StftEngine> stft;
    std::unique_ptr<SpectralEnvelope> envelope;
    PitchDetector pitchDetector;
    SpectrumFifo spectrum;
    int order = SpectralEnvelope::kDefaultCepstralOrder; // el del bloque en curso

    std::vector<float> magnitudes;
    std::vector<float> envelopeIn;
};

} // namespace mv
