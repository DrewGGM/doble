#include "ParameterLayout.h"

namespace mv
{
namespace
{
using APVTS = juce::AudioProcessorValueTreeState;

// Rangos del PRD (FR-13 a FR-17). Cambiarlos cambia lo que significa un
// preset guardado: se tocan sólo con una razón escrita.
constexpr float kShiftSemitones = 12.0f;
constexpr float kPercentMax = 100.0f;
constexpr float kGainMinDb = -24.0f;
constexpr float kGainMaxDb = 12.0f;
constexpr float kFineStep = 0.1f;

void addFloat (APVTS::ParameterLayout& layout,
               const char* id,
               const char* name,
               juce::NormalisableRange<float> range,
               float defaultValue,
               const char* unit)
{
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { id, kParameterLayoutVersion }, name, range, defaultValue,
        juce::AudioParameterFloatAttributes().withLabel (unit)));
}
} // namespace

APVTS::ParameterLayout createParameterLayout()
{
    APVTS::ParameterLayout layout;
    const juce::NormalisableRange<float> semitones { -kShiftSemitones, kShiftSemitones, kFineStep };
    const juce::NormalisableRange<float> percent { 0.0f, kPercentMax, kFineStep };

    // ── LA FUENTE — lo que hacen las cuerdas vocales ──────────────────
    addFloat (layout, ParamID::pitchShift, "Tono", semitones, 0.0f, "st");
    addFloat (layout, ParamID::breath, "Aliento", percent, 0.0f, "%");
    addFloat (layout, ParamID::jitter, "Micro-variacion", percent, 0.0f, "%");

    // ── EL FILTRO — lo que hace el tracto vocal ───────────────────────
    addFloat (layout, ParamID::formantShift, "Formantes", semitones, 0.0f, "st");

    // ── Salida ────────────────────────────────────────────────────────
    addFloat (layout, ParamID::dryWet, "Mezcla", percent, kPercentMax, "%");
    addFloat (layout, ParamID::outputGain, "Volumen", { kGainMinDb, kGainMaxDb, kFineStep }, 0.0f,
              "dB");

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamID::panic, kParameterLayoutVersion }, "Panico", false));

    return layout;
}

} // namespace mv
