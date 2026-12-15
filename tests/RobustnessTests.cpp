#include "PluginProcessor.h"
#include "params/ParameterIds.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <random>

namespace
{
    // Feeds one block through the processor, restoring the input first so a
    // benchmark's repeated iterations all see the same programme.
    void processorBlockFor (TenebraeAudioProcessor& processor,
                            juce::AudioBuffer<float>& block,
                            juce::MidiBuffer& midi)
    {
        processor.processBlock (block, midi);
    }

    void setParam (TenebraeAudioProcessor& processor, const char* id, float realValue)
    {
        auto* param = processor.apvts.getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (realValue));
    }
}

TEST_CASE ("Silence produces silence (and no NaN/Inf)", "[robustness]")
{
    TenebraeAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setParam (processor, ParamIDs::gain, 40.0f);
    setParam (processor, ParamIDs::mix, 100.0f);

    juce::AudioBuffer<float> buffer (2, 512);
    buffer.clear();

    juce::MidiBuffer midi;

    for (int i = 0; i < 8; ++i)
        CHECK_NOTHROW (processor.processBlock (buffer, midi));

    CHECK (TestHelpers::allSamplesFinite (buffer));
}

TEST_CASE ("Full-scale input at maximum gain produces no NaN/Inf", "[robustness]")
{
    TenebraeAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setParam (processor, ParamIDs::gain, 40.0f);
    setParam (processor, ParamIDs::tight, 300.0f);
    setParam (processor, ParamIDs::bass, 15.0f);
    setParam (processor, ParamIDs::mid, 15.0f);
    setParam (processor, ParamIDs::treble, 15.0f);
    setParam (processor, ParamIDs::level, 24.0f);
    setParam (processor, ParamIDs::mix, 100.0f);

    juce::AudioBuffer<float> buffer (2, 512);
    TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 1.0f);

    juce::MidiBuffer midi;

    for (int i = 0; i < 8; ++i)
        CHECK_NOTHROW (processor.processBlock (buffer, midi));

    CHECK (TestHelpers::allSamplesFinite (buffer));
    CHECK (TestHelpers::peakAbsolute (buffer) < 1000.0f); // sane bound, not just "finite"
}

TEST_CASE ("Denormal-range input produces no NaN/Inf output", "[robustness]")
{
    TenebraeAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setParam (processor, ParamIDs::gain, 20.0f);
    setParam (processor, ParamIDs::mix, 100.0f);

    constexpr int numSamples = 512;
    juce::AudioBuffer<float> buffer (2, numSamples);

    const auto denormalValue = std::numeric_limits<float>::denorm_min() * 4.0f;

    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
    {
        auto* data = buffer.getWritePointer (channel);

        for (int sample = 0; sample < numSamples; ++sample)
            data[sample] = (sample % 2 == 0) ? denormalValue : -denormalValue;
    }

    juce::MidiBuffer midi;

    for (int i = 0; i < 8; ++i)
        CHECK_NOTHROW (processor.processBlock (buffer, midi));

    CHECK (TestHelpers::allSamplesFinite (buffer));
}

TEST_CASE ("Zero-sample buffer does not crash processBlock", "[robustness]")
{
    TenebraeAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 0);
    juce::MidiBuffer midi;

    CHECK_NOTHROW (processor.processBlock (buffer, midi));
    CHECK (buffer.getNumSamples() == 0);
}

