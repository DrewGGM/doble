#include <catch2/catch_test_macros.hpp>

#include "dsp/PitchDetector.h"
#include "RtSafety.h"
#include "Signals.h"

#include <cmath>
#include <random>
#include <vector>

using namespace mv;
using namespace mv::test;

namespace
{
float detect (const std::vector<float>& signal,
              double sampleRate = kTestSampleRate,
              int blockSize = 512)
{
    PitchDetector detector;
    detector.prepare (sampleRate);
    for (size_t pos = 0; pos < signal.size(); pos += static_cast<size_t> (blockSize))
    {
        const auto n = std::min (static_cast<size_t> (blockSize), signal.size() - pos);
        detector.process (signal.data() + pos, static_cast<int> (n));
    }
    return detector.getF0();
}
} // namespace

TEST_CASE ("PitchDetector mide un seno en todo el rango de la voz", "[pitch][m3]")
{
    for (const double rate : { 44100.0, 48000.0 })
        for (const float f0 : { 65.0f, 85.0f, 120.0f, 220.0f, 330.0f, 440.0f, 490.0f })
        {
            INFO (f0 << " Hz a " << rate << " Hz");
            const auto measured = detect (sine (24000, f0, 0.3f, rate), rate);
            CHECK (std::abs (measured - f0) < 0.005f * f0);
        }
}

// Una voz tiene todos los armónicos, y el más fuerte suele ser el del
// formante, no F0. El detector no puede confundir el periodo con un múltiplo.
TEST_CASE ("PitchDetector no confunde F0 con un armonico ni con su mitad", "[pitch][m3]")
{
    for (const float f0 : { 90.0f, 120.0f, 210.0f, 300.0f })
    {
        INFO ("F0 " << f0 << " Hz con formante en 800 Hz");
        const auto measured = detect (formantVoice (24000, f0, 800.0f));
        CHECK (std::abs (measured - f0) < 0.01f * f0);
    }
}

// FR-12: en un susurro no hay F0, y el detector lo dice en vez de inventarlo.
TEST_CASE ("PitchDetector devuelve 0 en ruido y en silencio", "[pitch][m3]")
{
    std::mt19937 rng { 7u };
    std::uniform_real_distribution<float> dist { -0.3f, 0.3f };
    std::vector<float> noise (24000);
    for (auto& s : noise)
        s = dist (rng);

    PitchDetector detector;
    detector.prepare (kTestSampleRate);
    detector.process (noise.data(), static_cast<int> (noise.size()));
    CHECK (detector.getF0() == 0.0f);
    CHECK (detector.getClarity() < PitchDetector::kClarityThreshold);

    const std::vector<float> silence (24000, 0.0f);
    detector.process (silence.data(), static_cast<int> (silence.size()));
    CHECK (detector.getF0() == 0.0f);
    CHECK (detector.getClarity() == 0.0f);
}

TEST_CASE ("PitchDetector da lo mismo con cualquier tamano de bloque", "[pitch][m3][property]")
{
    const auto voice = formantVoice (24000, 140.0f, 700.0f);
    const float reference = detect (voice, kTestSampleRate, 4096);
    for (const int block : { 1, 7, 64, 333, 1024 })
        REQUIRE (detect (voice, kTestSampleRate, block) == reference);
}

// A tasas altas analiza diezmado: la misma trama de 2048 (y su FFT) a
// cualquier tasa, y sigue midiendo del F0 más grave al más agudo.
TEST_CASE ("PitchDetector mide igual a tasas altas sin agrandar la trama", "[pitch][m3]")
{
    for (const double rate : { 88200.0, 96000.0, 192000.0 })
    {
        PitchDetector detector;
        detector.prepare (rate);
        CHECK (detector.getFrameSize() == 2048);
        for (const float f0 : { 65.0f, 440.0f })
        {
            INFO (f0 << " Hz a " << rate << " Hz");
            const auto signal = sine (static_cast<size_t> (rate / 2), f0, 0.3f, rate);
            CHECK (std::abs (detect (signal, rate) - f0) < 0.005f * f0);
        }
    }
}

TEST_CASE ("PitchDetector no asigna memoria al procesar", "[pitch][rt-safety]")
{
    PitchDetector detector;
    detector.prepare (kTestSampleRate);
    const auto voice = formantVoice (8192, 120.0f, 800.0f);

    mv::test::ScopedAllocationTrap trap;
    detector.process (voice.data(), static_cast<int> (voice.size()));
    REQUIRE (trap.count() == 0);
}
