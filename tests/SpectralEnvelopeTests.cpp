#include <catch2/catch_test_macros.hpp>

#include "dsp/SpectralEnvelope.h"
#include "RtSafety.h"
#include "Signals.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace mv;
using namespace mv::test;

namespace
{
constexpr int kOrder = 10; // N = 1024
constexpr size_t kFrameStart = 9600;

std::vector<float> envelopeOf (const std::vector<float>& magnitudes, int order = kOrder)
{
    SpectralEnvelope envelope (order);
    envelope.prepare();
    std::vector<float> out (magnitudes.size());
    envelope.estimate (magnitudes.data(), out.data());
    return out;
}

float rippleDb (const std::vector<float>& bins, size_t first, size_t last)
{
    const auto [lo, hi] = std::minmax_element (bins.begin() + static_cast<std::ptrdiff_t> (first),
                                               bins.begin() + static_cast<std::ptrdiff_t> (last));
    return 20.0f * std::log10 (*hi / *lo);
}
} // namespace

// La envolvente encuentra el formante, no los armónicos: con un tren de
// impulsos por un resonador de 800 Hz, su pico está en 800 Hz, a menos de un
// bin, para voces graves y agudas.
TEST_CASE ("SpectralEnvelope pone su pico en el formante", "[envelope][m3]")
{
    for (const float f0 : { 100.0f, 150.0f, 250.0f })
        for (const float formant : { 500.0f, 800.0f, 1600.0f, 2500.0f })
        {
            INFO ("F0 " << f0 << " Hz, formante " << formant << " Hz");
            const auto voice = formantVoice (16384, f0, formant);
            const auto envelope = envelopeOf (magnitudesAt (voice, kFrameStart, kOrder));
            const float binHz = static_cast<float> (kTestSampleRate) / (1 << kOrder);
            CHECK (std::abs (peakHz (envelope, kOrder, 200.0f, 6000.0f) - formant) <= binHz);
        }
}

// Lo contrario: un peine de armónicos con envolvente plana (un tren de
// impulsos sin resonador) da una envolvente plana. El rizado de los
// armónicos se queda en el residuo.
TEST_CASE ("SpectralEnvelope no ve el peine de armonicos", "[envelope][m3]")
{
    // 240 Hz: con N = 1024 los armónicos quedan a 5 bins y se resuelven.
    std::vector<float> pulses (16384, 0.0f);
    for (size_t i = 0; i < pulses.size(); i += 200)
        pulses[i] = 0.5f;

    const auto magnitudes = magnitudesAt (pulses, kFrameStart, kOrder);
    const auto envelope = envelopeOf (magnitudes);

    // Entre 300 Hz y 15 kHz: lejos de DC, donde la ventana deja su huella.
    REQUIRE (rippleDb (magnitudes, 7, 320) > 20.0f);
    CHECK (rippleDb (envelope, 7, 320) < 6.0f);
}

// TG6: el log separa la ganancia. Una voz el doble de fuerte tiene la
// envolvente el doble de alta y la misma forma.
TEST_CASE ("SpectralEnvelope escala con la ganancia de la entrada", "[envelope][m3][property]")
{
    auto magnitudes = magnitudesAt (formantVoice (16384, 150.0f, 900.0f), kFrameStart, kOrder);
    const auto reference = envelopeOf (magnitudes);
    for (auto& m : magnitudes)
        m *= 4.0f;
    const auto louder = envelopeOf (magnitudes);

    for (size_t k = 0; k < reference.size(); ++k)
        REQUIRE (std::abs (louder[k] / reference[k] - 4.0f) < 4.0e-3f);
}

TEST_CASE ("SpectralEnvelope en silencio da el suelo y nunca NaN", "[envelope][m3]")
{
    const std::vector<float> silence ((1 << kOrder) / 2 + 1, 0.0f);
    for (const int cepstralOrder : { 1, 40, 100000 })
    {
        SpectralEnvelope envelope (kOrder);
        envelope.prepare();
        std::vector<float> out (silence.size());
        envelope.estimate (silence.data(), out.data(), cepstralOrder);
        for (const float e : out)
        {
            REQUIRE (std::isfinite (e));
            REQUIRE (std::abs (e / SpectralEnvelope::kMagnitudeFloor - 1.0f) < 1.0e-3f);
        }
    }
}