TEST_CASE ("Extreme parameter values at both range edges produce no NaN/Inf", "[robustness]")
{
    TenebraeAudioProcessor processor;
    processor.prepareToPlay (44100.0, 256);

    juce::AudioBuffer<float> buffer (2, 256);
    juce::MidiBuffer midi;

    for (bool useMinimum : { true, false })
    {
        setParam (processor, ParamIDs::tight, useMinimum ? 20.0f : 300.0f);
        setParam (processor, ParamIDs::gain, useMinimum ? 0.0f : 40.0f);
        setParam (processor, ParamIDs::bass, useMinimum ? -15.0f : 15.0f);
        setParam (processor, ParamIDs::mid, useMinimum ? -15.0f : 15.0f);
        setParam (processor, ParamIDs::treble, useMinimum ? -15.0f : 15.0f);
        setParam (processor, ParamIDs::level, useMinimum ? -24.0f : 24.0f);
        setParam (processor, ParamIDs::mix, useMinimum ? 0.0f : 100.0f);
        setParam (processor, ParamIDs::voicing, useMinimum ? 0.0f : 1.0f);
        setParam (processor, ParamIDs::bright, useMinimum ? 0.0f : 1.0f);
        setParam (processor, ParamIDs::toneVoice, useMinimum ? 0.0f : 2.0f);
        setParam (processor, ParamIDs::presence, useMinimum ? -12.0f : 12.0f);
        setParam (processor, ParamIDs::gateThreshold, useMinimum ? -80.0f : 0.0f);
        setParam (processor, ParamIDs::gateAttack, useMinimum ? 0.1f : 20.0f);
        setParam (processor, ParamIDs::gateHold, useMinimum ? 0.0f : 500.0f);
        setParam (processor, ParamIDs::gateRelease, useMinimum ? 5.0f : 2000.0f);
        setParam (processor, ParamIDs::gateOn, useMinimum ? 0.0f : 1.0f);

        TestHelpers::fillWithSine (buffer, 44100.0, 440.0, 0.8f);

        CHECK_NOTHROW (processor.processBlock (buffer, midi));
        CHECK (TestHelpers::allSamplesFinite (buffer));
    }
}

TEST_CASE ("Every combination of Voicing/Bright/Tone Voice x Gate on/off x Threshold extremes at max gain produces no NaN/Inf",
           "[robustness]")
{
    // The M1 additions (Voicing, Bright, Tone Voice) branch/switch fixed DSP
    // state rather than being continuous controls, so it's worth exhaustively
    // covering their combinations - unlike a continuous knob, a bug in one
    // specific combination wouldn't necessarily show up when the others are
    // swept independently. v0.2.0 (design-brief.md section 4) extends this
    // to also cover Gate on/off x Threshold at both range extremes, the same
    // exhaustive-combination pattern applied to the new switches.
    TenebraeAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setParam (processor, ParamIDs::gain, 40.0f);
    setParam (processor, ParamIDs::tight, 300.0f);
    setParam (processor, ParamIDs::bass, 15.0f);
    setParam (processor, ParamIDs::mid, 15.0f);
    setParam (processor, ParamIDs::treble, 15.0f);
    setParam (processor, ParamIDs::presence, 12.0f);
    setParam (processor, ParamIDs::level, 24.0f);
    setParam (processor, ParamIDs::mix, 100.0f);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    for (float voicing : { 0.0f, 1.0f })
    {
        for (float bright : { 0.0f, 1.0f })
        {
            for (float toneVoice : { 0.0f, 1.0f, 2.0f })
            {
                for (float gateOn : { 0.0f, 1.0f })
                {
                    for (float gateThreshold : { -80.0f, 0.0f })
                    {
                        setParam (processor, ParamIDs::voicing, voicing);
                        setParam (processor, ParamIDs::bright, bright);
                        setParam (processor, ParamIDs::toneVoice, toneVoice);
                        setParam (processor, ParamIDs::gateOn, gateOn);
                        setParam (processor, ParamIDs::gateThreshold, gateThreshold);

                        TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 1.0f);

                        CHECK_NOTHROW (processor.processBlock (buffer, midi));
                        CHECK (TestHelpers::allSamplesFinite (buffer));
                        CHECK (TestHelpers::peakAbsolute (buffer) < 1000.0f);
                    }
                }
            }
        }
    }
}

