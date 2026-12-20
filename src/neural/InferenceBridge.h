#pragma once

#include "ChunkWorker.h"
#include "IdentityStream.h"
#include "SharedMemoryChannel.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <optional>

namespace mv
{
/**
    El puente del Modo Identidad (N1): hilo trabajador + memoria compartida
    + proceso hijo doble-infer, arrancado y vigilado desde aquí (FR-32).

    Nada de esto corre en el hilo de audio. Si el proceso muere, se cuelga o
    no está instalado, el audio sigue: IdentityStream no recibe resultados y
    suena la señal seca (FR-36). El puente lo reintenta con espera creciente.
*/
class InferenceBridge : private juce::Thread
{
public:
    enum class ProcessState : uint8_t
    {
        stopped,      // el Modo Identidad no está activo
        notInstalled, // no se encontró doble-infer con su entorno
        starting,     // lanzado, esperando su primer latido
        running,
        restarting, // murió o se colgó; se reintentará
    };

    struct Snapshot
    {
        ProcessState process = ProcessState::stopped;
        InferStatus infer;
        int lastRoundTripMicros = 0;  // petición → respuesta, medido aquí
        uint32_t inferenceMicros = 0; // sólo la inferencia, medido por doble-infer
        bool voiceLoaded = false;
        std::string lastExitMessage; // lo último que publicó un proceso que murió
    };

    explicit InferenceBridge (IdentityStream& streamToFeed);
    ~InferenceBridge() override;

    InferenceBridge (const InferenceBridge&) = delete;
    InferenceBridge& operator= (const InferenceBridge&) = delete;
    InferenceBridge (InferenceBridge&&) = delete;
    InferenceBridge& operator= (InferenceBridge&&) = delete;

    /** Abre la memoria compartida, lanza doble-infer y arranca el trabajador.
        Llamar con el stream ya preparado y desde fuera del hilo de audio.
        false si no se pudo crear la memoria compartida. */
    bool start (double sampleRate, int maxBlockSize);

    /** Vuelve a preparar el stream con la misma geometría sin parar el
        proceso: el trabajador espera fuera mientras tanto. */
    void reprepareStream (const std::function<void()>& prepare, int maxBlockSize);
    void stop();

    void setPitch (float semitones) noexcept;
    void setVoice (const juce::File& voiceFile);

    Snapshot getSnapshot() const;

    /** Dónde busca doble-infer: DOBLE_INFER_DIR o la carpeta del repo. */
    static juce::File findInferDirectory();

private:
    void run() override;
    enum class Launch : uint8_t
    {
        started,
        notInstalled,
        failed,
    };

    void superviseProcess();
    Launch launchProcess();
    bool killProcess(); // true si el proceso ya no existe
    void applyPendingVoice();
    void publishSnapshot();

    IdentityStream& stream;
    SharedMemoryChannel channel;
    std::unique_ptr<ChunkWorker> worker;
    juce::ChildProcess process;

    ProcessState state = ProcessState::stopped;
    uint64_t lastHeartbeat = 0;
    juce::uint32 lastHeartbeatChangeMs = 0;
    juce::uint32 lastLaunchMs = 0;  // cuándo se lanzó (o se intentó) el último
    juce::uint32 launchDelayMs = 0; // lo que hay que esperar desde entonces
    int launchAttempts = 0;
    std::optional<juce::uint32> readySinceMs; // desde cuándo está listo sin interrupción
    juce::uint32 lastSupervisionMs = 0;
    std::string lastExitMessage;

    mutable juce::CriticalSection lock; // UI ↔ trabajador, nunca el audio
    juce::CriticalSection workerLock;   // step() ↔ quien vuelve a preparar el stream
    juce::File pendingVoice;
    bool voicePending = false;
    uint32_t requestedVoiceSerial = 0;
    Snapshot snapshot;
};

} // namespace mv
