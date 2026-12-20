#pragma once

#include "engine/VoiceEngine.h"
#include "neural/InferenceBridge.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace mv
{
/**
    El lado del hilo de mensajes del motor: arranca y para el puente del
    Modo Identidad, aplica los cambios de modo, de chunk (FR-38), de voz
    (FR-39) y de tamaño de trama del Modo Cuerpo (ADR-003), y mantiene al día
    la latencia que se declara al host.

    Nada de esto toca el hilo de audio. Cambiar el chunk o la trama exige
    reservar buffers nuevos, así que se hace con el procesado suspendido.
*/
class IdentityController : private juce::Timer
{
public:
    /** Tamaños de chunk que ofrece el selector, en ms. Más corto = menos
        latencia y más artefactos; el barrido de N4 eligió el de por defecto. */
    static constexpr std::array<int, 6> kChunkChoicesMs { 40, 60, 80, 100, 150, 200 };

    IdentityController (juce::AudioProcessor& processor,
                        VoiceEngine& engine,
                        juce::AudioProcessorValueTreeState& apvts);
    ~IdentityController() override;

    IdentityController (const IdentityController&) = delete;
    IdentityController& operator= (const IdentityController&) = delete;
    IdentityController (IdentityController&&) = delete;
    IdentityController& operator= (IdentityController&&) = delete;

    /** Desde prepareToPlay: prepara el motor con la geometría actual. El
        proceso de inferencia no se para en releaseResources: vive lo que
        vive el plugin, para no recargar modelos cada vez que el host para. */
    void prepare (double sampleRate, int maxBlockSize);

    /** p99 medido de una inferencia en la RTX 5060 (N4) más margen. */
    static constexpr double kInferenceBudgetMs = 28.0;

    /** %APPDATA%/Doble/voces: cada .onnx es una voz (FR-39). */
    static juce::File getVoicesDirectory();
    juce::Array<juce::File> listVoices() const;
    juce::File getSelectedVoice() const;
    void selectVoice (const juce::File& voice);

    /** Desde setStateInformation, en el hilo que elija el host: la voz del
        estado recuperado se aplica en el próximo tick del hilo de mensajes. */
    void voiceRestored() noexcept { voiceRestoredPending = true; }

    InferenceBridge::Snapshot getBridgeSnapshot() const { return bridge.getSnapshot(); }
    bool isIdentityMode() const noexcept;
    double getSampleRate() const noexcept { return sampleRate.load(); }

    /** La geometría preparada ahora mismo, copiada con el lock. */
    ChunkLayout getLayout() const;

    /** La geometría para el chunk elegido, esta tasa y este bloque. */
    static ChunkLayout layoutFor (double sampleRate, int chunkMs, int blockSize) noexcept;
    static bool isSupportedRate (double sampleRate) noexcept;
    int selectedChunkMs() const noexcept;

    /** log2 de la N elegida para la STFT del Modo Cuerpo: 10 o 11. */
    int selectedFftOrder() const noexcept;

private:
    void timerCallback() override;
    void applyChunkChange();
    void applyFftChange();
    void updateLatency();
    void startBridgeIfNeeded();

    juce::AudioProcessor& processor;
    VoiceEngine& engine;
    juce::AudioProcessorValueTreeState& apvts;
    InferenceBridge bridge;

    std::atomic<float>* modeParam = nullptr;
    std::atomic<float>* chunkParam = nullptr;
    std::atomic<float>* pitchParam = nullptr;
    std::atomic<float>* fftSizeParam = nullptr;

    // Dos locks, y siempre en este orden. lifecycleLock: quién arranca, para
    // o reprepara el puente y el motor (prepareToPlay del host o el
    // temporizador); se retiene mientras se para un proceso, y el
    // temporizador sólo lo intenta. lock: el estado que lee la UI, retenido
    // lo justo para leerlo o cambiarlo, nunca mientras se para el puente.
    juce::CriticalSection lifecycleLock;
    mutable juce::CriticalSection lock;
    std::atomic<double> sampleRate { 0.0 }; // la lee la UI
    int maxBlockSize = 0;
    ChunkLayout preparedLayout;
    int preparedFftOrder = StftEngine::kDefaultFftOrder;
    bool bridgeStarted = false; // sólo con lifecycleLock
    std::atomic<bool> voiceRestoredPending { false };
};

} // namespace mv
