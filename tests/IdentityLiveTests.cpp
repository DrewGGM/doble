#include <catch2/catch_test_macros.hpp>

#include "neural/IdentityStream.h"
#include "neural/InferenceBridge.h"

#include <juce_core/juce_core.h>

#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>
#include <vector>

using namespace mv;

// ═════════════════════════════════════════════════════════════════════
// Sesión en vivo contra el doble-infer real y la GPU real (N1, N4).
//
// Oculto ([.]): necesita doble-infer instalado, los modelos exportados en
// %APPDATA%/Doble y una GPU. No corre en la CI. Se lanza a mano:
//
//     mv_tests "[live]"
//
// Simula el hilo de audio a tiempo real (bloques de 256 a 48 kHz) durante
// DOBLE_LIVE_SECONDS segundos (60 por defecto) y mide lo que el oído no
// puede medir: bloques perdidos por plazo, tiempo de inferencia, proveedor
// real y VRAM. Que la voz suene bien sigue siendo cosa del oído.
// ═════════════════════════════════════════════════════════════════════
namespace
{
constexpr double kRate = 48000.0;
constexpr int kBlock = 256;

/** Algo con forma de voz: pulso glotal a 120 Hz con vibrato y una
    envolvente silábica de 4 Hz, para que ContentVec y RMVPE trabajen. */
float voiceLike (int64_t n)
{
    const double t = static_cast<double> (n) / kRate;
    const double f0 =
        120.0 * (1.0 + 0.03 * std::sin (2.0 * juce::MathConstants<double>::pi * 5.0 * t));
    const double phase = std::fmod (t * f0, 1.0);
    const double pulse = std::exp (-phase * 12.0) - 0.08;
    const double syllable = 0.5 + 0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 4.0 * t);
    return static_cast<float> (0.3 * pulse * syllable);
}

juce::File firstVoice()
{
    const auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                         .getChildFile ("Doble")
                         .getChildFile ("voces");
    const auto voices = dir.findChildFiles (juce::File::findFiles, false, "*.onnx");
    return voices.isEmpty() ? juce::File() : voices.getFirst();
}
} // namespace

TEST_CASE ("Sesion en vivo con doble-infer y la GPU", "[.][live]")
{
    const auto voice = firstVoice();
    REQUIRE (voice.existsAsFile());

    const int seconds =
        juce::SystemStats::getEnvironmentVariable ("DOBLE_LIVE_SECONDS", "60").getIntValue();
    const int chunkMs =
        juce::SystemStats::getEnvironmentVariable ("DOBLE_LIVE_CHUNK_MS", "80").getIntValue();
    const int deadlineMs =
        juce::SystemStats::getEnvironmentVariable ("DOBLE_LIVE_DEADLINE_MS", "40").getIntValue();
    const int contextMs =
        juce::SystemStats::getEnvironmentVariable ("DOBLE_LIVE_CONTEXT_MS", "1000").getIntValue();

    IdentityStream stream;
    stream.prepare (ChunkLayout::fromMilliseconds (kRate, chunkMs, 20, contextMs, deadlineMs));
    InferenceBridge bridge (stream);
    bridge.setVoice (voice);
    REQUIRE (bridge.start (kRate, kBlock));

    // Esperar a que doble-infer cargue la voz antes de empezar a contar.
    const auto loadDeadline = std::chrono::steady_clock::now() + std::chrono::seconds (60);
    while (! bridge.getSnapshot().voiceLoaded && std::chrono::steady_clock::now() < loadDeadline)
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
    REQUIRE (bridge.getSnapshot().voiceLoaded);

    std::vector<float> block (kBlock);
    int64_t n = 0;
    const auto blockPeriod = std::chrono::duration<double> (kBlock / kRate);
    const auto start = std::chrono::steady_clock::now();
    const int64_t playedBefore = stream.getChunksPlayed();
    const int64_t lostBefore = stream.getChunksLost();
    const int totalBlocks = static_cast<int> (seconds * kRate / kBlock);

    for (int b = 0; b < totalBlocks; ++b)
    {
        for (auto& s : block)
            s = voiceLike (n++);
        stream.process (block.data(), kBlock);
        std::this_thread::sleep_until (start + (b + 1) * blockPeriod);
    }

    const auto snapshot = bridge.getSnapshot();
    const auto played = stream.getChunksPlayed() - playedBefore;
    const auto lost = stream.getChunksLost() - lostBefore;
    bridge.stop();

    const double lostPercent =
        100.0 * static_cast<double> (lost) / static_cast<double> (std::max<int64_t> (played, 1));
    std::cout << "chunk " << chunkMs << " ms · plazo " << deadlineMs << " ms · contexto "
              << contextMs << " ms · latencia " << stream.getLayout().latency() * 1000.0 / kRate
              << " ms\n"
              << "chunks " << played << " · perdidos " << lost << " (" << lostPercent << " %)"
              << " · ultima inferencia " << snapshot.inferenceMicros / 1000.0
              << " ms (ida y vuelta " << snapshot.lastRoundTripMicros / 1000.0 << " ms)"
              << " · proveedor " << static_cast<int> (snapshot.infer.provider) << " · VRAM "
              << snapshot.infer.vramMiB << " MiB\n"
              << "doble-infer: " << snapshot.infer.message << "\n";

    CHECK (snapshot.infer.provider == shm::Provider::cuda);
    CHECK (lostPercent < 1.0); // métrica del PRD para el fin de N4
}
