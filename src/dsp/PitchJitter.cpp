#include "PitchJitter.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>

namespace mv
{
void PitchJitter::prepare (double framesPerSecond) noexcept
{
    framesPerSegment =
        std::max (1, static_cast<int> (std::lround (framesPerSecond / kBreakpointHz)));
    reset();
}

void PitchJitter::reset() noexcept
{
    random.reseed (kSeed);
    frame = 0;
    from = 0.0f;
    to = random.nextBipolar();
}

float PitchJitter::next (float depth) noexcept
{
    const float t = static_cast<float> (frame) / static_cast<float> (framesPerSegment);
    const float shape = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * t);
    const float value = from + (to - from) * shape;

    if (++frame == framesPerSegment)
    {
        frame = 0;
        from = to;
        to = random.nextBipolar();
    }
    return 1.0f + std::clamp (depth, 0.0f, 1.0f) * kMaxDeviation * value;
}

} // namespace mv
