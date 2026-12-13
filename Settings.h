#pragma once
#include "Shared.h"
#include "Dialog.h"
#include <shlobj.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;
namespace json = winrt::Windows::Data::Json;

inline fs::path folder(REFKNOWNFOLDERID id) {
    PWSTR name{};
    winrt::check_hresult(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &name));
    fs::path result(name);
    CoTaskMemFree(name);
    return result;
}

inline fs::path shortcut() { return folder(FOLDERID_Startup) / L"DualClock.lnk"; }
inline fs::path configPath() { return folder(FOLDERID_LocalAppData) / L"DualClock" / L"settings.json"; }

inline void startup(bool enable) {
    auto path = shortcut();
    if (!enable) { fs::remove(path); return; }
    wchar_t exe[MAX_PATH]{};
    auto length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!length || length == MAX_PATH) throw std::runtime_error("Bad executable path");
    winrt::com_ptr<IShellLinkW> link;
    winrt::check_hresult(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(link.put())));
    winrt::check_hresult(link->SetPath(exe));
    winrt::check_hresult(link->SetArguments(L"--startup"));
    winrt::check_hresult(link->SetWorkingDirectory(fs::path(exe).parent_path().c_str()));
    winrt::check_hresult(link.as<IPersistFile>()->Save(path.c_str(), TRUE));
}

struct Option {
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    unsigned place;
    std::wstring title, search;
};

struct Settings {
    int first{}, second{}, dateZone{};
    bool flags = true, date = true, weekday = true;
};

inline std::wstring normalize(std::wstring s) {
    CharLowerBuffW(s.data(), DWORD(s.size()));
    std::replace(s.begin(), s.end(), L'ё', L'е');
    std::replace(s.begin(), s.end(), L'-', L' ');
    return s;
}

struct Catalog {
    std::vector<Option> options;
    Settings current;
    HWND dialog{};

    Catalog() {
        std::vector<DYNAMIC_TIME_ZONE_INFORMATION> zones;
        DYNAMIC_TIME_ZONE_INFORMATION tz{};
        for (DWORD i = 0; EnumDynamicTimeZoneInformation(i, &tz) == ERROR_SUCCESS; ++i)
            zones.push_back(tz);
        auto installed = [&](const wchar_t* id) {
            return std::any_of(zones.begin(), zones.end(), [&](auto& z) {
                return !wcscmp(z.TimeZoneKeyName, id);
            });
        };
        for (auto& z : zones) {
            std::wstring key = z.TimeZoneKeyName;
            auto before = options.size();
            for (unsigned i = 1; i < _countof(locations); ++i) {
                auto& loc = locations[i];
                if (key != loc.zone) continue;
                std::wstring id = loc.id;
                if ((id == L"America/Vancouver" && key == L"Pacific Standard Time" && installed(L"British Columbia Standard Time")) ||
                    (id == L"America/Edmonton" && key == L"Mountain Standard Time" && installed(L"Alberta Standard Time")) ||
                    (id == L"America/Winnipeg" && key == L"Central Standard Time" && installed(L"Manitoba Standard Time"))) continue;
                std::wstring title = loc.city;
                if (title != loc.country) title += std::wstring(L", ") + loc.country;
                auto search = title + L" " + loc.english + L" " + loc.code + L" " + key;
                if (!wcscmp(loc.code, L"US")) search += L" США USA";
                if (!wcscmp(loc.code, L"GB")) search += L" Англия UK";
                if (id == L"Europe/Kiev") search += L" Kyiv";
                if (id == L"Asia/Calcutta") search += L" Kolkata";
                options.push_back({z, i, title, normalize(search)});
            }
            // Keep new, legacy and fixed-offset Windows zones selectable too.
            if (before == options.size() || key.starts_with(L"UTC")) {
                options.push_back({z, 0, key, normalize(key + L" " + z.StandardName)});
            }
        }
        if (options.empty()) throw std::runtime_error("No Windows time zones");
        std::sort(options.begin(), options.end(), [](auto& a, auto& b) { return a.title < b.title; });
        current = defaults();
        load();
    }

