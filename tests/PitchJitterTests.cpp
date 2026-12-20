#include <catch2/catch_test_macros.hpp>

#include "dsp/PitchJitter.h"
#include "engine/VoiceEngine.h"
#include "RtSafety.h"
#include "Signals.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace mv;
using namespace mv::test;

/**
    M6 — la micro-variación (FR-16): el F0 se pasea, despacio, a ±2 % como
    mucho, y en 0 no se mueve nada.
*/
namespace
{
// Tramas por segundo del Modo Cuerpo con N = 1024 a 48 kHz.
constexpr double kFramesPerSecond = 48000.0 / 256.0;

std::vector<float> sequence (float depth, size_t length)
{
    PitchJitter jitter;
    jitter.prepare (kFramesPerSecond);
    std::vector<float> out (length);
    for (auto& r : out)
        r = jitter.next (depth);
    return out;
}

/** Los F0 que mide el detector, análisis a análisis, desde la muestra from. */
std::vector<float> trackF0 (const std::vector<float>& signal, size_t from)
{
    PitchDetector detector;
    detector.prepare (kTestSampleRate);
    const auto hop = static_cast<size_t> (detector.getFrameSize() / 2);
    detector.process (signal.data(), static_cast<int> (from));
    std::vector<float> track;
    for (size_t pos = from; pos + hop <= signal.size(); pos += hop)
    {
        detector.process (signal.data() + pos, static_cast<int> (hop));
        track.push_back (detector.getF0());
    }
    return track;
}

std::vector<float> runBody (std::vector<float> signal, const EngineParameters& params)
{
    VoiceEngine engine;
    engine.prepare (kTestSampleRate, 512);
    for (size_t pos = 0; pos + 512 <= signal.size(); pos += 512)
        engine.process (signal.data() + pos, 512, params);
    return signal;
}
} // namespace

TEST_CASE ("PitchJitter en 0 deja el tono exacto", "[jitter][m6]")
{
    const auto still = sequence (0.0f, 10000);
    CHECK (std::all_of (still.begin(), still.end(), [] (float r) { return r == 1.0f; }));
}

TEST_CASE ("PitchJitter nunca pasa de su profundidad y la usa entera", "[jitter][m6][property]")
{
    for (const float depth : { 0.1f, 0.25f, 0.5f, 1.0f })
    {
        INFO ("profundidad " << depth);
        const auto ratios = sequence (depth, 200000);
        float worst = 0.0f;
        for (const float r : ratios)
            worst = std::max (worst, std::abs (r - 1.0f));
        CHECK (worst <= PitchJitter::kMaxDeviation * depth + 1.0e-6f);
        CHECK (worst > 0.9f * PitchJitter::kMaxDeviation * depth);
    }
}

// Sin esquinas: entre dos tramas el factor cambia, como mucho, lo que da la
// pendiente máxima de media onda de coseno entre -1 y 1.
TEST_CASE ("PitchJitter se mueve sin saltos y despacio", "[jitter][m6]")
{
    const auto ratios = sequence (1.0f, 1 << 15);
    const double framesPerSegment = std::round (kFramesPerSecond / PitchJitter::kBreakpointHz);
    const double maxStep =
        PitchJitter::kMaxDeviation * juce::MathConstants<double>::pi / framesPerSegment;
    float worstStep = 0.0f;
    for (size_t i = 1; i < ratios.size(); ++i)
        worstStep = std::max (worstStep, std::abs (ratios[i] - ratios[i - 1]));
    CHECK (worstStep <= maxStep * 1.001);
    CHECK (std::abs (ratios.front() - 1.0f) < 1.0e-6f);

    // Baja frecuencia: casi toda la variación queda por debajo de la mitad
    // de la cadencia de los puntos (4 Hz).
    constexpr int kOrder = 15;
    juce::dsp::FFT fft (kOrder);
    std::vector<float> data (2 << kOrder, 0.0f);
    for (size_t i = 0; i < ratios.size(); ++i)
        data[i] = ratios[i] - 1.0f;
    fft.performFrequencyOnlyForwardTransform (data.data());
    const double binHz = kFramesPerSecond / (1 << kOrder);
    double low = 0.0;
    double total = 0.0;
    for (size_t k = 1; k <= (1u << kOrder) / 2; ++k)
    {
        const double energy = static_cast<double> (data[k]) * data[k];
        total += energy;
        if (static_cast<double> (k) * binHz < PitchJitter::kBreakpointHz / 2.0)
            low += energy;
    }
    INFO ("energia por debajo de 4 Hz: " << 100.0 * low / total << " %");
    CHECK (low / total > 0.9);
}

TEST_CASE ("PitchJitter repite su secuencia tras reset", "[jitter][m6]")
{
    PitchJitter jitter;
    jitter.prepare (kFramesPerSecond);
    std::vector<float> first (500);
    for (auto& r : first)
        r = jitter.next (1.0f);
    jitter.reset();
    for (const float r : first)
        REQUIRE (jitter.next (1.0f) == r);
}

TEST_CASE ("PitchJitter no asigna memoria", "[jitter][rt-safety]")
{
    PitchJitter jitter;
    jitter.prepare (kFramesPerSecond);
    ScopedAllocationTrap trap;
    for (int i = 0; i < 1000; ++i)
        jitter.next (0.5f);
    REQUIRE (trap.count() == 0);
}

// A través del motor: el F0 de un seno de 220 Hz con la micro-variación al
// 100 % se pasea dentro de ±2 % (más la precisión del detector, 0.5 %), y se
// pasea de verdad; en 0 se queda clavado.
TEST_CASE ("La micro-variacion pasea el F0 a menos del 2 %", "[engine][m6]")
{
    const auto input = sine (4 * 48000, 220.0f);
    EngineParameters params;
    params.jitter = 1.0f;
    const auto alive = trackF0 (runBody (input, params), 12000);
    const auto still = trackF0 (runBody (input, EngineParameters {}), 12000);

    const auto [lowest, highest] = std::minmax_element (alive.begin(), alive.end());
    INFO ("F0 entre " << *lowest << " y " << *highest << " Hz");
    CHECK (*lowest >= 220.0f * (1.0f - PitchJitter::kMaxDeviation - 0.005f));
    CHECK (*highest <= 220.0f * (1.0f + PitchJitter::kMaxDeviation + 0.005f));
    CHECK (*highest - *lowest > 0.01f * 220.0f);

    const auto [stillLow, stillHigh] = std::minmax_element (still.begin(), still.end());
    CHECK (*stillHigh - *stillLow < 0.5f);
}
