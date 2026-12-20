#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <map>
#include <optional>
#include <vector>

namespace mv
{
/**
    Presets en JSON (FR-29) y los cinco de fábrica (FR-30).

    Un preset es un nombre, una descripción de lo que hace acústicamente y
    el valor de cada parámetro de la voz, por su parameterID (el contrato de
    ParameterLayout.h). Cargar uno pone cada uno en su valor, o en su valor
    por defecto si el preset no lo trae: así un preset viejo sigue cargando
    cuando aparecen parámetros nuevos, y siempre suena igual. Un ID que ya no
    existe se ignora. Nunca viajan el pánico, el chunk, la trama, el tono
    previo ni el volumen (ADR-012).

        { "version": 1, "name": "...", "description": "...",
          "parameters": { "pitchShift": -5.0, "formantShift": -4.0, ... } }

    Los del usuario viven en %APPDATA%/Doble/presets, un .json cada uno.
*/
struct Preset
{
    static constexpr int kFormatVersion = 1;

    juce::String name;
    juce::String description;
    std::map<juce::String, float> values; // parameterID → valor en sus unidades

    /** Los parámetros actuales, con nombre y descripción. */
    static Preset capture (const juce::AudioProcessorValueTreeState& apvts,
                           const juce::String& name,
                           const juce::String& description);

    /** Lo aplica desde el hilo de mensajes, con gesto, como un usuario. */
    void applyTo (juce::AudioProcessorValueTreeState& apvts) const;

    juce::String toJson() const;

    /** nullopt si el texto no es un preset de Doble. */
    static std::optional<Preset> fromJson (const juce::String& json);

    /** Los cinco de fábrica, todos del Modo Cuerpo. */
    static const std::vector<Preset>& factory();

    /** %APPDATA%/Doble/presets. */
    static juce::File getUserDirectory();
};

} // namespace mv
