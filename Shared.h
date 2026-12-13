#pragma once
#include "ClockId.h"
#include <windows.h>

inline constexpr wchar_t mappingName[] = L"Local\\DualClock.Clock.v1";
inline constexpr wchar_t stopName[] = L"Local\\DualClock.Stop";

// Only the host writes owner, heartbeat and the pair of minutes. Only the
// XAML thread writes rendered. GetTickCount differences allow wraparound.
struct State {
    LONG owner;
    LONG heartbeat;
    LONG minutes;
    LONG rendered;
};

inline DWORD age(LONG tick) { return GetTickCount() - DWORD(tick); }
