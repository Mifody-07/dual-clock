#pragma once
#include "ClockId.h"
#include <windows.h>
#include <bit>

inline constexpr wchar_t mappingName[] = L"Local\\DualClock.Clock.v3";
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

// Publish a single atomic value so midnight cannot mix two different dates.
struct Snapshot {
    UINT64 first : 11, second : 11;
    UINT64 day : 5, month : 4, weekday : 3;
    UINT64 showDate : 1, showWeekday : 1, showFlags : 1;
    UINT64 place1 : 10, place2 : 10, reserved : 7;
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