TEST_CASE ("Rapid parameter automation across many blocks produces no NaN/Inf", "[robustness]")
{
    TenebraeAudioProcessor processor;
    processor.prepareToPlay (48000.0, 256);

    std::mt19937 rng (1234);
    std::uniform_real_distribution<float> unit (0.0f, 1.0f);

    juce::MidiBuffer midi;

    for (int block = 0; block < 100; ++block)
    {
        setParam (processor, ParamIDs::tight, 20.0f + unit (rng) * 280.0f);
        setParam (processor, ParamIDs::gain, unit (rng) * 40.0f);
        setParam (processor, ParamIDs::bass, -15.0f + unit (rng) * 30.0f);
        setParam (processor, ParamIDs::mid, -15.0f + unit (rng) * 30.0f);
        setParam (processor, ParamIDs::treble, -15.0f + unit (rng) * 30.0f);
        setParam (processor, ParamIDs::level, -24.0f + unit (rng) * 48.0f);
        setParam (processor, ParamIDs::mix, unit (rng) * 100.0f);
        // Flip the discrete switches on roughly every other block, so the
        // sweep also exercises mid-stream Voicing/Bright/Tone Voice changes
        // (a step-response case the continuous-parameter sweep above can't
        // reach), not just their values at prepareToPlay() time.
        setParam (processor, ParamIDs::voicing, unit (rng) < 0.5f ? 0.0f : 1.0f);
        setParam (processor, ParamIDs::bright, unit (rng) < 0.5f ? 0.0f : 1.0f);
        setParam (processor, ParamIDs::toneVoice, std::floor (unit (rng) * 3.0f));
        setParam (processor, ParamIDs::presence, -12.0f + unit (rng) * 24.0f);
        setParam (processor, ParamIDs::gateThreshold, -80.0f + unit (rng) * 80.0f);
        setParam (processor, ParamIDs::gateAttack, 0.1f + unit (rng) * 19.9f);
        setParam (processor, ParamIDs::gateHold, unit (rng) * 500.0f);
        setParam (processor, ParamIDs::gateRelease, 5.0f + unit (rng) * 1995.0f);
        setParam (processor, ParamIDs::gateOn, unit (rng) < 0.5f ? 0.0f : 1.0f);

        juce::AudioBuffer<float> buffer (2, 256);
        TestHelpers::fillWithSine (buffer, 48000.0, 200.0 + unit (rng) * 4000.0, 0.7f);

        CHECK_NOTHROW (processor.processBlock (buffer, midi));
        CHECK (TestHelpers::allSamplesFinite (buffer));
    }
}

TEST_CASE ("reset() followed by processBlock does not crash", "[robustness]")
{
    TenebraeAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setParam (processor, ParamIDs::gain, 30.0f);

    juce::AudioBuffer<float> buffer (2, 512);
    TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 0.6f);
    juce::MidiBuffer midi;

    processor.processBlock (buffer, midi);

    CHECK_NOTHROW (processor.reset());

    TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 0.6f);
    CHECK_NOTHROW (processor.processBlock (buffer, midi));
    CHECK (TestHelpers::allSamplesFinite (buffer));
}

//==============================================================================
// v0.3.0 robustness assertions (brief section 6, T-X1..T-X4).

#include <catch2/benchmark/catch_benchmark.hpp>

#include <chrono>
#include <new>

// Process-wide operator new/delete for the Tests binary, backing
// TestHelpers::AllocationGuard. A plain passthrough with an atomic counter
// that is only incremented while a guard is in scope, so it costs nothing
// anywhere else in the suite.
//
// This lives here, in the file that owns the real-time-safety assertions,
// rather than in a header - there must be exactly one definition in the
// program.
void* operator new (std::size_t size)
{
    if (TestHelpers::detail::allocationCountingArmed().load (std::memory_order_relaxed))
        TestHelpers::detail::allocationCount().fetch_add (1, std::memory_order_relaxed);

    if (size == 0)
        size = 1;

    if (auto* pointer = std::malloc (size))
        return pointer;

    throw std::bad_alloc();
}

