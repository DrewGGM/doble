#include "PresetBar.h"

namespace mv
{
namespace
{
const juce::Colour kInk { 0xff191627 };
constexpr float kDescriptionAlpha = 0.7f;
constexpr float kDescriptionFontSize = 12.0f;
constexpr int kSelectorWidth = 170;
constexpr int kSaveWidth = 90;
constexpr int kGap = 8;
constexpr int kControlHeight = 28;
} // namespace

PresetBar::PresetBar (juce::AudioProcessorValueTreeState& state)
    : apvts (state)
{
    selector.setTextWhenNothingSelected ("Preset");
    selector.onChange = [this] { applySelected(); };
    addAndMakeVisible (selector);

    saveButton.setTooltip ("Guarda los controles actuales en %APPDATA%/Doble/presets");
    saveButton.onClick = [this] { save(); };
    addAndMakeVisible (saveButton);

    description.setColour (juce::Label::textColourId, kInk.withAlpha (kDescriptionAlpha));
    description.setFont (juce::FontOptions (kDescriptionFontSize));
    description.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (description);

    refresh();
}

void PresetBar::refresh()
{
    entries = Preset::factory();
    const auto factoryCount = entries.size();

    auto files = Preset::getUserDirectory().findChildFiles (juce::File::findFiles, false, "*.json");
    files.sort();
    for (const auto& file : files)
        if (auto preset = Preset::fromJson (file.loadFileAsString()))
        {
            if (preset->name.isEmpty())
                preset->name = file.getFileNameWithoutExtension();
            entries.push_back (std::move (*preset));
        }

    selector.clear (juce::dontSendNotification);
    description.setText ({}, juce::dontSendNotification);
    selector.addSectionHeading (juce::String::fromUTF8 ("De fábrica"));
    for (size_t i = 0; i < entries.size(); ++i)
    {
        if (i == factoryCount)
            selector.addSectionHeading ("Tuyos");
        selector.addItem (entries[i].name, static_cast<int> (i) + 1);
    }
}

void PresetBar::applySelected()
{
    const int index = selector.getSelectedId() - 1;
    if (index < 0 || index >= static_cast<int> (entries.size()))
        return;

    const auto& preset = entries[static_cast<size_t> (index)];
    preset.applyTo (apvts);
    description.setText (preset.name + ": " + preset.description, juce::dontSendNotification);
    // Sin selección, volver a elegir el mismo preset tras tocar los diales
    // lo vuelve a cargar: el selector sólo avisa cuando cambia.
    selector.setSelectedId (0, juce::dontSendNotification);
}

void PresetBar::save()
{
    const auto directory = Preset::getUserDirectory();
    directory.createDirectory();
    chooser = std::make_unique<juce::FileChooser> ("Guardar preset", directory, "*.json");

    constexpr int chooserFlags = juce::FileBrowserComponent::saveMode
                                 | juce::FileBrowserComponent::canSelectFiles
                                 | juce::FileBrowserComponent::warnAboutOverwriting;
    chooser->launchAsync (chooserFlags,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto chosen = fc.getResult();
                              if (chosen == juce::File())
                                  return;
                              const auto file = chosen.withFileExtension ("json");
                              const auto preset =
                                  Preset::capture (apvts, file.getFileNameWithoutExtension(), {});
                              if (file.replaceWithText (preset.toJson()))
                                  refresh();
                          });
}

void PresetBar::resized()
{
    auto area = getLocalBounds();
    selector.setBounds (area.removeFromLeft (kSelectorWidth).removeFromTop (kControlHeight));
    area.removeFromLeft (kGap);
    saveButton.setBounds (area.removeFromLeft (kSaveWidth).removeFromTop (kControlHeight));
    area.removeFromLeft (kGap);
    description.setBounds (area);
}

} // namespace mv
