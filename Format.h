#pragma once
#include "Shared.h"
#include <winrt/base.h>
#include <dwrite.h>
#include <algorithm>
#include <string>
#include <vector>
#pragma comment(lib, "dwrite.lib")

inline constexpr PCWSTR timePatterns[]{L"HH:mm", L"H:mm", L"HH:mm:ss", L"h:mm tt", L"hh:mm tt"};
inline constexpr PCWSTR datePatterns[]{L"dd.MM", L"MM.dd", L"dd/MM", L"dd.MM.yy",
    L"dd.MM.yyyy", L"MM.dd.yyyy", L"MM/dd/yyyy", L"yyyy-MM-dd", L"dd MMM"};
inline constexpr PCWSTR weekdayStyles[]{L"Пн", L"ПН", L"пн", L"Mon", L"MON", L"Понедельник"};

struct Option {
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    unsigned place;
    std::wstring title, search;
};

struct Settings {
    std::vector<int> cities;
    int dateZone = 0;
    bool flags = true, date = true, weekday = true;
    int weekdayStyle = 0;
    std::wstring timePattern = timePatterns[0];
    std::wstring datePattern = datePatterns[0];

    void move(int from, int to) {
        int step = from < to ? 1 : -1;
        for (int i = from; i != to; i += step) {
            std::swap(cities[i], cities[i+step]);
            if (dateZone == i) dateZone += step;
            else if (dateZone == i+step) dateZone -= step;
        }
    }
    void remove(int at) {
        if (cities.size() <= 2) return;
        cities.erase(cities.begin() + at);
        if (dateZone == at) dateZone = 0;
        else if (dateZone > at) --dateZone;
    }
};

// Accept only the supported tokens, never arbitrary Win32 format strings.
inline std::wstring timeFormat(std::wstring pattern) {
    for (auto& ch : pattern) {
        if (ch == L'ч' || ch == L'Ч') ch = L'H';
        if (ch == L'м' || ch == L'М' || ch == L'M') ch = L'm';
        if (ch == L'с' || ch == L'С') ch = L's';
    }
    std::wstring_view rest(pattern);
    if (rest.empty() || (rest.front() != L'H' && rest.front() != L'h')) return {};
    auto hour = rest.front();
    rest.remove_prefix(1);
    if (rest.starts_with(hour)) rest.remove_prefix(1);
    if (rest.size() < 3 || !wcschr(L":.-", rest.front()) || rest.substr(1,2) != L"mm") return {};
    auto separator = rest.front();
    rest.remove_prefix(3);
    if (rest.starts_with(separator) && rest.substr(1,2) == L"ss") rest.remove_prefix(3);
    if (!rest.empty() && !(hour == L'h' && rest == L" tt")) return {};
    return pattern;
}

inline std::wstring timeLabel(const std::wstring& format, const SYSTEMTIME& local) {
    wchar_t time[32]{};
    winrt::check_bool(GetTimeFormatEx(L"en-US", 0, &local, format.c_str(), time, _countof(time)));
    return time;
}

inline std::wstring dateLabel(std::wstring pattern, const SYSTEMTIME& t) {
    constexpr PCWSTR months[]{L"янв",L"фев",L"мар",L"апр",L"май",L"июн",
                              L"июл",L"авг",L"сен",L"окт",L"ноя",L"дек"};
    for (auto& ch : pattern) {
        if (ch == L'д' || ch == L'Д') ch = L'd';
        if (ch == L'м' || ch == L'М' || ch == L'm') ch = L'M';
        if (ch == L'г' || ch == L'Г') ch = L'y';
    }
    std::wstring out;
    bool day = false, month = false, year = false;
    for (size_t i = 0; i < pattern.size();) {
        wchar_t ch = pattern[i++];
        if (wcschr(L" .-/", ch)) {
            if (i == 1 || i == pattern.size() || wcschr(L" .-/", pattern[i])) return {};
            out += ch;
            continue;
        }
        int n = 1;
        while (i < pattern.size() && pattern[i] == ch) { ++i; ++n; }
        int number{};
        if (ch == L'd' && n <= 2 && !day) { day = true; number = t.wDay; }
        else if (ch == L'M' && n <= 3 && !month) {
            month = true;
            if (n == 3) { out += months[t.wMonth-1]; continue; }
            number = t.wMonth;
        } else if (ch == L'y' && (n == 2 || n == 4) && !year) {
            year = true;
            number = n == 2 ? t.wYear % 100 : t.wYear;
        } else return {};
        if (number < 10 && n == 2) out += L'0';
        out += std::to_wstring(number);
    }
    return day && month ? out : L"";
}

