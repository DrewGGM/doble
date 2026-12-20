#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "dsp/StftEngine.h"
#include "RtSafety.h"

#include <algorithm>
#include <cmath>
#include <random>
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

/** Ruido rosa sencillo (Voss-McCartney simplificado). Se usa en vez de
    ruido blanco porque tiene energía en todo el espectro con una pendiente
    parecida a la de la voz: si la reconstrucción falla en graves o en
    agudos, se nota más. */
std::vector<float> makePinkNoise (int numSamples, unsigned seed = 1234u)
{
    std::mt19937 rng { seed };
    std::uniform_real_distribution<float> dist { -1.0f, 1.0f };

    std::vector<float> out (static_cast<size_t> (numSamples));
    float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;

    for (auto& s : out)
    {
        const float white = dist (rng);
        b0 = 0.99765f * b0 + white * 0.0990460f;
        b1 = 0.96300f * b1 + white * 0.2965164f;
        b2 = 0.57000f * b2 + white * 1.0526913f;
        s = (b0 + b1 + b2 + white * 0.1848f) * 0.25f;
    }
    return out;
}

float rmsErrorDb (const std::vector<float>& a, const std::vector<float>& b, int offset)
{
    double sum = 0.0;
    int n = 0;

    for (size_t i = 0; i + static_cast<size_t> (offset) < a.size(); ++i)
    {
        const double d = static_cast<double> (b[i + static_cast<size_t> (offset)]) - a[i];
        sum += d * d;
        ++n;
    }

    if (n == 0)
        return 0.0f;

    const double rms = std::sqrt (sum / n);
    return rms > 0.0 ? static_cast<float> (20.0 * std::log10 (rms)) : -200.0f;
}
} // namespace

// ═════════════════════════════════════════════════════════════════════
// TEST 1 — Reconstrucción perfecta.
//
// El test más importante del proyecto. Ruido rosa entra, atraviesa STFT e
// ISTFT sin ningún procesado, y tiene que salir igual. Si esto falla, nada
// más importa: cualquier artefacto que oigas después será imposible de
// atribuir al algoritmo o a la infraestructura.
//
// ESTADO: ROJO. StftEngine::process es un stub. Empieza M2 por aquí.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("StftEngine reconstruye la senal con error < -60 dBFS", "[stft][m2][!mayfail]")
{
    StftEngine stft;
    stft.prepare (kSampleRate, 512);

    const auto input = makePinkNoise (48000);
    auto buffer = input;

    for (size_t pos = 0; pos < buffer.size(); pos += 512)
    {
        const int n = static_cast<int> (std::min<size_t> (512, buffer.size() - pos));
        stft.process (buffer.data() + pos, n);
    }

    // La salida llega retrasada exactamente getLatencySamples().
    const float errorDb = rmsErrorDb (input, buffer, stft.getLatencySamples());

    INFO ("error de reconstruccion: " << errorDb << " dBFS");
    REQUIRE (errorDb < -60.0f);
}

// ═════════════════════════════════════════════════════════════════════
// TEST 6 — Robustez de bloque.
//
// Los hosts VST no entregan bloques regulares: dan 64, luego 512, luego
// 127 porque hay automatización a mitad. El motor tiene que ser inmune.
//
// ESTADO: ROJO.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("StftEngine da el mismo resultado con cualquier tamano de bloque",
           "[stft][m2][!mayfail]")
{
    const auto input = makePinkNoise (24000, 99u);

    auto runWithBlockSize = [&input] (int blockSize)
    {
        StftEngine stft;
        stft.prepare (kSampleRate, 1024);

        auto buffer = input;
        for (size_t pos = 0; pos < buffer.size(); pos += static_cast<size_t> (blockSize))
        {
            const int n = static_cast<int> (
                std::min<size_t> (static_cast<size_t> (blockSize), buffer.size() - pos));
            stft.process (buffer.data() + pos, n);
        }
        return buffer;
    };

    const auto reference = runWithBlockSize (1024);

    for (const int blockSize : { 64, 127, 512 })
    {
        const auto candidate = runWithBlockSize (blockSize);
        REQUIRE (candidate.size() == reference.size());

        float maxDiff = 0.0f;
        for (size_t i = 0; i < reference.size(); ++i)
            maxDiff = std::max (maxDiff, std::abs (candidate[i] - reference[i]));

        INFO ("bloque de " << blockSize << " · diferencia maxima " << maxDiff);
        REQUIRE (maxDiff < 1.0e-5f);
    }
}

// ═════════════════════════════════════════════════════════════════════
// TEST 5 — Seguridad de tiempo real.
//
// process() no puede asignar memoria. Nunca. Este test lo hace imposible
// de olvidar.
//
// ESTADO: pasa ya (el stub no asigna), pero tiene que SEGUIR pasando
// cuando implementes M2. Ése es su valor.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("StftEngine no asigna memoria durante process", "[stft][rt-safety][m1]")
{
    StftEngine stft;
    stft.prepare (kSampleRate, 512); // aquí SÍ se puede asignar

    std::vector<float> buffer (512, 0.1f);

    {
        mv::test::ScopedAllocationTrap trap;
        stft.process (buffer.data(), 512);
        REQUIRE (trap.count() == 0);
    }
}
