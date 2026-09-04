#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace mv
{
class VoiceModProcessor;

/**
    UI mínima de M1: un slider por parámetro y el botón de pánico.

    En M3 llega SpectrumView, que es donde esto se convierte en el
    laboratorio: espectro en vivo, envolvente superpuesta, marcadores
    F1/F2/F3 y lectura de F0. Esa vista NO leerá el estado del motor
    directamente — consumirá un juce::AbstractFifo que llena el hilo de
    audio (ADR-004).
*/
class VoiceModEditor : public juce::AudioProcessorEditor
{
public:
    explicit VoiceModEditor (VoiceModProcessor&);
    ~VoiceModEditor() override = default;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct LabelledSlider
    {
        juce::Label  label;
        juce::Slider slider;
        std::unique_ptr<SliderAttachment> attachment;
    };

    void setUpSlider (LabelledSlider&, const juce::String& text, const char* paramID);

    VoiceModProcessor& processor;

    LabelledSlider pitch, formant, breath, jitter, dryWet, gain;

    juce::TextButton panicButton { "PANICO" };
    std::unique_ptr<ButtonAttachment> panicAttachment;

    juce::Label failureLabel;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoiceModEditor)
};

} // namespace mv
