#pragma once

#include "engine/SpectrumFifo.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mv
{
class VoiceModProcessor;

/**
    El laboratorio (M3): el espectro de tu voz en vivo, en dB, con la
    envolvente que estima el motor encima (FR-24), sus tres primeros picos
    marcados como F1, F2 y F3 (FR-26) y el F0 detectado junto al que sale
    tras el desplazamiento de tono (FR-25).

    No lee el estado del motor: recoge las tramas que el hilo de audio deja
    en SpectrumFifo (ADR-004). Funciona en los dos modos, porque el análisis
    del Modo Cuerpo corre siempre.
*/
class SpectrumView : public juce::Component, private juce::Timer
{
public:
    explicit SpectrumView (VoiceModProcessor&);
    ~SpectrumView() override = default;

    SpectrumView (const SpectrumView&) = delete;
    SpectrumView& operator= (const SpectrumView&) = delete;
    SpectrumView (SpectrumView&&) = delete;
    SpectrumView& operator= (SpectrumView&&) = delete;

    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    juce::Path curve (const std::vector<float>& bins, float binHz) const;
    float xFor (float hz) const;
    float yFor (float magnitude) const;
    juce::String f0Text() const;
    void paintFormants (juce::Graphics&, float binHz) const;

    VoiceModProcessor& processor;
    SpectrumFifo::Frame frame;
    bool hasFrame = false;
};

} // namespace mv
