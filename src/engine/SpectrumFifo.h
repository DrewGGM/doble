#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace mv
{
/**
    Tramas de análisis del hilo de audio a la UI: el espectro, la envolvente
    que estimó el motor, la que suena tras mover las formantes y el F0
    (FR-24 a FR-26). Es el único flujo de audio → UI, y va por un
    juce::AbstractFifo como pide ADR-004: si la UI no ha recogido, la trama
    se descarta; el audio nunca espera.

    La memoria se reserva una vez, para la trama más grande posible, y no se
    vuelve a tocar: así preparar el motor desde el hilo del host no puede
    mover nada que la UI esté leyendo. Cada trama lleva su número de bins, y
    una de antes de cambiar de tamaño simplemente se pinta una vez.
*/
class SpectrumFifo
{
public:
    struct Frame
    {
        int numBins = 0;
        float f0 = 0.0f;         // Hz, 0 si no hay tono
        float pitchRatio = 1.0f; // la del Modo Cuerpo en esta trama
        std::vector<float> spectrum;
        std::vector<float> envelope;
        std::vector<float> shiftedEnvelope;
    };

    explicit SpectrumFifo (int maxBins)
    {
        for (auto& frame : frames)
            for (auto* v : { &frame.spectrum, &frame.envelope, &frame.shiftedEnvelope })
                v->assign (static_cast<size_t> (maxBins), 0.0f);
    }

    /** Hilo de audio. Si la UI va atrasada, la trama se descarta. */
    void push (const float* spectrum,
               const float* envelope,
               const float* shiftedEnvelope,
               int numBins,
               float f0,
               float pitchRatio) noexcept
    {
        if (fifo.getFreeSpace() == 0)
            return;

        const auto scope = fifo.write (1);
        auto& frame = frames[static_cast<size_t> (scope.startIndex1)];
        frame.numBins = numBins;
        frame.f0 = f0;
        frame.pitchRatio = pitchRatio;
        std::copy (spectrum, spectrum + frame.numBins, frame.spectrum.begin());
        std::copy (envelope, envelope + frame.numBins, frame.envelope.begin());
        std::copy (shiftedEnvelope, shiftedEnvelope + frame.numBins, frame.shiftedEnvelope.begin());
    }

    /** Hilo de la UI: vacía la cola y copia en out la última trama que entró
        en ella. Con la cola llena el audio descarta las nuevas, así que esa
        trama tiene como mucho un periodo de refresco de la UI de retraso.
        false si no había ninguna nueva. */
    bool pullLatest (Frame& out)
    {
        const int ready = fifo.getNumReady();
        if (ready == 0)
            return false;

        const auto scope = fifo.read (ready);
        const int newest = scope.blockSize2 > 0 ? scope.startIndex2 + scope.blockSize2 - 1
                                                : scope.startIndex1 + scope.blockSize1 - 1;
        const auto& frame = frames[static_cast<size_t> (newest)];
        const auto bins = static_cast<std::ptrdiff_t> (frame.numBins);
        out.numBins = frame.numBins;
        out.f0 = frame.f0;
        out.pitchRatio = frame.pitchRatio;
        out.spectrum.assign (frame.spectrum.begin(), frame.spectrum.begin() + bins);
        out.envelope.assign (frame.envelope.begin(), frame.envelope.begin() + bins);
        out.shiftedEnvelope.assign (frame.shiftedEnvelope.begin(),
                                    frame.shiftedEnvelope.begin() + bins);
        return true;
    }

private:
    static constexpr int kSlots = 4; // AbstractFifo guarda una menos

    std::array<Frame, kSlots> frames;
    juce::AbstractFifo fifo { kSlots };
};

} // namespace mv
