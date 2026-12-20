#include <catch2/catch_test_macros.hpp>

#include "engine/VoiceEngine.h"
#include "Signals.h"

#include <algorithm>
#include <array>
#include <chrono>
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

std::vector<float> runBody (std::vector<float> signal,
                            const EngineParameters& params,
                            int fftOrder = StftEngine::kDefaultFftOrder)
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512,
                    ChunkLayout::fromMilliseconds (
                        kSampleRate, VoiceEngine::kDefaultChunkMs, VoiceEngine::kDefaultCrossfadeMs,
                        VoiceEngine::kDefaultContextMs, VoiceEngine::kDefaultDeadlineMs),
                    fftOrder);
    for (size_t pos = 0; pos + 512 <= signal.size(); pos += 512)
        engine.process (signal.data() + pos, 512, params);
    return signal;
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
// F0 y la envolvente de la voz. Si la UI no recoge, el audio descarta y sigue;
// aquí la "UI" recoge cada 8 bloques, como su temporizador.
TEST_CASE ("VoiceEngine publica espectro, envolvente y F0 para la UI", "[engine][m3]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);
    const auto voice = formantVoice (96 * 512, 150.0f, 900.0f);
    std::vector<float> output (voice);
    SpectrumFifo::Frame frame;
    for (size_t pos = 0; pos < output.size(); pos += 512)
    {
        engine.process (output.data() + pos, 512, EngineParameters {});
        if ((pos / 512) % 8 == 7)
            REQUIRE (engine.getSpectrum().pullLatest (frame));
    }
    engine.process (output.data(), 512, EngineParameters {});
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
    CHECK (std::abs (worstF0 (output, 12000, 440.0f) - 440.0f) <= 2.0f);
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

            CHECK (std::abs (worstF0 (output, 12000, f0 * ratio) - f0 * ratio)
                   < 0.01f * f0 * ratio);

            const auto envelope = envelopeOf (input);
            const float kept = harmonicSpreadDb (output, envelope, f0 * ratio, 1.0f);
            const float dragged = harmonicSpreadDb (output, envelope, f0 * ratio, ratio);
            INFO ("siguen la original a " << kept << " dB; la desplazada, a " << dragged << " dB");
            CHECK (kept < 5.0f);
            CHECK (kept < dragged / 2.0f);
        }
}

// ═════════════════════════════════════════════════════════════════════
// TEST 4 — Formantes independientes. Una voz de 150 Hz con formante en
// 800 Hz y formantShift de +12 st: el pico de la envolvente de la salida
// aparece en 1600 ± 50 Hz y F0 no cambia. La tesis del proyecto como
// aserción, con N = 1024 y con N = 2048.
//
// No vale para cualquier voz: lo que la envolvente cepstral no alcanza a
// seguir de un formante agudo se queda en el residuo y no se mueve, y con
// N = 2048 ese resto pesa más. Las cifras, del test oculto [medida].
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("VoiceEngine sube las formantes una octava sin tocar el tono", "[engine][m5]")
{
    for (const int fftOrder : { StftEngine::kDefaultFftOrder, StftEngine::kDefaultFftOrder + 1 })
    {
        INFO ("N = " << (1 << fftOrder));
        EngineParameters params;
        params.formantRatio = 2.0f;
        const auto output = runBody (formantVoice (48128, 150.0f, 800.0f), params, fftOrder);

        CHECK (std::abs (worstF0 (output, 12000, 150.0f) - 150.0f) < 1.5f);

        constexpr int kOrder = 10;
        SpectralEnvelope envelope (kOrder);
        envelope.prepare();
        const auto magnitudes = magnitudesAt (output, kAnalysisAt, kOrder);
        std::vector<float> shape (magnitudes.size());
        envelope.estimate (magnitudes.data(), shape.data());
        CHECK (std::abs (peakHz (shape, kOrder, 200.0f, 6000.0f) - 1600.0f) <= 50.0f);
    }
}

// Las dos cosas a la vez, cada una por su lado: el tono baja una cuarta y
// las formantes suben una quinta. Los armónicos nuevos siguen la envolvente
// desplazada por las formantes, no la original.
TEST_CASE ("VoiceEngine mueve tono y formantes por separado", "[engine][m5]")
{
    for (const int fftOrder : { StftEngine::kDefaultFftOrder, StftEngine::kDefaultFftOrder + 1 })
    {
        INFO ("N = " << (1 << fftOrder));
        const auto input = formantVoice (48128, 160.0f, { 700.0f, 1800.0f }, 150.0f);
        EngineParameters params;
        params.pitchRatio = 0.75f;
        params.formantRatio = 1.5f;
        const auto output = runBody (input, params, fftOrder);

        CHECK (std::abs (worstF0 (output, 12000, 120.0f) - 120.0f) < 1.2f);

        const auto envelope = envelopeOf (input);
        const float followed = harmonicSpreadDb (output, envelope, 120.0f, 1.5f);
        const float original = harmonicSpreadDb (output, envelope, 120.0f, 1.0f);
        INFO ("siguen la desplazada a " << followed << " dB; la original, a " << original << " dB");
        CHECK (followed < 5.0f);
        CHECK (followed < original / 2.0f);
    }
}

