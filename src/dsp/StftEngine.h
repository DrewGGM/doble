#pragma once

#include <juce_dsp/juce_dsp.h>
#include <vector>

namespace mv
{
/**
    Análisis y síntesis por STFT con overlap-add.

    Es la infraestructura sobre la que se apoya todo el motor. Si esto no
    reconstruye la señal exactamente, nada más importa — de ahí que el test 1
    del blueprint ("reconstrucción perfecta") sea el primero que se escribe.

    Parámetros de diseño (ADR-003):
      N = 1024, H = N/4 = 256, ventana Hann.
      A 48 kHz eso son 21.3 ms de latencia algorítmica, dentro del
      presupuesto de 35 ms. El solape del 75 % cumple la condición COLA,
      que es lo que hace posible la reconstrucción perfecta.

    La clase acepta bloques de CUALQUIER tamaño (FR-4): acumula en un buffer
    circular de entrada hasta completar un salto, procesa las tramas que
    quepan, y devuelve por el buffer de salida. El test 6 verifica que
    bloques de 64, 127, 512 y 1024 dan resultados idénticos.
*/
class StftEngine
{
public:
    static constexpr int kDefaultFftOrder = 10;   // 2^10 = 1024
    static constexpr int kOverlapFactor   = 4;    // H = N/4 → 75 %

    /** Se invoca con una trama en el dominio de la frecuencia para que el
        llamador la transforme in-place. Recibe N/2+1 bins complejos.

        Todo el procesado real del motor (envolvente, phase vocoder,
        aliento) ocurre dentro de este callback. StftEngine no sabe nada
        de voz: sólo mueve datos entre dominios. */
    using FrameProcessor = void (*) (juce::dsp::Complex<float>* bins,
                                     int numBins,
                                     void* userData);

    explicit StftEngine (int fftOrder = kDefaultFftOrder);

    /** Reserva TODO. Después de esto, process() no puede asignar memoria. */
    void prepare (double sampleRate, int maxBlockSize);

    void reset() noexcept;

    /** Procesa in-place. Seguro para el hilo de audio.
        Si frameProcessor es nullptr, actúa como passthrough por el dominio
        de la frecuencia — que es justo lo que mide el test 1. */
    void process (float* samples,
                  int numSamples,
                  FrameProcessor frameProcessor = nullptr,
                  void* userData = nullptr) noexcept;

    int getFftSize()   const noexcept { return fftSize; }
    int getHopSize()   const noexcept { return hopSize; }
    int getNumBins()   const noexcept { return fftSize / 2 + 1; }

    /** Latencia algorítmica en muestras. El host la necesita para
        compensar, y el bypass A/B la necesita para no saltar (FR-27). */
    int getLatencySamples() const noexcept { return fftSize; }

private:
    juce::dsp::FFT fft;
    int fftSize = 1 << kDefaultFftOrder;
    int hopSize = (1 << kDefaultFftOrder) / kOverlapFactor;

    std::vector<float> window;        // Hann, normalizada para COLA
    std::vector<float> inputBuffer;   // circular
    std::vector<float> outputBuffer;  // acumulador de overlap-add
    std::vector<juce::dsp::Complex<float>> frame;

    int writePos = 0;
    int samplesUntilNextHop = 0;
};

} // namespace mv