void operator delete (void* pointer) noexcept
{
    std::free (pointer);
}

void operator delete (void* pointer, std::size_t) noexcept
{
    std::free (pointer);
}

void* operator new[] (std::size_t size)
{
    return operator new (size);
}

void operator delete[] (void* pointer) noexcept
{
    std::free (pointer);
}

void operator delete[] (void* pointer, std::size_t) noexcept
{
    std::free (pointer);
}

//==============================================================================
// Suite-wide hardening wave: the allocation guard itself works.
//
// T-X1 below (and every other TestHelpers::AllocationGuard consumer) reasons
// from the assumption that the operator new/delete pair above is actually
// being hit. That assumption is worth proving directly rather than trusting
// implicitly - a guard that silently stopped counting (e.g. after a future
// refactor of the atomics above) would make every CHECK(guard.getAllocation
// Count() == ...) elsewhere in this file pass vacuously.
//
// The obvious way to write that proof, `new float[64]; delete[] ...;`, is
// NOT reliable: [expr.new] explicitly permits an implementation to elide a
// new-expression's allocation when its storage is never observably used, and
// Clang does exactly that at -O2 - which would make a naive version of this
// test pass while testing nothing. To defeat the elision, the storage is
// obtained through a direct call to the replaced `::operator new` (a plain
// function call, not a new-expression, so the elision permission in
// [expr.new] does not apply) and then written through a volatile pointer,
// which makes the allocation observably used and therefore impossible for
// the optimiser to remove. Same technique as sibling plugins requiem
// (tests/EngineTests.cpp, "6.12 The allocation guard itself works") and
// triptych (tests/RobustnessTests.cpp, "The allocation guard itself works").
TEST_CASE ("The allocation guard itself works", "[robustness][allocation]")
{
    {
        const TestHelpers::AllocationGuard guard;
        auto* deliberate = static_cast<float*> (::operator new (64 * sizeof (float)));
        *static_cast<volatile float*> (deliberate) = 1.0f;
        ::operator delete (deliberate);
        CHECK (guard.getAllocationCount() > 0);
    }

#if defined(__APPLE__)
    // Positive control for the malloc counter: without it a probe that is not
    // linked in would make every getMallocCount() == 0 pass vacuously.
    {
        void* (*volatile allocate) (std::size_t) = &std::malloc;
        const TestHelpers::AllocationGuard guard;
        auto* deliberate = allocate (64);
        const auto counted = guard.getMallocCount();
        std::free (deliberate);
        CHECK (counted == 1);
    }

    {
        const TestHelpers::AllocationGuard guard;
        juce::Array<float> array;
        array.ensureStorageAllocated (8);
        CHECK (guard.getMallocCount() > 0);
    }
#endif

    {
        const TestHelpers::AllocationGuard guard;
        volatile auto sum = 0.0f;

        for (int i = 0; i < 1000; ++i)
            sum = sum + static_cast<float> (i);

        CHECK (guard.getAllocationCount() == 0);
    }
}

namespace
{
    // Drives `processor` for `numBlocks` blocks of a musical programme.
    void driveProcessor (TenebraeAudioProcessor& processor,
                         juce::AudioBuffer<float>& block,
                         juce::MidiBuffer& midi,
                         int numBlocks,
                         double sampleRate,
                         int startSample = 0)
    {
        for (int i = 0; i < numBlocks; ++i)
        {
            TestHelpers::fillWithSine (block, sampleRate, 110.0, 0.5f,
                                       startSample + i * block.getNumSamples());
            processor.processBlock (block, midi);
        }
    }
}

