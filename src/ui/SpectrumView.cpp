#include "SpectrumView.h"
#include "dsp/SpectralEnvelope.h"
#include "plugin/VoiceModProcessor.h"

#include <algorithm>
#include <array>

namespace mv
{
namespace
{
const juce::Colour kInk { 0xff191627 };
const juce::Colour kFilter { 0xff2a6a88 };
const juce::Colour kPanel { 0xffebe7f1 };

constexpr int kRefreshHz = 30;
constexpr float kMaxHz = 5000.0f;         // F1-F3 de cualquier voz caben aquí
constexpr float kFloorDb = -90.0f;        // lo de abajo es ruido de fondo
constexpr float kFirstFormantHz = 200.0f; // por debajo sólo hay F0 y la inclinación
constexpr int kNumFormants = 3;
constexpr float kSpectrumAlpha = 0.35f;
constexpr float kOriginalAlpha = 0.45f;
constexpr float kCurveWidth = 2.0f;
constexpr float kThinWidth = 1.0f;
constexpr float kTextSize = 12.0f;
constexpr int kTextHeight = 16;
constexpr int kTextInset = 6;
constexpr int kLabelWidth = 80;
constexpr float kGridHz = 1000.0f;
constexpr float kGridAlpha = 0.12f;
} // namespace

SpectrumView::SpectrumView (VoiceModProcessor& p)
    : processor (p)
{
    startTimerHz (kRefreshHz);
}

SpectrumView::~SpectrumView() { stopTimer(); }

void SpectrumView::timerCallback()
{
    if (processor.getEngine().getSpectrum().pullLatest (frame))
    {
        hasFrame = frame.numBins > 1;
        repaint();
    }
}

float SpectrumView::xFor (float hz) const { return static_cast<float> (getWidth()) * hz / kMaxHz; }

float SpectrumView::yFor (float magnitude) const
{
    // 0 dB es un seno de amplitud 1: con Hann, su bin vale N/4.
    const float reference = static_cast<float> (frame.numBins - 1) / 2.0f;
    const float db = juce::Decibels::gainToDecibels (magnitude / reference, kFloorDb);
    return static_cast<float> (getHeight()) * db / kFloorDb;
}

juce::Path SpectrumView::curve (const std::vector<float>& bins, float binHz) const
{
    juce::Path path;
    const int last = std::min (frame.numBins - 1, static_cast<int> (kMaxHz / binHz) + 1);
    path.startNewSubPath (xFor (0.0f), yFor (bins[0]));
    for (int k = 1; k <= last; ++k)
        path.lineTo (xFor (static_cast<float> (k) * binHz), yFor (bins[static_cast<size_t> (k)]));
    return path;
}

juce::String SpectrumView::f0Text() const
{
    if (frame.f0 <= 0.0f)
        return juce::String (juce::CharPointer_UTF8 ("F0 \xe2\x80\x94"));

    // Lo que sale: en Cuerpo, el tono del phase vocoder; en Identidad, el
    // tono previo que se aplica antes de inferir (FR-42).
    const float ratio =
        processor.getIdentity().isIdentityMode()
            ? semitonesToRatio (
                  processor.apvts.getRawParameterValue (ParamID::identityPitch)->load())
            : frame.pitchRatio;
    return "F0 " + juce::String (juce::roundToInt (frame.f0)) + " Hz  ->  "
           + juce::String (juce::roundToInt (frame.f0 * ratio)) + " Hz";
}

void SpectrumView::paintFormants (juce::Graphics& g, float binHz) const
{
    std::array<int, kNumFormants> peaks {};
    const int found = SpectralEnvelope::findPeaks (frame.shiftedEnvelope.data(), frame.numBins,
                                                   static_cast<int> (kFirstFormantHz / binHz),
                                                   peaks.data(), kNumFormants);
    g.setFont (juce::FontOptions (kTextSize));
    for (int i = 0; i < found; ++i)
    {
        const float hz = static_cast<float> (peaks[static_cast<size_t> (i)]) * binHz;
        if (hz > kMaxHz)
            break;
        const float x = xFor (hz);
        g.setColour (kFilter);
        g.drawVerticalLine (juce::roundToInt (x), 0.0f, static_cast<float> (getHeight()));
        g.drawText ("F" + juce::String (i + 1) + " " + juce::String (juce::roundToInt (hz)),
                    juce::roundToInt (x) + kTextInset, kTextInset, kLabelWidth, kTextHeight,
                    juce::Justification::left);
    }
}

void SpectrumView::paint (juce::Graphics& g)
{
    g.fillAll (kPanel);

    // Una línea por kHz: las formantes de una voz adulta caen entre 0.3 y 4 kHz.
    g.setFont (juce::FontOptions (kTextSize));
    for (float hz = kGridHz; hz < kMaxHz; hz += kGridHz)
    {
        const int x = juce::roundToInt (xFor (hz));
        g.setColour (kInk.withAlpha (kGridAlpha));
        g.drawVerticalLine (x, 0.0f, static_cast<float> (getHeight()));
        g.setColour (kInk.withAlpha (kSpectrumAlpha));
        g.drawText (juce::String (juce::roundToInt (hz / kGridHz)) + " kHz", x + kTextInset,
                    getHeight() - kTextHeight - kTextInset, kLabelWidth, kTextHeight,
                    juce::Justification::left);
    }

    if (! hasFrame)
        return;

    const auto sampleRate = static_cast<float> (processor.getIdentity().getSampleRate());
    const float binHz = sampleRate / static_cast<float> (2 * (frame.numBins - 1));
    if (binHz <= 0.0f)
        return;

    g.setColour (kInk.withAlpha (kSpectrumAlpha));
    g.strokePath (curve (frame.spectrum, binHz), juce::PathStrokeType (kThinWidth));

    // La envolvente que sale; si las formantes se movieron, la de tu voz
    // queda debajo, fina, para ver cuánto.
    if (frame.shiftedEnvelope != frame.envelope)
    {
        g.setColour (kFilter.withAlpha (kOriginalAlpha));
        g.strokePath (curve (frame.envelope, binHz), juce::PathStrokeType (kThinWidth));
    }
    g.setColour (kFilter);
    g.strokePath (curve (frame.shiftedEnvelope, binHz), juce::PathStrokeType (kCurveWidth));

    paintFormants (g, binHz);

    g.setColour (kInk);
    g.setFont (juce::FontOptions (kTextSize).withStyle ("Bold"));
    g.drawText (f0Text(), getLocalBounds().reduced (kTextInset).removeFromTop (kTextHeight),
                juce::Justification::right);
}

} // namespace mv
