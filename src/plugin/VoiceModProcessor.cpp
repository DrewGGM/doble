#include "VoiceModProcessor.h"
#include "ui/VoiceModEditor.h"

#include <chrono>

namespace mv
{
VoiceModProcessor::VoiceModProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Entrada", juce::AudioChannelSet::mono(), true)
                                .withOutput ("Salida", juce::AudioChannelSet::mono(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout()),
      // Cacheados una vez, aquí. Nunca dentro de processBlock.
      pitchParam (apvts.getRawParameterValue (ParamID::pitchShift)),
      formantParam (apvts.getRawParameterValue (ParamID::formantShift)),
      breathParam (apvts.getRawParameterValue (ParamID::breath)),
      jitterParam (apvts.getRawParameterValue (ParamID::jitter)),
      dryWetParam (apvts.getRawParameterValue (ParamID::dryWet)),
      gainParam (apvts.getRawParameterValue (ParamID::outputGain)),
      panicParam (apvts.getRawParameterValue (ParamID::panic)),
      modeParam (apvts.getRawParameterValue (ParamID::mode)),
      cepstralOrderParam (apvts.getRawParameterValue (ParamID::cepstralOrder)),
      phaseLockingParam (apvts.getRawParameterValue (ParamID::phaseLocking)),
      identity (*this, engine, apvts)
{
}

void VoiceModProcessor::prepareToPlay (double sampleRate, int maxBlockSize)
{
    // Todo se reserva aquí. Después de esto, processBlock no asigna nunca.
    identity.prepare (sampleRate, maxBlockSize);
}

void VoiceModProcessor::releaseResources() {}

void VoiceModProcessor::reset()
{
    // El host llama a reset al parar y reanudar (VST3 setProcessing): sin
    // esto no habría rampa de entrada al volver (FR-23).
    engine.reset();
}

bool VoiceModProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Mono o estéreo, igual a la entrada y a la salida. El estéreo real es un
    // non-goal del PRD: se suma a mono y sale duplicado.
    const auto& in = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();

    if (in != out)
        return false;

    return in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
}

EngineParameters VoiceModProcessor::readParameters() const noexcept
{
    EngineParameters p;
    p.pitchRatio = semitonesToRatio (pitchParam->load());
    p.formantRatio = semitonesToRatio (formantParam->load());
    p.breath = breathParam->load() * 0.01f;
    p.jitter = jitterParam->load() * 0.01f;
    p.dryWet = dryWetParam->load() * 0.01f;
    p.outputGain = juce::Decibels::decibelsToGain (gainParam->load());
    p.panic = panicParam->load() > 0.5f;
    p.identityMix = modeParam->load() > 0.5f ? 1.0f : 0.0f;
    p.cepstralOrder = juce::roundToInt (cepstralOrderParam->load());
    p.phaseLocking = phaseLockingParam->load() > 0.5f;
    return p;
}

void VoiceModProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ignoreUnused (midi);

    // Snapshot del bloque: a partir de aquí los parámetros no cambian.
    process (buffer, readParameters());
}

void VoiceModProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                              juce::MidiBuffer& midi)
{
    juce::ignoreUnused (midi);

    // El bypass del host tiene que respetar la latencia declarada: sale el
    // seco retrasado por el mismo camino del modo activo.
    auto params = readParameters();
    params.bypass = true;
    process (buffer, params);
}

void VoiceModProcessor::process (juce::AudioBuffer<float>& buffer,
                                 const EngineParameters& params) noexcept
{
    // Denormales: sin esto, las colas que decaen hacia cero pueden costar
    // un orden de magnitud más de CPU en x86.
    juce::ScopedNoDenormals noDenormals;
    const auto started = std::chrono::steady_clock::now();

    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();

    for (int ch = 1; ch < numChannels; ++ch)
        buffer.addFrom (0, 0, buffer, ch, 0, numSamples);
    if (numChannels > 1)
        buffer.applyGain (0, 0, numSamples, 1.0f / static_cast<float> (numChannels));

    engine.process (buffer.getWritePointer (0), numSamples, params);

    for (int ch = 1; ch < numChannels; ++ch)
        buffer.copyFrom (ch, 0, buffer, 0, 0, numSamples);

    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    loadMeter.record (elapsed.count(), numSamples, identity.getSampleRate());
}

juce::AudioProcessorEditor* VoiceModProcessor::createEditor() { return new VoiceModEditor (*this); }

void VoiceModProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void VoiceModProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
            identity.voiceRestored();
        }
}

} // namespace mv

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new mv::VoiceModProcessor(); }
