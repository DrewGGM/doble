#include <catch2/catch_test_macros.hpp>

#include "dsp/SafetyLimiter.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace mv;

namespace
{
constexpr double kSampleRate = 48000.0;

/** -1 dBFS en lineal. El limitador nunca puede dejar pasar más que esto. */
const float kCeilingLinear = std::pow (10.0f, SafetyLimiter::kCeilingDb / 20.0f);

float maxAbs (const std::vector<float>& v)
{
    float m = 0.0f;
    for (const float s : v)
        m = std::max (m, std::abs (s));
    return m;
}

bool allFinite (const std::vector<float>& v)
{
    for (const float s : v)
        if (! std::isfinite (s))
            return false;
    return true;
}

/** Salta la rampa de entrada de 50 ms para poder medir el limitador solo. */
void skipFadeIn (SafetyLimiter& limiter)
{
    std::vector<float> warmUp (static_cast<size_t> (kSampleRate * 0.2), 0.0f);
    limiter.process (warmUp.data(), static_cast<int> (warmUp.size()));
}
} // namespace

// ═════════════════════════════════════════════════════════════════════
// Criticidad ALTA — objetivo de cobertura 95 %.
//
// Este componente existe por una razón: un bug de DSP mete ruido a fondo
// de escala en tus audífonos, y eso puede dañar el oído.
// ═════════════════════════════════════════════════════════════════════

TEST_CASE ("SafetyLimiter silencia un bloque que contiene NaN", "[safety][m2]")
{
    SafetyLimiter limiter;
    limiter.prepare (kSampleRate);
    skipFadeIn (limiter);

    std::vector<float> block (256, 0.2f);
    block[137] = std::numeric_limits<float>::quiet_NaN();

    limiter.process (block.data(), static_cast<int> (block.size()));

    // El bloque COMPLETO se silencia, no sólo la muestra mala: un NaN suelto
    // suele significar que el estado del motor ya está corrupto.
    REQUIRE (allFinite (block));
    REQUIRE (maxAbs (block) == 0.0f);
    REQUIRE (limiter.hasFailed());
}

TEST_CASE ("SafetyLimiter silencia un bloque que contiene Inf", "[safety][m2]")
{
    SafetyLimiter limiter;
    limiter.prepare (kSampleRate);
    skipFadeIn (limiter);

    std::vector<float> block (256, 0.2f);
    block[0] = std::numeric_limits<float>::infinity();

    limiter.process (block.data(), static_cast<int> (block.size()));

    REQUIRE (allFinite (block));
    REQUIRE (maxAbs (block) == 0.0f);
    REQUIRE (limiter.hasFailed());
}

TEST_CASE ("SafetyLimiter nunca deja pasar mas de -1 dBFS", "[safety][m2]")
{
    SafetyLimiter limiter;
    limiter.prepare (kSampleRate);
    skipFadeIn (limiter);

    // Señal brutal: cuatro veces fondo de escala, sostenida.
    std::vector<float> block (4096);
    for (size_t i = 0; i < block.size(); ++i)
        block[i] = (i % 2 == 0) ? 4.0f : -4.0f;

    limiter.process (block.data(), static_cast<int> (block.size()));

    INFO ("pico de salida: " << maxAbs (block) << " · techo: " << kCeilingLinear);
    REQUIRE (maxAbs (block) <= kCeilingLinear + 1.0e-4f);
    REQUIRE (allFinite (block));
}

TEST_CASE ("SafetyLimiter deja intacta una senal por debajo del techo", "[safety][m2]")
{
    SafetyLimiter limiter;
    limiter.prepare (kSampleRate);
    skipFadeIn (limiter);

    std::vector<float> block (512);
    for (size_t i = 0; i < block.size(); ++i)
        block[i] = 0.1f * std::sin (static_cast<float> (i) * 0.05f);

    const auto original = block;
    limiter.process (block.data(), static_cast<int> (block.size()));

    // Un limitador que colorea lo que no debe limitar es un limitador roto.
    for (size_t i = 0; i < block.size(); ++i)
        REQUIRE (std::abs (block[i] - original[i]) < 1.0e-5f);

    REQUIRE_FALSE (limiter.hasFailed());
}

