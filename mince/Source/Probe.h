// What the tests see of the window: its state, what is on its sheet, and its clock's tick.
#pragma once
#include "Face.h"

namespace mince
{
struct Probe
{
    virtual ~Probe() = default;
    virtual const face::State& state() const = 0;
    virtual const face::Sheet& sheetSeen() const = 0;
    virtual void tick() = 0;
    virtual bool settled() const = 0; // no picture of what is coming is on its way
};
} // namespace mince
