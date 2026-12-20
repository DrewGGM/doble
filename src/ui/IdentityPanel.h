#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace mv
{
class VoiceModProcessor;

/**
    Los controles y medidores del Modo Identidad (N3, N4):

      · modo Cuerpo / Identidad, voz de la biblioteca (FR-39), tono previo a
        la inferencia (FR-42) y tamaño de chunk con su compromiso (FR-38);
      · estado de doble-infer, con aviso prominente si la inferencia cayó a
        CPU (FR-40);
      · latencia, bloques perdidos y VRAM (FR-41).

    Lee sólo copias que publica el puente y contadores atómicos: nunca toca
    el estado del hilo de audio.
*/
class IdentityPanel : public juce::Component, private juce::Timer
{
public:
    explicit IdentityPanel (VoiceModProcessor&);
    ~IdentityPanel() override;

    IdentityPanel (const IdentityPanel&) = delete;
    IdentityPanel& operator= (const IdentityPanel&) = delete;
    IdentityPanel (IdentityPanel&&) = delete;
    IdentityPanel& operator= (IdentityPanel&&) = delete;

    void resized() override;

private:
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;

    void timerCallback() override;
    void refreshVoices();
    void refreshStatus();
    void refreshMeters();
    double deviceLatencyMs() const;

    VoiceModProcessor& processor;

    juce::Label modeLabel { {}, "Modo" }, voiceLabel { {}, "Voz" };
    juce::Label pitchLabel { {}, "Tono previo" }, chunkLabel { {}, "Chunk" };
    juce::ComboBox modeBox, voiceBox, chunkBox;
    juce::TextButton reloadButton { "Recargar" };
    juce::Slider pitchSlider;
    juce::Label statusLabel, metersLabel, tradeoffLabel;

    std::unique_ptr<ComboAttachment> modeAttachment, chunkAttachment;
    std::unique_ptr<SliderAttachment> pitchAttachment;

    juce::Array<juce::File> voices;
    int64_t lastPlayed = 0;
    int64_t lastLost = 0;
    double recentLostPercent = 0.0;
    int ticks = 0;
};

} // namespace mv
