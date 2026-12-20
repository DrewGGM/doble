#include <catch2/catch_test_macros.hpp>

#include "engine/VoiceEngine.h"
#include "RtSafety.h"
#include "Signals.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace mv;

namespace
{
constexpr double kSampleRate = 48000.0;

std::vector<float> makeSine (int numSamples, float freqHz, float amp = 0.3f)
{
    std::vector<float> out (static_cast<size_t> (numSamples));
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = amp
                 * std::sin (2.0f * 3.14159265f * freqHz * static_cast<float> (i)
                             / static_cast<float> (kSampleRate));
    return out;
}
} // namespace

// ═════════════════════════════════════════════════════════════════════
// TEST 2 — Identidad.
//
// El tripwire más barato y más útil del proyecto. Con todos los parámetros
// neutros, el motor tiene que devolver la entrada — por muchas etapas que
// se hayan ido añadiendo en M3, M4, M5 y M6.
//
// Cada vez que añadas una etapa nueva y este test se ponga rojo, acabas de
// introducir una regresión que de otro modo habrías descubierto semanas
// después preguntándote por qué "suena raro".
//
// Los primeros 50 ms son la rampa de entrada obligatoria (FR-23): se
// comparan sólo las muestras posteriores.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("VoiceEngine con parametros neutros devuelve la entrada", "[engine][m2]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    const auto input = makeSine (24000, 220.0f);
    auto buffer = input;

    EngineParameters params; // por defecto = neutro
    REQUIRE (params.isNeutral());

    for (size_t pos = 0; pos < buffer.size(); pos += 512)
    {
        const int n = static_cast<int> (std::min<size_t> (512, buffer.size() - pos));
        engine.process (buffer.data() + pos, n, params);
    }

    const auto latency = static_cast<size_t> (engine.getLatencySamples());
    const auto fadeIn = static_cast<size_t> (kSampleRate * SafetyLimiter::kFadeInMs / 1000.0);
    float maxDiff = 0.0f;

    for (size_t i = fadeIn; i + latency < input.size(); ++i)
        maxDiff = std::max (maxDiff, std::abs (buffer[i + latency] - input[i]));

    INFO ("diferencia maxima: " << maxDiff);
    REQUIRE (maxDiff < 1.0e-3f);
}

// ═════════════════════════════════════════════════════════════════════
// TEST 5 aplicado al motor completo.
//
// Éste es el que de verdad importa: audita la cadena entera tal y como la
// llama processBlock.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("VoiceEngine no asigna memoria durante process", "[engine][rt-safety][m1]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    auto buffer = makeSine (512, 220.0f);

    // Parámetros lejos de lo neutro: cuando M3-M6 los usen, este test
    // auditará también esos caminos.
    EngineParameters params;
    params.pitchRatio = 0.5f;
    params.formantRatio = 1.5f;
    params.breath = 0.4f;
    params.jitter = 0.2f;
    params.dryWet = 0.5f;
    params.identityMix = 0.5f;

    {
        mv::test::ScopedAllocationTrap trap;
        engine.process (buffer.data(), 512, params);
        REQUIRE (trap.count() == 0);
    }
}

// ═════════════════════════════════════════════════════════════════════
// Casos borde del PRD que no pueden esperar a M6.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("VoiceEngine sobrevive al silencio absoluto sin producir NaN", "[engine][m2]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    std::vector<float> buffer (4096, 0.0f);
    EngineParameters params;
    params.pitchRatio = 0.5f;
    params.formantRatio = 2.0f; // extremos: aquí es donde se divide por cero

    for (size_t pos = 0; pos < buffer.size(); pos += 512)
        engine.process (buffer.data() + pos, 512, params);

    for (const float s : buffer)
        REQUIRE (std::isfinite (s));

    REQUIRE_FALSE (engine.hasFailed());
}

TEST_CASE ("VoiceEngine silencia la salida cuando se activa el panico", "[engine][m1]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    auto buffer = makeSine (512, 440.0f, 0.8f);

    EngineParameters params;
    params.panic = true;

    engine.process (buffer.data(), 512, params);

    for (const float s : buffer)
        REQUIRE (s == 0.0f);
}

namespace
{
std::vector<float> runEngine (VoiceEngine& engine,
                              std::vector<float> buffer,
                              int blockSize,
                              const EngineParameters& params)
{
    for (size_t pos = 0; pos < buffer.size(); pos += static_cast<size_t> (blockSize))
    {
        const int n = static_cast<int> (
            std::min<size_t> (static_cast<size_t> (blockSize), buffer.size() - pos));
        engine.process (buffer.data() + pos, n, params);
    }
    return buffer;
}
} // namespace

