#pragma once
#include "ClockId.h"
#include <windows.h>
#include <bit>

inline constexpr wchar_t mappingName[] = L"Local\\DualClock.Clock.v4";
inline constexpr wchar_t stopName[] = L"Local\\DualClock.Stop";
inline constexpr wchar_t menuName[] = L"Local\\DualClock.Menu.v1";
inline constexpr wchar_t windowClass[] = L"DualClock.Host.v3";
inline constexpr UINT menuMessage = WM_APP + 1, settingsMessage = WM_APP + 2;

struct Location {
    const wchar_t *zone, *id, *code, *city, *country, *english;
    unsigned flag;
};
inline constexpr Location locations[] = {
    {L"", L"", L"", L"", L"", L"", 0}, // Windows zones without a country
#include "Locations.inc"
};
static_assert(_countof(locations) <= 1024);

constexpr int maxClocks = 4;
struct Line {
    wchar_t text[32]{};
    unsigned place{};
    int fontTenths{};
};
struct Snapshot {
    Line clocks[maxClocks]{}, calendar[2]{};
    int flags{};
};

// Only the host writes owner, heartbeat and the snapshot. Only the
// XAML thread writes rendered. GetTickCount differences allow wraparound.
struct State {
    LONG owner;
    LONG heartbeat;
    LONG busy;
    Snapshot snapshot;
    LONG rendered;

    // Never block the Explorer UI thread. A busy reader/writer skips one tick.
    bool exchange(Snapshot& value, bool write) noexcept {
        if (InterlockedCompareExchange(&busy, 1, 0)) return false;
        if (write) snapshot = value;
        else value = snapshot;
        InterlockedExchange(&busy, 0);
        return true;
    }
};

inline DWORD age(LONG tick) { return GetTickCount() - DWORD(tick); }
