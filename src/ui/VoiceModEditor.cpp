#include "VoiceModEditor.h"
#include "plugin/VoiceModProcessor.h"

#include <array>

namespace mv
{
namespace
{
// Los dos acentos del proyecto: la fuente y el filtro.
const juce::Colour kSource { 0xffc9501c };
const juce::Colour kFilter { 0xff2a6a88 };
const juce::Colour kInk { 0xff191627 };
const juce::Colour kGround { 0xfff6f4f9 };
const juce::Colour kAlarm { 0xffa3282e };
const juce::Colour kWarning { 0xffb06f00 };

constexpr int kIndicatorRefreshHz = 10;
constexpr int kXrunAlarmTicks = 5 * kIndicatorRefreshHz; // 5 s en rojo

// Geometría de la ventana, en píxeles.
constexpr int kWidth = 760;
constexpr int kHeight = 772;
constexpr int kIdentityHeight = 6 * 32;
constexpr int kSpectrumHeight = 180;
constexpr int kLabRowHeight = 28;
constexpr int kLabLabelWidth = 120;
constexpr int kLabToggleWidth = 150;
constexpr int kLabComboWidth = 130;
constexpr int kLabGap = 8;
constexpr int kSectionGap = 16;
constexpr int kMargin = 16;
constexpr int kHeaderHeight = 48;
constexpr int kTitleHeight = 26;
constexpr int kTitleTop = 12;
constexpr int kSubtitleTop = 38;
constexpr int kSubtitleHeight = 18;
constexpr int kTextWidth = 520;
constexpr int kFooterHeight = 32;
constexpr int kFooterGap = 12;
constexpr int kPanicWidth = 110;
constexpr int kLoadWidth = 240;
constexpr int kPresetRowHeight = 44;
constexpr int kSliderLabelHeight = 20;
constexpr int kValueBoxWidth = 72;
constexpr int kValueBoxHeight = 18;
constexpr float kTitleFontSize = 20.0f;
constexpr float kSubtitleFontSize = 12.0f;
constexpr float kSubtitleAlpha = 0.55f;
} // namespace

VoiceModEditor::VoiceModEditor (VoiceModProcessor& p)
    : juce::AudioProcessorEditor (&p),
      processor (p),
      identityPanel (p),
      spectrumView (p),
      presetBar (p.apvts)
{
    addAndMakeVisible (identityPanel);
    addAndMakeVisible (spectrumView);
    addAndMakeVisible (presetBar);

    setUpSlider (pitch, "Tono", ParamID::pitchShift);
    setUpSlider (formant, "Formantes", ParamID::formantShift);
    setUpSlider (breath, "Aliento", ParamID::breath);
    setUpSlider (jitter, "Micro-variacion", ParamID::jitter);
    setUpSlider (dryWet, "Mezcla", ParamID::dryWet);
    setUpSlider (gain, "Volumen", ParamID::outputGain);
    setUpSlider (cepstralOrder, "Orden cepstral", ParamID::cepstralOrder);
    cepstralOrder.slider.setSliderStyle (juce::Slider::LinearHorizontal);
    cepstralOrder.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, kValueBoxWidth,
                                          kValueBoxHeight);
    cepstralOrder.slider.setTooltip (
        "Coeficientes que forman la envolvente: pocos la alisan, muchos siguen los armonicos");
    cepstralOrder.label.setJustificationType (juce::Justification::centredLeft);

    phaseLockingButton.setColour (juce::ToggleButton::textColourId, kInk);
    phaseLockingButton.setColour (juce::ToggleButton::tickColourId, kSource);
    phaseLockingButton.setColour (juce::ToggleButton::tickDisabledColourId, kInk);
    phaseLockingButton.setTooltip ("Apagalo para oir la phasiness que quita (experimento de M4)");
    addAndMakeVisible (phaseLockingButton);