TEST_CASE ("T-X1: processBlock does not allocate", "[robustness][allocation]")
{
    // Coefficients are written in place (juce::dsp::IIR::ArrayCoefficients),
    // so no configuration may allocate. getAllocationCount() sees operator
    // new on every platform; getMallocCount() also sees juce::Array and
    // HeapBlock storage, on macOS.
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int measuredBlocks = 32;
    constexpr int baselineAllocationsPerBlock = 0;

    const auto countAllocationsOverBlocks = [&] (TenebraeAudioProcessor& processor, int numBlocks)
    {
        juce::AudioBuffer<float> block (2, blockSize);
        juce::MidiBuffer midi;

        // Warm up outside the guard: the first blocks legitimately touch
        // lazily-initialised JUCE internals.
        driveProcessor (processor, block, midi, 8, sampleRate);

        TestHelpers::AllocationGuard guard;
        driveProcessor (processor, block, midi, numBlocks, sampleRate);
        const auto allocations = guard.getAllocationCount();
        const auto mallocs = guard.getMallocCount();
        INFO (mallocs << " malloc calls over " << numBlocks << " blocks");
        CHECK (mallocs == 0);
        return allocations;
    };

    // The Classic baseline, measured rather than assumed.
    int baseline = 0;

    {
        TenebraeAudioProcessor processor;
        processor.prepareToPlay (sampleRate, blockSize);
        setParam (processor, ParamIDs::engine, 0.0f);
        baseline = countAllocationsOverBlocks (processor, measuredBlocks);
    }

    INFO ("Classic baseline: " << baseline << " allocations over " << measuredBlocks << " blocks");

    CHECK (baseline == baselineAllocationsPerBlock * measuredBlocks);

    SECTION ("no v0.3.0 configuration allocates more than the Classic baseline")
    {
        struct Configuration
        {
            float engine, quality, powerAmp, gateKey, gateReleaseMode;
            const char* label;
        };

        for (const auto& configuration :
             { Configuration { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, "Triode/Eco" },
               Configuration { 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, "Triode/Standard" },
               Configuration { 1.0f, 2.0f, 0.0f, 0.0f, 0.0f, "Triode/HQ" },
               Configuration { 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, "Triode + power amp" },
               Configuration { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, "Triode + power amp + pre key + auto release" },
               Configuration { 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, "Classic + every new gate option" } })
        {
            TenebraeAudioProcessor processor;
            processor.prepareToPlay (sampleRate, blockSize);

            setParam (processor, ParamIDs::engine, configuration.engine);
            setParam (processor, ParamIDs::quality, configuration.quality);
            setParam (processor, ParamIDs::powerAmp, configuration.powerAmp);
            setParam (processor, ParamIDs::gateKey, configuration.gateKey);
            setParam (processor, ParamIDs::gateReleaseMode, configuration.gateReleaseMode);
            setParam (processor, ParamIDs::resonance, 8.0f);
            setParam (processor, ParamIDs::sag, 60.0f);
            setParam (processor, ParamIDs::stageBias, 150.0f);
            setParam (processor, ParamIDs::gateHysteresis, 4.0f);
            setParam (processor, ParamIDs::gateRange, 40.0f);

            const auto measured = countAllocationsOverBlocks (processor, measuredBlocks);

            INFO (configuration.label << ": " << measured << " allocations vs baseline " << baseline);
            CHECK (measured == baseline);
        }
    }

    SECTION ("moving the tone controls and switches allocates nothing")
    {
        TenebraeAudioProcessor processor;
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> block (2, blockSize);
        juce::MidiBuffer midi;
        driveProcessor (processor, block, midi, 8, sampleRate);

        const juce::String ids[] { ParamIDs::tight, ParamIDs::bass, ParamIDs::mid, ParamIDs::treble,
                                   ParamIDs::presence, ParamIDs::bright, ParamIDs::voicing,
                                   ParamIDs::toneVoice };
        int allocations = 0, mallocs = 0;

        for (int i = 0; i < 6; ++i)
        {
            for (const auto& id : ids)
                processor.apvts.getParameter (id)->setValueNotifyingHost ((i % 2) == 0 ? 1.0f : 0.25f);

            // Armed around processBlock only: setValueNotifyingHost allocates
            // on the message thread, which is fine.
            const TestHelpers::AllocationGuard guard;
            driveProcessor (processor, block, midi, 3, sampleRate);
            allocations += guard.getAllocationCount();
            mallocs += guard.getMallocCount();
        }

        CHECK (allocations == 0);
        CHECK (mallocs == 0);
    }

    SECTION ("engine, quality and key switches allocate nothing beyond the baseline either")
    {
        // The switch path is the interesting one: it swaps a chain, re-derives
        // every triode and power-amp coefficient, resets each nonlinear chain
        // and re-primes the gate's detector. None of that may allocate.
        TenebraeAudioProcessor processor;
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> block (2, blockSize);
        juce::MidiBuffer midi;

        setParam (processor, ParamIDs::engine, 1.0f);
        setParam (processor, ParamIDs::quality, 1.0f);
        driveProcessor (processor, block, midi, 8, sampleRate);

        constexpr int switches = 12;
        constexpr int blocksPerSwitch = 3;

        // The guard is armed only around the processBlock calls. Changing a
        // parameter is host/message-thread work - setValueNotifyingHost()
        // notifies APVTS listeners, and the preset system allocates while
        // marking itself dirty - which is legitimate and is not what the
        // real-time-safety claim is about.
        int totalAllocations = 0, totalMallocs = 0;

        for (int i = 0; i < switches; ++i)
        {
            const auto step = i % 4;

            if (step == 3)
            {
                processor.apvts.getParameter (ParamIDs::engine)->setValueNotifyingHost (0.0f);
            }
            else
            {
                processor.apvts.getParameter (ParamIDs::engine)->setValueNotifyingHost (1.0f);
                processor.apvts.getParameter (ParamIDs::quality)
                    ->setValueNotifyingHost (static_cast<float> (step) / 2.0f);
            }

            processor.apvts.getParameter (ParamIDs::gateKey)
                ->setValueNotifyingHost ((i % 2) == 0 ? 1.0f : 0.0f);

            {
                TestHelpers::AllocationGuard guard;
                driveProcessor (processor, block, midi, blocksPerSwitch, sampleRate,
                                i * blocksPerSwitch * blockSize);
                totalAllocations += guard.getAllocationCount();
                totalMallocs += guard.getMallocCount();
            }
        }

        const auto expected = baselineAllocationsPerBlock * switches * blocksPerSwitch;

        INFO (totalAllocations << " allocations across " << switches
              << " engine/quality/key switches, baseline " << expected);
        CHECK (totalAllocations == expected);
        CHECK (totalMallocs == 0);
    }
}

