#pragma once
#include "Mince.h"

// While a preset or a project is being put in place, a host that asks for the state gets the one from before, whole.
struct MinceProcessor::Transaction
{
    MinceProcessor& p;
    const juce::ScopedLock writer;
    const bool outer;
    explicit Transaction(MinceProcessor& owner) : p(owner), writer(p.txLock), outer(!p.busy)
    {
        const juce::ScopedLock lock(p.stateLock);
        if (outer) p.serialize(p.committed), p.busy = true;
    }
    ~Transaction()
    {
        const juce::ScopedLock lock(p.stateLock);
        if (outer) p.busy = false;
    }
};
