#include "BodyMode.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace mv
{
BodyMode::BodyMode()
    : stft (std::make_unique<StftEngine>()),
      envelope (std::make_unique<SpectralEnvelope> (StftEngine::kDefaultFftOrder)),
      spectrum ((1 << kMaxFftOrder) / 2 + 1)
{
}

void BodyMode::prepare (double sampleRate, int fftOrder)
{
    jassert (fftOrder <= kMaxFftOrder);

    // El FFT de cada etapa se crea con su tamaño: cambiar N es crear otros.
    if (stft->getFftSize() != (1 << fftOrder))
    {
        stft = std::make_unique<StftEngine> (fftOrder);
        envelope = std::make_unique<SpectralEnvelope> (fftOrder);
    }
    stft->prepare();
    envelope->prepare();
    vocoder.prepare (stft->getFftSize(), stft->getHopSize());
    breath.prepare (stft->getFftSize(), stft->getHopSize());
    pitchDetector.prepare (sampleRate);
    // Las razones avanzan una vez por trama, y SmoothedValue redondea los
    // pasos hacia abajo: con N = 2048 los 20 ms serían un solo paso. Se
    // redondea hacia arriba, a un número entero de tramas.
    const double framesPerSecond = sampleRate / stft->getHopSize();
    const double ramp =
        std::ceil (EngineParameters::kSmoothingSeconds * framesPerSecond) / framesPerSecond;
    for (auto* ratio : { &pitch, &formant })
        ratio->reset (framesPerSecond, ramp);
    for (auto* amount : { &breathAmount, &jitterDepth })
        amount->reset (framesPerSecond, ramp);
    jitter.prepare (framesPerSecond);

    const auto numBins = static_cast<size_t> (stft->getNumBins());
    magnitudes.assign (numBins, 0.0f);
    envelopeIn.assign (numBins, 0.0f);
    envelopeOut.assign (numBins, 0.0f);
    residual.assign (numBins, {});
    reset();
}

void BodyMode::reset() noexcept
{
    stft->reset();
    vocoder.reset();
    pitchDetector.reset();
    jitter.reset();
    breath.reset();
    pitch.setCurrentAndTargetValue (pitch.getTargetValue());
    formant.setCurrentAndTargetValue (formant.getTargetValue());
    breathAmount.setCurrentAndTargetValue (breathAmount.getTargetValue());
    jitterDepth.setCurrentAndTargetValue (jitterDepth.getTargetValue());
}

void BodyMode::process (float* samples, int numSamples, const EngineParameters& params) noexcept
{
    order = params.cepstralOrder;
    pitch.setTargetValue (params.pitchRatio);
    formant.setTargetValue (params.formantRatio);
    breathAmount.setTargetValue (params.breath);
    jitterDepth.setTargetValue (params.jitter);
    vocoder.setPhaseLocking (params.phaseLocking);
    pitchDetector.process (samples, numSamples);
    stft->process (samples, numSamples, &BodyMode::processFrame, this);
}

void BodyMode::processFrame (juce::dsp::Complex<float>* bins, int numBins, void* self) noexcept
{
    static_cast<BodyMode*> (self)->transform (bins, numBins);
}

void BodyMode::transform (juce::dsp::Complex<float>* bins, int numBins) noexcept
{
    for (int k = 0; k < numBins; ++k)
        magnitudes[static_cast<size_t> (k)] = std::abs (bins[k]);

    envelope->estimate (magnitudes.data(), envelopeIn.data(), order);

    // La fuente: lo que queda al quitar la envolvente. El tono sólo se mueve
    // aquí, así que las formantes se quedan donde estaban.
    for (int k = 0; k < numBins; ++k)
    {
        const auto at = static_cast<size_t> (k);
        residual[at] = bins[k] / std::max (envelopeIn[at], SpectralEnvelope::kMagnitudeFloor);
    }
    // La micro-variación también es tono: viaja en la misma razón.
    const float pitchRatio = pitch.getNextValue() * jitter.next (jitterDepth.getNextValue());
    vocoder.process (residual.data(), numBins, pitchRatio);

    // El filtro: la envolvente se reescala por su lado, y por eso tono y
    // formantes son independientes (la tesis, test 4).
    SpectralEnvelope::warp (envelopeIn.data(), envelopeOut.data(), numBins, formant.getNextValue());

    // El aliento entra en la fuente y sale por el filtro ya desplazado: es
    // aire que pasa por el mismo tracto vocal (FR-15).
    breath.process (residual.data(), envelopeOut.data(), numBins, breathAmount.getNextValue());

    for (int k = 0; k < numBins; ++k)
    {
        const auto at = static_cast<size_t> (k);
        bins[k] = residual[at] * envelopeOut[at];
    }

    spectrum.push (magnitudes.data(), envelopeIn.data(), envelopeOut.data(), numBins,
                   pitchDetector.getF0(), pitchRatio);
}

} // namespace mv