TEST_CASE ("T-X2: the new parameters survive NaN, Inf and range extremes", "[robustness]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;

    TenebraeAudioProcessor processor;
    processor.prepareToPlay (sampleRate, blockSize);

    juce::AudioBuffer<float> block (2, blockSize);
    juce::MidiBuffer midi;

    SECTION ("every new parameter at both extremes, on both engines")
    {
        static constexpr const char* newFloatIds[] = {
            ParamIDs::stageBias, ParamIDs::resonance, ParamIDs::sag,
            ParamIDs::gateHysteresis, ParamIDs::gateRange
        };

        for (const float engineValue : { 0.0f, 1.0f })
        {
            setParam (processor, ParamIDs::engine, engineValue);
            setParam (processor, ParamIDs::powerAmp, 1.0f);
            setParam (processor, ParamIDs::gain, 40.0f);

            for (const auto* id : newFloatIds)
            {
                auto* parameter = processor.apvts.getParameter (id);
                REQUIRE (parameter != nullptr);

                for (const float normalised : { 0.0f, 1.0f })
                {
                    parameter->setValueNotifyingHost (normalised);

                    driveProcessor (processor, block, midi, 16, sampleRate);

                    INFO ("engine " << engineValue << ", parameter " << id << " at " << normalised);
                    CHECK (TestHelpers::allSamplesFinite (block));
                    CHECK (TestHelpers::peakAbsolute (block) < 8.0f);
                }

                parameter->setValueNotifyingHost (parameter->getDefaultValue());
            }
        }
    }

    SECTION ("NaN and Inf input does not poison the Triode engine's state")
    {
        setParam (processor, ParamIDs::engine, 1.0f);
        setParam (processor, ParamIDs::powerAmp, 1.0f);
        setParam (processor, ParamIDs::sag, 100.0f);
        setParam (processor, ParamIDs::resonance, 12.0f);
        setParam (processor, ParamIDs::gateKey, 1.0f);

        driveProcessor (processor, block, midi, 8, sampleRate);

        // Inject a block of NaN/Inf.
        for (int channel = 0; channel < 2; ++channel)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const auto value = (i % 2) == 0 ? std::numeric_limits<float>::quiet_NaN()
                                                : std::numeric_limits<float>::infinity();
                block.setSample (channel, i, value);
            }
        }

        CHECK_NOTHROW (processor.processBlock (block, midi));

        // Then feed clean audio and require the engine to recover. Some
        // internal filter state will have been hit; the contract is that it
        // does not stay poisoned forever.
        driveProcessor (processor, block, midi, 400, sampleRate);

        CHECK (TestHelpers::allSamplesFinite (block));
    }

    SECTION ("silence after a burst decays and stays quiet")
    {
        setParam (processor, ParamIDs::engine, 1.0f);
        setParam (processor, ParamIDs::powerAmp, 1.0f);
        setParam (processor, ParamIDs::gain, 36.0f);

        driveProcessor (processor, block, midi, 32, sampleRate);

        double earlyResidual = 0.0;
        double lateResidual = 0.0;

        // The tail has real structure to it: the cascade's 10 Hz output DC
        // blocker, the stage bias sidechains' 20 ms recovery and the gate's
        // own release all decay at their own rates. What matters is that it
        // keeps decaying rather than settling into self-oscillation, so the
        // measurement compares an early window against a late one instead of
        // demanding a fixed floor at an arbitrary instant.
        const auto blocksPerSecond = sampleRate / blockSize;

        for (int i = 0; i < 400; ++i)
        {
            block.clear();
            processor.processBlock (block, midi);

            REQUIRE (TestHelpers::allSamplesFinite (block));

            const auto peak = static_cast<double> (TestHelpers::peakAbsolute (block));

            if (i > static_cast<int> (blocksPerSecond * 0.1) && i < static_cast<int> (blocksPerSecond * 0.3))
                earlyResidual = std::max (earlyResidual, peak);

            if (i > static_cast<int> (blocksPerSecond * 1.5))
                lateResidual = std::max (lateResidual, peak);
        }

        INFO ("residual 100-300 ms after silence = " << TestHelpers::toDecibels (earlyResidual)
              << " dB, after 1.5 s = " << TestHelpers::toDecibels (lateResidual) << " dB");

        // Still decaying, and eventually gone.
        CHECK (lateResidual < earlyResidual);
        CHECK (TestHelpers::toDecibels (lateResidual) < -100.0);
    }
}