TEST_CASE ("SpectralEnvelope::warp mueve el pico por la razon y es la identidad en 1",
           "[envelope][m3]")
{
    const auto envelope =
        envelopeOf (magnitudesAt (formantVoice (16384, 120.0f, 800.0f), kFrameStart, kOrder));
    std::vector<float> warped (envelope.size());

    SpectralEnvelope::warp (envelope.data(), warped.data(), static_cast<int> (envelope.size()),
                            1.0f);
    REQUIRE (warped == envelope);

    const float binHz = static_cast<float> (kTestSampleRate) / (1 << kOrder);
    const float before = peakHz (envelope, kOrder, 200.0f, 6000.0f);
    for (const float ratio : { 0.5f, 0.8f, 1.5f, 2.0f })
    {
        INFO ("razon " << ratio);
        SpectralEnvelope::warp (envelope.data(), warped.data(), static_cast<int> (envelope.size()),
                                ratio);
        CHECK (std::abs (peakHz (warped, kOrder, 100.0f, 12000.0f) - before * ratio) <= binHz);
    }
}

// Caso borde del PRD: con la razón en el extremo, lo que caería fuera del
// rango se extrapola con el último valor; nunca se lee fuera del array (el
// job de AddressSanitizer lo vigila).
TEST_CASE ("SpectralEnvelope::warp extrapola con el ultimo valor en los extremos", "[envelope][m3]")
{
    std::vector<float> envelope (513);
    for (size_t k = 0; k < envelope.size(); ++k)
        envelope[k] = 1.0f + static_cast<float> (k);
    std::vector<float> warped (envelope.size());

    SpectralEnvelope::warp (envelope.data(), warped.data(), 513, 0.5f);
    for (size_t k = 256; k < warped.size(); ++k)
        REQUIRE (warped[k] == envelope.back());
    REQUIRE (warped[100] == envelope[200]);

    SpectralEnvelope::warp (envelope.data(), warped.data(), 513, 2.0f);
    REQUIRE (warped[200] == envelope[100]);
    REQUIRE (warped[201] == 0.5f * (envelope[100] + envelope[101]));
    REQUIRE (warped.back() == envelope[256]);
}

// FR-26: los marcadores F1, F2 y F3 son los primeros máximos de la envolvente.
TEST_CASE ("SpectralEnvelope::findPeaks encuentra las formantes en orden", "[envelope][m3]")
{
    const auto voice = formantVoice (16384, 120.0f, { 700.0f, 1800.0f, 2900.0f });

    const auto envelope = envelopeOf (magnitudesAt (voice, kFrameStart, kOrder));
    std::array<int, 3> peaks {};
    const float binHz = static_cast<float> (kTestSampleRate) / (1 << kOrder);
    const int firstBin = static_cast<int> (200.0f / binHz);
    REQUIRE (SpectralEnvelope::findPeaks (envelope.data(), static_cast<int> (envelope.size()),
                                          firstBin, peaks.data(), 3)
             == 3);
    // Aproximadas: la envolvente alisa sobre unos 800 Hz, y dos formantes
    // vecinas se empujan un poco la una a la otra.
    constexpr float kToleranceHz = 100.0f;
    CHECK (std::abs (static_cast<float> (peaks[0]) * binHz - 700.0f) <= kToleranceHz);
    CHECK (std::abs (static_cast<float> (peaks[1]) * binHz - 1800.0f) <= kToleranceHz);
    CHECK (std::abs (static_cast<float> (peaks[2]) * binHz - 2900.0f) <= kToleranceHz);

    // Una envolvente plana no tiene formantes.
    const std::vector<float> flat (envelope.size(), 1.0f);
    REQUIRE (SpectralEnvelope::findPeaks (flat.data(), static_cast<int> (flat.size()), firstBin,
                                          peaks.data(), 3)
             == 0);
}

TEST_CASE ("SpectralEnvelope no asigna memoria al estimar ni al reescalar", "[envelope][rt-safety]")
{
    const auto magnitudes =
        magnitudesAt (formantVoice (16384, 120.0f, 800.0f), kFrameStart, kOrder);
    SpectralEnvelope envelope (kOrder);
    envelope.prepare();
    std::vector<float> out (magnitudes.size()), warped (magnitudes.size());

    mv::test::ScopedAllocationTrap trap;
    envelope.estimate (magnitudes.data(), out.data());
    SpectralEnvelope::warp (out.data(), warped.data(), static_cast<int> (out.size()), 1.3f);
    REQUIRE (trap.count() == 0);
}
