#include "PresetLibrary.h"
#include "ParameterLayout.h"

#include <cmath>

namespace mv
{
namespace
{
const juce::Identifier kVersionKey { "version" };
const juce::Identifier kNameKey { "name" };
const juce::Identifier kDescriptionKey { "description" };
const juce::Identifier kParametersKey { "parameters" };

/** Lo que nunca viaja en un preset: el pánico; la configuración, que
    reinicia el proceso de inferencia (chunk) o cambia la latencia declarada
    al host (trama); el tono previo, que depende de tu voz y de cada modelo; y
    el volumen, que un preset no debe subir de golpe (§4.2). */
bool travelsInPresets (const juce::String& id)
{
    for (const auto* excluded : { ParamID::panic, ParamID::chunkMs, ParamID::fftSize,
                                  ParamID::identityPitch, ParamID::outputGain })
        if (id == excluded)
            return false;
    return true;
}

template <typename Visit>
void forEachPresetParameter (juce::AudioProcessor& processor, Visit visit)
{
    for (auto* parameter : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter))
            if (travelsInPresets (ranged->getParameterID()))
                visit (*ranged);
}

Preset makeFactory (const char* name, const char* description, std::map<juce::String, float> values)
{
    // Los de fábrica son del Modo Cuerpo: sin esto, el modo iría a su valor
    // por defecto, que es Identidad.
    values.emplace (ParamID::mode, 0.0f);
    return { juce::String::fromUTF8 (name), juce::String::fromUTF8 (description),
             std::move (values) };
}
} // namespace

Preset Preset::capture (const juce::AudioProcessorValueTreeState& apvts,
                        const juce::String& name,
                        const juce::String& description)
{
    Preset preset { name, description, {} };
    forEachPresetParameter (apvts.processor,
                            [&preset] (juce::RangedAudioParameter& parameter)
                            {
                                preset.values[parameter.getParameterID()] =
                                    parameter.convertFrom0to1 (parameter.getValue());
                            });
    return preset;
}

void Preset::applyTo (juce::AudioProcessorValueTreeState& apvts) const
{
    forEachPresetParameter (apvts.processor,
                            [this] (juce::RangedAudioParameter& parameter)
                            {
                                const auto found = values.find (parameter.getParameterID());
                                const float normalised =
                                    found != values.end() ? parameter.convertTo0to1 (found->second)
                                                          : parameter.getDefaultValue();
                                parameter.beginChangeGesture();
                                parameter.setValueNotifyingHost (normalised);
                                parameter.endChangeGesture();
                            });
}

juce::String Preset::toJson() const
{
    auto parameters = juce::DynamicObject::Ptr (new juce::DynamicObject());
    for (const auto& [id, value] : values)
        parameters->setProperty (id, value);

    auto root = juce::DynamicObject::Ptr (new juce::DynamicObject());
    root->setProperty (kVersionKey, kFormatVersion);
    root->setProperty (kNameKey, name);
    root->setProperty (kDescriptionKey, description);
    root->setProperty (kParametersKey, juce::var (parameters.get()));
    return juce::JSON::toString (juce::var (root.get()));
}

std::optional<Preset> Preset::fromJson (const juce::String& json)
{
    juce::var parsed;
    if (juce::JSON::parse (json, parsed).failed() || ! parsed.isObject())
        return std::nullopt;

    const auto version = parsed.getProperty (kVersionKey, {});
    const auto* parameters = parsed.getProperty (kParametersKey, {}).getDynamicObject();
    if (! version.isInt() || static_cast<int> (version) < 1
        || static_cast<int> (version) > kFormatVersion || parameters == nullptr)
        return std::nullopt;

    Preset preset { parsed.getProperty (kNameKey, {}).toString(),
                    parsed.getProperty (kDescriptionKey, {}).toString(),
                    {} };
    for (const auto& property : parameters->getProperties())
    {
        const auto& value = property.value;
        if ((value.isDouble() || value.isInt()) && std::isfinite (static_cast<double> (value)))
            preset.values[property.name.toString()] = static_cast<float> (value);
    }
    return preset;
}

const std::vector<Preset>& Preset::factory()
{
    static const std::vector<Preset> presets {
        makeFactory ("Gigante",
                     "Baja el tono 5 st y alarga el tracto vocal un 26 % (formantes −4 st): un "
                     "cuerpo grande, no un monstruo hueco. Algo de micro-variación para que no "
                     "suene a máquina.",
                     { { ParamID::pitchShift, -5.0f },
                       { ParamID::formantShift, -4.0f },
                       { ParamID::jitter, 25.0f } }),
        makeFactory ("Pequeño",
                     "Sube el tono 4 st y acorta el tracto vocal un 25 % (formantes +5 st): una "
                     "cabeza pequeña, con su vocal entera.",
                     { { ParamID::pitchShift, 4.0f }, { ParamID::formantShift, 5.0f } }),
        makeFactory ("Otro cuerpo",
                     "El mismo tono con un tracto vocal un 19 % más largo (formantes −3 st): sólo "
                     "cambia el filtro. Es la tesis del proyecto, para oírla.",
                     { { ParamID::formantShift, -3.0f } }),
        makeFactory ("Ardilla",
                     "Tono y formantes suben juntos 7 st, como en un cambiador de tono de los de "
                     "siempre: el efecto chipmunk que el Modo Cuerpo existe para evitar.",
                     { { ParamID::pitchShift, 7.0f }, { ParamID::formantShift, 7.0f } }),
        makeFactory ("Susurro",
                     "Las cuerdas vocales dejan de vibrar y sólo pasa aire por el tracto: no hay "
                     "F0, pero la vocal se sigue entendiendo.",
                     { { ParamID::breath, 100.0f } }),
    };
    return presets;
}

juce::File Preset::getUserDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Doble")
        .getChildFile ("presets");
}

} // namespace mv
