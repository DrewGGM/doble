#pragma once

#include "plugin/PresetLibrary.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace mv
{
/**
    La fila de presets: el selector (los cinco de fábrica y los tuyos de
    %APPDATA%/Doble/presets), el botón de guardar y la descripción de lo que
    hace acústicamente el preset elegido (FR-29, FR-30).
*/
class PresetBar : public juce::Component
{
public:
    explicit PresetBar (juce::AudioProcessorValueTreeState& apvts);
    ~PresetBar() override = default;

    void resized() override;

private:
    void refresh();
    void applySelected();
    void save();

    juce::AudioProcessorValueTreeState& apvts;
    std::vector<Preset> entries; // en el orden del selector, id = índice + 1

    juce::ComboBox selector;
    juce::TextButton saveButton { "Guardar..." };
    juce::Label description;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBar)
};

} // namespace mv
