#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace mv
{
/** Geometría del troceado del Modo Identidad, en muestras del host.

    Un chunk k cubre la entrada [kC, (k+1)C). El modelo devuelve además los
    X samples anteriores, que se solapan con la cola del chunk previo y es
    donde se cose la costura (FR-37). Para convertir necesita contexto a la
    izquierda: sin él corta las palabras por la mitad (N2.2). */
struct ChunkLayout
{
    int chunk = 0;     // C · lo que avanza cada inferencia
    int crossfade = 0; // X · solape con el chunk anterior
    int context = 0;   // audio previo que ve el modelo, además de C + X
    int deadline = 0;  // D · margen para inferir antes de que haga falta

    /** Lo que se envía al modelo por chunk. */
    int windowLength() const noexcept { return context + chunk + crossfade; }

    /** Lo que devuelve el modelo por chunk: la cola de la ventana. */
    int resultLength() const noexcept { return chunk + crossfade; }

    /** Latencia total del modo: hay que esperar a que el chunk se llene (C),
        al solape (X) y al plazo de inferencia (D). */
    int latency() const noexcept { return chunk + crossfade + deadline; }

    bool operator== (const ChunkLayout& other) const noexcept
    {
        return chunk == other.chunk && crossfade == other.crossfade && context == other.context
               && deadline == other.deadline;
    }

    /** Geometría en milisegundos, alineada a tramas de 10 ms: es el salto
        del extractor de F0 y de los rasgos del modelo, y así ninguna
        ventana parte una trama a 44.1 ni a 48 kHz. */
    static ChunkLayout fromMilliseconds (
        double sampleRate, int chunkMs, int crossfadeMs, int contextMs, int deadlineMs) noexcept;
};

/**
    El lado de tiempo real del Modo Identidad (blueprint §3.4b).

    Regla que lo gobierna todo: el hilo de audio nunca espera a la GPU. Aquí
    sólo hay copias de memoria y atómicos; quien habla con el proceso de
    inferencia es el hilo trabajador (FR-34), a través de dos estructuras sin
    locks:

      · Entrada: un anillo indexado por posición absoluta. El audio escribe
        y publica hasta dónde llegó; el trabajador lee la ventana que quiera
        y comprueba después que no se la sobrescribieron mientras copiaba.
      · Salida: S ranuras indexadas por número de chunk. El trabajador
        escribe el resultado y publica el número; el audio lo copia cuando le
        toca y vuelve a comprobar el número.

    Los dos son seqlocks: un lado puede estar leyendo una muestra mientras el
    otro la reescribe, y la marca que se comprueba después dice si la copia
    vale. Para que esa lectura a medias no sea una carrera de datos (que en
    C++ es comportamiento indefinido aunque luego se descarte), cada muestra
    compartida es un std::atomic<float> con orden relajado, y las vallas
    ordenan las muestras respecto a la marca (Boehm, «Can seqlocks get along
    with programming language memory models?», 2012). En x86-64 un acceso
    relajado es la misma instrucción que uno normal.

    Cuando le toca un chunk que no llegó a tiempo, sale la señal seca
    —retrasada la misma latencia, sin salto temporal— y se cuenta como bloque
    perdido (FR-35, FR-36). Lo que llega tarde se ignora: encolarlo
    acumularía desfase para siempre.
*/
class IdentityStream
{
public:
    static constexpr int kResultSlots = 4;

    /** Muestras que leen y escriben a la vez el audio y el trabajador. */
    using SharedSamples = std::vector<std::atomic<float>>;
    static_assert (std::atomic<float>::is_always_lock_free);

    /** Reserva todo. Cambiar de geometría exige volver a llamarla con el
        audio parado (suspendProcessing). */
    void prepare (const ChunkLayout& layout);

    void reset() noexcept;

    /** Olvida el audio y los resultados pendientes sin reiniciar la cuenta
        de posiciones, así el trabajador sigue sincronizado. Seguro en el
        hilo de audio (lo usa la salida del pánico). */
    void flush() noexcept;

    // ── Hilo de audio ──────────────────────────────────────────────────
    /** forceDry: el bypass del host. Sale el seco con la misma latencia y
        los chunks no cuentan como perdidos. */
    void process (float* samples, int numSamples, bool forceDry = false) noexcept;

    // ── Hilo trabajador ────────────────────────────────────────────────
    /** Posición absoluta hasta la que hay entrada publicada. */
    int64_t getWrittenPosition() const noexcept { return written.load (std::memory_order_acquire); }

    /** Cuántas veces se ha olvidado el audio (flush): el trabajador lo usa
        para no reaprovechar cálculos de antes. */
    uint32_t getFlushCount() const noexcept { return flushes.load (std::memory_order_acquire); }

    /** Copia la entrada [end - length, end). Lo anterior al arranque sale
        como silencio. false si el anillo ya la sobrescribió. */
    bool readInput (int64_t end, float* destination, int length) const noexcept;

    /** Publica el resultado del chunk k (resultLength muestras). */
    void publishResult (int64_t chunkIndex, const float* result) noexcept;

    const ChunkLayout& getLayout() const noexcept { return layout; }

    // ── Medidores (FR-41), cualquier hilo ──────────────────────────────
    int64_t getChunksPlayed() const noexcept { return played.load (std::memory_order_relaxed); }
    int64_t getChunksLost() const noexcept { return lost.load (std::memory_order_relaxed); }

private:
    struct ResultSlot
    {
        std::atomic<int64_t> chunkIndex { -1 };
        SharedSamples samples;
    };

    void startChunk (int64_t chunkIndex, bool forceDry) noexcept;
    float renderSample (float dry, int offset) const noexcept;

    ChunkLayout layout;

    SharedSamples inputRing; // potencia de 2 para indexar con máscara
    int64_t ringMask = 0;
    std::atomic<int64_t> written { 0 };

    std::array<ResultSlot, kResultSlots> slots;

    std::vector<float> dryRing; // la entrada retrasada `latency` muestras
    size_t dryPosition = 0;
    std::vector<float> fadeIn; // medio Hann de 0 a 1, X muestras

    // Lo que suena ahora y lo que sonó antes, para coser la costura.
    std::vector<float> current;
    std::vector<float> previous;
    bool currentIsWet = false;
    bool previousIsWet = false;

    int64_t position = 0;    // muestras de entrada recibidas
    int64_t flushedUpTo = 0; // lo anterior a esta posición se olvidó
    std::atomic<uint32_t> flushes { 0 };
    int64_t nextChunk = 0;          // el próximo chunk que empezará a sonar
    int64_t samplesToNextChunk = 0; // cuenta atrás hasta su primera muestra
    int renderOffset = -1;          // muestra del chunk actual; -1 antes del primero
    std::atomic<int64_t> played { 0 };
    std::atomic<int64_t> lost { 0 };
};

} // namespace mv
