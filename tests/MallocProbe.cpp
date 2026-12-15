// Counts malloc/calloc/realloc calls made by the Tests binary, including the
// statically linked JUCE code. juce::Array and juce::HeapBlock allocate with
// these directly, so the operator new counter in RobustnessTests.cpp never
// sees them.
//
// macOS only: a definition in the executable wins over libSystem's at static
// link time (two-level namespace), so no runtime hook is involved.
#include "TestHelpers.h"

#if defined(__APPLE__)

#include <malloc/malloc.h>

namespace
{
    void countCall() noexcept
    {
        if (TestHelpers::detail::allocationCountingArmed().load (std::memory_order_acquire)
            && pthread_equal (pthread_self(), TestHelpers::detail::countingThread()) != 0)
            TestHelpers::detail::mallocCount().fetch_add (1, std::memory_order_relaxed);
    }
}

extern "C" void* malloc (size_t size)
{
    countCall();
    return malloc_zone_malloc (malloc_default_zone(), size);
}

extern "C" void* calloc (size_t count, size_t size)
{
    countCall();
    return malloc_zone_calloc (malloc_default_zone(), count, size);
}

extern "C" void* realloc (void* pointer, size_t size)
{
    countCall();

    if (pointer == nullptr)
        return malloc_zone_malloc (malloc_default_zone(), size);

    auto* zone = malloc_zone_from_ptr (pointer);
    return malloc_zone_realloc (zone != nullptr ? zone : malloc_default_zone(), pointer, size);
}

#endif
