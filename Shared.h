#pragma once
#include "ClockId.h"
#include <windows.h>
#include <bit>

inline constexpr wchar_t mappingName[] = L"Local\\DualClock.Clock.v2";
inline constexpr wchar_t stopName[] = L"Local\\DualClock.Stop";

// Publish a single atomic value so midnight cannot mix two different dates.
struct Snapshot {
    WORD singapore, moscow;
    BYTE day, month, weekday, reserved;
};
static_assert(sizeof(Snapshot) == sizeof(LONG64));

// Only the host writes owner, heartbeat and the snapshot. Only the
// XAML thread writes rendered. GetTickCount differences allow wraparound.
struct State {
    LONG owner;
    LONG heartbeat;
    alignas(8) LONG64 snapshot;
    LONG rendered;
};

inline DWORD age(LONG tick) { return GetTickCount() - DWORD(tick); }
