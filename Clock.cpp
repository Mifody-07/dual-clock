#include "ClockId.h"
#include "XamlSite.h"
#include "Shared.h"
#include "Flags.h"
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <memory>

using namespace winrt;
namespace automation = x::Automation;

static c::Grid row(bool singapore, c::TextBlock const& text) {
    c::Grid line;
    line.Height(16);
    line.Width(46);
    auto flag = flags::make(singapore);
    flag.HorizontalAlignment(x::HorizontalAlignment::Left);
    line.Children().Append(flag);
    text.FontFamily(x::Media::FontFamily(L"Segoe UI"));
    text.FontSize(11.5);
    text.Margin({15,0,0,0});
    text.VerticalAlignment(x::VerticalAlignment::Center);
    text.TextAlignment(x::TextAlignment::Center);
    automation::AutomationProperties::SetAutomationId(text, singapore ? L"DualClock.SG" : L"DualClock.RU");
    line.Children().Append(text);
    return line;
}

static void setTime(c::TextBlock const& text, int minutes, const wchar_t* city) {
    wchar_t value[6];
    swprintf_s(value, L"%02d:%02d", minutes / 60, minutes % 60);
    text.Text(value);
    automation::AutomationProperties::SetName(text, hstring(city) + L" " + value);
}

struct Clock {
    weak_ref<c::Grid> grid;
    weak_ref<c::StackPanel> original;
    weak_ref<c::TextBlock> source;
    c::StackPanel display;
    c::TextBlock sg, ru, date;
    x::DispatcherTimer timer;
    event_token tick{};
    HANDLE file{};
    State* state{};
    LONG owner{};
    LONG64 previous = -1;
    double oldOpacity{};
    bool hadOpacity{};

    Clock(c::Grid const& g, c::StackPanel const& stack, c::TextBlock const& text)
        : grid(g), original(stack), source(text) {
        display.Name(L"DualClock");
        display.IsHitTestVisible(false);
        display.HorizontalAlignment(x::HorizontalAlignment::Center);
        display.VerticalAlignment(x::VerticalAlignment::Center);
        // Reuse the horizontal padding and reserve height for all three rows.
        auto p = g.Padding();
        display.Margin({-p.Left, 2 - p.Top, -p.Right, 2 - p.Bottom});
        display.Children().Append(row(true, sg));
        display.Children().Append(row(false, ru));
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
            if (now.singapore >= 1440 || now.moscow >= 1440 || now.weekday >= 7 ||
                !now.day || now.day > 31 || !now.month || now.month > 12) return false;
            setTime(sg, now.singapore, L"Сингапур");
            setTime(ru, now.moscow, L"Москва");
            wchar_t label[9];
            swprintf_s(label, L"%02d.%02d %s", now.day, now.month, days[now.weekday]);
            if (date.Text() != label) date.Text(label);
            previous = value;
        }
        if (sg.Foreground() != text.Foreground()) {
            sg.Foreground(text.Foreground());
            ru.Foreground(text.Foreground());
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
