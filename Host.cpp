#define NOMINMAX
#include "Shared.h"
#include <xamlom.h>
#include <string>
#include <stdexcept>
#include "Settings.h"

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

struct Handle {
    HANDLE value;
    ~Handle() { if (value) CloseHandle(value); }
};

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

struct Host {
    Catalog catalog;
    State* state;
    HANDLE stop;
    std::wstring path;
    DWORD lastShell{};
    ULONGLONG nextAttempt{};
    int failures{};
    bool inMenu{};

    Host(State* s, HANDLE event, std::wstring dll) : state(s), stop(event), path(std::move(dll)) {}
    void update() {
        SYSTEMTIME utc{};
        GetSystemTime(&utc);
        auto cfg = catalog.current;
        auto& a = catalog.options[cfg.first];
        auto& b = catalog.options[cfg.second];
        auto t1 = localTime(utc, a.zone);
        auto t2 = localTime(utc, b.zone);
        auto& date = cfg.dateZone ? t2 : t1;
        Snapshot now{minutes(t1), minutes(t2), date.wDay, date.wMonth, date.wDayOfWeek,
                     cfg.date, cfg.weekday, cfg.flags, a.place, b.place, 0};
        InterlockedExchange64(&state->snapshot, std::bit_cast<LONG64>(now));
        InterlockedExchange(&state->heartbeat, GetTickCount());
        InterlockedExchange(&state->owner, GetCurrentProcessId());
        DWORD shell = verticalShell();
        if (shell != lastShell) {
            lastShell = shell;
            nextAttempt = 0;
            failures = 0;
        }
        if (shell && age(state->rendered) > 4000 && GetTickCount64() >= nextAttempt) {
            connect(shell, path);
            nextAttempt = GetTickCount64() + (++failures < 3 ? 5000 : 60000);
        } else if (age(state->rendered) <= 4000) {
            failures = 0;
            nextAttempt = 0;
        }
    }
    void menu(HWND hwnd) {
        if (catalog.dialog) { SetForegroundWindow(catalog.dialog); return; }
        if (inMenu) { EndMenu(); return; }
        bool enabled = fs::exists(shortcut());
        HMENU popup = CreatePopupMenu();
        if (!popup) return;
        AppendMenuW(popup, MF_STRING, 1, L"Настройки...");
        AppendMenuW(popup, MF_STRING | (enabled ? MF_CHECKED : 0), 2, L"Запускать вместе с Windows");
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(popup, MF_STRING, 3, L"Выход");
        POINT p{};
        GetCursorPos(&p);
        SetForegroundWindow(hwnd);
        inMenu = true;
        int cmd = TrackPopupMenu(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, nullptr);
        inMenu = false;
        DestroyMenu(popup);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        if (cmd == 1) catalog.open(hwnd);
        if (cmd == 2) startup(!enabled);
        if (cmd == 3) SetEvent(stop);
    }
    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) noexcept {
        if (msg == WM_NCCREATE)
            SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
        auto self = reinterpret_cast<Host*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (self) try {
            switch (msg) {
            case WM_TIMER:
                if (WaitForSingleObject(self->stop, 0) == WAIT_OBJECT_0) {
                    if (self->inMenu) EndMenu();
                    if (self->catalog.dialog) EndDialog(self->catalog.dialog, IDCANCEL);
                    PostQuitMessage(0);
                } else self->update();
                return 0;
            case menuMessage: self->menu(h); return 0;
            case settingsMessage: self->catalog.open(h); return 0;
            case WM_CLOSE: SetEvent(self->stop); return 0;
            }
        } catch (...) {
            if (msg == WM_TIMER) PostQuitMessage(1);
            else MessageBoxW(h, L"Не удалось изменить настройки автозапуска.", L"DualClock", MB_ICONERROR);
            return 0;
        }
        return DefWindowProcW(h, msg, w, l);
    }
    int loop(bool show) {
        WNDCLASSW cls{};
        cls.lpfnWndProc = proc;
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = windowClass;
        if (!RegisterClassW(&cls)) return 1;
        auto h = CreateWindowExW(WS_EX_TOOLWINDOW, windowClass, L"DualClock", WS_POPUP,
                                 0,0,0,0,nullptr,nullptr,cls.hInstance,this);
        if (!h || !SetTimer(h, 1, 1000, nullptr)) return 1;
        update();
        // Explorer and the host can have different integrity levels. Receive
        // the gesture via an event, then dispatch locally on our UI thread.
        Handle request{CreateEventW(nullptr, FALSE, FALSE, menuName)};
        HANDLE wait{};
        if (!request.value || !RegisterWaitForSingleObject(&wait, request.value,
            [](void* window, BOOLEAN) { PostMessageW(static_cast<HWND>(window), menuMessage, 0, 0); },
            h, INFINITE, WT_EXECUTEDEFAULT)) {
            DestroyWindow(h);
            return 1;
        }
        if (show) PostMessageW(h, settingsMessage, 0, 0);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        UnregisterWaitEx(wait, INVALID_HANDLE_VALUE);
        DestroyWindow(h);
        return int(message.wParam);
    }
};

static int run(PCWSTR args) {
    if (!_wcsicmp(args, L"--exit")) {
        Handle event{OpenEventW(EVENT_MODIFY_STATE, FALSE, stopName)};
        if (event.value) SetEvent(event.value);
        return 0;
    }
    Handle stop{CreateEventW(nullptr, TRUE, FALSE, stopName)};
    if (!stop.value) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (_wcsicmp(args, L"--startup")) {
            if (auto host = FindWindowW(windowClass, nullptr)) {
                DWORD pid{};
                GetWindowThreadProcessId(host, &pid);
                AllowSetForegroundWindow(pid);
                PostMessageW(host, settingsMessage, 0, 0);
            }
        }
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
    Handle file{CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(State), mappingName)};
    if (!file.value) return 1;
    auto s = static_cast<State*>(MapViewOfFile(file.value, FILE_MAP_WRITE, 0, 0, sizeof(State)));
    if (!s) return 1;
    InterlockedExchange(&s->rendered, GetTickCount() - 30000);
    Host host(s, stop.value, path);
    int result = host.loop(!_wcsicmp(args, L"--settings"));
    InterlockedExchange(&s->owner, 0);
    UnmapViewOfFile(s);
    return result;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        return run(args);
    }
    catch (...) {
        MessageBoxW(nullptr, L"Не удалось запустить часы. Проверь часовые пояса Windows.",
                    L"DualClock", MB_ICONERROR);
        return 1;
    }
}
