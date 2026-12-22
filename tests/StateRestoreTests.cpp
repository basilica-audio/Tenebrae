#include "PluginProcessor.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>

// Does a saved session restore the sound? A preset loaded through the preset
// path is rendered, its state is saved and restored into a fresh processor
// (before and after prepareToPlay), and the renders must agree.

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int warmupBlocks = 47;   // ~0.5 s: lets parameter ramps and filters settle
    constexpr int measuredBlocks = 47;

    // DI-like programme: decaying 110 Hz note with a partial, over a noise floor.
    // Deterministic: the same call always produces the same samples.
    juce::AudioBuffer<float> makeProgramme (int numBlocks)
    {
        juce::AudioBuffer<float> programme (2, numBlocks * blockSize);
        std::mt19937 engine (0x57A7u);
        std::uniform_real_distribution<float> noise (-0.0005f, 0.0005f);

        for (int i = 0; i < programme.getNumSamples(); ++i)
        {
            const auto t = i / sampleRate;
            const auto env = std::exp (-std::fmod (t, 0.5) * 3.0);
            const auto tone = 0.15 * env * std::sin (juce::MathConstants<double>::twoPi * 110.0 * t)
                            + 0.04 * env * std::sin (juce::MathConstants<double>::twoPi * 1210.0 * t);
            const auto value = static_cast<float> (tone) + noise (engine);
            programme.setSample (0, i, value);
            programme.setSample (1, i, value);
        }

        return programme;
    }

    // Plays the programme and returns only the measured part.
    juce::AudioBuffer<float> render (TenebraeAudioProcessor& processor)
    {
        const auto programme = makeProgramme (warmupBlocks + measuredBlocks);
        juce::AudioBuffer<float> measured (2, measuredBlocks * blockSize);
        juce::AudioBuffer<float> block (2, blockSize);
        juce::MidiBuffer midi;

        for (int b = 0; b < warmupBlocks + measuredBlocks; ++b)
        {
            for (int c = 0; c < 2; ++c)
                block.copyFrom (c, 0, programme, c, b * blockSize, blockSize);

            processor.processBlock (block, midi);

            if (b >= warmupBlocks)
                for (int c = 0; c < 2; ++c)
                    measured.copyFrom (c, (b - warmupBlocks) * blockSize, block, c, 0, blockSize);
        }

        return measured;
    }

    double residualDb (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        juce::AudioBuffer<float> difference (a.getNumChannels(), a.getNumSamples());

        for (int c = 0; c < a.getNumChannels(); ++c)
            for (int i = 0; i < a.getNumSamples(); ++i)
                difference.setSample (c, i, a.getSample (c, i) - b.getSample (c, i));

        const auto reference = TestHelpers::rms (a);
        const auto residual = TestHelpers::rms (difference);
        return 20.0 * std::log10 (std::max (residual, 1.0e-12) / std::max (reference, 1.0e-12));
    }

    juce::MemoryBlock saveState (TenebraeAudioProcessor& processor)
    {
        juce::MemoryBlock state;
        processor.getStateInformation (state);
        return state;
    }
}

TEST_CASE ("A saved session restores every factory preset's sound", "[state][preset]")
{
    TenebraeAudioProcessor lister;

    for (const auto& entry : lister.presetManager.getAllPresets())
    {
        if (! entry.isFactory)
            continue;

        INFO ("preset " << entry.name);

        TenebraeAudioProcessor source;
        REQUIRE (source.presetManager.loadPreset (entry.name));
        source.prepareToPlay (sampleRate, blockSize);
        const auto state = saveState (source);
        const auto expected = render (source);

        // Restored before prepareToPlay, the order a host uses on load.
        {
            TenebraeAudioProcessor restored;
            restored.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
            restored.prepareToPlay (sampleRate, blockSize);
            const auto actual = render (restored);
            INFO ("restored before prepareToPlay");
            CHECK (residualDb (expected, actual) < -90.0);
        }

        // Restored after prepareToPlay.
        {
            TenebraeAudioProcessor restored;
            restored.prepareToPlay (sampleRate, blockSize);
            restored.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
            const auto actual = render (restored);
            INFO ("restored after prepareToPlay");
            CHECK (residualDb (expected, actual) < -90.0);
        }
    }
}

TEST_CASE ("A v0.2.0 session restores the sound its values describe", "[state][migration]")
{
    juce::MemoryBlock legacy;
    REQUIRE (juce::File (juce::String (TENEBRAE_TEST_FIXTURE_DIR) + "/state_v020.xml").loadFileAsData (legacy));

    const std::unique_ptr<juce::XmlElement> xml (juce::XmlDocument::parse (legacy.toString()));
    REQUIRE (xml != nullptr);
    juce::MemoryBlock binary;
    juce::AudioProcessor::copyXmlToBinary (*xml, binary);

    TenebraeAudioProcessor first;
    first.setStateInformation (binary.getData(), static_cast<int> (binary.getSize()));
    first.prepareToPlay (sampleRate, blockSize);
    const auto saved = saveState (first);
    const auto expected = render (first);

    // The state written back must restore the same sound...
    TenebraeAudioProcessor second;
    second.prepareToPlay (sampleRate, blockSize);
    second.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    CHECK (residualDb (expected, render (second)) < -90.0);

    // ...and the legacy state must differ from a fresh instance's sound, i.e. it was applied.
    TenebraeAudioProcessor fresh;
    fresh.prepareToPlay (sampleRate, blockSize);
    CHECK (residualDb (expected, render (fresh)) > -60.0);
}
