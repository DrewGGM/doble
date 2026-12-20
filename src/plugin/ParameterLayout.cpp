#include "ParameterLayout.h"
#include "IdentityController.h"
#include "dsp/SpectralEnvelope.h"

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
// FR-42: acercar tu F0 al del modelo; dos octavas cubren hombre ↔ mujer ↔ niño.
constexpr float kIdentityPitchSemitones = 24.0f;
constexpr int kDefaultChunkIndex = 2; // 80 ms, ver IdentityController::kChunkChoicesMs
// FR-7: de una envolvente que sólo ve la inclinación a una que empieza a
// seguir los armónicos de las voces más agudas (ver dsp-notes, M3).
constexpr int kMinCepstralOrder = 10;
constexpr int kMaxCepstralOrder = 100;

void addFloat (APVTS::ParameterLayout& layout,
               const char* id,
               const char* name,
               const juce::NormalisableRange<float>& range,
               float defaultValue,
               const char* unit)
{
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { id, kFirstLayoutVersion }, name, range, defaultValue,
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
        juce::ParameterID { ParamID::panic, kFirstLayoutVersion }, "Panico", false));

    // ── Modo Identidad (layout v2) ────────────────────────────────────
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamID::mode, kIdentityLayoutVersion }, "Modo",
        juce::StringArray { "Cuerpo", "Identidad" }, 1));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamID::identityPitch, kIdentityLayoutVersion }, "Tono previo",
        juce::NormalisableRange<float> { -kIdentityPitchSemitones, kIdentityPitchSemitones,
                                         kFineStep },
        0.0f, juce::AudioParameterFloatAttributes().withLabel ("st")));

    juce::StringArray chunkNames;
    for (const int ms : IdentityController::kChunkChoicesMs)
        chunkNames.add (juce::String (ms) + " ms");
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamID::chunkMs, kIdentityLayoutVersion }, "Chunk", chunkNames,
        kDefaultChunkIndex));

    // ── Laboratorio del Modo Cuerpo (layout v3) ───────────────────────
    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { ParamID::cepstralOrder, kBodyLabLayoutVersion }, "Orden cepstral",
        kMinCepstralOrder, kMaxCepstralOrder, SpectralEnvelope::kDefaultCepstralOrder));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamID::phaseLocking, kBodyLabLayoutVersion }, "Bloqueo de fase",
        true));
    // ADR-003: N = 1024 por defecto; 2048 resuelve mejor una voz grave a cambio de 21 ms.
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamID::fftSize, kBodyLabLayoutVersion }, "Trama",
        juce::StringArray { "1024 (21 ms)", "2048 (43 ms)" }, 0));

    return layout;
}

} // namespace mv
