#pragma once

#include "IdentityPanel.h"
#include "PresetBar.h"
#include "SpectrumView.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace mv
{
class VoiceModProcessor;

/**
    La ventana: el panel del Modo Identidad arriba, el laboratorio en medio
    (SpectrumView y sus controles), los presets y los seis controles del Modo
    Cuerpo debajo, y al pie el botón de pánico (también con Esc), el aviso de
    fallo del limitador o de entrada saturada y la carga de processBlock.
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
    SpectrumView spectrumView;

    LabelledSlider pitch, formant, breath, jitter, dryWet, gain;
    LabelledSlider cepstralOrder; // laboratorio: dónde se corta fuente / filtro
    juce::ToggleButton phaseLockingButton { "Bloqueo de fase" };
    std::unique_ptr<ButtonAttachment> phaseLockingAttachment;
    juce::ComboBox fftSizeBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> fftSizeAttachment;

    PresetBar presetBar;

    juce::TextButton panicButton { "PANICO" };
    std::unique_ptr<ButtonAttachment> panicAttachment;

    // Invisible salvo que haya algo que avisar; al pulsarlo se borra el aviso.
    juce::TextButton failureButton;

    // Carga de processBlock frente a su presupuesto y xruns (FR-28).
    juce::Label loadLabel;
    int64_t shownXruns = 0;
    int xrunAlarmTicks = 0;

    // Sin una ventana de tooltips, JUCE no enseña ninguno.
    juce::SharedResourcePointer<juce::TooltipWindow> tooltips;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoiceModEditor)
};

} // namespace mv
