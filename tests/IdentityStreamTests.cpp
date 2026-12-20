#include <catch2/catch_test_macros.hpp>

#include "neural/ChunkWorker.h"
#include "neural/IdentityStream.h"
#include "RtSafety.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <thread>
#include <vector>

using namespace mv;

namespace
{
constexpr double kSampleRate = 48000.0;
constexpr int kBlock = 256;

/** 80 ms de chunk, 10 ms de costura, 0.5 s de contexto, 40 ms de plazo. */
ChunkLayout testLayout()
{
    ChunkLayout layout;
    layout.chunk = 3840;
    layout.crossfade = 480;
    layout.context = 24000;
    layout.deadline = 1920;
    return layout;
}

/** Devuelve la cola de la ventana multiplicada por una ganancia: un
    "modelo" perfecto que no cambia la voz, o que la cambia de forma
    medible. Puede fallar a propósito en los chunks que se le digan. */
struct FakeConverter final : Converter
{
    float gain = 1.0f;
    int failEvery = 0; // 0 = nunca; n = falla un chunk de cada n
    int calls = 0;
    int64_t lastEnd = -1;
    int lastTimeoutMs = -1;

    bool convert (const float* window,
                  int windowLength,
                  int64_t endPosition,
                  float* out,
                  int outLength,
                  int timeoutMs) override
    {
        ++calls;
        lastEnd = endPosition;
        lastTimeoutMs = timeoutMs;
        if (failEvery > 0 && calls % failEvery == 0)
            return false;
        for (int i = 0; i < outLength; ++i)
            out[i] = gain * window[windowLength - outLength + i];
        return true;
    }
};

std::vector<float> makeSine (size_t numSamples, float freqHz)
{
    std::vector<float> out (numSamples);
    for (size_t i = 0; i < numSamples; ++i)
        out[i] = 0.4f
                 * std::sin (6.2831853f * freqHz * static_cast<float> (i)
                             / static_cast<float> (kSampleRate));
    return out;
}

/** Audio en bloques; el trabajador avanza tras cada bloque salvo en los
    que el test declare "GPU ocupada". */
template <typename StallPredicate>
std::vector<float>
run (IdentityStream& stream, ChunkWorker& worker, std::vector<float> buffer, StallPredicate stalled)
{
    for (size_t pos = 0, block = 0; pos < buffer.size(); pos += kBlock, ++block)
    {
        const int n = static_cast<int> (std::min<size_t> (kBlock, buffer.size() - pos));
        stream.process (buffer.data() + pos, n);
        if (! stalled (block))
            worker.step();
    }
    return buffer;
}

std::vector<float> run (IdentityStream& stream, ChunkWorker& worker, std::vector<float> buffer)
{
    return run (stream, worker, std::move (buffer), [] (size_t) { return false; });
}

float maxDelayedError (const std::vector<float>& output,
                       const std::vector<float>& input,
                       size_t delay,
                       float gain)
{
    float worst = 0.0f;
    for (size_t t = delay; t < output.size(); ++t)
        worst = std::max (worst, std::abs (output[t] - gain * input[t - delay]));
    return worst;
}
} // namespace

TEST_CASE ("La latencia del Modo Identidad es chunk + costura + plazo", "[identity][n2]")
{
    REQUIRE (testLayout().latency() == 3840 + 480 + 1920);
    REQUIRE (testLayout().windowLength() == 24000 + 3840 + 480);
    REQUIRE (testLayout().resultLength() == 3840 + 480);
}

// La prueba de las costuras (N2.1): si el modelo devuelve exactamente lo que
// recibe, la salida tiene que ser la entrada retrasada, sin rastro de dónde
// empieza y acaba cada chunk.
TEST_CASE ("Con un modelo identidad las costuras no se notan", "[identity][n2]")
{
    IdentityStream stream;
    stream.prepare (testLayout());
    FakeConverter converter;
    ChunkWorker worker (stream, converter, kSampleRate);

    const auto input = makeSine (96000, 233.0f);
    const auto output = run (stream, worker, input);

    REQUIRE (maxDelayedError (output, input, static_cast<size_t> (testLayout().latency()), 1.0f)
             < 1.0e-6f);
    REQUIRE (stream.getChunksLost() == 0);
}

