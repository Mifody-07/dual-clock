#pragma once
#include "Picker.h"

struct SettingsDialog {
    Catalog& catalog;
    Settings draft;
    HWND h{};
    Snapshot preview{};
    int displayed = maxClocks;
    int drag = -1;
    bool filling{};
    bool valid = true;

    HWND item(int id) const { return GetDlgItem(h, id); }
    bool checked(int id) const { return IsDlgButtonChecked(h, id) == BST_CHECKED; }
    int count() const { return int(draft.cities.size()); }
    int px(int units) const { return MulDiv(units, GetDpiForWindow(h), 96); }

    static void flag(HDC dc, int x, int y, int w, int height, unsigned place) {
        if (!place) return;
        auto module = GetModuleHandleW(nullptr);
        auto resource = FindResourceW(module, MAKEINTRESOURCEW(1), RT_RCDATA);
        constexpr size_t stride = 27 * 18 * 4;
        auto index = locations[place].flag;
        if (!resource || index >= SizeofResource(module, resource)/stride) return;
        auto pixels = static_cast<const BYTE*>(LockResource(LoadResource(module, resource)));
        if (!pixels) return;
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER),27,-18,1,32,BI_RGB};
        StretchDIBits(dc, x, y, w, height, 0, 0, 27, 18, pixels + index*stride, &info, DIB_RGB_COLORS, SRCCOPY);
    }
    void paint(const DRAWITEMSTRUCT& draw) const {
        auto dc = draw.hDC;
        RECT r = draw.rcItem;
        SetBkMode(dc, TRANSPARENT);
        if (draw.CtlID == ID_PREVIEW) {
            FillRect(dc, &r, GetSysColorBrush(COLOR_3DFACE));
            int height = 4 + count()*16;
            for (auto& row : preview.calendar) if (*row.text) height += 15;
            int x = (r.right - px(48))/2;
            int y = (r.bottom - px(height))/2;
            RECT box{x,y,x+px(48),y+px(height)};
            SetDCBrushColor(dc, RGB(28,36,48));
            FillRect(dc, &box, HBRUSH(GetStockObject(DC_BRUSH)));
            SetTextColor(dc, RGB(255,255,255));
            y += px(2);
            auto print = [&](const Line& line, int rowHeight, bool icon) {
                if (!*line.text) return;
                if (icon) flag(dc, x+px(1), y+px(4), px(14), px(9), line.place);
                RECT label{x+px(icon ? 16 : 0),y,x+px(icon ? 47 : 48),y+px(rowHeight)};
                auto font = CreateFontW(-MulDiv(line.fontTenths,GetDpiForWindow(h),960),0,0,0,FW_NORMAL,
                    FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
                auto old = SelectObject(dc, font);
                DrawTextW(dc, line.text, -1, &label, DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
                SelectObject(dc, old);
                DeleteObject(font);
                y += px(rowHeight);
            };
            for (auto& row : preview.clocks) print(row, 16, preview.flags && row.place);
            for (auto& row : preview.calendar) print(row, 15, false);
            return;
        }
        int i = int(draw.CtlID) - ID_CITY;
        if (i < 0 || i >= count()) return;
        bool active = (draw.itemState & (ODS_FOCUS | ODS_SELECTED)) || drag == i;
        FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));
        FrameRect(dc, &r, GetSysColorBrush(active ? COLOR_HIGHLIGHT : COLOR_ACTIVEBORDER));
        auto& opt = catalog.options[draft.cities[i]];
        auto title = optionLabel(opt);
        int center = r.bottom/2;
        flag(dc, px(8), center-px(6), px(18), px(12), opt.place);
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        r.left += px(32);
        r.right -= px(24);
        DrawTextW(dc, title.c_str(), -1, &r, DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        int x = r.right+px(12);
        auto pen = SelectObject(dc, GetStockObject(DC_PEN));
        SetDCPenColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        MoveToEx(dc,x-px(4),center-px(2),nullptr);
        LineTo(dc,x,center+px(2));
        LineTo(dc,x+px(4),center-px(2));
        SelectObject(dc, pen);
    }
    void refresh() {
        SYSTEMTIME utc{};
        GetSystemTime(&utc);
        valid = !draft.date || !dateLabel(draft.datePattern, utc).empty();
        auto value = catalog.formatter.format(draft, catalog.options, utc);
        if (memcmp(&value, &preview, sizeof value)) {
            preview = value;
            InvalidateRect(item(ID_PREVIEW), nullptr, FALSE);
        }
        bool reduced = false;
        for (auto& row : preview.calendar) reduced |= *row.text && row.fontTenths < 90;
        for (auto& row : preview.clocks) reduced |= *row.text && row.fontTenths < 90;
        PCWSTR note = !valid ? L"Проверь формат даты. Примеры: dd.MM, дд.мм.гг, yyyy-MM-dd."
            : reduced ? L"Строка шире панели. Шрифт уменьшен. Для крупных цифр выбери короткий формат."
            : *preview.calendar[1].text ? L"День недели перенесён на отдельную строку."
            : L"Можно ввести свой формат даты, например дд.мм.гг.";
        wchar_t old[160]{};
        GetDlgItemTextW(h, ID_NOTE, old, _countof(old));
        if (wcscmp(old, note)) SetDlgItemTextW(h, ID_NOTE, note);
        EnableWindow(item(IDOK), valid);
        EnableWindow(item(ID_DATEZONE), draft.date || draft.weekday);
        EnableWindow(item(ID_DATEFMT), draft.date);
        EnableWindow(item(ID_DAYFMT), draft.weekday);
    }
    void arrange() {
        int n = count();
        const bool resized = displayed != n;
        if (resized) {
            RECT step{0,0,0,23};
            MapDialogRect(h, &step);
            int dy = (n-displayed)*step.bottom;
            RECT window{}, add{};
            GetWindowRect(h, &window);
            GetWindowRect(item(ID_ADD), &add);
            // Move the lower section as a unit. Copying pixels between overlapping
            // old and new positions leaves pieces of other labels in the controls.
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | SWP_NOREDRAW;
            auto batch = BeginDeferWindowPos(24);
            winrt::check_bool(batch != nullptr);
            for (auto child = GetWindow(h,GW_CHILD); child; child = GetWindow(child,GW_HWNDNEXT)) {
                RECT r{};
                GetWindowRect(child, &r);
                int id = GetDlgCtrlID(child);
                if (r.top < add.top || (id >= ID_GRIP && id < ID_REMOVE+maxClocks)) continue;
                POINT p{r.left,r.top};
                ScreenToClient(h, &p);
                batch = DeferWindowPos(batch, child, nullptr, p.x, p.y+dy, 0, 0, flags | SWP_NOSIZE);
                winrt::check_bool(batch != nullptr);
            }
            winrt::check_bool(EndDeferWindowPos(batch));
            MONITORINFO mi{sizeof(MONITORINFO)};
            GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
            int height = window.bottom-window.top+dy;
            int y = std::max<int>(mi.rcWork.top, std::min<int>(window.top-dy/2, mi.rcWork.bottom-height));
            SetWindowPos(h,nullptr,window.left,y,window.right-window.left,height,flags);
            displayed = n;
        }
        auto zone = item(ID_DATEZONE);
        ComboBox_ResetContent(zone);
        for (int i = 0; i < maxClocks; ++i) {
            for (int base : {ID_GRIP,ID_CITY,ID_REMOVE})
                ShowWindow(item(base+i),i < n && (base != ID_REMOVE || n > 2) ? SW_SHOWNA : SW_HIDE);
            if (i >= n) continue;
            auto title = optionLabel(catalog.options[draft.cities[i]]);
            SetDlgItemTextW(h,ID_CITY+i,title.c_str());
            InvalidateRect(item(ID_CITY+i),nullptr,FALSE);
            ComboBox_AddString(zone,title.c_str());
        }
        ComboBox_SetCurSel(zone,draft.dateZone);
        EnableWindow(item(ID_ADD), n < maxClocks);
        refresh();
        if (resized) {
            RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME |
                         RDW_ALLCHILDREN | RDW_UPDATENOW);
        }
    }
    void fill() {
        filling = true;
        ComboBox_SetCurSel(item(ID_TIMEFMT),draft.timeStyle);
        SetDlgItemTextW(h,ID_DATEFMT,draft.datePattern.c_str());
        ComboBox_SetCurSel(item(ID_DAYFMT),draft.weekdayStyle);
        CheckDlgButton(h,ID_FLAGS,draft.flags);
        CheckDlgButton(h,ID_DATE,draft.date);
        CheckDlgButton(h,ID_WEEKDAY,draft.weekday);
        arrange();
        filling = false;
    }
    void reorder(int from, int to) {
        if (to < 0 || to >= count() || from == to) return;
        draft.move(from,to);
        arrange();
        SetFocus(item(ID_GRIP+to));
    }
    static LRESULT CALLBACK grip(HWND button, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) noexcept {
        auto self = reinterpret_cast<SettingsDialog*>(data);
        try {
            if (msg == WM_SETCURSOR) { SetCursor(LoadCursorW(nullptr,IDC_SIZEALL)); return TRUE; }
            if (msg == WM_GETDLGCODE && (w == VK_UP || w == VK_DOWN)) return DLGC_WANTMESSAGE;
            if (msg == WM_KEYDOWN && (w == VK_UP || w == VK_DOWN)) {
                self->reorder(int(id), int(id) + (w == VK_UP ? -1 : 1));
                return 0;
            }
            if (msg == WM_LBUTTONDOWN) {
                self->drag = int(id);
                SetCapture(button);
                SetFocus(button);
                InvalidateRect(self->item(ID_CITY+int(id)),nullptr,FALSE);
                return 0;
            }
            if (msg == WM_MOUSEMOVE && GetCapture() == button && self->drag >= 0) {
                POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                ClientToScreen(button,&pt);
                for (int i = 0; i < self->count(); ++i) {
                    RECT r{};
                    GetWindowRect(self->item(ID_GRIP+i),&r);
                    if (pt.y >= r.top && pt.y < r.bottom && i != self->drag) {
                        int old = self->drag;
                        self->drag = i;
                        self->reorder(old,i);
                        break;
                    }
                }
                return 0;
            }
            if (msg == WM_LBUTTONUP && GetCapture() == button) { ReleaseCapture(); return 0; }
            if (msg == WM_CAPTURECHANGED && self->drag >= 0) {
                InvalidateRect(self->item(ID_CITY+self->drag),nullptr,FALSE);
                self->drag = -1;
            }
        } catch (...) { if (GetCapture() == button) ReleaseCapture(); }
        return DefSubclassProc(button,msg,w,l);
    }
    void init() {
        for (auto text : timePatterns) ComboBox_AddString(item(ID_TIMEFMT),text);
        for (auto text : datePatterns) ComboBox_AddString(item(ID_DATEFMT),text);
        for (auto text : weekdayStyles) ComboBox_AddString(item(ID_DAYFMT),text);
        ComboBox_LimitText(item(ID_DATEFMT),20);
        for (int i = 0; i < maxClocks; ++i)
            SetWindowSubclass(item(ID_GRIP+i),grip,i,DWORD_PTR(this));
        CheckDlgButton(h,ID_STARTUP,fs::exists(shortcut()));
        fill();
        SetTimer(h,1,1000,nullptr);
        SetForegroundWindow(h);
    }
    void command(int id, int code) {
        if (filling) return;
        if ((id >= ID_CITY && id < ID_CITY+count()) || (id == ID_ADD && count() < maxClocks)) {
            int index = id == ID_ADD ? count() : id-ID_CITY;
            Picker picker{catalog,item(id),index == count() ? -1 : draft.cities[index]};
            int picked = picker.choose();
            if (picked < 0) return;
            if (index == count()) draft.cities.push_back(picked);
            else draft.cities[index] = picked;
            arrange();
            SetFocus(item(ID_CITY+index));
            return;
        }
        if (id >= ID_REMOVE && id < ID_REMOVE+count()) {
            draft.remove(id-ID_REMOVE);
            arrange();
            SetFocus(item(ID_ADD));
            return;
        }
        if (id == IDCANCEL) { EndDialog(h,IDCANCEL); return; }
        if (id == ID_RESET) { draft = catalog.defaults(); fill(); return; }
        if (id == IDOK) {
            if (!valid) return;
            catalog.save(draft,checked(ID_STARTUP));
            EndDialog(h,IDOK);
            return;
        }
        if (code == CBN_SELCHANGE || code == CBN_EDITCHANGE || code == BN_CLICKED) {
            draft.dateZone = std::max(0,ComboBox_GetCurSel(item(ID_DATEZONE)));
            draft.timeStyle = std::max(0,ComboBox_GetCurSel(item(ID_TIMEFMT)));
            draft.weekdayStyle = std::max(0,ComboBox_GetCurSel(item(ID_DAYFMT)));
            if (id == ID_DATEFMT) {
                wchar_t pattern[32]{};
                int n = ComboBox_GetCurSel(item(ID_DATEFMT));
                if (code == CBN_SELCHANGE && n >= 0) ComboBox_GetLBText(item(ID_DATEFMT),n,pattern);
                else GetDlgItemTextW(h,ID_DATEFMT,pattern,_countof(pattern));
                draft.datePattern = pattern;
            }
            draft.flags = checked(ID_FLAGS);
            draft.date = checked(ID_DATE);
            draft.weekday = checked(ID_WEEKDAY);
            refresh();
        }
    }
    static INT_PTR CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) noexcept {
        auto self = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(h,DWLP_USER));
        try {
            if (msg == WM_INITDIALOG) {
                self = reinterpret_cast<SettingsDialog*>(l);
                SetWindowLongPtrW(h,DWLP_USER,l);
                self->catalog.dialog = self->h = h;
                self->init();
                return TRUE;
            }
            if (!self) return FALSE;
            switch (msg) {
            case WM_TIMER: self->refresh(); return TRUE;
            case WM_DRAWITEM: self->paint(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
            case WM_COMMAND: self->command(LOWORD(w),HIWORD(w)); return TRUE;
            case WM_CLOSE: EndDialog(h,IDCANCEL); return TRUE;
            }
        } catch (...) {
            if (msg == WM_TIMER) KillTimer(h,1);
            MessageBoxW(h,L"Не удалось применить настройки. Проверь доступ к профилю Windows.",L"DualClock",MB_ICONERROR);
        }
        return FALSE;
    }
};

inline void Catalog::open(HWND host) {
    if (dialog) { SetForegroundWindow(dialog); return; }
    SettingsDialog window{*this,current};
    DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_SETTINGS),host,
                    SettingsDialog::proc,LPARAM(&window));
    dialog = nullptr;
}