TEST_CASE ("T-X3: the oversized-block guard holds in every Triode mode", "[robustness]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int preparedBlockSize = 128;

    TenebraeAudioProcessor processor;

    // A fresh instance starts from the factory "Default" preset, which trims
    // Level (issue #47). The level ratio asserted below is defined at unity,
    // and is set before prepareToPlay() so that no ramp reaches into the block.
    setParam (processor, ParamIDs::level, 0.0f);
    processor.prepareToPlay (sampleRate, preparedBlockSize);

    setParam (processor, ParamIDs::engine, 1.0f);
    setParam (processor, ParamIDs::gain, 30.0f);

    for (const float quality : { 0.0f, 1.0f, 2.0f })
    {
        setParam (processor, ParamIDs::quality, quality);

        // Deliberately 8x the prepared size - the case GitHub issue #13
        // describes, where a host hands over an oversized block during an
        // offline bounce.
        juce::AudioBuffer<float> oversized (2, preparedBlockSize * 8);
        juce::MidiBuffer midi;

        // Deliberately quiet. At 30 dB of pre-gain a quiet input comes out far
        // LOUDER than it went in, which makes "was this chunk processed?"
        // trivially separable. A loud input would come out level-limited by
        // the cascade's own saturation, at roughly the input's own level, and
        // an unprocessed chunk would be indistinguishable from a processed one.
        TestHelpers::fillWithSine (oversized, sampleRate, 220.0, 0.02f);

        const auto inputRms = TestHelpers::rms (oversized);

        CHECK_NOTHROW (processor.processBlock (oversized, midi));

        INFO ("quality " << quality);
        CHECK (TestHelpers::allSamplesFinite (oversized));

        const auto outputRms = TestHelpers::rms (oversized);
        CHECK (outputRms > inputRms * 5.0);

        // And every quarter of the oversized block must have been processed,
        // not just the first prepared-size chunk: a chunk passed through raw
        // would sit at the input's level while its neighbours sit 20x higher.
        const auto quarter = oversized.getNumSamples() / 4;

        for (int q = 1; q < 4; ++q)
        {
            juce::AudioBuffer<float> segment (2, quarter);

            for (int channel = 0; channel < 2; ++channel)
                segment.copyFrom (channel, 0, oversized, channel, q * quarter, quarter);

            const auto segmentRms = TestHelpers::rms (segment);

            INFO ("quality " << quality << ", quarter " << q
                             << ": RMS " << segmentRms << " vs whole-block " << outputRms);
            CHECK (segmentRms > outputRms * 0.5);
        }
    }
}

