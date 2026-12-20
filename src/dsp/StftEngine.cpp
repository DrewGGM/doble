#include "StftEngine.h"

#include <algorithm>
#include <cmath>

namespace mv
{
StftEngine::StftEngine (int fftOrder)
    : fft (fftOrder),
      fftSize (1 << fftOrder),
      hopSize ((1 << fftOrder) / kOverlapFactor)
{
}

void StftEngine::prepare()
{
    const auto n = static_cast<size_t> (fftSize);

    // Hann PERIÓDICA (divide por N, no por N-1): es la que cumple COLA
    // exacta con salto N/4. La simétrica deja un rizado de ~0.1 %.
    window.resize (n);
    const float radiansPerSample = juce::MathConstants<float>::twoPi / static_cast<float> (n);
    for (size_t i = 0; i < n; ++i)
        window[i] = 0.5f - 0.5f * std::cos (radiansPerSample * static_cast<float> (i));

    // Se ventanea dos veces (análisis y síntesis), así que lo que solapa es
    // w². Con Hann al 75 % esa suma vale exactamente 1.5 en todas las
    // muestras: de ahí la señal "amplificada 1.5x" si se olvida dividir.
    float overlapSum = 0.0f;
    for (size_t i = 0; i < n; i += static_cast<size_t> (hopSize))
        overlapSum += window[i] * window[i];
    synthesisGain = 1.0f / overlapSum;

    inputBuffer.resize (n);
    outputBuffer.resize (n);
    readyBuffer.resize (static_cast<size_t> (hopSize));
    fftBuffer.resize (2 * n);
    reset();
}

void StftEngine::reset() noexcept
{
    // std::fill sobre un vector ya dimensionado no asigna: es seguro aquí.
    std::fill (inputBuffer.begin(), inputBuffer.end(), 0.0f);
    std::fill (outputBuffer.begin(), outputBuffer.end(), 0.0f);
    std::fill (readyBuffer.begin(), readyBuffer.end(), 0.0f);
    hopPosition = 0;
}

void StftEngine::process (float* samples,
                          int numSamples,
                          FrameProcessor frameProcessor,
                          void* userData) noexcept
{
    const int tail = fftSize - hopSize;

    while (numSamples > 0)
    {
        const int count = std::min (numSamples, hopSize - hopPosition);

        // La salida de este salto salió de la trama anterior, así que leerla
        // y escribir la entrada nueva no interfieren entre sí.
        std::copy (samples, samples + count, inputBuffer.begin() + tail + hopPosition);
        std::copy (readyBuffer.begin() + hopPosition, readyBuffer.begin() + hopPosition + count,
                   samples);

        samples += count;
        numSamples -= count;
        hopPosition += count;

        if (hopPosition == hopSize)
        {
            processFrame (frameProcessor, userData);
            hopPosition = 0;
        }
    }
}

void StftEngine::processFrame (FrameProcessor frameProcessor, void* userData) noexcept
{
    const auto n = static_cast<size_t> (fftSize);

    for (size_t i = 0; i < n; ++i)
        fftBuffer[i] = inputBuffer[i] * window[i];

    fft.performRealOnlyForwardTransform (fftBuffer.data(), true);

    if (frameProcessor != nullptr)
        frameProcessor (reinterpret_cast<juce::dsp::Complex<float>*> (fftBuffer.data()),
                        getNumBins(), userData);

    // Escala ya 1/N: JUCE normaliza la inversa.
    fft.performRealOnlyInverseTransform (fftBuffer.data());

    for (size_t i = 0; i < n; ++i)
        outputBuffer[i] += fftBuffer[i] * window[i] * synthesisGain;

    // Las primeras H muestras ya recibieron las cuatro tramas que las
    // cubren: son definitivas. Se entregan durante el salto siguiente.
    std::copy (outputBuffer.begin(), outputBuffer.begin() + hopSize, readyBuffer.begin());
    std::copy (outputBuffer.begin() + hopSize, outputBuffer.end(), outputBuffer.begin());
    std::fill (outputBuffer.end() - hopSize, outputBuffer.end(), 0.0f);

    std::copy (inputBuffer.begin() + hopSize, inputBuffer.end(), inputBuffer.begin());
}

} // namespace mv
