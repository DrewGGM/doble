#include <catch2/catch_test_macros.hpp>

#include "dsp/BreathNoise.h"
#include "engine/VoiceEngine.h"
#include "RtSafety.h"
#include "Signals.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <random>
#include <vector>

using namespace mv;
using namespace mv::test;

/**
    M6 — el aliento (FR-15): ruido que entra por la fuente y sale por el
    filtro, sin cambiar el volumen y sin borrar la vocal.
*/
namespace
{
using Bins = std::vector<juce::dsp::Complex<float>>;
constexpr int kFftSize = 1024;
constexpr int kHopSize = 256;
constexpr int kNumBins = kFftSize / 2 + 1;
constexpr double kOverlap = static_cast<double> (kFftSize) / kHopSize;

BreathNoise preparedBreath()
{
    BreathNoise breath;
    breath.prepare (kFftSize, kHopSize);
    return breath;
}

/** Un residuo de laboratorio: un peine de armónicos cada 8 bins sobre un
    suelo bajo, con fases cualesquiera. DC y Nyquist, reales. */
Bins combResidual()
{
    Bins residual (kNumBins);
    for (int k = 0; k < kNumBins; ++k)
        residual[static_cast<size_t> (k)] =
            std::polar (k % 8 == 0 ? 4.0f : 0.1f, 0.7f * static_cast<float> (k));
    residual.front() = { residual.front().real(), 0.0f };
    residual.back() = { residual.back().real(), 0.0f };
    return residual;
}

/** Una envolvente que cae con la frecuencia, como la de una voz. */
std::vector<float> fallingEnvelope()
{
    std::vector<float> envelope (kNumBins);
    for (int k = 0; k < kNumBins; ++k)
        envelope[static_cast<size_t> (k)] = 1.0f / (1.0f + static_cast<float> (k) / 50.0f);
    return envelope;
}

double energyUnder (const Bins& residual, const std::vector<float>& envelope)
{
    double energy = 0.0;
    for (size_t k = 0; k < residual.size(); ++k)
        energy += std::norm (residual[k]) * envelope[k] * envelope[k];
    return energy;
}

std::vector<float> runBody (std::vector<float> signal, const EngineParameters& params, int block)
{
    VoiceEngine engine;
    engine.prepare (kTestSampleRate, 1024);
    for (size_t pos = 0; pos < signal.size(); pos += static_cast<size_t> (block))
    {
        const auto n = std::min (static_cast<size_t> (block), signal.size() - pos);
        engine.process (signal.data() + pos, static_cast<int> (n), params);
    }
    return signal;
}

double rms (const std::vector<float>& signal, size_t from)
{
    double sum = 0.0;
    for (size_t i = from; i < signal.size(); ++i)
        sum += static_cast<double> (signal[i]) * signal[i];
    return std::sqrt (sum / static_cast<double> (signal.size() - from));
}

/** Magnitud media de 16 tramas de 4096 puntos: con ruido, una sola trama
    sale demasiado rugosa para leer en ella la envolvente. */
std::vector<float> averageMagnitudes (const std::vector<float>& signal)
{
    constexpr int kOrder = 12;
    std::vector<float> mean ((1 << kOrder) / 2 + 1, 0.0f);
    for (size_t frame = 0; frame < 16; ++frame)
    {
        const auto magnitudes = magnitudesAt (signal, 8192 + frame * 2048, kOrder);
        for (size_t k = 0; k < mean.size(); ++k)
            mean[k] += magnitudes[k] / 16.0f;
    }
    return mean;
}

double bandEnergy (const std::vector<float>& magnitudes, float fromHz, float toHz)
{
    const double binHz = kTestSampleRate / 4096.0;
    double energy = 0.0;
    for (auto k = static_cast<size_t> (fromHz / binHz); k < static_cast<size_t> (toHz / binHz); ++k)
        energy += static_cast<double> (magnitudes[k]) * magnitudes[k];
    return energy;
}

/** Fracción de análisis del detector, desde la muestra from, que cumplen
    una condición sobre el F0 medido. */
template <typename Condition>
float f0Fraction (const std::vector<float>& signal, size_t from, Condition condition)
{
    PitchDetector detector;
    detector.prepare (kTestSampleRate);
    const auto hop = static_cast<size_t> (detector.getFrameSize() / 2);
    detector.process (signal.data(), static_cast<int> (from));
    int matching = 0;
    int total = 0;
    for (size_t pos = from; pos + hop <= signal.size(); pos += hop, ++total)
    {
        detector.process (signal.data() + pos, static_cast<int> (hop));
        matching += condition (detector.getF0()) ? 1 : 0;
    }
    return static_cast<float> (matching) / static_cast<float> (total);
}

float unvoicedFraction (const std::vector<float>& signal, size_t from)
{
    return f0Fraction (signal, from, [] (float f0) { return f0 == 0.0f; });
}
} // namespace