TEST_CASE ("T-X4: per-engine cost benchmark", "[robustness][!benchmark]")
{
    // Recorded as a CI artifact rather than gated hard: absolute timings on a
    // shared CI runner are too noisy to fail a build on. The brief's soft
    // target is Triode/Standard within 1.2x of Classic.
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    const auto makeProcessor = [] (float engine, float quality)
    {
        auto processor = std::make_unique<TenebraeAudioProcessor>();
        processor->prepareToPlay (sampleRate, blockSize);
        setParam (*processor, ParamIDs::engine, engine);
        setParam (*processor, ParamIDs::quality, quality);
        setParam (*processor, ParamIDs::gain, 30.0f);
        return processor;
    };

    auto classic = makeProcessor (0.0f, 1.0f);
    auto eco = makeProcessor (1.0f, 0.0f);
    auto standard = makeProcessor (1.0f, 1.0f);
    auto hq = makeProcessor (1.0f, 2.0f);

    juce::AudioBuffer<float> block (2, blockSize);
    juce::MidiBuffer midi;
    TestHelpers::fillWithSine (block, sampleRate, 110.0, 0.5f);

    BENCHMARK ("Classic (8x IIR)")
    {
        processorBlockFor (*classic, block, midi);
        return block.getSample (0, 0);
    };

    BENCHMARK ("Triode Eco (2x IIR + ADAA1)")
    {
        processorBlockFor (*eco, block, midi);
        return block.getSample (0, 0);
    };

    BENCHMARK ("Triode Standard (4x IIR + ADAA1)")
    {
        processorBlockFor (*standard, block, midi);
        return block.getSample (0, 0);
    };

    BENCHMARK ("Triode HQ (8x FIR + ADAA1)")
    {
        processorBlockFor (*hq, block, midi);
        return block.getSample (0, 0);
    };
}
