#include "IdentityPanel.h"
#include "plugin/VoiceModProcessor.h"

#if JucePlugin_Build_Standalone
// El holder del standalone da acceso al dispositivo de audio, para mostrar
// su latencia junto a la del modo.
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

namespace mv
{
namespace
{
const juce::Colour kInk { 0xff191627 };
const juce::Colour kAlarm { 0xffa3282e };
const juce::Colour kOk { 0xff2e6b3a };

constexpr int kRefreshHz = 5;
constexpr float kHintAlpha = 0.6f;
constexpr int kRowHeight = 26;
constexpr int kLabelWidth = 90;
constexpr int kGap = 6;
constexpr int kReloadWidth = 90;
constexpr int kSliderBoxWidth = 64;
// Los perdidos se cuentan por ventanas de unos segundos: el acumulado desde
// el arranque esconde un mal momento reciente.
constexpr int kLostWindowTicks = 2 * kRefreshHz;

juce::String processText (InferenceBridge::ProcessState state)
{
    switch (state)
    {
        case InferenceBridge::ProcessState::stopped:
            return "inactivo (Modo Cuerpo)";
        case InferenceBridge::ProcessState::notInstalled:
            return "doble-infer no instalado: ver README";
        case InferenceBridge::ProcessState::starting:
            return "arrancando doble-infer...";
        case InferenceBridge::ProcessState::running:
            return "doble-infer en marcha";
        case InferenceBridge::ProcessState::restarting:
            return "doble-infer se cayo: reintentando";
    }
    return {};
}
} // namespace

IdentityPanel::IdentityPanel (VoiceModProcessor& p)
    : processor (p)
{
    for (auto* label : { &modeLabel, &voiceLabel, &pitchLabel, &chunkLabel })
    {
        label->setColour (juce::Label::textColourId, kInk);
        addAndMakeVisible (*label);
    }

    modeBox.addItemList ({ "Cuerpo (DSP, <= 35 ms)", "Identidad (neuronal)" }, 1);
    chunkBox.addItemList (processor.apvts.getParameter (ParamID::chunkMs)->getAllValueStrings(), 1);
    for (auto* box : { &modeBox, &voiceBox, &chunkBox })
        addAndMakeVisible (*box);
    modeAttachment = std::make_unique<ComboAttachment> (processor.apvts, ParamID::mode, modeBox);
    chunkAttachment =
        std::make_unique<ComboAttachment> (processor.apvts, ParamID::chunkMs, chunkBox);

    voiceBox.onChange = [this]
    {
        const int index = voiceBox.getSelectedItemIndex();
        if (juce::isPositiveAndBelow (index, voices.size()))
            processor.getIdentity().selectVoice (voices[index]);
    };
    reloadButton.onClick = [this] { refreshVoices(); };
    addAndMakeVisible (reloadButton);

    pitchSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    pitchSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, kSliderBoxWidth, kRowHeight);
    pitchSlider.setColour (juce::Slider::textBoxTextColourId, kInk);
    pitchSlider.setTooltip ("Acerca tu F0 al de la voz del modelo antes de inferir");
    addAndMakeVisible (pitchSlider);
    pitchAttachment =
        std::make_unique<SliderAttachment> (processor.apvts, ParamID::identityPitch, pitchSlider);

    tradeoffLabel.setText ("Chunk menor = menos latencia y mas artefactos; mayor = al reves.",
                           juce::dontSendNotification);
    tradeoffLabel.setColour (juce::Label::textColourId, kInk.withAlpha (kHintAlpha));
    metersLabel.setColour (juce::Label::textColourId, kInk);
    for (auto* label : { &statusLabel, &metersLabel, &tradeoffLabel })
        addAndMakeVisible (*label);

    refreshVoices();
    timerCallback();
    startTimerHz (kRefreshHz);
}

IdentityPanel::~IdentityPanel() { stopTimer(); }

void IdentityPanel::refreshVoices()
{
    voices = processor.getIdentity().listVoices();
    const auto selected = processor.getIdentity().getSelectedVoice();

    voiceBox.clear (juce::dontSendNotification);
    for (int i = 0; i < voices.size(); ++i)
        voiceBox.addItem (voices[i].getFileNameWithoutExtension(), i + 1);
    voiceBox.setSelectedItemIndex (voices.indexOf (selected), juce::dontSendNotification);
    voiceBox.setTextWhenNoChoicesAvailable (
        "sin voces en " + IdentityController::getVoicesDirectory().getFullPathName());
}

void IdentityPanel::timerCallback()
{
    refreshStatus();
    refreshMeters();
}