    fftSizeBox.addItemList (processor.apvts.getParameter (ParamID::fftSize)->getAllValueStrings(),
                            1);
    fftSizeBox.setTooltip ("Trama de la STFT: 2048 separa mejor los armonicos de una voz grave");
    addAndMakeVisible (fftSizeBox);
    fftSizeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.apvts, ParamID::fftSize, fftSizeBox);
    phaseLockingAttachment = std::make_unique<ButtonAttachment> (
        processor.apvts, ParamID::phaseLocking, phaseLockingButton);

    // Codificación de color: naranja = fuente, azul = filtro.
    pitch.slider.setColour (juce::Slider::rotarySliderFillColourId, kSource);
    breath.slider.setColour (juce::Slider::rotarySliderFillColourId, kSource);
    jitter.slider.setColour (juce::Slider::rotarySliderFillColourId, kSource);
    breath.slider.setTooltip ("Aire que pasa sin hacer vibrar las cuerdas: al 100 % es un susurro");
    jitter.slider.setTooltip (
        "El F0 se pasea despacio, hasta un 2 %: una voz viva nunca esta quieta");
    formant.slider.setColour (juce::Slider::rotarySliderFillColourId, kFilter);

    // El pánico es un parámetro booleano: sin clickingTogglesState el
    // botón nunca cambiaría de estado y la ButtonAttachment no lo vería.
    panicButton.setClickingTogglesState (true);
    panicButton.setColour (juce::TextButton::buttonColourId, kAlarm);
    panicButton.setColour (juce::TextButton::buttonOnColourId, kAlarm.darker());
    panicButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    panicButton.setTooltip ("Silencia la salida al instante. Atajo: Esc");
    addAndMakeVisible (panicButton);
    panicAttachment =
        std::make_unique<ButtonAttachment> (processor.apvts, ParamID::panic, panicButton);

    failureButton.setColour (juce::TextButton::buttonColourId, kAlarm);
    failureButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    failureButton.onClick = [this]
    {
        processor.getEngine().clearFailure();
        processor.getEngine().clearInputClip();
    };
    addChildComponent (failureButton);

    loadLabel.setJustificationType (juce::Justification::centredRight);
    loadLabel.setTooltip (
        "Lo que tarda el bloque mas caro frente a lo que dura. Por encima del 70 % se pone ambar; "
        "por encima del 100 % es un corte (xrun) y se cuenta");
    addAndMakeVisible (loadLabel);

    setWantsKeyboardFocus (true);
    setSize (kWidth, kHeight);
    startTimerHz (kIndicatorRefreshHz);
}

bool VoiceModEditor::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey)
        return false;

    if (auto* panic = processor.apvts.getParameter (ParamID::panic))
    {
        // Con gesto, para que el host lo registre como un cambio del usuario.
        panic->beginChangeGesture();
        panic->setValueNotifyingHost (panic->getValue() < 0.5f ? 1.0f : 0.0f);
        panic->endChangeGesture();
    }
    return true;
}

void VoiceModEditor::timerCallback()
{
    const auto& engine = processor.getEngine();
    juce::String warning;

    if (engine.hasFailed())
        warning << "FALLO: " << engine.getFailureCount() << " bloque(s) con NaN/Inf silenciados. ";
    if (engine.hasInputClipped())
        warning << "Entrada saturada: baja la ganancia del micro. ";

    failureButton.setVisible (warning.isNotEmpty());
    if (warning.isNotEmpty())
        failureButton.setButtonText (warning + "(clic para borrar)");

    auto& meter = processor.getLoadMeter();
    const auto peak = meter.takePeak();
    const auto xruns = meter.getXruns();
    loadLabel.setText ("Carga " + juce::String (juce::roundToInt (100.0f * peak.load)) + " % ("
                           + juce::String (juce::roundToInt (peak.micros))
                           + juce::String::fromUTF8 (" µs)  xruns ") + juce::String (xruns),
                       juce::dontSendNotification);
    // El rojo dura unos segundos tras cada xrun nuevo; el contador sigue a la
    // vista, pero un bloque lento al arrancar no tapa el ámbar para siempre.
    if (xruns > shownXruns)
        xrunAlarmTicks = kXrunAlarmTicks;
    shownXruns = xruns;
    if (xrunAlarmTicks > 0)
        --xrunAlarmTicks;
    loadLabel.setColour (juce::Label::textColourId, xrunAlarmTicks > 0                    ? kAlarm
                                                    : peak.load > LoadMeter::kWarningLoad ? kWarning
                                                                                          : kInk);
}

