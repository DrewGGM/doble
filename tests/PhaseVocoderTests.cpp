#include <catch2/catch_test_macros.hpp>

#include "dsp/PhaseVocoder.h"
#include "dsp/PitchDetector.h"
#include "dsp/StftEngine.h"
#include "RtSafety.h"
#include "Signals.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace mv;
using namespace mv::test;

namespace
{
/** El phase vocoder solo, sobre la STFT del motor y sin envolvente. */
struct Shifter
{
    StftEngine stft;
    PhaseVocoder vocoder;
    float ratio = 1.0f;

    Shifter (float pitchRatio, bool locking)
        : ratio (pitchRatio)
    {
        stft.prepare();
        vocoder.prepare (stft.getFftSize(), stft.getHopSize());
        vocoder.setPhaseLocking (locking);
    }

    static void frame (juce::dsp::Complex<float>* bins, int numBins, void* self) noexcept
    {
        auto* s = static_cast<Shifter*> (self);
        s->vocoder.process (bins, numBins, s->ratio);
    }

    std::vector<float> run (std::vector<float> signal)
    {
        for (size_t pos = 0; pos < signal.size(); pos += 512)
            stft.process (signal.data() + pos,
                          static_cast<int> (std::min<size_t> (512, signal.size() - pos)),
                          &Shifter::frame, this);
        return signal;
    }
};

/** Fracción de la energía de la señal (a partir de la muestra 12000) que
    cae a menos de 30 Hz de `hz`. */
float energyNear (const std::vector<float>& signal, float hz)
{
    constexpr int kOrder = 12;
    const auto magnitudes = magnitudesAt (signal, 12000, kOrder);
    const double binHz = kTestSampleRate / (1 << kOrder);
    double near = 0.0, total = 0.0;
    for (size_t k = 0; k < magnitudes.size(); ++k)
    {
        const double e = static_cast<double> (magnitudes[k]) * magnitudes[k];
        total += e;
        if (std::abs (static_cast<double> (k) * binHz - hz) < 30.0)
            near += e;
    }
    return static_cast<float> (near / total);
}
} // namespace

TEST_CASE ("PhaseVocoder con razon 1 deja los bins intactos", "[vocoder][m4]")
{
    std::mt19937 rng { 11u };
    std::normal_distribution<float> dist;
    std::vector<juce::dsp::Complex<float>> bins (513);
    PhaseVocoder vocoder;
    vocoder.prepare (1024, 256);

    for (int frame = 0; frame < 4; ++frame)
    {
        for (auto& b : bins)
            b = { dist (rng), dist (rng) };
        const auto before = bins;
        vocoder.process (bins.data(), static_cast<int> (bins.size()), 1.0f);
        REQUIRE (bins == before);
    }
}

// Lo que el oído llama tono es F0: un seno desplazado tiene que medir su
// frecuencia por la razón en cada trama. Sin bloqueo, la energía cae en su
// sitio, pero el batido de la fase suelta confunde al detector en alguna
// trama (a 220 Hz por 2, una mide la octava de abajo): eso es la phasiness.
TEST_CASE ("PhaseVocoder desplaza un seno por la razon", "[vocoder][m4]")
{
    struct Case
    {
        float hz, ratio;
    };
    for (const bool locking : { true, false })
        for (const auto c : { Case { 220.0f, 2.0f }, Case { 440.0f, 0.5f }, Case { 300.0f, 1.5f },
                              Case { 200.0f, std::pow (2.0f, 7.0f / 12.0f) } })
        {
            INFO (c.hz << " Hz por " << c.ratio << (locking ? " con" : " sin") << " bloqueo");
            Shifter shifter (c.ratio, locking);
            const auto output = shifter.run (sine (48128, c.hz));
            const float expected = c.hz * c.ratio;
            CHECK (energyNear (output, expected) > 0.9f);
            if (locking)
                CHECK (std::abs (worstF0 (output, 9600, expected) - expected) < 0.005f * expected);
        }
}

// Llevar cada pico con su región entera conserva el lóbulo de la ventana: un
// seno desplazado sale puro. Estirar el espectro bin a bin lo ensancharía y
// la salida latiría al ritmo de las tramas, con bandas laterales a ±187 Hz.
TEST_CASE ("Un seno desplazado sale puro, sin batido a ritmo de trama", "[vocoder][m4]")
{
    for (const bool locking : { true, false })
    {
        INFO ((locking ? "con bloqueo" : "sin bloqueo"));
        Shifter shifter (1.5f, locking);
        const auto output = shifter.run (sine (48128, 300.0f));
        CHECK (energyNear (output, 450.0f) > 0.98f);
    }
}

// Al volver el tono a 0, la síntesis recupera la fase de la voz poco a poco:
// sin hueco de nivel en la vuelta, y al final la salida vuelve a ser la
// entrada retrasada, muestra a muestra.
TEST_CASE ("PhaseVocoder vuelve a la razon 1 sin hueco y sin dejar rastro", "[vocoder][m4]")
{
    Shifter shifter (1.02f, true);
    const auto input = sine (96256, 300.0f);
    auto output = input;
    for (size_t pos = 0; pos < output.size(); pos += 512)
    {
        shifter.ratio = pos < 24064 ? 1.02f : 1.0f;
        shifter.stft.process (output.data() + pos, 512, &Shifter::frame, &shifter);
    }

    // RMS en ventanas de un periodo exacto (160 muestras a 300 Hz).
    float lowest = 1.0f;
    for (size_t start = 12000; start + 160 <= 48000; start += 32)
    {
        double sum = 0.0;
        for (size_t t = start; t < start + 160; ++t)
            sum += static_cast<double> (output[t]) * output[t];
        lowest = std::min (lowest, static_cast<float> (std::sqrt (sum / 160.0)));
    }
    const float steady = 0.3f / std::sqrt (2.0f);
    INFO ("nivel minimo " << 20.0f * std::log10 (lowest / steady) << " dB");
    CHECK (lowest > 0.89f * steady); // menos de 1 dB de hueco

    float worst = 0.0f;
    for (size_t t = 72000; t < output.size(); ++t)
        worst = std::max (worst, std::abs (output[t] - input[t - 1024]));
    CHECK (worst < 1.0e-4f);
}

TEST_CASE ("PhaseVocoder en silencio da silencio y nunca NaN", "[vocoder][m4]")
{
    for (const bool locking : { true, false })
    {
        Shifter shifter (0.5f, locking);
        const auto output = shifter.run (std::vector<float> (16384, 0.0f));
        for (const float s : output)
            REQUIRE (s == 0.0f);
    }
}

TEST_CASE ("PhaseVocoder no asigna memoria al desplazar", "[vocoder][rt-safety]")
{
    Shifter shifter (0.75f, true);
    auto signal = formantVoice (4096, 150.0f, 800.0f);

    mv::test::ScopedAllocationTrap trap;
    shifter.stft.process (signal.data(), static_cast<int> (signal.size()), &Shifter::frame,
                          &shifter);
    REQUIRE (trap.count() == 0);
}
