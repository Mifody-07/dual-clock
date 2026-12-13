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
    void update(Line const& data, bool show) {
        line.Visibility(*data.text ? x::Visibility::Visible : x::Visibility::Collapsed);
        if (!*data.text) return;
        unsigned place = data.place;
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
        text.FontSize(data.fontTenths / 10.0);
        text.Text(data.text);
        automation::AutomationProperties::SetName(text, hstring(locations[place].city) + L" " + data.text);
    }
};

struct Clock {
    weak_ref<c::Grid> grid;
    weak_ref<c::StackPanel> original;
    weak_ref<c::TextBlock> source;
    c::StackPanel display;
    Row rows[maxClocks]{Row(L"DualClock.First"), Row(L"DualClock.Second"),
                        Row(L"DualClock.Third"), Row(L"DualClock.Fourth")};
    c::TextBlock calendar[2];
    x::DispatcherTimer timer;
    event_token tick{};
    HANDLE file{};
    State* state{};
    LONG owner{};
    Snapshot previous{};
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
        // Reuse the horizontal padding and let XAML measure the visible rows.
        auto p = g.Padding();
        display.Margin({-p.Left, -p.Top, -p.Right, -p.Bottom});
        display.Padding({0,2,0,2});
        for (auto& row : rows) display.Children().Append(row.line);
        for (int i = 0; i < 2; ++i) {
            auto& label = calendar[i];
            label.FontFamily(x::Media::FontFamily(L"Segoe UI"));
            label.TextAlignment(x::TextAlignment::Center);
            automation::AutomationProperties::SetAutomationId(label, i ? L"DualClock.Weekday" : L"DualClock.Date");
            display.Children().Append(label);
        }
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
        Snapshot value{};
        if (!state->exchange(value, false)) return *previous.clocks[0].text != 0;
        if (memcmp(&value, &previous, sizeof value)) {
            auto valid = [](const Line& line) {
                return !line.text[31] && line.place < _countof(locations) &&
                    (!*line.text || (line.fontTenths >= 50 && line.fontTenths <= 120));
            };
            for (auto& row : value.clocks) if (!valid(row)) return false;
            for (auto& row : value.calendar) if (!valid(row)) return false;
            if (!*value.clocks[0].text || !*value.clocks[1].text) return false;
            for (int i = 0; i < maxClocks; ++i) rows[i].update(value.clocks[i], value.flags != 0);
            for (int i = 0; i < 2; ++i) {
                auto& data = value.calendar[i];
                calendar[i].Visibility(*data.text ? x::Visibility::Visible : x::Visibility::Collapsed);
                if (*data.text) calendar[i].FontSize(data.fontTenths / 10.0);
                calendar[i].Text(data.text);
            }
            previous = value;
        }
        if (rows[0].text.Foreground() != text.Foreground()) {
            for (auto& row : rows) row.text.Foreground(text.Foreground());
            for (auto& label : calendar) label.Foreground(text.Foreground());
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
