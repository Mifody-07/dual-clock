#pragma once
#include "Format.h"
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

inline std::wstring normalize(std::wstring s) {
    CharLowerBuffW(s.data(), DWORD(s.size()));
    std::replace(s.begin(), s.end(), L'ё', L'е');
    std::replace(s.begin(), s.end(), L'-', L' ');
    return s;
}

struct Catalog {
    std::vector<Option> options;
    Formatter formatter;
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
        return {{find(L"Singapore Standard Time", L"Asia/Singapore", 0),
                 find(L"Russian Standard Time", L"Europe/Moscow", 0)}};
    }
    void load() {
        std::ifstream input(configPath(), std::ios::binary);
        if (!input) return;
        try {
            std::string bytes((std::istreambuf_iterator<char>(input)), {});
            auto obj = json::JsonObject::Parse(winrt::to_hstring(bytes));
            Settings cfg = defaults();
            if (obj.HasKey(L"clocks")) {
                auto clocks = obj.GetNamedArray(L"clocks");
                if (clocks.Size() < 2 || clocks.Size() > maxClocks) return;
                auto index = obj.GetNamedNumber(L"dateIndex", 0);
                for (unsigned i = 0; i < clocks.Size(); ++i) {
                    auto row = clocks.GetObjectAt(i);
                    int city = find(row.GetNamedString(L"zone"), row.GetNamedString(L"city"), -1);
                    if (city < 0) return;
                    if (i < 2) cfg.cities[i] = city;
                    else cfg.cities.push_back(city);
                    if (index == i) cfg.dateZone = int(i);
                }
                auto time = obj.GetNamedString(L"timeFormat", L"HH:mm");
                for (int i = 0; i < _countof(timePatterns); ++i)
                    if (time == timePatterns[i]) cfg.timeStyle = i;
                auto day = obj.GetNamedString(L"weekdayFormat", L"Пн");
                for (int i = 0; i < _countof(weekdayStyles); ++i)
                    if (day == weekdayStyles[i]) cfg.weekdayStyle = i;
                auto pattern = obj.GetNamedString(L"dateFormat", L"dd.MM");
                SYSTEMTIME today{};
                GetSystemTime(&today);
                if (pattern.size() <= 20 && !dateLabel(pattern.c_str(), today).empty())
                    cfg.datePattern = pattern.c_str();
            } else {
                cfg.cities[0] = find(obj.GetNamedString(L"firstZone"), obj.GetNamedString(L"firstCity"), cfg.cities[0]);
                cfg.cities[1] = find(obj.GetNamedString(L"secondZone"), obj.GetNamedString(L"secondCity"), cfg.cities[1]);
                cfg.dateZone = obj.GetNamedBoolean(L"dateFromSecond", false);
            }
            cfg.flags = obj.GetNamedBoolean(L"showFlags", true);
            cfg.date = obj.GetNamedBoolean(L"showDate", true);
            cfg.weekday = obj.GetNamedBoolean(L"showWeekday", true);
            current = cfg;
        } catch (winrt::hresult_error const&) { /* Use defaults for damaged JSON. */ }
    }
    void save(Settings cfg, bool autorun) {
        json::JsonObject obj;
        auto& a = options.at(cfg.cities[0]);
        auto& b = options.at(cfg.cities[1]);
        using J = json::JsonValue;
        json::JsonArray clocks;
        for (int id : cfg.cities) {
            const auto& opt = options.at(id);
            json::JsonObject row;
            row.Insert(L"zone", J::CreateStringValue(opt.zone.TimeZoneKeyName));
            row.Insert(L"city", J::CreateStringValue(locations[opt.place].id));
            clocks.Append(row);
        }
        obj.Insert(L"clocks", clocks);
        obj.Insert(L"dateIndex", J::CreateNumberValue(cfg.dateZone));
        obj.Insert(L"timeFormat", J::CreateStringValue(timePatterns[cfg.timeStyle]));
        obj.Insert(L"weekdayFormat", J::CreateStringValue(weekdayStyles[cfg.weekdayStyle]));
        obj.Insert(L"dateFormat", J::CreateStringValue(cfg.datePattern));
        // Retain the first two cities for rollback to 1.2.
        obj.Insert(L"firstZone", J::CreateStringValue(a.zone.TimeZoneKeyName));
        obj.Insert(L"secondZone", J::CreateStringValue(b.zone.TimeZoneKeyName));
        obj.Insert(L"firstCity", J::CreateStringValue(locations[a.place].id));
        obj.Insert(L"secondCity", J::CreateStringValue(locations[b.place].id));
        obj.Insert(L"dateFromSecond", J::CreateBooleanValue(cfg.dateZone == 1));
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

    void open(HWND host);
};
