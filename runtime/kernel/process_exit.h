#pragma once
// Ending the program. Every exit of the runtime (window closed, watchdog timeout, the title's
// own exit, fatal errors) leaves while guest threads are still running, so nothing is torn
// down: the process ends at once, after stdio (the log file) is flushed.
//
// On Windows this is TerminateProcess rather than ExitProcess. ExitProcess also runs every
// DLL's DLL_PROCESS_DETACH, in an order the runtime does not control. With Vulkan, DLSS Ray
// Reconstruction and the validation layer, NVIDIA's nvngx_dlssd.dll destroys its samplers in
// its detach, after the validation layer's detach has dropped the device. The layer then
// aborts (vvl::GetDeviceFromKey, 0xC0000409; seen in a crash dump). Elsewhere the runtime
// already ends with _Exit, which runs no exit handlers either (host_compat.h).

// Before ending, EndProcess runs the exit hook, if one is set: the presenter's device writes
// its pipeline cache (otherwise saved every 300 frames). Settings, achievements and game saves
// need nothing: they are written to disk when they change.

namespace Kernel
{
    [[noreturn]] void EndProcess(unsigned code);
    // Main thread, at start-up. The hook runs on whichever thread ends the program, once.
    void SetExitHook(void (*hook)(void*), void* context);
}