TEST_CASE ("SafetyLimiter aplica rampa de entrada tras reset", "[safety][m2]")
{
    SafetyLimiter limiter;
    limiter.prepare (kSampleRate);
    skipFadeIn (limiter);
    limiter.reset();

    // Tras el reset, sin calentar: queremos ver la rampa (FR-23).
    std::vector<float> block (64, 0.5f);
    limiter.process (block.data(), static_cast<int> (block.size()));

    // La primera muestra tras un reset tiene que salir prácticamente muda,
    // y el bloque debe crecer de forma monótona. Es lo que evita el "pop"
    // al arrancar el audio o al cambiar de dispositivo.
    REQUIRE (std::abs (block[0]) < 0.01f);
    REQUIRE (std::abs (block.back()) > std::abs (block.front()));
}

TEST_CASE ("SafetyLimiter recupera la ganancia tras un pico", "[safety][m2]")
{
    SafetyLimiter limiter;
    limiter.prepare (kSampleRate);
    skipFadeIn (limiter);

    std::vector<float> burst (256, 3.0f);
    limiter.process (burst.data(), static_cast<int> (burst.size()));

    // Medio segundo después (diez constantes de release) la señal baja ya
    // no debe notar el pico.
    std::vector<float> quiet (static_cast<size_t> (kSampleRate * 0.5), 0.1f);
    limiter.process (quiet.data(), static_cast<int> (quiet.size()));

    REQUIRE (std::abs (quiet.back() - 0.1f) < 1.0e-4f);
    REQUIRE (quiet.front() < 0.1f);
}

TEST_CASE ("SafetyLimiter mantiene la bandera de fallo hasta que se borra", "[safety][m2]")
{
    SafetyLimiter limiter;
    limiter.prepare (kSampleRate);

    for (int round = 0; round < 2; ++round)
    {
        std::vector<float> block (64, std::numeric_limits<float>::quiet_NaN());
        limiter.process (block.data(), static_cast<int> (block.size()));
    }
    REQUIRE (limiter.getFailureCount() == 2);

    // Un reset (cambio de dispositivo) no borra la evidencia del fallo.
    limiter.reset();
    REQUIRE (limiter.hasFailed());

    limiter.clearFailure();
    REQUIRE_FALSE (limiter.hasFailed());
}

TEST_CASE ("SafetyLimiter vuelve con rampa despues de un bloque no finito", "[safety][m2]")
{
    SafetyLimiter limiter;
    limiter.prepare (kSampleRate);
    skipFadeIn (limiter);

    std::vector<float> bad (64, std::numeric_limits<float>::infinity());
    limiter.process (bad.data(), static_cast<int> (bad.size()));

    std::vector<float> next (64, 0.5f);
    limiter.process (next.data(), static_cast<int> (next.size()));

    REQUIRE (std::abs (next.front()) < 0.01f);
    REQUIRE (next.back() > next.front());
}

TEST_CASE ("SafetyLimiter dura 50 ms de rampa a cualquier tasa", "[safety][m2]")
{
    for (const double rate : { 44100.0, 48000.0 })
    {
        SafetyLimiter limiter;
        limiter.prepare (rate);

        const auto fadeSamples = static_cast<size_t> (rate * SafetyLimiter::kFadeInMs / 1000.0);
        std::vector<float> block (fadeSamples + 16, 0.5f);
        limiter.process (block.data(), static_cast<int> (block.size()));

        INFO ("tasa " << rate);
        REQUIRE (block[fadeSamples / 2] < 0.3f);
        REQUIRE (std::abs (block.back() - 0.5f) < 1.0e-5f);
    }
}
