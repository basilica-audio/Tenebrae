#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>

// Does the gate close between notes on a realistic DI? A guitar DI has a noise
// floor around -70 dBFS; the Default preset must mute it, whatever the Gain.

namespace
{
    // Plays notes (a decaying 110 Hz tone starting at -20 dBFS) over a -70 dBFS
    // rms noise floor, and returns the output rms in dBFS over the last
    // `tailSeconds` of the final gap.
    double gapLevelDb (TenebraeAudioProcessor& processor, double tailSeconds)
    {
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 512;
        constexpr int noteBlocks = 94;  // ~1.0 s
        constexpr int gapBlocks = 94;
        constexpr int cycles = 3;

        processor.prepareToPlay (sampleRate, blockSize);

        std::mt19937 engine (0x6A7Eu);
        const auto noiseAmplitude = static_cast<float> (std::pow (10.0, -70.0 / 20.0) * std::sqrt (3.0));
        std::uniform_real_distribution<float> noise (-noiseAmplitude, noiseAmplitude);

        juce::AudioBuffer<float> block (2, blockSize);
        juce::MidiBuffer midi;
        juce::AudioBuffer<float> tail (2, 0);
        const auto tailBlocks = static_cast<int> (tailSeconds * sampleRate / blockSize);
        long position = 0;

        for (int cycle = 0; cycle < cycles; ++cycle)
        {
            for (int b = 0; b < noteBlocks + gapBlocks; ++b)
            {
                const bool note = b < noteBlocks;

                for (int i = 0; i < blockSize; ++i, ++position)
                {
                    const auto t = static_cast<double> (b * blockSize + i) / sampleRate;
                    const auto tone = note ? 0.1 * std::exp (-t * 2.0)
                                                 * std::sin (juce::MathConstants<double>::twoPi * 110.0 * t)
                                           : 0.0;
                    const auto value = static_cast<float> (tone) + noise (engine);
                    block.setSample (0, i, value);
                    block.setSample (1, i, value);
                }

                processor.processBlock (block, midi);

                const bool lastGap = cycle == cycles - 1 && b >= noteBlocks + gapBlocks - tailBlocks;

                if (lastGap)
                {
                    const auto old = tail.getNumSamples();
                    tail.setSize (2, old + blockSize, true);
                    for (int c = 0; c < 2; ++c)
                        tail.copyFrom (c, old, block, c, 0, blockSize);
                }
            }
        }

        return juce::Decibels::gainToDecibels (static_cast<float> (TestHelpers::rms (tail)), -200.0f);
    }
}

TEST_CASE ("The Default preset mutes the noise floor between notes", "[gate][preset]")
{
    TenebraeAudioProcessor processor;
    REQUIRE (processor.presetManager.loadPreset ("Default"));

    const auto after = gapLevelDb (processor, 0.5);
    INFO ("Default preset, gap output: " << after << " dBFS");
    CHECK (after < -80.0);

    // For the PR: the same programme with the old Post key at -48 dB.
    TenebraeAudioProcessor old;
    REQUIRE (old.presetManager.loadPreset ("Default"));
    old.apvts.getParameter (ParamIDs::gateKey)->setValueNotifyingHost (0.0f);
    old.apvts.getParameter (ParamIDs::gateThreshold)
        ->setValueNotifyingHost (old.apvts.getParameter (ParamIDs::gateThreshold)->convertTo0to1 (-48.0f));
    old.apvts.getParameter (ParamIDs::gateHysteresis)->setValueNotifyingHost (0.0f);
    WARN ("Before (Post key, -48 dB): " << gapLevelDb (old, 0.5) << " dBFS; after: " << after << " dBFS");
}