    int find(std::wstring_view zone, std::wstring_view id, int fallback) const {
        for (int i = 0; i < int(options.size()); ++i) {
            auto& opt = options[i];
            if (opt.zone.TimeZoneKeyName == zone && locations[opt.place].id == id) return i;
        }
        return fallback;
    }
    Settings defaults() const {
        return {find(L"Singapore Standard Time", L"Asia/Singapore", 0),
                find(L"Russian Standard Time", L"Europe/Moscow", 0)};
    }
    void load() {
        std::ifstream input(configPath(), std::ios::binary);
        if (!input) return;
        try {
            std::string bytes((std::istreambuf_iterator<char>(input)), {});
            auto obj = json::JsonObject::Parse(winrt::to_hstring(bytes));
            Settings cfg = defaults();
            cfg.first = find(obj.GetNamedString(L"firstZone"), obj.GetNamedString(L"firstCity"), cfg.first);
            cfg.second = find(obj.GetNamedString(L"secondZone"), obj.GetNamedString(L"secondCity"), cfg.second);
            cfg.dateZone = obj.GetNamedBoolean(L"dateFromSecond", false);
            cfg.flags = obj.GetNamedBoolean(L"showFlags", true);
            cfg.date = obj.GetNamedBoolean(L"showDate", true);
            cfg.weekday = obj.GetNamedBoolean(L"showWeekday", true);
            current = cfg;
        } catch (winrt::hresult_error const&) { /* Use defaults for damaged JSON. */ }
    }
    void save(Settings cfg, bool autorun) {
        json::JsonObject obj;
        auto& a = options.at(cfg.first);
        auto& b = options.at(cfg.second);
        using J = json::JsonValue;
        obj.Insert(L"firstZone", J::CreateStringValue(a.zone.TimeZoneKeyName));
        obj.Insert(L"secondZone", J::CreateStringValue(b.zone.TimeZoneKeyName));
        obj.Insert(L"firstCity", J::CreateStringValue(locations[a.place].id));
        obj.Insert(L"secondCity", J::CreateStringValue(locations[b.place].id));
        obj.Insert(L"dateFromSecond", J::CreateBooleanValue(cfg.dateZone != 0));
        obj.Insert(L"showFlags", J::CreateBooleanValue(cfg.flags));
        obj.Insert(L"showDate", J::CreateBooleanValue(cfg.date));
        obj.Insert(L"showWeekday", J::CreateBooleanValue(cfg.weekday));
        auto path = configPath();
        fs::create_directories(path.parent_path());
        auto temp = path.parent_path() / L"settings.tmp";
        std::ofstream out;
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(temp, std::ios::binary | std::ios::trunc);
        out << winrt::to_string(obj.Stringify()) << '\n';
        out.close();
        startup(autorun);
        fs::rename(temp, path);
        current = cfg;
    }

