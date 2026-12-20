#include "SpectralEnvelope.h"

#include <algorithm>
#include <cmath>

namespace mv
{
SpectralEnvelope::SpectralEnvelope (int fftOrder)
    : fft (fftOrder),
      fftSize (1 << fftOrder)
{
}

void SpectralEnvelope::prepare() { cepstrum.assign (2 * static_cast<size_t> (fftSize), 0.0f); }

void SpectralEnvelope::estimate (const float* magnitudes,
                                 float* envelopeOut,
                                 int cepstralOrder) noexcept
{
    const int numBins = getNumBins();
    const int order = std::clamp (cepstralOrder, 1, numBins - 2);

    // El log del espectro de una señal real es par: basta su mitad positiva,
    // con parte imaginaria nula, y la inversa da el cepstrum real.
    for (int k = 0; k < numBins; ++k)
    {
        const auto at = 2 * static_cast<size_t> (k);
        cepstrum[at] = std::log (std::max (magnitudes[k], kMagnitudeFloor));
        cepstrum[at + 1] = 0.0f;
    }
    fft.performRealOnlyInverseTransform (cepstrum.data());

    // Liftrado: los coeficientes bajos son la envolvente; los altos, el peine
    // de armónicos (que en el cepstrum es un pico en la quefrencia 1/F0). Se
    // conservan los dos extremos para que el cepstrum siga siendo par.
    std::fill (cepstrum.begin() + order + 1, cepstrum.begin() + fftSize - order, 0.0f);
    std::fill (cepstrum.begin() + fftSize, cepstrum.end(), 0.0f);

    // De vuelta al dominio de la frecuencia: la parte real es el log de la
    // envolvente (la imaginaria es nula por la simetría).
    fft.performRealOnlyForwardTransform (cepstrum.data(), true);
    for (int k = 0; k < numBins; ++k)
        envelopeOut[k] = std::exp (cepstrum[2 * static_cast<size_t> (k)]);
}

void SpectralEnvelope::warp (const float* envelope,
                             float* envelopeOut,
                             int numBins,
                             float ratio) noexcept
{
    // Cada bin de salida lee la envolvente original en k / ratio: así no
    // quedan huecos ni al subir ni al bajar.
    const auto last = static_cast<float> (numBins - 1);
    for (int k = 0; k < numBins; ++k)
    {
        const float source = std::min (static_cast<float> (k) / ratio, last);
        const auto below = static_cast<int> (source);
        const int above = std::min (below + 1, numBins - 1);
        const float fraction = source - static_cast<float> (below);
        envelopeOut[k] = envelope[below] + fraction * (envelope[above] - envelope[below]);
    }
}

int SpectralEnvelope::findPeaks (
    const float* envelope, int numBins, int firstBin, int* peaks, int maxPeaks) noexcept
{
    int found = 0;
    for (int k = std::max (1, firstBin); k < numBins - 1 && found < maxPeaks; ++k)
        if (envelope[k] > envelope[k - 1] && envelope[k] >= envelope[k + 1])
            peaks[found++] = k;
    return found;
}

} // namespace mv