void IdentityPanel::refreshStatus()
{
    auto& identity = processor.getIdentity();
    const auto snapshot = identity.getBridgeSnapshot();
    juce::String text = processText (snapshot.process);
    auto colour = kInk;

    const auto rate = identity.getSampleRate();
    if (identity.isIdentityMode() && rate > 0.0 && ! IdentityController::isSupportedRate (rate))
    {
        // FR-2: una tasa que no se puede procesar bien se dice, no se procesa mal.
        statusLabel.setText ("Tasa de " + juce::String (rate, 0)
                                 + " Hz no soportada en Modo Identidad: usa 44.1 o 48 kHz",
                             juce::dontSendNotification);
        statusLabel.setColour (juce::Label::textColourId, kAlarm);
        return;
    }

    if (snapshot.process == InferenceBridge::ProcessState::running)
    {
        text << " · " << juce::String (snapshot.infer.message);
        if (snapshot.infer.provider == shm::Provider::cpu)
        {
            // FR-40: caer a CPU no puede pasar desapercibido.
            text = "AVISO: la inferencia corre en CPU, no en la GPU. " + text;
            colour = kAlarm;
        }
        else if (snapshot.infer.provider == shm::Provider::cuda)
        {
            text << " · CUDA";
            colour = kOk;
        }
        if (snapshot.infer.state == shm::InferState::failed)
            colour = kAlarm;
    }
    else if (snapshot.process != InferenceBridge::ProcessState::stopped)
    {
        // Si el proceso anterior murió contando por qué, que se vea.
        if (! snapshot.lastExitMessage.empty())
            text << " · " << juce::String (snapshot.lastExitMessage);
        if (snapshot.process != InferenceBridge::ProcessState::starting)
            colour = kAlarm;
    }

    statusLabel.setText (text, juce::dontSendNotification);
    statusLabel.setColour (juce::Label::textColourId, colour);
}

void IdentityPanel::refreshMeters()
{
    auto& stream = processor.getEngine().getIdentityStream();
    const auto rate = processor.getIdentity().getSampleRate();
    if (rate <= 0.0)
        return;

    if (++ticks % kLostWindowTicks == 0)
    {
        const auto played = stream.getChunksPlayed() - lastPlayed;
        const auto lost = stream.getChunksLost() - lastLost;
        recentLostPercent =
            played > 0 ? 100.0 * static_cast<double> (lost) / static_cast<double> (played) : 0.0;
        lastPlayed = stream.getChunksPlayed();
        lastLost = stream.getChunksLost();
    }

    const auto layout = processor.getIdentity().getLayout();
    const auto ms = [rate] (int samples) { return static_cast<double> (samples) * 1000.0 / rate; };
    const auto snapshot = processor.getIdentity().getBridgeSnapshot();

    juce::String text;
    text << "Latencia " << juce::String (ms (layout.latency()), 0) << " ms (chunk "
         << juce::String (ms (layout.chunk), 0) << " + costura "
         << juce::String (ms (layout.crossfade), 0) << " + plazo "
         << juce::String (ms (layout.deadline), 0) << ")";
    if (const auto device = deviceLatencyMs(); device > 0.0)
        text << " + E/S ~" << juce::String (device, 1) << " ms";
    text << "  ·  inferencia " << juce::String (snapshot.inferenceMicros / 1000.0, 1)
         << " ms (ida y vuelta " << juce::String (snapshot.lastRoundTripMicros / 1000.0, 1) << ")"
         << "  ·  perdidos " << juce::String (recentLostPercent, 1) << " %"
         << "  ·  VRAM " << static_cast<int> (snapshot.infer.vramMiB) << " MiB";
    metersLabel.setText (text, juce::dontSendNotification);
}

double IdentityPanel::deviceLatencyMs() const
{
    // Lo que declara el driver más un buffer de entrada y otro de salida. Es
    // una estimación: la cifra real sólo la da la medida con bucle de
    // routing-windows.md.
#if JucePlugin_Build_Standalone
    if (auto* holder = juce::StandalonePluginHolder::getInstance())
        if (auto* device = holder->deviceManager.getCurrentAudioDevice())
            return 1000.0
                   * (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples()
                      + 2 * device->getCurrentBufferSizeSamples())
                   / device->getCurrentSampleRate();
#endif
    return 0.0;
}

void IdentityPanel::resized()
{
    auto area = getLocalBounds();
    const auto row = [&area]
    {
        auto r = area.removeFromTop (kRowHeight);
        area.removeFromTop (kGap);
        return r;
    };

    auto modeRow = row();
    modeLabel.setBounds (modeRow.removeFromLeft (kLabelWidth));
    modeBox.setBounds (modeRow);

    auto voiceRow = row();
    voiceLabel.setBounds (voiceRow.removeFromLeft (kLabelWidth));
    reloadButton.setBounds (voiceRow.removeFromRight (kReloadWidth));
    voiceBox.setBounds (voiceRow.withTrimmedRight (kGap));

    auto pitchRow = row();
    pitchLabel.setBounds (pitchRow.removeFromLeft (kLabelWidth));
    pitchSlider.setBounds (pitchRow);

    auto chunkRow = row();
    chunkLabel.setBounds (chunkRow.removeFromLeft (kLabelWidth));
    chunkBox.setBounds (chunkRow.removeFromLeft (kLabelWidth * 2));
    tradeoffLabel.setBounds (chunkRow.withTrimmedLeft (kGap));

    statusLabel.setBounds (row());
    metersLabel.setBounds (row());
}

} // namespace mv
