#include <catch2/catch_test_macros.hpp>

#include "dsp/StftEngine.h"
#include "RtSafety.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace mv;

namespace
{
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

std::vector<float> runInBlocks (StftEngine& stft, std::vector<float> buffer, int blockSize)
{
    for (size_t pos = 0; pos < buffer.size(); pos += static_cast<size_t> (blockSize))
    {
        const int n = static_cast<int> (
            std::min<size_t> (static_cast<size_t> (blockSize), buffer.size() - pos));
        stft.process (buffer.data() + pos, n);
    }
    return buffer;
}
} // namespace

// ═════════════════════════════════════════════════════════════════════
// TEST 1 — Reconstrucción perfecta.
//
// El test más importante del proyecto. Ruido rosa entra, atraviesa STFT e
// ISTFT sin ningún procesado, y tiene que salir igual. Si esto falla, nada
// más importa: cualquier artefacto que oigas después será imposible de
// atribuir al algoritmo o a la infraestructura.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("StftEngine reconstruye la senal con error < -60 dBFS", "[stft][m2]")
{
    // N = 1024 por defecto y N = 2048, el modo de calidad de ADR-003.
    for (const int order : { StftEngine::kDefaultFftOrder, StftEngine::kDefaultFftOrder + 1 })
    {
        StftEngine stft (order);
        stft.prepare();

        const auto input = makePinkNoise (48000);
        const auto output = runInBlocks (stft, input, 512);

        // La salida llega retrasada exactamente getLatencySamples().
        const float errorDb = rmsErrorDb (input, output, stft.getLatencySamples());

        INFO ("N = " << stft.getFftSize() << " · error de reconstruccion: " << errorDb << " dBFS");
        REQUIRE (errorDb < -60.0f);
    }
}

TEST_CASE ("StftEngine retrasa un impulso exactamente N muestras", "[stft][m2]")
{
    StftEngine stft;
    stft.prepare();

    std::vector<float> buffer (4096, 0.0f);
    constexpr size_t kImpulseAt = 1500;
    buffer[kImpulseAt] = 1.0f;

    const auto output = runInBlocks (stft, buffer, 256);
    const auto peak = std::max_element (output.begin(), output.end(), [] (float a, float b)
                                        { return std::abs (a) < std::abs (b); });

    REQUIRE (static_cast<size_t> (peak - output.begin())
             == kImpulseAt + static_cast<size_t> (stft.getLatencySamples()));
    REQUIRE (std::abs (*peak - 1.0f) < 1.0e-4f);
}

// ═════════════════════════════════════════════════════════════════════
// TEST 6 — Robustez de bloque.
//
// Los hosts VST no entregan bloques regulares: dan 64, luego 512, luego
// 127 porque hay automatización a mitad. El motor tiene que ser inmune.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("StftEngine da el mismo resultado con cualquier tamano de bloque", "[stft][m2]")
{
    const auto input = makePinkNoise (24000, 99u);

    auto runWithBlockSize = [&input] (int blockSize)
    {
        StftEngine stft;
        stft.prepare();
        return runInBlocks (stft, input, blockSize);
    };

    const auto reference = runWithBlockSize (1024);

    for (const int blockSize : { 1, 64, 127, 512, 4096 })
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

// Propiedad (TG6): una secuencia aleatoria de tamaños, como la de un host
// con automatización, tampoco cambia el resultado.
TEST_CASE ("StftEngine es inmune a una secuencia aleatoria de bloques", "[stft][m2][property]")
{
    const auto input = makePinkNoise (24000, 7u);

    StftEngine regular;
    regular.prepare();
    const auto reference = runInBlocks (regular, input, 512);

    std::mt19937 rng { 2026u };
    std::uniform_int_distribution<int> sizes { 1, 1500 };

    StftEngine irregular;
    irregular.prepare();
    auto buffer = input;
    for (size_t pos = 0; pos < buffer.size();)
    {
        const auto n = std::min (static_cast<size_t> (sizes (rng)), buffer.size() - pos);
        irregular.process (buffer.data() + pos, static_cast<int> (n));
        pos += n;
    }

    for (size_t i = 0; i < reference.size(); ++i)
        REQUIRE (std::abs (buffer[i] - reference[i]) < 1.0e-5f);
}

TEST_CASE ("StftEngine vuelve a cero tras reset", "[stft][m2]")
{
    StftEngine stft;
    stft.prepare();

    auto noise = makePinkNoise (4096);
    stft.process (noise.data(), static_cast<int> (noise.size()));
    stft.reset();

    std::vector<float> silence (2048, 0.0f);
    stft.process (silence.data(), static_cast<int> (silence.size()));

    for (const float s : silence)
        REQUIRE (s == 0.0f);
}

// ═════════════════════════════════════════════════════════════════════
// TEST 5 — Seguridad de tiempo real.
//
// process() no puede asignar memoria. Nunca. Con bloques que cruzan varias
// tramas, para que el camino del FFT también quede auditado.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("StftEngine no asigna memoria durante process", "[stft][rt-safety][m1]")
{
    StftEngine stft;
    stft.prepare(); // aquí SÍ se puede asignar

    std::vector<float> buffer (2048, 0.1f);

    {
        mv::test::ScopedAllocationTrap trap;
        stft.process (buffer.data(), static_cast<int> (buffer.size()));
        REQUIRE (trap.count() == 0);
    }
}