void VoiceModEditor::setUpSlider (LabelledSlider& s, const juce::String& text, const char* paramID)
{
    s.label.setText (text, juce::dontSendNotification);
    s.label.setJustificationType (juce::Justification::centred);
    s.label.setColour (juce::Label::textColourId, kInk);
    addAndMakeVisible (s.label);

    s.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    s.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, kValueBoxWidth, kValueBoxHeight);
    s.slider.setColour (juce::Slider::textBoxTextColourId, kInk);
    addAndMakeVisible (s.slider);

    s.attachment = std::make_unique<SliderAttachment> (processor.apvts, paramID, s.slider);
}

void VoiceModEditor::paint (juce::Graphics& g)
{
    g.fillAll (kGround);

    g.setColour (kInk);
    g.setFont (juce::FontOptions (kTitleFontSize).withStyle ("Bold"));
    g.drawText ("Doble", kMargin, kTitleTop, kTextWidth, kTitleHeight, juce::Justification::left);

    g.setColour (kInk.withAlpha (kSubtitleAlpha));
    g.setFont (juce::FontOptions (kSubtitleFontSize));
    // fromUTF8: el constructor de juce::String desde const char* lee Latin-1.
    g.drawText (
        juce::String::fromUTF8 (
            "Identidad: suena como otra persona  ·  Cuerpo: naranja = fuente, azul = filtro"),
        kMargin, kSubtitleTop, kTextWidth, kSubtitleHeight, juce::Justification::left);
}

void VoiceModEditor::resized()
{
    auto area = getLocalBounds().reduced (kMargin);
    area.removeFromTop (kHeaderHeight);

    auto bottom = area.removeFromBottom (kFooterHeight);
    panicButton.setBounds (bottom.removeFromLeft (kPanicWidth));
    loadLabel.setBounds (bottom.removeFromRight (kLoadWidth));
    failureButton.setBounds (bottom.reduced (8, 0));

    area.removeFromBottom (kFooterGap);

    identityPanel.setBounds (area.removeFromTop (kIdentityHeight));
    area.removeFromTop (kSectionGap);

    spectrumView.setBounds (area.removeFromTop (kSpectrumHeight));
    area.removeFromTop (kLabGap);
    auto lab = area.removeFromTop (kLabRowHeight);
    fftSizeBox.setBounds (lab.removeFromRight (kLabComboWidth));
    lab.removeFromRight (kLabGap);
    phaseLockingButton.setBounds (lab.removeFromRight (kLabToggleWidth));
    cepstralOrder.label.setBounds (lab.removeFromLeft (kLabLabelWidth));
    cepstralOrder.slider.setBounds (lab);
    area.removeFromTop (kSectionGap);

    presetBar.setBounds (area.removeFromTop (kPresetRowHeight));
    area.removeFromTop (kLabGap);

    const std::array<LabelledSlider*, 6> all { &pitch, &formant, &breath, &jitter, &dryWet, &gain };
    const int columnWidth = area.getWidth() / static_cast<int> (all.size());

    for (auto* s : all)
    {
        auto column = area.removeFromLeft (columnWidth);
        s->label.setBounds (column.removeFromTop (kSliderLabelHeight));
        s->slider.setBounds (column);
    }
}

} // namespace mv
