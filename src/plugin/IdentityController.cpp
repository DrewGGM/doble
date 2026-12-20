#include "IdentityController.h"
#include "ParameterLayout.h"

#include <algorithm>
#include <cmath>

namespace mv
{
namespace
{
constexpr int kRefreshHz = 10;
constexpr int kFrameMs = 10; // tramas de doble-infer
const juce::Identifier kVoiceProperty { "voice" };
} // namespace

IdentityController::IdentityController (juce::AudioProcessor& p,
                                        VoiceEngine& e,
                                        juce::AudioProcessorValueTreeState& state)
    : processor (p),
      engine (e),
      apvts (state),
      bridge (e.getIdentityStream()),
      modeParam (state.getRawParameterValue (ParamID::mode)),
      chunkParam (state.getRawParameterValue (ParamID::chunkMs)),
      pitchParam (state.getRawParameterValue (ParamID::identityPitch)),
      fftSizeParam (state.getRawParameterValue (ParamID::fftSize))
{
    startTimerHz (kRefreshHz);
}

IdentityController::~IdentityController()
{
    stopTimer();
    bridge.stop();
}

ChunkLayout IdentityController::layoutFor (double rate, int chunkMs, int blockSize) noexcept
{
    // El bloque del host manda: un chunk menor que el bloque se completaría
    // de dos en dos, y el plazo tiene que cubrir la inferencia más el bloque
    // en el que el audio descubre que el resultado ya está.
    const auto roundUpToFrame = [] (double ms)
    { return static_cast<int> (std::ceil (ms / kFrameMs)) * kFrameMs; };
    const double blockMs = 1000.0 * blockSize / rate;
    const int chunk = std::max (chunkMs, roundUpToFrame (blockMs));
    const int deadline =
        std::max (VoiceEngine::kDefaultDeadlineMs, roundUpToFrame (kInferenceBudgetMs + blockMs));
    return ChunkLayout::fromMilliseconds (rate, chunk, VoiceEngine::kDefaultCrossfadeMs,
                                          VoiceEngine::kDefaultContextMs, deadline);
}

bool IdentityController::isSupportedRate (double rate) noexcept
{
    // doble-infer trabaja en tramas de 10 ms: la tasa tiene que dividirse
    // exactamente entre 100 (44.1, 48, 88.2, 96 kHz...).
    constexpr int kFramesPerSecond = 100;
    return rate > 0.0 && rate == std::floor (rate)
           && static_cast<int> (rate) % kFramesPerSecond == 0;
}

int IdentityController::selectedChunkMs() const noexcept
{
    const auto index = juce::jlimit (0, static_cast<int> (kChunkChoicesMs.size()) - 1,
                                     static_cast<int> (chunkParam->load()));
    return kChunkChoicesMs[static_cast<size_t> (index)];
}

int IdentityController::selectedFftOrder() const noexcept
{
    return fftSizeParam->load() > 0.5f ? StftEngine::kDefaultFftOrder + 1
                                       : StftEngine::kDefaultFftOrder;
}

bool IdentityController::isIdentityMode() const noexcept { return modeParam->load() > 0.5f; }

void IdentityController::prepare (double rate, int blockSize)
{
    // Si el temporizador está parando el puente, el host espera aquí:
    // prepareToPlay no es tiempo real.
    const juce::ScopedLock life (lifecycleLock);
    const int chunkMs = selectedChunkMs();
    const auto layout = layoutFor (rate, chunkMs, blockSize);
    const int fftOrder = selectedFftOrder();

    // Los hosts llaman a prepareToPlay a menudo. Con la misma geometría, el
    // proceso y sus grafos CUDA siguen calientes: sólo se rehace el stream.
    const bool keepBridge = bridgeStarted && rate == sampleRate.load() && layout == preparedLayout;
    if (! keepBridge)
    {
        // Parar el proceso lleva hasta segundos: sin el lock del estado, que
        // la UI lee en cada vuelta de su temporizador.
        bridge.stop();
        bridgeStarted = false;
    }

    const juce::ScopedLock sl (lock);
    if (keepBridge)
        bridge.reprepareStream ([&] { engine.prepare (rate, blockSize, layout, fftOrder); });
    else
        engine.prepare (rate, blockSize, layout, fftOrder);

    sampleRate = rate;
    maxBlockSize = blockSize;
    preparedLayout = layout;
    preparedFftOrder = fftOrder;
    updateLatency();
    // El proceso lo arranca el temporizador, en el hilo de mensajes: leer la
    // voz guardada (un ValueTree) desde el hilo del host sería una carrera.
}

ChunkLayout IdentityController::getLayout() const
{
    const juce::ScopedLock sl (lock);
    return preparedLayout;
}

juce::File IdentityController::getVoicesDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Doble")
        .getChildFile ("voces");
}

