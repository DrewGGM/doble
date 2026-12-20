// El tramo que RtRules.cmake busca entre estas dos marcas, vacío.
EngineParameters VoiceModProcessor::readParameters() const noexcept { return {}; }

juce::AudioProcessorEditor* VoiceModProcessor::createEditor() { return nullptr; }
