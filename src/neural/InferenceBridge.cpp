#include "InferenceBridge.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <timeapi.h>

#pragma comment(lib, "winmm.lib")

#include <functional>
#include <utility>

namespace mv
{
namespace
{
// Sin latido en este tiempo, el proceso se da por colgado.
constexpr juce::uint32 kHangTimeoutMs = 3000;
// Arrancar Python e importar ONNX Runtime con CUDA lleva segundos.
constexpr juce::uint32 kStartupGraceMs = 30000;
constexpr juce::uint32 kMaxBackoffMs = 10000;
constexpr juce::uint32 kRetryNotInstalledMs = 5000;
constexpr int kStopTimeoutMs = 2000;
// stopThread nunca debe vencer: JUCE mataría el hilo (TerminateThread) quizá
// dentro de CreateProcess, con el cargador bloqueado. Cubre matar + lanzar.
constexpr int kStopThreadTimeoutMs = 3 * kStopTimeoutMs;
// Cortesía para que doble-infer atienda la orden de apagado antes de matarlo.
constexpr int kCleanExitMs = 300;
constexpr int kKillSliceMs = 50;
// Un tick de supervisión que llega tan tarde es suspensión o depurador, no
// silencio del proceso.
constexpr juce::uint32 kStalledTickMs = 1000;
// La espera creciente sólo vuelve a empezar tras este tiempo listo: un
// proceso que carga, falla y sale no se relanza cada segundo.
constexpr juce::uint32 kHealthyAfterMs = 30000;
} // namespace

InferenceBridge::InferenceBridge (IdentityStream& streamToFeed)
    : juce::Thread ("doble-infer bridge"),
      stream (streamToFeed)
{
}

InferenceBridge::~InferenceBridge() { stop(); }

juce::File InferenceBridge::findInferDirectory()
{
    const auto fromEnvironment = juce::SystemStats::getEnvironmentVariable ("DOBLE_INFER_DIR", {});
    if (fromEnvironment.isNotEmpty())
        return juce::File (fromEnvironment);
    return juce::File (DOBLE_INFER_DEFAULT_DIR);
}

bool InferenceBridge::start (double rate, int maxBlockSize)
{
    stop();

    const auto& layout = stream.getLayout();
    if (! channel.open (static_cast<uint32_t> (rate), static_cast<uint32_t> (layout.windowLength()),
                        static_cast<uint32_t> (layout.resultLength())))
        return false;

    worker = std::make_unique<ChunkWorker> (stream, channel, rate, maxBlockSize);
    state = ProcessState::starting;
    lastExitMessage.clear();
    lastHeartbeat = 0;
    launchDelayMs = 0;
    launchAttempts = 0;
    {
        const juce::ScopedLock sl (lock);
        voicePending = pendingVoice != juce::File();
    }
    startThread (juce::Thread::Priority::high);
    return true;
}

void InferenceBridge::reprepareStream (const std::function<void()>& prepare, int maxBlockSize)
{
    const juce::ScopedLock sl (workerLock);
    prepare();
    if (worker != nullptr)
    {
        worker->setBlockSize (maxBlockSize);
        worker->restart();
    }
}

void InferenceBridge::stop()
{
    if (isThreadRunning())
    {
        channel.requestShutdown();
        stopThread (kStopThreadTimeoutMs);
    }
    process.waitForProcessToFinish (kCleanExitMs);
    killProcess();

    channel.close();
    worker.reset();
    state = ProcessState::stopped;
    publishSnapshot();
}

void InferenceBridge::setPitch (float semitones) noexcept { channel.setPitch (semitones); }

void InferenceBridge::setVoice (const juce::File& voiceFile)
{
    const juce::ScopedLock sl (lock);
    pendingVoice = voiceFile;
    voicePending = voiceFile != juce::File();
}

InferenceBridge::Snapshot InferenceBridge::getSnapshot() const
{
    const juce::ScopedLock sl (lock);
    return snapshot;
}

void InferenceBridge::run()
{
    // Sleep(1) sólo duerme 1 ms si se sube la resolución del temporizador;
    // con la de por defecto (15.6 ms) cada chunk llegaría tarde a la GPU.
    timeBeginPeriod (1);

    juce::uint32 lastSupervision = 0;
    while (! threadShouldExit())
    {
        const auto now = juce::Time::getMillisecondCounter();
        if (now - lastSupervision >= 100)
        {
            superviseProcess();
            applyPendingVoice();
            publishSnapshot();
            lastSupervision = now;
        }

        bool worked = false;
        if (state == ProcessState::running)
        {
            const juce::ScopedLock sl (workerLock);
            worked = worker->step();
        }
        if (! worked)
            juce::Thread::sleep (1);
    }

    timeEndPeriod (1);
}

void InferenceBridge::superviseProcess()
{
    const auto now = juce::Time::getMillisecondCounter();
    if (threadShouldExit())
        return;

    // Tras una suspensión el reloj ha seguido corriendo sin que nadie
    // latiera: no es un cuelgue, se vuelve a contar desde ahora.
    if (now - lastSupervisionMs > kStalledTickMs)
        lastHeartbeatChangeMs = now;
    lastSupervisionMs = now;

    const auto status = channel.readStatus();
    const auto heartbeat = status.heartbeat;

    if (heartbeat != lastHeartbeat)
    {
        lastHeartbeat = heartbeat;
        lastHeartbeatChangeMs = now;
        if (state == ProcessState::starting)
        {
            state = ProcessState::running;
            const juce::ScopedLock sl (workerLock);
            worker->restart();
        }
    }

    const bool alive = process.isRunning();
    const auto silence = now - lastHeartbeatChangeMs;
    // Mientras arranca o carga una voz (sesiones CUDA, grafos), el margen
    // es el de arranque; en servicio, el de cuelgue.
    const bool loading =
        state == ProcessState::starting || status.state == shm::InferState::loading;
    const bool hung = silence > (loading ? kStartupGraceMs : kHangTimeoutMs);

    // El reloj de "sano" empieza al quedar listo, no al primer latido: una
    // carga larga no cuenta como tiempo sano.
    const bool ready = state == ProcessState::running && status.state == shm::InferState::ready;
    if (ready && ! readySinceMs.has_value())
        readySinceMs = now;
    else if (! ready)
        readySinceMs.reset();

    if (readySinceMs.has_value() && now - *readySinceMs > kHealthyAfterMs)
    {
        launchAttempts = 0;
        lastExitMessage.clear();
    }

    if (alive && ! hung)
        return;

    // Lo último que dijo antes de morir (p. ej. el FALLO de una voz) se
    // conserva: el relanzamiento borra la región.
    if (! status.message.empty())
        lastExitMessage = status.message;
    if (state == ProcessState::running || state == ProcessState::starting)
        state = ProcessState::restarting;
    // Si el viejo no ha muerto (aún tiene la VRAM), no se lanza otro: se
    // reintenta en el próximo tick.
    if (! killProcess())
        return;

    // Se mide lo transcurrido desde el último intento, con resta sin signo: el
    // contador cuenta desde que arrancó Windows y da la vuelta cada 49.7 días.
    // Sin un intento previo no hay espera: un instante inicial de 0 haría que,
    // con Windows encendido entre 24.8 y 49.7 días, no se lanzara nunca.
    if (now - lastLaunchMs < launchDelayMs)
        return;
    lastLaunchMs = now;

    const auto launch = launchProcess();
    if (launch == Launch::started)
    {
        state = ProcessState::starting;
        lastHeartbeatChangeMs = now;
        // Espera creciente: 1, 2, 4... hasta 10 s entre intentos.
        launchDelayMs = juce::jmin (kMaxBackoffMs, 1000u << juce::jmin (launchAttempts, 4));
        ++launchAttempts;
        const juce::ScopedLock sl (lock);
        voicePending = pendingVoice != juce::File();
    }
    else
    {
        state =
            launch == Launch::notInstalled ? ProcessState::notInstalled : ProcessState::restarting;
        launchDelayMs = kRetryNotInstalledMs;
    }
}

bool InferenceBridge::killProcess()
{
    // TerminateProcess vuelve antes de que el proceso muera: sin esperar, un
    // latido tardío del viejo se confundiría con el arranque del nuevo. Se
    // espera a tramos para atender una orden de parar. El python.exe del venv
    // es un lanzador que mete al intérprete en un Job que se cierra con él:
    // muerto el lanzador, el intérprete cae unos milisegundos después (6 ms
    // medidos). Queda esa ventana: un latido del viejo en ella pasaría por el
    // arranque del nuevo, y lo corregiría el plazo de cuelgue.
    if (process.isRunning())
        process.kill();
    for (int waited = 0; process.isRunning() && waited < kStopTimeoutMs; waited += kKillSliceMs)
    {
        if (isThreadRunning() && threadShouldExit())
            break;
        process.waitForProcessToFinish (kKillSliceMs);
    }
    return ! process.isRunning();
}

InferenceBridge::Launch InferenceBridge::launchProcess()
{
    const auto dir = findInferDirectory();
    const auto python =
        dir.getChildFile (".venv").getChildFile ("Scripts").getChildFile ("python.exe");
    if (! python.existsAsFile())
        return Launch::notInstalled;

    // Lo que dejó el proceso anterior (latido, voz cargada, peticiones) no
    // vale para el nuevo: sin limpiarlo, la UI diría "voz cargada" antes de
    // tiempo y la voz se cargaría dos veces.
    channel.resetForNewProcess();
    lastHeartbeat = 0;
    requestedVoiceSerial = 0;

    // Sin tuberías: doble-infer no escribe por consola, todo su estado viaja
    // por la memoria compartida. Una tubería sin leer acabaría bloqueándolo.
    // --padre: si este proceso muere sin avisar, doble-infer se cierra solo
    // y libera la VRAM.
    const juce::StringArray command { python.getFullPathName(),
                                      "-m",
                                      "doble_infer",
                                      "serve",
                                      "--shm",
                                      juce::String (channel.getName()),
                                      "--padre",
                                      juce::String (
                                          static_cast<juce::int64> (GetCurrentProcessId())) };
    return process.start (command, 0) ? Launch::started : Launch::failed;
}

void InferenceBridge::applyPendingVoice()
{
    if (state != ProcessState::running)
        return;

    juce::File voice;
    {
        const juce::ScopedLock sl (lock);
        if (! voicePending)
            return;
        voice = pendingVoice;
        voicePending = false;
    }
    requestedVoiceSerial = channel.requestVoice (voice.getFullPathName().toStdString());
}

void InferenceBridge::publishSnapshot()
{
    Snapshot next;
    next.process = state;
    next.infer = channel.readStatus();
    next.inferenceMicros = channel.getReportedInferenceMicros();
    next.lastExitMessage = lastExitMessage;
    next.voiceLoaded =
        requestedVoiceSerial != 0 && next.infer.loadedVoiceSerial == requestedVoiceSerial;
    if (worker != nullptr)
        next.lastRoundTripMicros = worker->getLastRoundTripMicros();

    const juce::ScopedLock sl (lock);
    snapshot = std::move (next);
}

} // namespace mv
