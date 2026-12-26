#pragma once
// Kernel objects (events, threads), the handle table and waiting (CLAUDE.md §5.2).
//
// Every object has a guest-memory body (a DISPATCHER_HEADER followed by type-specific
// space) so that handle-based calls (Nt*) and pointer-based calls (Ke*, Ob*) reach the same
// host object. Objects the game initialises itself in its own memory (e.g. a KEVENT passed
// to KeSetEvent) are adopted on first use from their header's type and signal state.
//
// All waiting goes through one dispatcher lock and condition variable, which keeps
// multi-object semantics simple and correct at Phase 1 scale.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

struct PPCContext;

namespace Kernel
{
    // Guest handle values for kernel objects: a runtime choice (non-zero, 4-aligned,
    // disjoint from file handles at 0xF8000000 and from the pseudo handles -1/-2).
    constexpr uint32_t kFirstObjectHandle = 0xF9000004;
    constexpr uint32_t kCurrentProcessHandle = 0xFFFFFFFF;
    constexpr uint32_t kCurrentThreadHandle = 0xFFFFFFFE;

    // Signal / reset an event handle (used by NtReadFile completion). False if `handle`
    // is not an event (logged by the caller).
    bool SetEventHandle(uint32_t handle);
    bool ResetEventHandle(uint32_t handle);

    // Queue a user APC routine(context, arg1, arg2) to the calling guest thread; it runs at the
    // thread's next alertable wait (I/O completion routines, as Xenia). False off a guest thread.
    bool QueueApcToCurrentThread(uint32_t routine, uint32_t context, uint32_t arg1, uint32_t arg2);

    // NtReadFile / NtWriteFile completion APC, as Xenia's xboxkrnl_io.cc: queued (to the calling
    // thread, after the synchronous transfer) when routine & ~1 and context are non-zero; the low
    // bit of the routine is a flag and is cleared. arg1 is the IO_STATUS_BLOCK.
    void QueueIoCompletionApc(uint32_t routine, uint32_t context, uint32_t io_status);

    // Create a host-owned event with a guest handle and body (e.g. the wait handle of a XAM
    // notification listener, which titles may pass to the Nt*/Ke* wait calls). Returns the
    // handle, or 0 if its guest body could not be allocated.
    uint32_t CreateEventHandle(bool manual_reset, bool initial_state);

    // Close a kernel-object handle; false if the handle is not one.
    bool CloseObjectHandle(uint32_t handle);

    // Start the title: runs `entry` (no arguments) as the first guest thread and returns
    // when it exits or after `timeout_ms` (returns false on timeout).
    bool RunMainThread(uint32_t entry, uint32_t timeout_ms);
    // The same in two steps, for runners whose host main thread has other work (the windowed
    // runner pumps window events): StartMainThread returns false if the thread could not be
    // created; WaitMainThread returns true once the guest main thread has exited.
    bool StartMainThread(uint32_t entry);
    bool WaitMainThread(uint32_t timeout_ms);

    // Start a runtime-driven guest thread: a host function that runs with its own guest
    // context, stack and r13 block (e.g. to deliver GPU interrupts into guest callbacks).
    // Returns the guest thread id (0 on failure).
    uint32_t StartRuntimeThread(const char* name, std::function<void(PPCContext&, uint8_t*)> body);

    // Log every guest thread's state (watchdog / crash reports).
    void LogAllThreads();
    // Does `what` while every guest thread stands still. A thread may be stopped inside of a host lock: `what` must not take any or use the heap.
    void WhileAllThreadsStop(const std::function<void()>& what);

    // Set the hardware-thread number (PCR + 268) seen by guest code on the calling thread,
    // e.g. before the null GPU delivers an interrupt aimed at a given CPU.
    void SetCurrentProcessor(uint8_t processor);

    // Context of the guest thread running on the calling host thread (nullptr if none).
    PPCContext* CurrentContext();
    // Guest thread id of the calling host thread (0 if not a guest thread).
    uint32_t CurrentThreadId();

    // Per-thread TLS, laid out as Xenia's XThread::Create: one guest block per thread holding
    // the static TLS (the xex template, reached by the title through *(r13 + 0)) followed by
    // TlsSlotCount() dynamic slots (KeTls*). Guest address of the calling thread's first
    // dynamic slot, or 0 if the caller is not a guest thread.
    uint32_t CurrentTlsSlots();
    uint32_t TlsSlotCount();

    // Headless test milestones (runner flags --exit-after-swaps / --exit-on-open, used by
    // ctest): when one is reached it is logged and the process ends with exit code 0.
    void SetExitAfterSwaps(uint64_t swaps);           // 0 = off
    void SetExitOnOpen(const std::string& substring); // case-insensitive; empty = off
    void NoteSwap(uint64_t swap_count);               // called by VdSwap
    void NoteFileOpened(const std::string& guest_path);

    // Debug input script (runner flag --press, kernel_input.cpp): "BUTTON[+BUTTON]@s[:hold_s]".
    bool AddInputScriptPress(const char* spec);
    // Debug mouse motion (runner flag --mouse, kernel_input.cpp): "DX,DY@s[:over_s]" in mouse
    // counts, added to the direct-aim look delta (TakeLookDelta) as a mouse at sensitivity 1.
    bool AddInputScriptMouse(const char* spec);
    // Input recording (runner flag --record-input FILE): user 0's pad as the title reads it,
    // one line per change, and the direct-aim look turns. Replay (--replay-input FILE) feeds a
    // recording back as user 0's pad and look turns. Both false (logged) if the file fails.
    bool SetInputRecording(const char* path);
    bool SetInputReplay(const char* path);
}