inline std::wstring weekdayLabel(int style, int day) {
    constexpr PCWSTR ru[]{L"Вс",L"Пн",L"Вт",L"Ср",L"Чт",L"Пт",L"Сб"};
    constexpr PCWSTR en[]{L"Sun",L"Mon",L"Tue",L"Wed",L"Thu",L"Fri",L"Sat"};
    constexpr PCWSTR full[]{L"Воскресенье",L"Понедельник",L"Вторник",L"Среда",L"Четверг",L"Пятница",L"Суббота"};
    if (style == 5) return full[day];
    std::wstring label = style >= 3 ? en[day] : ru[day];
    if (style == 1 || style == 4) CharUpperBuffW(label.data(), DWORD(label.size()));
    if (style == 2) CharLowerBuffW(label.data(), DWORD(label.size()));
    return label;
}

// The settings preview and taskbar use the very same measured lines.
struct Formatter {
    winrt::com_ptr<IDWriteFactory> factory;
    winrt::com_ptr<IDWriteTextFormat> font;
    Formatter() {
        winrt::check_hresult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                                  reinterpret_cast<IUnknown**>(factory.put())));
        winrt::check_hresult(factory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11, L"ru-RU", font.put()));
    }
    float width(const std::wstring& text) const {
        winrt::com_ptr<IDWriteTextLayout> layout;
        winrt::check_hresult(factory->CreateTextLayout(text.c_str(), UINT32(text.size()), font.get(),
                                                       1000, 100, layout.put()));
        DWRITE_TEXT_METRICS metrics{};
        winrt::check_hresult(layout->GetMetrics(&metrics));
        return metrics.width;
    }
    void fit(Line& line, const std::wstring& label, int size, int space) const {
        if (label.empty()) return;
        wcscpy_s(line.text, label.c_str());
        line.fontTenths = std::clamp(int(space * 110 / std::max(1.f, width(label))), 50, size);
    }
    Snapshot format(const Settings& cfg, const std::vector<Option>& options, const SYSTEMTIME& utc) const {
        Snapshot result{};
        result.flags = cfg.flags;
        SYSTEMTIME date{};
        auto format = timeFormat(cfg.timePattern);
        for (int i = 0; i < int(cfg.cities.size()); ++i) {
            auto& opt = options.at(cfg.cities[i]);
            SYSTEMTIME local{};
            winrt::check_bool(SystemTimeToTzSpecificLocalTimeEx(&opt.zone, &utc, &local));
            if (i == cfg.dateZone) date = local;
            result.clocks[i].place = opt.place;
            fit(result.clocks[i], timeLabel(format, local), 115, cfg.flags && opt.place ? 30 : 45);
        }
        auto d = cfg.date ? dateLabel(cfg.datePattern, date) : L"";
        auto w = cfg.weekday ? weekdayLabel(cfg.weekdayStyle, date.wDayOfWeek) : L"";
        if (!d.empty() && !w.empty() && width(d + L" " + w) > 45) {
            fit(result.calendar[0], d, 110, 45);
            fit(result.calendar[1], w, 110, 45);
        } else {
            fit(result.calendar[0], d + (!d.empty() && !w.empty() ? L" " : L"") + w, 110, 45);
        }
        return result;
    }
};
