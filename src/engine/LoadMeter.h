#pragma once

#include <atomic>
#include <cstdint>

namespace mv
{
/**
    Lo que cuesta cada processBlock frente a su presupuesto, blockSize /
    sampleRate (blueprint §4.5, FR-28).

    El hilo de audio apunta cada bloque con record(); la UI se lleva el pico
    desde su última lectura, que vuelve a cero. Por encima del 70 % el bloque
    se come el margen del SLO; por encima del 100 % el driver ya no llega a
    tiempo y se oye un corte: eso es un xrun, y se cuenta.

    Todo son atómicos sueltos con orden relajado (enmienda de ADR-004): un
    medidor sólo necesita el último valor y no ordena nada más. Los picos se
    actualizan con load + store, no con un bucle de compare-exchange: si la UI
    lee justo entre las dos, ese bloque cuenta en la lectura siguiente.
*/
class LoadMeter
{
public:
    /** Carga a partir de la cual se avisa en ámbar (§4.5). */
    static constexpr float kWarningLoad = 0.7f;

    struct Peak
    {
        float load = 0.0f;   // el bloque más caro, en fracción de su presupuesto
        float micros = 0.0f; // el bloque más largo, en µs
    };

    /** Hilo de audio. elapsedSeconds: lo que tardó el bloque. */
    void record (double elapsedSeconds, int numSamples, double sampleRate) noexcept
    {
        if (numSamples <= 0 || sampleRate <= 0.0)
            return;
        const auto load = static_cast<float> (elapsedSeconds * sampleRate / numSamples);
        raise (peakLoad, load);
        raise (peakMicros, static_cast<float> (elapsedSeconds * kMicrosPerSecond));
        if (load > 1.0f)
            xruns.fetch_add (1, std::memory_order_relaxed);
    }

    /** UI: los picos desde la llamada anterior. */
    Peak takePeak() noexcept
    {
        return { peakLoad.exchange (0.0f, std::memory_order_relaxed),
                 peakMicros.exchange (0.0f, std::memory_order_relaxed) };
    }

    /** Bloques que no cupieron en su presupuesto desde que se creó. */
    int64_t getXruns() const noexcept { return xruns.load (std::memory_order_relaxed); }

private:
    static constexpr double kMicrosPerSecond = 1.0e6;

    static void raise (std::atomic<float>& peak, float value) noexcept
    {
        if (value > peak.load (std::memory_order_relaxed))
            peak.store (value, std::memory_order_relaxed);
    }

    std::atomic<float> peakLoad { 0.0f };
    std::atomic<float> peakMicros { 0.0f };
    std::atomic<int64_t> xruns { 0 };
};

} // namespace mv
