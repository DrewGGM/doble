#pragma once

#include "EngineParameters.h"
#include "SpectrumFifo.h"
#include "dsp/BreathNoise.h"
#include "dsp/PhaseVocoder.h"
#include "dsp/PitchDetector.h"
#include "dsp/PitchJitter.h"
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
        residual' = PhaseVocoder::shift(residual, tono · micro-variación)
        env'      = SpectralEnvelope::warp(env, formantes)
        residual" = BreathNoise(residual', aliento, env')
        X'        = env' · residual"

    Con todo en 0 la trama sale igual que entró (test 2). Los cuatro controles
    se suavizan trama a trama en unos 20 ms (FR-18), y cada trama de análisis
    sale además hacia la UI por SpectrumFifo.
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
    void process (float* samples, int numSamples, const EngineParameters& params) noexcept;

    int getLatencySamples() const noexcept { return stft->getLatencySamples(); }
    int getFftSize() const noexcept { return stft->getFftSize(); }

    /** Para la UI (sólo pullLatest). */
    SpectrumFifo& getSpectrum() noexcept { return spectrum; }

private:
    static void processFrame (juce::dsp::Complex<float>* bins, int numBins, void* self) noexcept;
    void transform (juce::dsp::Complex<float>* bins, int numBins) noexcept;

    std::unique_ptr<StftEngine> stft;
    std::unique_ptr<SpectralEnvelope> envelope;
    PhaseVocoder vocoder;
    PitchDetector pitchDetector;
    PitchJitter jitter;
    BreathNoise breath;
    SpectrumFifo spectrum;
    int order = SpectralEnvelope::kDefaultCepstralOrder; // el del bloque en curso

    // Controles por trama: avanzan una vez por salto, no por muestra.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> pitch { 1.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> formant { 1.0f };
    juce::SmoothedValue<float> breathAmount;
    juce::SmoothedValue<float> jitterDepth;

    std::vector<float> magnitudes;
    std::vector<float> envelopeIn;
    std::vector<float> envelopeOut;
    std::vector<juce::dsp::Complex<float>> residual;
};

} // namespace mv