TEST_CASE ("Un modelo que cambia la voz suena entero y alineado", "[identity][n2]")
{
    IdentityStream stream;
    stream.prepare (testLayout());
    FakeConverter converter;
    converter.gain = 0.5f;
    ChunkWorker worker (stream, converter, kSampleRate);

    const auto input = makeSine (96000, 180.0f);
    const auto output = run (stream, worker, input);

    REQUIRE (maxDelayedError (output, input, static_cast<size_t> (testLayout().latency()), 0.5f)
             < 1.0e-6f);
}

// FR-36: sin proceso de inferencia (o con la GPU colgada) nunca hay silencio.
TEST_CASE ("Sin resultados sale la senal seca y nunca silencio", "[identity][n2]")
{
    IdentityStream stream;
    stream.prepare (testLayout());
    FakeConverter converter;
    ChunkWorker worker (stream, converter, kSampleRate);

    const auto input = makeSine (48000, 300.0f);
    const auto output = run (stream, worker, input, [] (size_t) { return true; });

    REQUIRE (maxDelayedError (output, input, static_cast<size_t> (testLayout().latency()), 1.0f)
             < 1.0e-6f);
    REQUIRE (stream.getChunksLost() == stream.getChunksPlayed());
    REQUIRE (stream.getChunksPlayed() > 0);
}

// Un modelo que devuelve NaN o un estallido no llega a sonar: esos chunks
// caen a seco y cuentan como perdidos, sin que el limitador tenga que
// silenciar nada.
TEST_CASE ("Un resultado no finito o desmedido cae a seco", "[identity][n2]")
{
    for (const float gain : { std::numeric_limits<float>::quiet_NaN(),
                              std::numeric_limits<float>::infinity(), 100.0f })
    {
        INFO ("ganancia del modelo " << gain);
        IdentityStream stream;
        stream.prepare (testLayout());
        FakeConverter converter;
        converter.gain = gain;
        ChunkWorker worker (stream, converter, kSampleRate);

        const auto input = makeSine (48000, 300.0f);
        const auto output = run (stream, worker, input);

        REQUIRE (maxDelayedError (output, input, static_cast<size_t> (testLayout().latency()), 1.0f)
                 < 1.0e-6f);
        REQUIRE (stream.getChunksLost() == stream.getChunksPlayed());
    }
}

// FR-35: si la GPU se para un rato, al volver se salta lo atrasado en vez de
// encolarlo. La latencia después del atasco es la misma que antes.
TEST_CASE ("Tras un atasco se descarta lo atrasado y no se acumula desfase", "[identity][n2]")
{
    IdentityStream stream;
    stream.prepare (testLayout());
    FakeConverter converter;
    converter.gain = 0.5f;
    ChunkWorker worker (stream, converter, kSampleRate);

    const auto input = makeSine (144000, 210.0f);
    // Medio segundo de GPU ocupada, del bloque 60 al 154.
    const auto output =
        run (stream, worker, input, [] (size_t block) { return block >= 60 && block < 154; });

    REQUIRE (worker.getChunksSkipped() > 0);
    REQUIRE (stream.getChunksLost() > 0);

    // El último segundo vuelve a ser húmedo y con la latencia de siempre.
    const auto latency = static_cast<size_t> (testLayout().latency());
    const std::vector<float> tailOut (output.end() - 48000, output.end());
    float worst = 0.0f;
    for (size_t t = output.size() - 48000; t < output.size(); ++t)
        worst = std::max (worst, std::abs (output[t] - 0.5f * input[t - latency]));
    REQUIRE (worst < 1.0e-6f);
}

