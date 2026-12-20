#include <catch2/catch_test_macros.hpp>

#include "engine/VoiceEngine.h"
#include "Signals.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace mv;
using namespace mv::test;

/**
    El Modo Cuerpo a través del motor entero (M3 a M5): lo que llega a la UI
    y lo que hacen el tono y las formantes a una voz de laboratorio.
*/
namespace
{
constexpr double kSampleRate = kTestSampleRate;

std::vector<float> runBody (std::vector<float> signal, const EngineParameters& params)
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);
    for (size_t pos = 0; pos + 512 <= signal.size(); pos += 512)
        engine.process (signal.data() + pos, 512, params);
    return signal;
}

float f0After (const std::vector<float>& signal, size_t from)
{
    PitchDetector detector;
    detector.prepare (kSampleRate);
    detector.process (signal.data() + from, static_cast<int> (signal.size() - from));
    return detector.getF0();
}

/** Con 4096 puntos los armónicos de una voz grave quedan resueltos. */
constexpr int kAnalysisOrder = 12;
constexpr size_t kAnalysisAt = 24000;

std::vector<float> envelopeOf (const std::vector<float>& signal)
{
    SpectralEnvelope envelope (kAnalysisOrder);
    envelope.prepare();
    const auto magnitudes = magnitudesAt (signal, kAnalysisAt, kAnalysisOrder);
    std::vector<float> shape (magnitudes.size());
    envelope.estimate (magnitudes.data(), shape.data());
    return shape;
}

/** Cuánto se apartan (desviación típica, en dB) los armónicos de la salida,
    de 300 Hz a 3 kHz, de una envolvente leída en f / envelopeScale. Si los
    armónicos siguen esa envolvente, la diferencia es casi constante. */
float harmonicSpreadDb (const std::vector<float>& output,
                        const std::vector<float>& envelope,
                        float f0,
                        float envelopeScale)
{
    const auto magnitudes = magnitudesAt (output, kAnalysisAt, kAnalysisOrder);
    const auto binHz = static_cast<float> (kSampleRate) / (1 << kAnalysisOrder);
    std::vector<float> deviation;
    for (float h = f0 * std::ceil (300.0f / f0); h < 3000.0f; h += f0)
    {
        // El armónico es el máximo a menos de un cuarto de F0 de su sitio.
        const auto from = static_cast<size_t> ((h - f0 / 4.0f) / binHz);
        const auto to = static_cast<size_t> ((h + f0 / 4.0f) / binHz);
        const float amplitude =
            *std::max_element (magnitudes.begin() + static_cast<std::ptrdiff_t> (from),
                               magnitudes.begin() + static_cast<std::ptrdiff_t> (to + 1));
        const float filter = envelope[static_cast<size_t> (h / envelopeScale / binHz)];
        deviation.push_back (20.0f * std::log10 (amplitude / filter));
    }

    float mean = 0.0f;
    for (const float d : deviation)
        mean += d / static_cast<float> (deviation.size());
    float variance = 0.0f;
    for (const float d : deviation)
        variance += (d - mean) * (d - mean) / static_cast<float> (deviation.size());
    return std::sqrt (variance);
}
} // namespace

// FR-24 a FR-26: el análisis de cada trama llega a la UI por la FIFO, con el
// F0 y la envolvente de la voz. Si la UI no recoge, el audio descarta y sigue.
TEST_CASE ("VoiceEngine publica espectro, envolvente y F0 para la UI", "[engine][m3]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);
    const auto voice = formantVoice (96 * 512, 150.0f, 900.0f);
    std::vector<float> output (voice);
    for (size_t pos = 0; pos < output.size(); pos += 512)
        engine.process (output.data() + pos, 512, EngineParameters {});

    SpectrumFifo::Frame frame;
    REQUIRE (engine.getSpectrum().pullLatest (frame));
    REQUIRE (frame.numBins == engine.getLatencySamples() / 2 + 1);
    CHECK (std::abs (frame.f0 - 150.0f) < 1.5f);
    CHECK (frame.shiftedEnvelope == frame.envelope);

    const auto order = static_cast<int> (std::log2 (engine.getLatencySamples()));
    CHECK (std::abs (peakHz (frame.envelope, order, 200.0f, 6000.0f) - 900.0f) < 50.0f);

    // Vaciada la cola, no hay trama nueva hasta el siguiente análisis.
    REQUIRE_FALSE (engine.getSpectrum().pullLatest (frame));
}

// ═════════════════════════════════════════════════════════════════════
// TEST 3 — Tono verificable. Seno de 220 Hz con +12 st: el detector mide
// 440 ± 2 Hz a la salida del motor entero.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("VoiceEngine sube un seno de 220 Hz una octava a 440 Hz", "[engine][m4]")
{
    EngineParameters params;
    params.pitchRatio = 2.0f;
    const auto output = runBody (sine (48128, 220.0f), params);
    CHECK (std::abs (f0After (output, 12000) - 440.0f) <= 2.0f);
}

// La mitad de la tesis: el tono mueve la fuente y las formantes se quedan.
// Una voz con formantes en 900 y 2200 Hz, con el tono subido o bajado: sus
// armónicos nuevos siguen la envolvente de la voz original (a unos pocos dB),
// no la envolvente desplazada con el tono, que es lo que haría un cambio de
// tono que arrastrara las formantes (el efecto chipmunk).
TEST_CASE ("VoiceEngine mueve el tono sin mover las formantes", "[engine][m4]")
{
    for (const float f0 : { 120.0f, 150.0f, 200.0f })
        for (const float ratio : { 0.75f, 1.5f })
        {
            INFO ("F0 " << f0 << " Hz por " << ratio);
            const auto input = formantVoice (48128, f0, { 900.0f, 2200.0f }, 150.0f);
            EngineParameters params;
            params.pitchRatio = ratio;
            const auto output = runBody (input, params);

            CHECK (std::abs (f0After (output, 12000) - f0 * ratio) < 0.01f * f0 * ratio);

            const auto envelope = envelopeOf (input);
            const float kept = harmonicSpreadDb (output, envelope, f0 * ratio, 1.0f);
            const float dragged = harmonicSpreadDb (output, envelope, f0 * ratio, ratio);
            INFO ("siguen la original a " << kept << " dB; la desplazada, a " << dragged << " dB");
            CHECK (kept < 5.0f);
            CHECK (kept < dragged / 2.0f);
        }
}
