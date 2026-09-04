#include "VoiceModEditor.h"
#include "plugin/VoiceModProcessor.h"

namespace mv
{
namespace
{
    // Los dos acentos del proyecto: la fuente y el filtro.
    const juce::Colour kSource { 0xffc9501c };
    const juce::Colour kFilter { 0xff2a6a88 };
    const juce::Colour kInk    { 0xff191627 };
    const juce::Colour kGround { 0xfff6f4f9 };
}

VoiceModEditor::VoiceModEditor (VoiceModProcessor& p)
    : juce::AudioProcessorEditor (&p), processor (p)
{
    setUpSlider (pitch,   "Tono",            ParamID::pitchShift);
    setUpSlider (formant, "Formantes",       ParamID::formantShift);
    setUpSlider (breath,  "Aliento",         ParamID::breath);
    setUpSlider (jitter,  "Micro-variacion", ParamID::jitter);
    setUpSlider (dryWet,  "Mezcla",          ParamID::dryWet);
    setUpSlider (gain,    "Volumen",         ParamID::outputGain);

    // Codificación de color: naranja = fuente, azul = filtro.
    pitch.slider  .setColour (juce::Slider::rotarySliderFillColourId, kSource);
    breath.slider .setColour (juce::Slider::rotarySliderFillColourId, kSource);
    jitter.slider .setColour (juce::Slider::rotarySliderFillColourId, kSource);
    formant.slider.setColour (juce::Slider::rotarySliderFillColourId, kFilter);

    panicButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xffa3282e));
    panicButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    addAndMakeVisible (panicButton);
    panicAttachment = std::make_unique<ButtonAttachment> (
        processor.apvts, ParamID::panic, panicButton);

    failureLabel.setText ({}, juce::dontSendNotification);
    failureLabel.setColour (juce::Label::textColourId, juce::Colour (0xffa3282e));
    failureLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (failureLabel);

    setSize (640, 320);
}

void VoiceModEditor::setUpSlider (LabelledSlider& s,
                                  const juce::String& text,
                                  const char* paramID)
{
    s.label.setText (text, juce::dontSendNotification);
    s.label.setJustificationType (juce::Justification::centred);
    s.label.setColour (juce::Label::textColourId, kInk);
    addAndMakeVisible (s.label);

    s.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    s.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, 18);
    addAndMakeVisible (s.slider);

    s.attachment = std::make_unique<SliderAttachment> (processor.apvts, paramID, s.slider);
}

void VoiceModEditor::paint (juce::Graphics& g)
{
    g.fillAll (kGround);

    g.setColour (kInk);
    g.setFont (juce::FontOptions (20.0f).withStyle ("Bold"));
    g.drawText ("Modulador de Voz", 16, 12, 300, 26, juce::Justification::left);

    g.setColour (kInk.withAlpha (0.55f));
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("naranja = fuente (cuerdas vocales)   ·   azul = filtro (tracto vocal)",
                16, 38, 520, 18, juce::Justification::left);

    // TODO(M3 · T3.2): aquí va SpectrumView — espectro, envolvente
    //                  superpuesta y marcadores F1/F2/F3.
}

void VoiceModEditor::resized()
{
    auto area = getLocalBounds().reduced (16);
    area.removeFromTop (48);                       // cabecera

    auto bottom = area.removeFromBottom (32);
    panicButton .setBounds (bottom.removeFromLeft (110));
    failureLabel.setBounds (bottom.reduced (8, 0));

    area.removeFromBottom (12);

    LabelledSlider* all[] { &pitch, &formant, &breath, &jitter, &dryWet, &gain };
    const int columnWidth = area.getWidth() / 6;

    for (auto* s : all)
    {
        auto column = area.removeFromLeft (columnWidth);
        s->label .setBounds (column.removeFromTop (20));
        s->slider.setBounds (column);
    }
}

} // namespace mv