// Seco y húmedo salen alineados: con mezcla al 50 %, un impulso sale como un
// único impulso N muestras después. Si el seco no se retrasara, saldrían
// dos impulsos de 0.25 separados N muestras (FR-27).
TEST_CASE ("VoiceEngine alinea el camino seco con la latencia del humedo", "[engine][m2]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    std::vector<float> input (8192, 0.0f);
    constexpr size_t kImpulseAt = 4000;
    input[kImpulseAt] = 0.5f;

    EngineParameters params;
    params.dryWet = 0.5f;
    const auto output = runEngine (engine, input, 512, params);

    const auto expectedAt = kImpulseAt + static_cast<size_t> (engine.getLatencySamples());
    REQUIRE (std::abs (output[expectedAt] - 0.5f) < 1.0e-4f);
    REQUIRE (std::abs (output[kImpulseAt]) < 1.0e-4f);
}

TEST_CASE ("VoiceEngine procesa bloques mayores que los preparados", "[engine][m2]")
{
    VoiceEngine reference;
    reference.prepare (kSampleRate, 4096);
    VoiceEngine undersized;
    undersized.prepare (kSampleRate, 256);

    const auto input = makeSine (16384, 330.0f);
    EngineParameters params;
    params.dryWet = 0.5f;

    const auto expected = runEngine (reference, input, 4096, params);
    const auto actual = runEngine (undersized, input, 4096, params);

    for (size_t i = 0; i < expected.size(); ++i)
        REQUIRE (std::abs (actual[i] - expected[i]) < 1.0e-5f);
}

// §4.2: el limitador va después del volumen. Con +12 dB sobre una entrada
// fuerte, nada sale por encima de −1 dBFS, en ninguno de los dos modos.
TEST_CASE ("VoiceEngine limita la salida despues del volumen", "[engine][safety]")
{
    const float ceiling = juce::Decibels::decibelsToGain (SafetyLimiter::kCeilingDb);
    for (const float mode : { 0.0f, 1.0f })
    {
        VoiceEngine engine;
        engine.prepare (kSampleRate, 512);
        EngineParameters params;
        params.outputGain = juce::Decibels::decibelsToGain (12.0f);
        params.identityMix = mode;

        auto buffer = makeSine (48128, 220.0f, 0.9f);
        for (size_t pos = 0; pos < buffer.size(); pos += 512)
            engine.process (buffer.data() + pos, 512, params);

        for (const float s : buffer)
            REQUIRE (std::abs (s) <= ceiling + 1.0e-6f);
    }
}

// §4.1: nada de lo que corre en el hilo de audio puede lanzar.
TEST_CASE ("El camino de tiempo real es noexcept", "[engine][rt-safety]")
{
    VoiceEngine engine;
    float* samples = nullptr;
    STATIC_REQUIRE (noexcept (engine.process (samples, 0, EngineParameters {})));
    STATIC_REQUIRE (noexcept (engine.reset()));
    STATIC_REQUIRE (noexcept (engine.getIdentityStream().process (samples, 0)));
}

// Un NaN del host no llega al estado del motor: sin la limpieza de la
// entrada, la STFT lo arrastraría N muestras y el limitador silenciaría.
TEST_CASE ("VoiceEngine deja en cero la entrada no finita", "[engine][safety]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    auto buffer = makeSine (8192, 220.0f);
    buffer[3000] = std::numeric_limits<float>::quiet_NaN();
    buffer[3001] = std::numeric_limits<float>::infinity();
    for (size_t pos = 0; pos < buffer.size(); pos += 512)
        engine.process (buffer.data() + pos, 512, EngineParameters {});

    for (const float s : buffer)
        REQUIRE (std::isfinite (s));
    REQUIRE_FALSE (engine.hasFailed());
    REQUIRE_FALSE (engine.hasInputClipped());
}

TEST_CASE ("VoiceEngine avisa de entrada saturada", "[engine][m2]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    auto quiet = makeSine (512, 220.0f, 0.5f);
    engine.process (quiet.data(), 512, EngineParameters {});
    REQUIRE_FALSE (engine.hasInputClipped());

    auto loud = makeSine (512, 220.0f, 1.0f);
    engine.process (loud.data(), 512, EngineParameters {});
    REQUIRE (engine.hasInputClipped());

    engine.clearInputClip();
    REQUIRE_FALSE (engine.hasInputClipped());
}