TEST_CASE ("BreathNoise sin aliento deja el residuo intacto", "[breath][m6]")
{
    const auto envelope = fallingEnvelope();
    const auto original = combResidual();
    auto residual = original;

    auto breath = preparedBreath();
    breath.process (residual.data(), envelope.data(), kNumBins, 0.0f);
    CHECK (residual == original);
}

// Igual potencia: al 100 % el ruido lleva bajo la envolvente la energía de
// la voz por las N/H tramas que se solapan (el ruido de tramas vecinas se
// suma en potencia, no en fase); entre medias, (1 - a) de voz y a de ruido de
// media (no están correlados, pero una trama sola sí tiene algo de cruce).
TEST_CASE ("BreathNoise conserva la energia que va a sonar", "[breath][m6][property]")
{
    const auto envelope = fallingEnvelope();
    const double voice = energyUnder (combResidual(), envelope);
    auto breath = preparedBreath();

    auto whisper = combResidual();
    breath.process (whisper.data(), envelope.data(), kNumBins, 1.0f);
    CHECK (std::abs (energyUnder (whisper, envelope) / voice / kOverlap - 1.0) < 1.0e-4);

    std::mt19937 rng (7);
    std::uniform_real_distribution<float> amounts (0.05f, 0.95f);
    for (int trial = 0; trial < 20; ++trial)
    {
        const float amount = amounts (rng);
        INFO ("aliento " << amount);
        double mean = 0.0;
        for (int frame = 0; frame < 200; ++frame)
        {
            auto residual = combResidual();
            breath.process (residual.data(), envelope.data(), kNumBins, amount);
            mean += energyUnder (residual, envelope) / voice / 200.0;
        }
        const double expected = 1.0 - amount + amount * kOverlap;
        CHECK (std::abs (mean / expected - 1.0) < 0.03);
    }
}

TEST_CASE ("BreathNoise no mete ruido en DC ni en Nyquist y deja el silencio en silencio",
           "[breath][m6]")
{
    const auto envelope = fallingEnvelope();
    auto breath = preparedBreath();

    const auto original = combResidual();
    auto residual = original;
    breath.process (residual.data(), envelope.data(), kNumBins, 1.0f);
    CHECK (residual.front() == juce::dsp::Complex<float> {});
    CHECK (residual.back() == juce::dsp::Complex<float> {});

    residual = original;
    breath.process (residual.data(), envelope.data(), kNumBins, 0.5f);
    CHECK (residual.front() == original.front() * std::sqrt (0.5f));
    CHECK (residual.back().imag() == 0.0f);
    CHECK (std::all_of (residual.begin(), residual.end(), [] (auto bin)
                        { return std::isfinite (bin.real()) && std::isfinite (bin.imag()); }));

    Bins silence (kNumBins);
    breath.process (silence.data(), envelope.data(), kNumBins, 1.0f);
    CHECK (silence == Bins (kNumBins));
}

TEST_CASE ("BreathNoise no asigna memoria", "[breath][rt-safety]")
{
    const auto envelope = fallingEnvelope();
    auto residual = combResidual();
    auto breath = preparedBreath();

    ScopedAllocationTrap trap;
    breath.process (residual.data(), envelope.data(), kNumBins, 0.7f);
    REQUIRE (trap.count() == 0);
}

