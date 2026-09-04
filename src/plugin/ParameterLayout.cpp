#include "ParameterLayout.h"

namespace mv
{
using APVTS = juce::AudioProcessorValueTreeState;

APVTS::ParameterLayout createParameterLayout()
{
    APVTS::ParameterLayout layout;

    // ── LA FUENTE — lo que hacen las cuerdas vocales ──────────────────
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamID::pitchShift, kParameterLayoutVersion },
        "Tono",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f },
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("st")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamID::breath, kParameterLayoutVersion },
        "Aliento",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f },
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamID::jitter, kParameterLayoutVersion },
        "Micro-variacion",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f },
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    // ── EL FILTRO — lo que hace el tracto vocal ───────────────────────
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamID::formantShift, kParameterLayoutVersion },
        "Formantes",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f },
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("st")));

    // ── Salida ────────────────────────────────────────────────────────
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamID::dryWet, kParameterLayoutVersion },
        "Mezcla",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f },
        100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamID::outputGain, kParameterLayoutVersion },
        "Volumen",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f },
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamID::panic, kParameterLayoutVersion },
        "Panico",
        false));

    return layout;
}

} // namespace mv
