#define NOMINMAX
#include "Shared.h"
#include <xamlom.h>
#include <string>
#include <stdexcept>

struct Handle {
    HANDLE value;
    ~Handle() { if (value) CloseHandle(value); }
};

static DYNAMIC_TIME_ZONE_INFORMATION zone(const wchar_t* key) {
    DYNAMIC_TIME_ZONE_INFORMATION info{};
    for (DWORD i = 0; EnumDynamicTimeZoneInformation(i, &info) == ERROR_SUCCESS; ++i)
        if (!wcscmp(info.TimeZoneKeyName, key)) return info;
    throw std::runtime_error("Time zone not found");
}

static SYSTEMTIME localTime(const SYSTEMTIME& utc, DYNAMIC_TIME_ZONE_INFORMATION& tz) {
    SYSTEMTIME local{};
    if (!SystemTimeToTzSpecificLocalTimeEx(&tz, &utc, &local))
        throw std::runtime_error("Time conversion failed");
    return local;
}

static WORD minutes(const SYSTEMTIME& local) {
    return WORD(local.wHour * 60 + local.wMinute);
}

static DWORD verticalShell() {
    HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
    RECT r{};
    DWORD pid{};
    if (!bar || !GetWindowRect(bar, &r) || r.right <= r.left ||
        r.bottom - r.top <= r.right - r.left) return 0;
    GetWindowThreadProcessId(bar, &pid);
    return pid;
}

static bool connect(DWORD pid, const std::wstring& path) {
    Handle shell{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    wchar_t file[MAX_PATH], windows[MAX_PATH];
    DWORD size = MAX_PATH;
    if (!shell.value || !QueryFullProcessImageNameW(shell.value, 0, file, &size) ||
        !GetWindowsDirectoryW(windows, MAX_PATH) ||
        _wcsicmp(file, (std::wstring(windows) + L"\\explorer.exe").c_str())) return false;
    static auto init = reinterpret_cast<decltype(&InitializeXamlDiagnosticsEx)>(
        GetProcAddress(LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32),
                       "InitializeXamlDiagnosticsEx"));
    if (!init) return false;
    for (int i = 1; i <= 16; ++i) {
        auto endpoint = L"VisualDiagConnection" + std::to_wstring(i);
        HRESULT hr = init(endpoint.c_str(), pid, L"", path.c_str(), clockId, L"");
        if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return SUCCEEDED(hr);
    }
    return false;
}

static int run(bool exitOnly) {
    if (exitOnly) {
        Handle event{OpenEventW(EVENT_MODIFY_STATE, FALSE, stopName)};
        if (event.value) SetEvent(event.value);
        return 0;
    }
    Handle stop{CreateEventW(nullptr, TRUE, FALSE, stopName)};
    if (!stop.value) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (MessageBoxW(nullptr, L"Закрыть DualClock и вернуть штатные часы?", L"DualClock",
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
            SetEvent(stop.value);
        return 0;
    }
    wchar_t exe[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!len || len >= MAX_PATH) return 1;
    std::wstring path(exe);
    path.replace(path.rfind(L'\\') + 1, std::wstring::npos, L"DualClock.Xaml.dll");
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(nullptr, L"Помести DualClock.Xaml.dll рядом с DualClock.exe.", L"DualClock", MB_ICONERROR);
        return 1;
    }
    auto singapore = zone(L"Singapore Standard Time");
    auto moscow = zone(L"Russian Standard Time");
    Handle file{CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(State), mappingName)};
    if (!file.value) return 1;
    auto s = static_cast<State*>(MapViewOfFile(file.value, FILE_MAP_WRITE, 0, 0, sizeof(State)));
    if (!s) return 1;
    InterlockedExchange(&s->rendered, GetTickCount() - 30000);
    DWORD lastShell = 0;
    ULONGLONG nextAttempt = 0;
    int failures = 0;
    SYSTEMTIME utc{};
    do {
        GetSystemTime(&utc);
        auto sg = localTime(utc, singapore);
        auto ru = localTime(utc, moscow);
        Snapshot now{minutes(sg), minutes(ru), BYTE(sg.wDay), BYTE(sg.wMonth), BYTE(sg.wDayOfWeek), 0};
        InterlockedExchange64(&s->snapshot, std::bit_cast<LONG64>(now));
        InterlockedExchange(&s->heartbeat, GetTickCount());
        InterlockedExchange(&s->owner, GetCurrentProcessId());
        DWORD shell = verticalShell();
        if (shell != lastShell) {
            lastShell = shell;
            nextAttempt = 0;
            failures = 0;
        }
        if (shell && age(s->rendered) > 4000 && GetTickCount64() >= nextAttempt) {
            connect(shell, path);
            nextAttempt = GetTickCount64() + (++failures < 3 ? 5000 : 60000);
        } else if (age(s->rendered) <= 4000) {
            failures = 0;
            nextAttempt = 0;
        }
    } while (WaitForSingleObject(stop.value, 1000 - utc.wMilliseconds) == WAIT_TIMEOUT);
    InterlockedExchange(&s->owner, 0);
    UnmapViewOfFile(s);
    return 0;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int) {
    try { return run(!_wcsicmp(args, L"--exit")); }
    catch (...) {
        MessageBoxW(nullptr, L"Не удалось запустить часы. Проверь часовые пояса Windows.",
                    L"DualClock", MB_ICONERROR);
        return 1;
    }
}