// Al 100 % la fuente es sólo aire: el detector ya no encuentra F0, pero la
// salida conserva el nivel y el reparto de energía entre graves y agudos de
// la voz. Un ruido plano tendría en 4-8 kHz decenas de dB más.
TEST_CASE ("El aliento al 100 % es un susurro con la vocal intacta", "[engine][m6]")
{
    const auto voice = formantVoice (48128, 150.0f, { 700.0f, 1800.0f }, 150.0f);
    const auto modal = runBody (voice, EngineParameters {}, 512);
    EngineParameters params;
    params.breath = 1.0f;
    const auto whisper = runBody (voice, params, 512);

    CHECK (unvoicedFraction (modal, 8192) == 0.0f);
    CHECK (unvoicedFraction (whisper, 8192) > 0.9f);

    const double levelDb = 20.0 * std::log10 (rms (whisper, 8192) / rms (modal, 8192));
    INFO ("nivel del susurro frente a la voz: " << levelDb << " dB");
    CHECK (std::abs (levelDb) < 1.5);

    const auto modalSpectrum = averageMagnitudes (modal);
    const auto whisperSpectrum = averageMagnitudes (whisper);
    const auto tilt = [] (const std::vector<float>& m)
    {
        return 10.0
               * std::log10 (bandEnergy (m, 4000.0f, 8000.0f) / bandEnergy (m, 300.0f, 2000.0f));
    };
    INFO ("agudos frente a graves: voz " << tilt (modalSpectrum) << " dB, susurro "
                                         << tilt (whisperSpectrum) << " dB");
    CHECK (std::abs (tilt (whisperSpectrum) - tilt (modalSpectrum)) < 6.0);
    CHECK (std::abs (peakHz (whisperSpectrum, 12, 300.0f, 1200.0f) - 700.0f) < 100.0f);
}

// Una voz soplada sigue teniendo tono: con poco aliento el detector mide el
// F0 de la voz en todas las tramas, y cuanto más aliento, en menos (medido:
// 100, 89, 70 y 17 % con 10, 30, 50 y 70 %), hasta el susurro.
TEST_CASE ("Con algo de aliento el tono se sigue oyendo", "[engine][m6]")
{
    const auto voice = formantVoice (96256, 150.0f, 800.0f);
    float previous = 1.0f;
    for (const float amount : { 0.1f, 0.3f, 0.5f, 0.7f })
    {
        EngineParameters params;
        params.breath = amount;
        const auto output = runBody (voice, params, 512);
        const float onPitch =
            f0Fraction (output, 12000, [] (float f0) { return std::abs (f0 - 150.0f) < 1.5f; });
        INFO ("aliento " << amount << ": F0 correcto en " << 100.0f * onPitch
                         << " % de las tramas");
        CHECK (onPitch <= previous);
        if (amount < 0.2f)
            CHECK (onPitch == 1.0f);
        else if (amount < 0.4f)
            CHECK (onPitch > 0.8f);
        previous = onPitch;
    }
}

// Test 6 con M6: el ruido se genera por trama, no por bloque, así que el
// troceado del host no lo cambia.
TEST_CASE ("El aliento y la micro-variacion dan lo mismo con cualquier bloque",
           "[engine][m6][property]")
{
    const auto voice = formantVoice (24064, 150.0f, 800.0f);
    EngineParameters params;
    params.breath = 0.5f;
    params.jitter = 1.0f;
    params.pitchRatio = 0.8f;
    const auto reference = runBody (voice, params, 1024);

    for (const int block : { 64, 127, 512 })
    {
        INFO ("bloque de " << block);
        const auto output = runBody (voice, params, block);
        float worst = 0.0f;
        for (size_t i = 0; i < output.size(); ++i)
            worst = std::max (worst, std::abs (output[i] - reference[i]));
        CHECK (worst < 1.0e-5f);
    }
}
