#include "ClockId.h"
#include "XamlSite.h"
#include "Shared.h"
#include "Flags.h"
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <memory>

using namespace winrt;
namespace automation = x::Automation;

struct Row {
    c::Grid line;
    c::TextBlock text;
    unsigned flagId = 0;
    explicit Row(const wchar_t* id) {
        line.Height(16);
        line.Width(46);
        text.FontFamily(x::Media::FontFamily(L"Segoe UI"));
        text.FontSize(11.5);
        text.VerticalAlignment(x::VerticalAlignment::Center);
        text.TextAlignment(x::TextAlignment::Center);
        automation::AutomationProperties::SetAutomationId(text, id);
        line.Children().Append(text);
    }
    void update(int minutes, unsigned place, bool show) {
        unsigned wanted = show ? place : 0;
        if (wanted != flagId) {
            if (flagId) line.Children().RemoveAt(1);
            if (wanted) {
                auto flag = flags::make(locations[wanted]);
                flag.HorizontalAlignment(x::HorizontalAlignment::Left);
                line.Children().Append(flag);
            }
            text.Margin({wanted ? 15.0 : 0.0,0,0,0});
            flagId = wanted;
        }
        wchar_t value[6];
        swprintf_s(value, L"%02d:%02d", minutes / 60, minutes % 60);
        text.Text(value);
        automation::AutomationProperties::SetName(text, hstring(locations[place].city) + L" " + value);
    }
};

struct Clock {
    weak_ref<c::Grid> grid;
    weak_ref<c::StackPanel> original;
    weak_ref<c::TextBlock> source;
    c::StackPanel display;
    Row first{L"DualClock.First"}, second{L"DualClock.Second"};
    c::TextBlock date;
    x::DispatcherTimer timer;
    event_token tick{};
    HANDLE file{};
    State* state{};
    LONG owner{};
    LONG64 previous = -1;
    double oldOpacity{};
    bool hadOpacity{};

    // The tray handles ContextRequested independently of RightTapped. Consume
    // both routes but signal the host only once per gesture.
    static void enableMenu(c::StackPanel const& surface, DWORD ownerId) {
        auto open = [ownerId, last = std::make_shared<ULONGLONG>(0)]() noexcept {
            auto now = GetTickCount64();
            if (*last && now - *last < 250) return true;
            auto event = OpenEventW(EVENT_MODIFY_STATE, FALSE, menuName);
            if (!event) return false;
            AllowSetForegroundWindow(ownerId);
            bool sent = SetEvent(event) != FALSE;
            CloseHandle(event);
            if (!sent) return false;
            *last = now;
            return true;
        };
        surface.ContextRequested([open](auto&&, x::Input::ContextRequestedEventArgs const& e) noexcept {
            try { if (open()) e.Handled(true); } catch (...) {}
        });
        surface.RightTapped([open](auto&&, x::Input::RightTappedRoutedEventArgs const& e) noexcept {
            try { if (open()) e.Handled(true); } catch (...) {}
        });
    }