// FR-36/37: entrar y salir del seco se hace con fundido, no de golpe. Con una
// entrada constante, sin fundido el salto sería de 0.25 en una muestra.
TEST_CASE ("Los cambios entre humedo y seco son fundidos y sin clicks", "[identity][n2]")
{
    IdentityStream stream;
    stream.prepare (testLayout());
    FakeConverter converter;
    converter.gain = 0.5f;
    converter.failEvery = 3;
    ChunkWorker worker (stream, converter, kSampleRate);

    const std::vector<float> input (96000, 0.5f);
    const auto output = run (stream, worker, input);

    REQUIRE (stream.getChunksLost() > 0);
    float biggestStep = 0.0f;
    for (size_t t = static_cast<size_t> (testLayout().latency()) + 1; t < output.size(); ++t)
        biggestStep = std::max (biggestStep, std::abs (output[t] - output[t - 1]));

    INFO ("salto maximo entre muestras: " << biggestStep);
    REQUIRE (biggestStep < 2.0e-3f);
}

TEST_CASE ("readInput rechaza una ventana que el anillo ya piso", "[identity][n1]")
{
    IdentityStream stream;
    stream.prepare (testLayout());

    std::vector<float> audio (static_cast<size_t> (testLayout().windowLength()) * 8, 0.1f);
    stream.process (audio.data(), static_cast<int> (audio.size()));

    std::vector<float> window (static_cast<size_t> (testLayout().windowLength()));
    const auto now = stream.getWrittenPosition();
    REQUIRE (stream.readInput (now, window.data(), testLayout().windowLength()));
    REQUIRE_FALSE (
        stream.readInput (testLayout().windowLength(), window.data(), testLayout().windowLength()));
}

// El margen de readInput es exacto: acepta una ventana que empieza un chunk
// antes de la vuelta del anillo y rechaza la que empieza una muestra antes.
// Y ese chunk basta: el audio puede escribir un bloque (nunca mayor que el
// chunk) sin publicarlo, y aun así la primera muestra copiada sigue intacta.
TEST_CASE ("readInput acepta justo hasta un chunk antes de la vuelta del anillo", "[identity][n1]")
{
    const auto layout = testLayout();
    IdentityStream stream;
    stream.prepare (layout);

    // La potencia de 2 que guarda cuatro ventanas, como en IdentityStream.cpp.
    constexpr int64_t kCapacity = 131072;
    REQUIRE (kCapacity >= 4 * layout.windowLength());
    REQUIRE (kCapacity / 2 < 4 * layout.windowLength());
    const int64_t margin = kCapacity - layout.chunk;

    // Valores distintos en cada posición del anillo y en su siguiente vuelta.
    const auto valueAt = [] (int64_t at) { return static_cast<float> (at % 4099) / 4099.0f; };
    std::vector<float> audio (static_cast<size_t> (2 * kCapacity));
    for (size_t i = 0; i < audio.size(); ++i)
        audio[i] = valueAt (static_cast<int64_t> (i));
    stream.process (audio.data(), static_cast<int> (audio.size()));

    const int64_t written = stream.getWrittenPosition();
    const int64_t oldest = written - margin;
    float copied = -1.0f;

    REQUIRE (stream.readInput (oldest + 1, &copied, 1));
    REQUIRE (copied == valueAt (oldest));
    REQUIRE_FALSE (stream.readInput (oldest, &copied, 1));

    // Un chunk más sin que readInput lo dé por válido: la muestra sigue ahí.
    std::vector<float> more (static_cast<size_t> (layout.chunk + 1));
    for (size_t i = 0; i < more.size(); ++i)
        more[i] = valueAt (written + static_cast<int64_t> (i));
    stream.process (more.data(), layout.chunk);
    copied = -1.0f;
    stream.readInput (oldest + 1, &copied, 1);
    REQUIRE (copied == valueAt (oldest));

    // La muestra siguiente ya la pisa.
    stream.process (more.data() + layout.chunk, 1);
    copied = -1.0f;
    stream.readInput (oldest + 1, &copied, 1);
    REQUIRE (copied == valueAt (oldest + kCapacity));
    REQUIRE (copied != valueAt (oldest));
}

