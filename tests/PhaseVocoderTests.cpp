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

float f0Of (const std::vector<float>& signal, size_t from)
{
    PitchDetector detector;
    detector.prepare (kTestSampleRate);
    detector.process (signal.data() + from, static_cast<int> (signal.size() - from));
    return detector.getF0();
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
// frecuencia por la razón, con y sin bloqueo de fase.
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
            CHECK (std::abs (f0Of (output, 9600) - c.hz * c.ratio) < 0.005f * c.hz * c.ratio);
        }
}

// El bloqueo mantiene juntos los bins de un parcial: un seno desplazado sale
// con la amplitud estable, sin el batido que deja la fase suelta.
TEST_CASE ("Con bloqueo de fase un seno desplazado tiene amplitud estable", "[vocoder][m4]")
{
    Shifter shifter (1.5f, true);
    const auto output = shifter.run (sine (48128, 300.0f));

    float lo = 1.0e9f, hi = 0.0f;
    for (size_t start = 9600; start + 960 <= output.size(); start += 960)
    {
        double sum = 0.0;
        for (size_t i = start; i < start + 960; ++i)
            sum += static_cast<double> (output[i]) * output[i];
        const auto rms = static_cast<float> (std::sqrt (sum / 960.0));
        lo = std::min (lo, rms);
        hi = std::max (hi, rms);
    }
    INFO ("rizado de amplitud " << 20.0f * std::log10 (hi / lo) << " dB");
    CHECK (20.0f * std::log10 (hi / lo) < 1.0f);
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
