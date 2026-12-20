#pragma once

#include "IdentityPanel.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace mv
{
class VoiceModProcessor;

/**
    La ventana: el panel del Modo Identidad arriba, los seis controles del
    Modo Cuerpo debajo, el botón de pánico (también con Esc) y el aviso de
    fallo del limitador o de entrada saturada.

    En M3 llega SpectrumView, que es donde esto se convierte en el
    laboratorio: espectro en vivo, envolvente superpuesta, marcadores
    F1/F2/F3 y lectura de F0. Esa vista NO leerá el estado del motor
    directamente — consumirá un juce::AbstractFifo que llena el hilo de
    audio (ADR-004).
*/
class VoiceModEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit VoiceModEditor (VoiceModProcessor&);
    ~VoiceModEditor() override = default;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void timerCallback() override;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct LabelledSlider
    {
        juce::Label label;
        juce::Slider slider;
        std::unique_ptr<SliderAttachment> attachment;
    };

    void setUpSlider (LabelledSlider&, const juce::String& text, const char* paramID);

    VoiceModProcessor& processor;
    IdentityPanel identityPanel;

    LabelledSlider pitch, formant, breath, jitter, dryWet, gain;

    juce::TextButton panicButton { "PANICO" };
    std::unique_ptr<ButtonAttachment> panicAttachment;

    // Invisible salvo que haya algo que avisar; al pulsarlo se borra el aviso.
    juce::TextButton failureButton;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoiceModEditor)
};

} // namespace mv
