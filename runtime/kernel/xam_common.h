#pragma once
// Shared helpers of the xam shims (kernel_xam_user.cpp, kernel_xam_content.cpp). Values and
// layouts follow Xenia (xbox.h, kernel_state.cc, xenumerator.cc).

#include <cstdint>
#include <functional>
#include <vector>

struct PPCContext;

namespace Xam
{
    // Win32-style results (X_RESULT) and HRESULTs (Xenia xbox.h).
    constexpr uint32_t X_ERROR_SUCCESS = 0x0;
    constexpr uint32_t X_ERROR_FILE_NOT_FOUND = 0x2;
    constexpr uint32_t X_ERROR_PATH_NOT_FOUND = 0x3;
    constexpr uint32_t X_ERROR_ACCESS_DENIED = 0x5;
    constexpr uint32_t X_ERROR_INVALID_HANDLE = 0x6;
    constexpr uint32_t X_ERROR_NO_MORE_FILES = 0x12;
    constexpr uint32_t X_ERROR_INVALID_PARAMETER = 0x57;
    constexpr uint32_t X_ERROR_INSUFFICIENT_BUFFER = 0x7A;
    constexpr uint32_t X_ERROR_ALREADY_EXISTS = 0xB7;
    constexpr uint32_t X_ERROR_IO_PENDING = 0x3E5;
    constexpr uint32_t X_ERROR_DEVICE_NOT_CONNECTED = 0x48F;
    constexpr uint32_t X_ERROR_NO_SUCH_USER = 0x525;
    constexpr uint32_t X_ERROR_FUNCTION_FAILED = 0x65B;
    constexpr uint32_t X_E_SUCCESS = 0x0;
    constexpr uint32_t X_E_INVALIDARG = 0x80070057;
    constexpr uint32_t X_E_NO_SUCH_USER = 0x80070525;

    // X_HRESULT_FROM_WIN32.
    constexpr uint32_t HresultFromWin32(uint32_t x)
    {
        return static_cast<int32_t>(x) <= 0 ? x : ((x & 0xFFFF) | (7u << 16) | 0x80000000u);
    }

    // Stack argument `index` (0-based over all arguments, so 8 is the ninth) of an import:
    // the caller stores it at its r1 + 0x54 + (index - 8) * 8 (checked at the call sites of
    // XamContentCreateEx and XamUserReadProfileSettings: `stw rN,84(r1)` before the bl).
    uint32_t StackArg(const PPCContext& ctx, uint32_t index);

    // XOVERLAPPED (28 bytes, big-endian): +0x0 result, +0x4 length, +0x8 context, +0xC event,
    // +0x10 completion routine, +0x14 completion context, +0x18 extended error. Writes result,
    // extended error and length, then signals the event (Xenia CompleteOverlappedEx).
    // Completion routines (APCs) are not delivered: logged.
    void CompleteOverlapped(uint32_t overlapped, uint32_t result, uint32_t extended_error, uint32_t length);
    // Xenia CompleteOverlappedImmediate: length 0 on success, 0xFFFFFFFF otherwise.
    void CompleteOverlappedImmediate(uint32_t overlapped, uint32_t result);

    // Enumerators (XamEnumerate): a list of fixed-size guest items handed out
    // `items_per_enumerate` at a time. Handles are a runtime choice (0xFA000004 upward, 4
    // apart), disjoint from file (0xF8...) and kernel object (0xF9...) handles.
    // `writer`, if given, writes items [first, first + count) to the guest buffer itself (for
    // items that point into the buffer, such as achievement strings); `items` then only
    // sizes the list (item_size bytes per item).
    using EnumeratorWriter = std::function<void(uint32_t buffer, uint32_t first, uint32_t count)>;
    uint32_t CreateEnumerator(uint32_t item_size, uint32_t items_per_enumerate, std::vector<uint8_t> items,
                              EnumeratorWriter writer = {});
    // NtClose of an enumerator handle; false if `handle` is not one.
    bool CloseHandle(uint32_t handle);
}