    void filter(int side, int chosen) {
        wchar_t buf[128]{};
        GetDlgItemTextW(dialog, ID_SEARCH1 + side, buf, _countof(buf));
        auto query = normalize(buf);
        auto list = GetDlgItem(dialog, ID_LIST1 + side);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        SYSTEMTIME utc{};
        GetSystemTime(&utc);
        int selection = 0;
        for (int i = 0; i < int(options.size()); ++i) {
            auto& opt = options[i];
            if (opt.search.find(query) == std::wstring::npos) continue;
            SYSTEMTIME local{};
            if (!SystemTimeToTzSpecificLocalTimeEx(&opt.zone, &utc, &local)) continue;
            FILETIME f{}, g{};
            SystemTimeToFileTime(&utc, &f);
            SystemTimeToFileTime(&local, &g);
            int offset = int((std::bit_cast<INT64>(g) - std::bit_cast<INT64>(f)) / 600000000);
            wchar_t label[256];
            swprintf_s(label, L"%s (UTC%c%02d:%02d)", opt.title.c_str(),
                       offset >= 0 ? L'+' : L'-', abs(offset)/60, abs(offset)%60);
            auto idx = SendMessageW(list, LB_ADDSTRING, 0, LPARAM(label));
            SendMessageW(list, LB_SETITEMDATA, idx, i);
            if (chosen == i) selection = int(idx);
        }
        SendMessageW(list, LB_SETCURSEL, selection, 0);
        SendMessageW(list, LB_SETHORIZONTALEXTENT, GetDpiForWindow(dialog) * 6, 0);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
    }
    void fill(Settings cfg) {
        for (int i = 0; i < 2; ++i) {
            SetDlgItemTextW(dialog, ID_SEARCH1+i, L"");
            filter(i, i ? cfg.second : cfg.first);
        }
        SendDlgItemMessageW(dialog, ID_DATEZONE, CB_SETCURSEL, cfg.dateZone, 0);
        CheckDlgButton(dialog, ID_FLAGS, cfg.flags);
        CheckDlgButton(dialog, ID_DATE, cfg.date);
        CheckDlgButton(dialog, ID_WEEKDAY, cfg.weekday);
    }
    int selection(int id) {
        auto index = SendDlgItemMessageW(dialog, id, LB_GETCURSEL, 0, 0);
        return index == LB_ERR ? -1 : int(SendDlgItemMessageW(dialog, id, LB_GETITEMDATA, index, 0));
    }
    static INT_PTR CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) noexcept {
        auto self = reinterpret_cast<Catalog*>(GetWindowLongPtrW(h, DWLP_USER));
        try {
            if (msg == WM_INITDIALOG) {
                self = reinterpret_cast<Catalog*>(l);
                SetWindowLongPtrW(h, DWLP_USER, l);
                self->dialog = h;
                for (auto title : {L"По верхним часам", L"По нижним часам"})
                    SendDlgItemMessageW(h, ID_DATEZONE, CB_ADDSTRING, 0, LPARAM(title));
                self->fill(self->current);
                CheckDlgButton(h, ID_STARTUP, fs::exists(shortcut()));
                SetForegroundWindow(h);
                return TRUE;
            }
            if (!self || msg != WM_COMMAND) return FALSE;
            switch (LOWORD(w)) {
            case ID_SEARCH1: case ID_SEARCH2:
                if (HIWORD(w) == EN_CHANGE) self->filter(LOWORD(w)-ID_SEARCH1, -1);
                return TRUE;
            case ID_RESET:
                self->fill(self->defaults());
                return TRUE;
            case IDOK: {
                auto checked = [h](int id) { return IsDlgButtonChecked(h, id) == BST_CHECKED; };
                Settings cfg{self->selection(ID_LIST1), self->selection(ID_LIST2),
                    int(SendDlgItemMessageW(h, ID_DATEZONE, CB_GETCURSEL, 0, 0)),
                    checked(ID_FLAGS), checked(ID_DATE), checked(ID_WEEKDAY)};
                if (cfg.first < 0 || cfg.second < 0) {
                    MessageBoxW(h, L"Выбери по одному городу в каждом списке.", L"DualClock", MB_ICONINFORMATION);
                    return TRUE;
                }
                self->save(cfg, checked(ID_STARTUP));
                EndDialog(h, IDOK);
                return TRUE;
            }
            case IDCANCEL: EndDialog(h, IDCANCEL); return TRUE;
            }
        } catch (...) {
            MessageBoxW(h, L"Не удалось применить настройки. Проверь доступ к профилю Windows.",
                        L"DualClock", MB_ICONERROR);
        }
        return FALSE;
    }
    void open(HWND host) {
        if (dialog) { SetForegroundWindow(dialog); return; }
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_SETTINGS), host, proc, LPARAM(this));
        dialog = nullptr;
    }
};
