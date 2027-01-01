#pragma once
// A device behind a window that nobody sees, for tests

#include "window_device.h"

struct TestDevice : WindowDevice
{
    explicit TestDevice(Rhi::Backend backend) : WindowDevice(backend, "Silent Hill: Downpour (test)", 320, 180, SDL_WINDOW_HIDDEN, true) {}
};
