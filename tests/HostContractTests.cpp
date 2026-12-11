#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

// Issue #53: what a host does around the audio - bypass and state chunks.

TEST_CASE ("Bypass delays the dry signal by the reported latency", "[latency][bypass]")
{
    constexpr int blockSize = 512;

    TenebraeAudioProcessor processor;
    processor.prepareToPlay (48000.0, blockSize);

    const auto latency = processor.getLatencySamples();
    REQUIRE (latency > 0);
    REQUIRE (latency < blockSize);

    juce::AudioBuffer<float> block (2, blockSize);
    juce::MidiBuffer midi;
    block.clear();
    block.setSample (0, 0, 1.0f);
    block.setSample (1, 0, 1.0f);

    processor.processBlockBypassed (block, midi);

    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < blockSize; ++sample)
            REQUIRE (block.getSample (channel, sample) == (sample == latency ? 1.0f : 0.0f));
}

TEST_CASE ("The first bypassed block carries the input that preceded it", "[latency][bypass]")
{
    constexpr int blockSize = 512;

    TenebraeAudioProcessor processor;
    processor.prepareToPlay (48000.0, blockSize);

    const auto latency = processor.getLatencySamples();

    juce::AudioBuffer<float> block (2, blockSize);
    juce::MidiBuffer midi;
    block.clear();
    block.setSample (0, blockSize - 1, 0.5f);
    processor.processBlock (block, midi);

    block.clear();
    processor.processBlockBypassed (block, midi);

    CHECK (block.getSample (0, latency - 1) == 0.5f);
}

TEST_CASE ("Malformed state chunks leave the parameters unchanged", "[state][robustness]")
{
    TenebraeAudioProcessor processor;

    auto* gain = processor.apvts.getParameter (ParamIDs::gain);
    gain->setValueNotifyingHost (0.25f);

    processor.setStateInformation (nullptr, 0);

    const char garbage[] = "not a state chunk at all";
    processor.setStateInformation (garbage, static_cast<int> (sizeof (garbage)));

    juce::MemoryBlock valid;
    processor.getStateInformation (valid);
    processor.setStateInformation (valid.getData(), static_cast<int> (valid.getSize() / 2));

    juce::XmlElement foreign ("SomethingElse");
    juce::MemoryBlock foreignChunk;
    juce::AudioProcessor::copyXmlToBinary (foreign, foreignChunk);
    processor.setStateInformation (foreignChunk.getData(), static_cast<int> (foreignChunk.getSize()));

    CHECK (std::abs (gain->getValue() - 0.25f) < 1.0e-4f);
}

TEST_CASE ("Non-finite values in a state chunk fall back to the parameter default", "[state][robustness]")
{
    TenebraeAudioProcessor processor;

    juce::XmlElement state (processor.apvts.state.getType().toString());

    const std::vector<std::pair<const char*, const char*>> entries {
        { ParamIDs::mix, "nan" }, { ParamIDs::level, "inf" }, { ParamIDs::gain, "nan" }
    };

    for (const auto& [id, value] : entries)
    {
        auto* child = state.createNewChildElement ("PARAM");
        child->setAttribute ("id", id);
        child->setAttribute ("value", value);
    }

    juce::MemoryBlock chunk;
    juce::AudioProcessor::copyXmlToBinary (state, chunk);
    processor.setStateInformation (chunk.getData(), static_cast<int> (chunk.getSize()));

    for (const auto& [id, value] : entries)
    {
        auto* parameter = processor.apvts.getParameter (id);
        CHECK (std::abs (parameter->getValue() - parameter->getDefaultValue()) < 1.0e-4f);
    }

    processor.prepareToPlay (48000.0, 256);

    juce::AudioBuffer<float> block (2, 256);
    juce::MidiBuffer midi;
    TestHelpers::fillWithSine (block, 48000.0, 220.0, 0.5f);
    processor.processBlock (block, midi);

    CHECK (TestHelpers::allSamplesFinite (block));
}