// Tras un pánico (flush) no vuelve a sonar nada calculado con el audio de
// antes, y la siguiente petición va sin posición para que el otro lado
// descarte su caché de F0.
TEST_CASE ("Tras flush no suena lo de antes y la posicion se vuelve a mandar desconocida",
           "[identity][n2]")
{
    IdentityStream stream;
    stream.prepare (testLayout());
    FakeConverter converter;
    converter.gain = 0.5f; // húmedo = 0.125, seco = 0.25
    ChunkWorker worker (stream, converter, kSampleRate);

    // Hasta el final del chunk 1 con el trabajador al día: su resultado está
    // publicado pero aún no ha sonado.
    const size_t chunkEnd = 2 * static_cast<size_t> (testLayout().chunk);
    run (stream, worker, std::vector<float> (chunkEnd, 0.25f));
    REQUIRE (converter.lastEnd == static_cast<int64_t> (chunkEnd));

    stream.flush();

    // Lo que el trabajador tenía en camino llega después del flush: se
    // calculó con el audio de antes y no puede sonar.
    const std::vector<float> stale (static_cast<size_t> (testLayout().resultLength()), 0.125f);
    stream.publishResult (1, stale.data());

    const auto afterLength = static_cast<size_t> (testLayout().latency() + testLayout().chunk);
    const auto after =
        run (stream, worker, std::vector<float> (afterLength, 0.25f), [] (size_t) { return true; });
    for (const float sample : after)
        REQUIRE ((std::abs (sample) < 1.0e-6f || std::abs (sample - 0.25f) < 1.0e-6f));
    REQUIRE (std::abs (after.back() - 0.25f) < 1.0e-6f);

    run (stream, worker, std::vector<float> (static_cast<size_t> (testLayout().chunk), 0.25f));
    REQUIRE (converter.lastEnd == 0);
}

TEST_CASE ("IdentityStream no asigna memoria en el hilo de audio", "[identity][rt-safety]")
{
    IdentityStream stream;
    stream.prepare (testLayout());
    FakeConverter converter;
    ChunkWorker worker (stream, converter, kSampleRate);

    auto buffer = makeSine (48128, 200.0f); // múltiplo de kBlock
    for (size_t pos = 0; pos < buffer.size(); pos += kBlock)
    {
        {
            mv::test::ScopedAllocationTrap trap;
            stream.process (buffer.data() + pos, kBlock);
            REQUIRE (trap.count() == 0);
        }
        worker.step();
    }
}

// FR-35: el plazo de cada conversión es lo que de verdad queda hasta que el
// audio mire su ranura. Recién completado un chunk quedan D = 40 ms, ni un
// bloque más; si el reloj real ya pasó de ahí, no se espera a nadie.
TEST_CASE ("El trabajador da a cada chunk el tiempo real que le queda", "[identity][n2]")
{
    const auto feed = [] (IdentityStream& stream, ChunkWorker& worker, int blocks)
    {
        std::vector<float> block (kBlock, 0.1f);
        for (int b = 0; b < blocks; ++b)
        {
            stream.process (block.data(), kBlock);
            worker.step();
        }
    };
    IdentityStream stream;
    stream.prepare (testLayout());
    FakeConverter converter;
    ChunkWorker worker (stream, converter, kSampleRate);

    feed (stream, worker, testLayout().chunk / kBlock);
    REQUIRE (converter.calls == 1);
    CHECK (converter.lastTimeoutMs > 0);
    CHECK (converter.lastTimeoutMs <= 40);

    // El siguiente chunk se completa, pero el trabajador no lo ve hasta
    // 60 ms después: ya tendría que estar sonando.
    std::vector<float> block (kBlock, 0.1f);
    for (int b = 0; b < testLayout().chunk / kBlock - 1; ++b)
    {
        stream.process (block.data(), kBlock);
        worker.step();
    }
    stream.process (block.data(), kBlock);
    std::this_thread::sleep_for (std::chrono::milliseconds (60));
    worker.step();
    CHECK (converter.calls == 1);
    CHECK (worker.getChunksSkipped() == 1);
}