// ADR-003: con N = 2048 el Modo Cuerpo sigue siendo transparente con todo
// neutro, con el doble de latencia.
TEST_CASE ("VoiceEngine con N = 2048 devuelve la entrada retrasada 2048 muestras", "[engine][m5]")
{
    const auto input = sine (24064, 220.0f);
    const auto output = runBody (input, EngineParameters {}, StftEngine::kDefaultFftOrder + 1);

    const size_t fadeIn = static_cast<size_t> (kSampleRate * SafetyLimiter::kFadeInMs / 1000.0);
    float worst = 0.0f;
    for (size_t i = fadeIn; i + 2048 < output.size(); ++i)
        worst = std::max (worst, std::abs (output[i + 2048] - input[i]));
    CHECK (worst < 1.0e-3f);
}

// §4.5: lo que cuesta un bloque con el Modo Cuerpo entero en marcha (tono,
// formantes, aliento y micro-variación) y el
// anillo del Modo Identidad, sin proceso de inferencia), frente a su
// presupuesto (blockSize / sampleRate). Oculto: mide la máquina, no el
// código, y en la CI (con AddressSanitizer en Debug) no diría nada útil.
TEST_CASE ("Coste de processBlock con el Modo Cuerpo entero", "[.][perf]")
{
    constexpr int kBlock = 512;
    const double budgetMicros = 1.0e6 * kBlock / kSampleRate;
    for (const int fftOrder : { StftEngine::kDefaultFftOrder, StftEngine::kDefaultFftOrder + 1 })
    {
        VoiceEngine engine;
        engine.prepare (kSampleRate, kBlock,
                        ChunkLayout::fromMilliseconds (kSampleRate, VoiceEngine::kDefaultChunkMs,
                                                       VoiceEngine::kDefaultCrossfadeMs,
                                                       VoiceEngine::kDefaultContextMs,
                                                       VoiceEngine::kDefaultDeadlineMs),
                        fftOrder);
        EngineParameters params;
        params.pitchRatio = 0.8f;
        params.formantRatio = 1.2f;
        params.breath = 0.5f;
        params.jitter = 1.0f;

        auto voice =
            formantVoice (static_cast<size_t> (kSampleRate) * 10, 140.0f, { 700.0f, 1800.0f });
        std::vector<double> micros;
        for (size_t pos = 0; pos + kBlock <= voice.size(); pos += kBlock)
        {
            const auto start = std::chrono::steady_clock::now();
            engine.process (voice.data() + pos, kBlock, params);
            micros.push_back (
                std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - start)
                    .count());
        }
        std::sort (micros.begin(), micros.end());
        const double p50 = micros[micros.size() / 2];
        const double p99 = micros[micros.size() * 99 / 100];
        WARN ("N = " << (1 << fftOrder) << ": p50 " << p50 << " us, p99 " << p99 << " us de "
                     << budgetMicros << " (" << 100.0 * p99 / budgetMicros << " %)");
        CHECK (p99 < 0.7 * budgetMicros);
    }
}

// Las cifras que citan ADR-010 y dsp-notes, para repetirlas: dónde cae el
// pico de la envolvente con cada orden cepstral y cada N, en las mismas voces
// de laboratorio que los tests.
TEST_CASE ("Medidas de la envolvente y del test 4", "[.][medida]")
{
    for (const int cepstralOrder : { 40, 60 })
        for (const float formant : { 500.0f, 800.0f, 1600.0f })
        {
            SpectralEnvelope envelope (StftEngine::kDefaultFftOrder);
            envelope.prepare();
            const auto magnitudes = magnitudesAt (formantVoice (16384, 120.0f, formant), 9600,
                                                  StftEngine::kDefaultFftOrder);
            std::vector<float> shape (magnitudes.size());
            envelope.estimate (magnitudes.data(), shape.data(), cepstralOrder);
            WARN ("orden " << cepstralOrder << ", formante " << formant << " Hz: pico en "
                           << peakHz (shape, StftEngine::kDefaultFftOrder, 200.0f, 6000.0f));
        }

    {
        SpectralEnvelope envelope (StftEngine::kDefaultFftOrder);
        envelope.prepare();
        const auto magnitudes = magnitudesAt (formantVoice (16384, 140.0f, { 700.0f, 1200.0f }),
                                              9600, StftEngine::kDefaultFftOrder);
        std::vector<float> shape (magnitudes.size());
        envelope.estimate (magnitudes.data(), shape.data());
        std::array<int, 3> peaks {};
        const int found = SpectralEnvelope::findPeaks (
            shape.data(), static_cast<int> (shape.size()), 4, peaks.data(), 3);
        const float binHz = static_cast<float> (kSampleRate) / (1 << StftEngine::kDefaultFftOrder);
        WARN ("formantes en 700 y 1200 Hz: " << found << " pico(s), el primero en "
                                             << static_cast<float> (peaks[0]) * binHz << " Hz");
    }

    for (const int fftOrder : { StftEngine::kDefaultFftOrder, StftEngine::kDefaultFftOrder + 1 })
        for (const float f0 : { 120.0f, 150.0f, 200.0f })
        {
            EngineParameters params;
            params.formantRatio = 2.0f;
            const auto output = runBody (formantVoice (48128, f0, 800.0f), params, fftOrder);
            SpectralEnvelope envelope (StftEngine::kDefaultFftOrder);
            envelope.prepare();
            const auto magnitudes =
                magnitudesAt (output, kAnalysisAt, StftEngine::kDefaultFftOrder);
            std::vector<float> shape (magnitudes.size());
            envelope.estimate (magnitudes.data(), shape.data());
            WARN ("test 4 con N = "
                  << (1 << fftOrder) << " y F0 " << f0 << " Hz: pico en "
                  << peakHz (shape, StftEngine::kDefaultFftOrder, 200.0f, 6000.0f));
        }
}