// Si el pánico fue por un acople, al soltarlo no puede volver a sonar lo que
// quedó dentro de la STFT y del camino seco.
TEST_CASE ("VoiceEngine olvida el audio de antes del panico", "[engine][m2]")
{
    // En los dos modos: el Modo Identidad guarda bastante más audio dentro.
    for (const float mode : { 0.0f, 1.0f })
    {
        INFO ("identityMix " << mode);
        VoiceEngine engine;
        engine.prepare (kSampleRate, 512);
        EngineParameters params;
        params.identityMix = mode;

        auto loud = makeSine (4096, 440.0f, 0.9f);
        for (size_t pos = 0; pos < loud.size(); pos += 512)
            engine.process (loud.data() + pos, 512, params);

        EngineParameters panic = params;
        panic.panic = true;
        std::vector<float> block (512, 0.9f);
        engine.process (block.data(), 512, panic);

        std::vector<float> silence (16384, 0.0f);
        for (size_t pos = 0; pos < silence.size(); pos += 512)
            engine.process (silence.data() + pos, 512, params);

        for (const float s : silence)
            REQUIRE (s == 0.0f);
    }
}

// Modo Identidad sin proceso de inferencia (FR-32, FR-36): suena la voz seca
// con la latencia del modo, nunca silencio.
TEST_CASE ("VoiceEngine en Modo Identidad sin inferencia deja pasar el seco", "[engine][n2]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    std::vector<float> input (48000, 0.0f);
    constexpr size_t kImpulseAt = 6000;
    input[kImpulseAt] = 0.5f;

    EngineParameters params;
    params.identityMix = 1.0f;
    const auto output = runEngine (engine, input, 512, params);

    const auto expectedAt = kImpulseAt + static_cast<size_t> (engine.getIdentityLatencySamples());
    REQUIRE (std::abs (output[expectedAt] - 0.5f) < 1.0e-4f);
}

TEST_CASE ("VoiceEngine cambia de modo con fundido y sin escalones de nivel", "[engine][n3]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    // Una rampa lenta: los dos caminos llevan latencias distintas, así que un
    // cambio sin fundido saltaría (latencia de Identidad − la de Cuerpo) ·
    // pendiente ≈ 0.03 de golpe. Con 50 ms de fundido el paso es ~1e−5.
    constexpr float kSlope = 5.0e-6f;
    std::vector<float> output (96256); // 188 bloques de 512
    for (size_t t = 0; t < output.size(); ++t)
        output[t] = kSlope * static_cast<float> (t);
    EngineParameters params;
    for (size_t pos = 0; pos < output.size(); pos += 512)
    {
        params.identityMix = pos < 48000 ? 0.0f : 1.0f;
        engine.process (output.data() + pos, 512, params);
    }

    float biggestStep = 0.0f;
    for (size_t t = 24000; t < output.size(); ++t)
        biggestStep = std::max (biggestStep, std::abs (output[t] - output[t - 1]));
    REQUIRE (biggestStep < 1.0e-3f);

    // Y al final suena el Modo Identidad: la rampa con su latencia.
    const auto latency = static_cast<size_t> (engine.getIdentityLatencySamples());
    REQUIRE (std::abs (output.back() - kSlope * static_cast<float> (output.size() - 1 - latency))
             < 1.0e-4f);
}

// FR-24 a FR-26: el análisis de cada trama llega a la UI por la FIFO, con el
// F0 y la envolvente de la voz. Si la UI no recoge, el audio descarta y sigue.
TEST_CASE ("VoiceEngine publica espectro, envolvente y F0 para la UI", "[engine][m3]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);
    const auto voice = mv::test::formantVoice (96 * 512, 150.0f, 900.0f);
    std::vector<float> output (voice);
    for (size_t pos = 0; pos < output.size(); pos += 512)
        engine.process (output.data() + pos, 512, EngineParameters {});

    SpectrumFifo::Frame frame;
    REQUIRE (engine.getSpectrum().pullLatest (frame));
    REQUIRE (frame.numBins == engine.getLatencySamples() / 2 + 1);
    CHECK (std::abs (frame.f0 - 150.0f) < 1.5f);
    CHECK (frame.shiftedEnvelope == frame.envelope);

    const auto order = static_cast<int> (std::log2 (engine.getLatencySamples()));
    CHECK (std::abs (mv::test::peakHz (frame.envelope, order, 200.0f, 6000.0f) - 900.0f) < 50.0f);

    // Vaciada la cola, no hay trama nueva hasta el siguiente análisis.
    REQUIRE_FALSE (engine.getSpectrum().pullLatest (frame));
}