juce::Array<juce::File> IdentityController::listVoices() const
{
    auto voices = getVoicesDirectory().findChildFiles (juce::File::findFiles, false, "*.onnx");
    voices.sort();
    return voices;
}

juce::File IdentityController::getSelectedVoice() const
{
    // El nombre viene de un preset, que puede venir de cualquier parte: sólo
    // vale un .onnx de la biblioteca, nunca una ruta que salga de ella. Uno
    // que no vale se ignora y sigue sonando la voz que hubiera.
    const auto name = apvts.state.getProperty (kVoiceProperty).toString();
    if (name.isNotEmpty())
        return name.containsAnyOf ("\\/:") || ! name.endsWithIgnoreCase (".onnx")
                   ? juce::File()
                   : getVoicesDirectory().getChildFile (name);

    // Sin elección guardada, la primera de la biblioteca: que suene algo.
    const auto voices = listVoices();
    return voices.isEmpty() ? juce::File() : voices.getFirst();
}

void IdentityController::selectVoice (const juce::File& voice)
{
    // Se guarda el nombre, no la ruta: el preset sigue valiendo si cambia la
    // carpeta de usuario.
    apvts.state.setProperty (kVoiceProperty, voice.getFileName(), nullptr);
    bridge.setVoice (voice);
}

void IdentityController::timerCallback()
{
    // Si prepareToPlay está parando el puente desde otro hilo, esta vuelta se
    // salta en vez de esperarlo. Lo que pare la propia vuelta (un chunk
    // nuevo) sí ocupa el hilo de mensajes lo que tarde en cerrarse.
    const juce::ScopedTryLock life (lifecycleLock);
    if (! life.isLocked() || sampleRate.load() <= 0.0)
        return;

    bridge.setPitch (pitchParam->load());
    if (voiceRestoredPending.exchange (false))
        bridge.setVoice (getSelectedVoice());

    // Se compara la geometría, no los ms: con bloques grandes, chunks
    // distintos dan la misma y no hace falta reiniciar nada.
    if (! (layoutFor (sampleRate.load(), selectedChunkMs(), maxBlockSize) == preparedLayout))
        applyChunkChange();
    else if (selectedFftOrder() != preparedFftOrder)
        applyFftChange();

    {
        const juce::ScopedLock sl (lock);
        updateLatency();
    }
    startBridgeIfNeeded();
}

void IdentityController::applyChunkChange()
{
    // Nuevos buffers: con el procesado suspendido, el hilo de audio no puede
    // estar dentro de processBlock mientras se reservan. El puente se para
    // antes, para no alargar el silencio lo que tarda en cerrarse.
    bridge.stop();
    bridgeStarted = false;

    const juce::ScopedLock sl (lock);
    preparedLayout = layoutFor (sampleRate.load(), selectedChunkMs(), maxBlockSize);
    preparedFftOrder = selectedFftOrder();

    processor.suspendProcessing (true);
    engine.prepare (sampleRate.load(), maxBlockSize, preparedLayout, preparedFftOrder);
    processor.suspendProcessing (false);
}

void IdentityController::applyFftChange()
{
    // La geometría del Modo Identidad no cambia: el proceso de inferencia
    // sigue en marcha y sólo se rehace el stream, como en prepare().
    const juce::ScopedLock sl (lock);
    preparedFftOrder = selectedFftOrder();
    processor.suspendProcessing (true);
    bridge.reprepareStream (
        [&]
        { engine.prepare (sampleRate.load(), maxBlockSize, preparedLayout, preparedFftOrder); });
    processor.suspendProcessing (false);
}

void IdentityController::updateLatency()
{
    const int latency =
        isIdentityMode() ? engine.getIdentityLatencySamples() : engine.getLatencySamples();
    if (latency != processor.getLatencySamples())
        processor.setLatencySamples (latency);
}

void IdentityController::startBridgeIfNeeded()
{
    // El proceso de inferencia sólo se lanza la primera vez que se pide el
    // Modo Identidad: en Modo Cuerpo no hay GPU ni Python de por medio.
    if (bridgeStarted || ! isIdentityMode() || ! isSupportedRate (sampleRate.load()))
        return;

    bridge.setVoice (getSelectedVoice());
    bridgeStarted = bridge.start (sampleRate.load());
}

} // namespace mv