    Clock(c::Grid const& g, c::StackPanel const& stack, c::TextBlock const& text)
        : grid(g), original(stack), source(text) {
        display.Name(L"DualClock");
        display.Background(x::Media::SolidColorBrush(Windows::UI::Colors::Transparent()));
        display.HorizontalAlignment(x::HorizontalAlignment::Stretch);
        display.VerticalAlignment(x::VerticalAlignment::Center);
        // Reuse the horizontal padding and reserve height for all three rows.
        auto p = g.Padding();
        display.Margin({-p.Left, -p.Top, -p.Right, -p.Bottom});
        display.Padding({0,2,0,2});
        display.Children().Append(first.line);
        display.Children().Append(second.line);
        date.FontFamily(x::Media::FontFamily(L"Segoe UI"));
        date.FontSize(11);
        date.TextAlignment(x::TextAlignment::Center);
        automation::AutomationProperties::SetAutomationId(date, L"DualClock.Date");
        display.Children().Append(date);
        oldOpacity = stack.Opacity();
        hadOpacity = stack.ReadLocalValue(x::UIElement::OpacityProperty()) != x::DependencyProperty::UnsetValue();
        file = OpenFileMappingW(FILE_MAP_WRITE, FALSE, mappingName);
        if (file) state = static_cast<State*>(MapViewOfFile(file, FILE_MAP_WRITE, 0, 0, sizeof(State)));
        if (state) owner = state->owner;
    }
    ~Clock() {
        if (state) UnmapViewOfFile(state);
        if (file) CloseHandle(file);
    }
    void stop() noexcept {
        try {
            if (auto stack = original.get()) {
                if (hadOpacity) stack.Opacity(oldOpacity);
                else stack.ClearValue(x::UIElement::OpacityProperty());
            }
        } catch (...) {}
        try {
            uint32_t index{};
            auto g = grid.get();
            if (g && g.Children().IndexOf(display, index)) g.Children().RemoveAt(index);
        } catch (...) {}
        try { timer.Stop(); timer.Tick(tick); } catch (...) {}
    }
    bool refresh() {
        auto g = grid.get();
        auto stack = original.get();
        auto text = source.get();
        RECT r{};
        if (!owner || state->owner != owner || age(state->heartbeat) > 15000 ||
            !g || !stack || !text || !g.IsLoaded() || !text.IsLoaded() ||
            g.ActualWidth() < 46 || g.ActualHeight() < 32 ||
            !GetWindowRect(FindWindowW(L"Shell_TrayWnd", nullptr), &r) ||
            r.right - r.left >= r.bottom - r.top) return false;
        auto value = InterlockedCompareExchange64(&state->snapshot, 0, 0);
        if (value != previous) {
            constexpr const wchar_t* days[]{L"Вс", L"Пн", L"Вт", L"Ср", L"Чт", L"Пт", L"Сб"};
            auto now = std::bit_cast<Snapshot>(value);
            if (now.first >= 1440 || now.second >= 1440 || now.weekday >= 7 ||
                now.place1 >= _countof(locations) || now.place2 >= _countof(locations) ||
                !now.day || now.day > 31 || !now.month || now.month > 12) return false;
            first.update(int(now.first), unsigned(now.place1), now.showFlags != 0);
            second.update(int(now.second), unsigned(now.place2), now.showFlags != 0);
            wchar_t label[9]{};
            if (now.showDate) swprintf_s(label, L"%02d.%02d", int(now.day), int(now.month));
            if (now.showWeekday) {
                if (now.showDate) wcscat_s(label, L" ");
                wcscat_s(label, days[now.weekday]);
            }
            date.Visibility(*label ? x::Visibility::Visible : x::Visibility::Collapsed);
            if (date.Text() != label) date.Text(label);
            previous = value;
        }
        if (first.text.Foreground() != text.Foreground()) {
            first.text.Foreground(text.Foreground());
            second.text.Foreground(text.Foreground());
            date.Foreground(text.Foreground());
        }
        InterlockedExchange(&state->rendered, GetTickCount());
        return true;
    }
};

void onClockText(c::TextBlock const& text) {
    auto stack = Tree::GetParent(text).try_as<c::StackPanel>();
    if (!stack || stack.Name() != L"DateTimeStackPanel") return;
    auto grid = Tree::GetParent(stack).try_as<c::Grid>();
    if (!grid || grid.Name() != L"ContainerGrid" ||
        get_class_name(Tree::GetParent(grid)) != L"SystemTray.DateTimeIconContent") return;
    for (auto const& child : grid.Children()) {
        auto el = child.try_as<x::FrameworkElement>();
        if (el && el.Name() == L"DualClock") return;
    }
    auto clock = std::make_shared<Clock>(grid, stack, text);
    if (!clock->refresh()) return;
    try {
        // Keep the original measured and clickable, including the date flyout.
        Clock::enableMenu(clock->display, clock->owner);
        grid.Children().Append(clock->display);
        stack.Opacity(0);
        clock->timer.Interval(std::chrono::seconds(1));
        clock->tick = clock->timer.Tick([clock](auto&&, auto&&) noexcept {
            try { if (clock->refresh()) return; } catch (...) {}
            clock->stop();
        });
        clock->timer.Start();
    } catch (...) { clock->stop(); }
}
