#include <catch2/catch_test_macros.hpp>

#include "engine/VoiceEngine.h"
#include "RtSafety.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace mv;

// ---------------------------------------------------------------------
// Sobre el tag [!mayfail]:
//   Marca los tests que estan en ROJO POR DISENO — la implementacion aun
//   no existe (TDD: el test se escribe primero). Catch2 los EJECUTA y
//   REPORTA el fallo, pero no tumba la suite, para que la CI no este roja
//   desde el primer commit.
//   AL IMPLEMENTAR: quita el tag. A partir de ahi el test protege de
//   regresiones de verdad.
// ---------------------------------------------------------------------


namespace
{
constexpr double kSampleRate = 48000.0;

std::vector<float> makeSine (int numSamples, float freqHz, float amp = 0.3f)
{
    std::vector<float> out (static_cast<size_t> (numSamples));
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = amp * std::sin (2.0f * 3.14159265f * freqHz
                                 * static_cast<float> (i) / static_cast<float> (kSampleRate));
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
// ESTADO: ROJO hasta que M2 implemente el camino completo.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("VoiceEngine con parametros en identidad devuelve la entrada", "[engine][m2][!mayfail]")
{
    VoiceEngine engine;
    engine.prepare (kSampleRate, 512);

    const auto input = makeSine (24000, 220.0f);
    auto buffer = input;

    EngineParameters params;   // por defecto = identidad
    REQUIRE (params.isIdentity());

    for (size_t pos = 0; pos < buffer.size(); pos += 512)
    {
        const int n = static_cast<int> (std::min<size_t> (512, buffer.size() - pos));
        engine.process (buffer.data() + pos, n, params);
    }

    const int latency = engine.getLatencySamples();
    float maxDiff = 0.0f;

    for (size_t i = 0; i + static_cast<size_t> (latency) < input.size(); ++i)
        maxDiff = std::max (maxDiff,
                            std::abs (buffer[i + static_cast<size_t> (latency)] - input[i]));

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

    EngineParameters params;
    params.pitchRatio   = 0.5f;    // parámetros no triviales a propósito:
    params.formantRatio = 1.5f;    // el camino rápido de identidad no debe
    params.breath       = 0.4f;    // ser el único que se audita.
    params.jitter       = 0.2f;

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
    params.pitchRatio   = 0.5f;
    params.formantRatio = 2.0f;   // extremos: aquí es donde se divide por cero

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
