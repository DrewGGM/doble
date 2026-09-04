#include "VoiceModProcessor.h"
#include "ui/VoiceModEditor.h"

namespace mv
{
VoiceModProcessor::VoiceModProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput  ("Entrada", juce::AudioChannelSet::mono(), true)
                                .withOutput ("Salida",  juce::AudioChannelSet::mono(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    // Cacheados una vez, aquí. Nunca dentro de processBlock.
    pitchParam   = apvts.getRawParameterValue (ParamID::pitchShift);
    formantParam = apvts.getRawParameterValue (ParamID::formantShift);
    breathParam  = apvts.getRawParameterValue (ParamID::breath);
    jitterParam  = apvts.getRawParameterValue (ParamID::jitter);
    dryWetParam  = apvts.getRawParameterValue (ParamID::dryWet);
    gainParam    = apvts.getRawParameterValue (ParamID::outputGain);
    panicParam   = apvts.getRawParameterValue (ParamID::panic);
}

void VoiceModProcessor::prepareToPlay (double sampleRate, int maxBlockSize)
{
    // Todo se reserva aquí. Después de esto, processBlock no asigna nunca.
    engine.prepare (sampleRate, maxBlockSize);
    setLatencySamples (engine.getLatencySamples());
}

bool VoiceModProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Mono in → mono out. El estéreo real es un non-goal explícito del PRD.
    const auto& in  = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();

    if (in != out)
        return false;

    return in == juce::AudioChannelSet::mono()
        || in == juce::AudioChannelSet::stereo();
}

EngineParameters VoiceModProcessor::readParameters() const noexcept
{
    EngineParameters p;
    p.pitchRatio   = semitonesToRatio (pitchParam->load());
    p.formantRatio = semitonesToRatio (formantParam->load());
    p.breath       = breathParam->load() * 0.01f;
    p.jitter       = jitterParam->load() * 0.01f;
    p.dryWet       = dryWetParam->load() * 0.01f;
    p.outputGain   = juce::Decibels::decibelsToGain (gainParam->load());
    p.panic        = panicParam->load() > 0.5f;
    return p;
}

void VoiceModProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                      juce::MidiBuffer& midi)
{
    juce::ignoreUnused (midi);

    // Denormales: sin esto, las colas que decaen hacia cero pueden costar
    // un orden de magnitud más de CPU en x86.
    juce::ScopedNoDenormals noDenormals;

    // Snapshot del bloque: a partir de aquí los parámetros no cambian.
    const auto params = readParameters();

    const int numSamples = buffer.getNumSamples();

    // Mono: si llegan dos canales, se procesa el primero y se copia.
    engine.process (buffer.getWritePointer (0), numSamples, params);

    for (int ch = 1; ch < buffer.getNumChannels(); ++ch)
        buffer.copyFrom (ch, 0, buffer, 0, 0, numSamples);
}

juce::AudioProcessorEditor* VoiceModProcessor::createEditor()
{
    return new VoiceModEditor (*this);
}

void VoiceModProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void VoiceModProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

} // namespace mv

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new mv::VoiceModProcessor();
}
