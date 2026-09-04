#include "StftEngine.h"

namespace mv
{
// ─────────────────────────────────────────────────────────────────────
// M2 · T2.1–T2.3 — Implementar con TDD. Ésta es la parte difícil del
// proyecto entero, y la que más te va a enseñar.
//
// Tests ya escritos y en ROJO en tests/StftEngineTests.cpp:
//   1. "reconstruye ruido rosa con error < -60 dBFS"   ← empieza por éste
//   2. "produce el mismo resultado con cualquier tamaño de bloque"
//   3. "no asigna memoria durante process()"
//
// Guion de implementación, en orden:
//   a) prepare(): reservar window, inputBuffer (fftSize), outputBuffer
//      (fftSize + maxBlockSize), frame (numBins). Rellenar la ventana
//      Hann. Ojo con la normalización: para overlap-add con Hann al 75 %
//      hay que dividir por la suma de ventanas solapadas, que vale 1.5
//      con hop = N/4. Si te sale la señal amplificada 1.5x, es esto.
//   b) process(): acumular en inputBuffer; cada vez que se completen
//      hopSize muestras nuevas, ventanear, fft.perform(...false),
//      invocar frameProcessor, fft.perform(...true), ventanear otra vez
//      y sumar en outputBuffer desplazado hopSize.
//   c) drenar outputBuffer hacia samples.
//
// Trampa clásica: aplicar la ventana sólo en el análisis. Para que
// overlap-add reconstruya bien hay que ventanear TAMBIÉN en la síntesis
// (ventana de raíz de Hann en ambos lados, o Hann en análisis + suma
// normalizada). El test 1 te lo dirá.
//
// Seguridad de tiempo real: process() no puede llamar a resize(),
// push_back(), new, ni a nada que bloquee. Todo se reserva en prepare().
// ─────────────────────────────────────────────────────────────────────

StftEngine::StftEngine (int fftOrder)
    : fft (fftOrder),
      fftSize (1 << fftOrder),
      hopSize ((1 << fftOrder) / kOverlapFactor)
{
}

void StftEngine::prepare (double sampleRate, int maxBlockSize)
{
    juce::ignoreUnused (sampleRate, maxBlockSize);
    // TODO(M2 · T2.1): reservar buffers y construir la ventana Hann.
    reset();
}

void StftEngine::reset() noexcept
{
    writePos = 0;
    samplesUntilNextHop = 0;
    // TODO(M2 · T2.1): poner a cero los buffers ya reservados.
    // (Ojo: std::fill sobre un vector ya dimensionado es seguro en el
    //  hilo de audio; resize() no lo es.)
}

void StftEngine::process (float* samples,
                          int numSamples,
                          FrameProcessor frameProcessor,
                          void* userData) noexcept
{
    // TODO(M2 · T2.2): implementar el ciclo análisis → callback → síntesis.
    //                  Passthrough por ahora: el test 1 falla, que es el
    //                  estado rojo correcto para empezar.
    juce::ignoreUnused (samples, numSamples, frameProcessor, userData);
}

} // namespace mv
