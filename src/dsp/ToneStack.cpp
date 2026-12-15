#include "ToneStack.h"

#include <cmath>

ToneStack::ToneStack() = default;

float ToneStack::clampCombinedGainDb (float gainDb) noexcept
{
    // juce::jlimit() is NOT NaN-safe (see GitHub issue #14): both of its
    // internal comparisons evaluate false for NaN, so a NaN gain falls
    // through unchanged instead of being clamped, and would otherwise reach
    // makeLowShelf/makePeakFilter/makeHighShelf as-is - producing NaN filter
    // coefficients that poison this band's delay-line state. gainDb here is
    // a smoothed Bass/Mid/Treble value plus a fixed Tone Voice tilt, and the
    // smoothed value can itself be driven NaN by NaN host automation (see
    // TenebraeEngine.cpp's clampBelowNyquist() for the fuller writeup of the
    // same class of gap). Replacing NaN with 0 dB (no gain) before the
    // jlimit() call below closes it.
    if (std::isnan (gainDb))
        gainDb = 0.0f;

    return juce::jlimit (-combinedGainLimitDb, combinedGainLimitDb, gainDb);
}

void ToneStack::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate = spec.sampleRate;

    bassShelf.prepare (spec);
    midPeak.prepare (spec);
    trebleShelf.prepare (spec);

    bassDbSmoothed.reset (sampleRate, smoothingTimeSeconds);
    bassDbSmoothed.setCurrentAndTargetValue (lastBassDb + toneVoiceBassTiltDb[toneVoiceIndex]);
    midDbSmoothed.reset (sampleRate, smoothingTimeSeconds);
    midDbSmoothed.setCurrentAndTargetValue (lastMidDb + toneVoiceMidTiltDb[toneVoiceIndex]);
    trebleDbSmoothed.reset (sampleRate, smoothingTimeSeconds);
    trebleDbSmoothed.setCurrentAndTargetValue (lastTrebleDb + toneVoiceTrebleTiltDb[toneVoiceIndex]);

    reset();

    // Prime the filter coefficients immediately so the very first process()
    // call runs with correct, non-default coefficients rather than an
    // identity/uninitialised state. Includes the Tone Voice tilt so a
    // non-Flat voice selected before prepare() (e.g. restored from state) is
    // already reflected in the very first block's coefficients.
    *bassShelf.state = juce::dsp::IIR::ArrayCoefficients<float>::makeLowShelf (
        sampleRate, bassShelfFrequencyHz, shelfQ,
        juce::Decibels::decibelsToGain (clampCombinedGainDb (lastBassDb + toneVoiceBassTiltDb[toneVoiceIndex])));
    *midPeak.state = juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter (
        sampleRate, midPeakFrequencyHz, midPeakQ,
        juce::Decibels::decibelsToGain (clampCombinedGainDb (lastMidDb + toneVoiceMidTiltDb[toneVoiceIndex])));
    *trebleShelf.state = juce::dsp::IIR::ArrayCoefficients<float>::makeHighShelf (
        sampleRate, trebleShelfFrequencyHz, shelfQ,
        juce::Decibels::decibelsToGain (clampCombinedGainDb (lastTrebleDb + toneVoiceTrebleTiltDb[toneVoiceIndex])));
}

void ToneStack::reset()
{
    bassShelf.reset();
    midPeak.reset();
    trebleShelf.reset();
}

void ToneStack::setBassDb (float newBassDb)
{
    lastBassDb = newBassDb;
    bassDbSmoothed.setTargetValue (newBassDb + toneVoiceBassTiltDb[toneVoiceIndex]);
}

void ToneStack::setMidDb (float newMidDb)
{
    lastMidDb = newMidDb;
    midDbSmoothed.setTargetValue (newMidDb + toneVoiceMidTiltDb[toneVoiceIndex]);
}

void ToneStack::setTrebleDb (float newTrebleDb)
{
    lastTrebleDb = newTrebleDb;
    trebleDbSmoothed.setTargetValue (newTrebleDb + toneVoiceTrebleTiltDb[toneVoiceIndex]);
}

void ToneStack::setToneVoice (int newToneVoiceIndex)
{
    jassert (newToneVoiceIndex >= 0 && newToneVoiceIndex < 3);
    toneVoiceIndex = juce::jlimit (0, 2, newToneVoiceIndex);

    // The tilt ramps together with the band gains. A step here would run ahead
    // of the Level ramp on a preset change and overshoot both settings.
    setBassDb (lastBassDb);
    setMidDb (lastMidDb);
    setTrebleDb (lastTrebleDb);
}

void ToneStack::updateCoefficients (int numSamples)
{
    // Coefficient recomputation involves trig calls, so band gains are
    // smoothed and the filter coefficients re-derived once per block rather
    // than per sample. Each smoother carries the band knob plus the Tone Voice
    // tilt (see the header); the combined value is clamped here.
    const auto bassDb = clampCombinedGainDb (bassDbSmoothed.skip (numSamples));
    const auto midDb = clampCombinedGainDb (midDbSmoothed.skip (numSamples));
    const auto trebleDb = clampCombinedGainDb (trebleDbSmoothed.skip (numSamples));

    *bassShelf.state = juce::dsp::IIR::ArrayCoefficients<float>::makeLowShelf (
        sampleRate, bassShelfFrequencyHz, shelfQ, juce::Decibels::decibelsToGain (bassDb));
    *midPeak.state = juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter (
        sampleRate, midPeakFrequencyHz, midPeakQ, juce::Decibels::decibelsToGain (midDb));
    *trebleShelf.state = juce::dsp::IIR::ArrayCoefficients<float>::makeHighShelf (
        sampleRate, trebleShelfFrequencyHz, shelfQ, juce::Decibels::decibelsToGain (trebleDb));
}

void ToneStack::process (juce::dsp::ProcessContextReplacing<float>& context)
{
    bassShelf.process (context);
    midPeak.process (context);
    trebleShelf.process (context);
}
