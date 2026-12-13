#pragma once
#include "Catalog.h"
#include <commctrl.h>
#include <windowsx.h>

inline std::wstring optionLabel(const Option& opt) {
    SYSTEMTIME utc{}, local{};
    GetSystemTime(&utc);
    if (!SystemTimeToTzSpecificLocalTimeEx(&opt.zone, &utc, &local)) return opt.title;
    FILETIME f{}, g{};
    SystemTimeToFileTime(&utc, &f);
    SystemTimeToFileTime(&local, &g);
    int offset = int((std::bit_cast<INT64>(g) - std::bit_cast<INT64>(f)) / 600000000);
    wchar_t suffix[24];
    swprintf_s(suffix, L" (UTC%c%02d:%02d)", offset >= 0 ? L'+' : L'-', abs(offset)/60, abs(offset)%60);
    return opt.title + suffix;
}

// Search text only lives in the popup. Cancelling never mutates the row.
struct Picker {
    const Catalog& catalog;
    HWND anchor;
    int selected;
    HWND popup{}, list{};
    int choice = -1;

    void close() {
        // EndDialog can send WA_INACTIVE synchronously while hiding the popup.
        SetWindowLongPtrW(popup, DWLP_USER, 0);
        EndDialog(popup, choice < 0 ? IDCANCEL : IDOK);
    }

    void search() {
        wchar_t text[128]{};
        GetDlgItemTextW(popup, ID_SEARCH, text, _countof(text));
        auto query = normalize(text);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        ListBox_ResetContent(list);
        int index = 0;
        // City prefixes take precedence over matches in the middle of a word.
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < int(catalog.options.size()); ++i) {
                auto& opt = catalog.options[i];
                auto pos = opt.search.find(query);
                if (pos == std::wstring::npos) continue;
                bool prefix = pos == 0 || normalize(locations[opt.place].english).starts_with(query);
                if (prefix != (pass == 0)) continue;
                int at = ListBox_AddString(list, optionLabel(opt).c_str());
                if (at < 0) continue;
                ListBox_SetItemData(list, at, i);
                if (query.empty() && i == selected) index = at;
            }
        }
        ListBox_SetCurSel(list, index);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
    }
    static LRESULT CALLBACK keys(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) noexcept {
        if (msg == WM_GETDLGCODE && (w == VK_RETURN || w == VK_UP || w == VK_DOWN))
            return DLGC_WANTMESSAGE;
        if (msg == WM_KEYDOWN && w == VK_RETURN) {
            PostMessageW(GetParent(h), WM_COMMAND, IDOK, 0);
            return 0;
        }
        if (id == ID_SEARCH && msg == WM_KEYDOWN && (w == VK_UP || w == VK_DOWN)) {
            HWND box = GetDlgItem(GetParent(h), ID_RESULTS);
            int next = ListBox_GetCurSel(box) + (w == VK_DOWN ? 1 : -1);
            if (next >= 0 && next < ListBox_GetCount(box)) ListBox_SetCurSel(box, next);
            return 0;
        }
        if (id == ID_RESULTS && msg == WM_LBUTTONUP) {
            auto hit = SendMessageW(h, LB_ITEMFROMPOINT, 0, l);
            RECT rect{};
            if (!HIWORD(hit) && ListBox_GetItemRect(h, LOWORD(hit), &rect) != LB_ERR &&
                PtInRect(&rect, {GET_X_LPARAM(l), GET_Y_LPARAM(l)}))
                PostMessageW(GetParent(h), WM_COMMAND, IDOK, 0);
        }
        return DefSubclassProc(h, msg, w, l);
    }
    static INT_PTR CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) noexcept {
        auto self = reinterpret_cast<Picker*>(GetWindowLongPtrW(h, DWLP_USER));
        try {
            if (msg == WM_INITDIALOG) {
                self = reinterpret_cast<Picker*>(l);
                SetWindowLongPtrW(h, DWLP_USER, l);
                self->popup = h;
                self->list = GetDlgItem(h, ID_RESULTS);
                auto edit = GetDlgItem(h, ID_SEARCH);
                Edit_LimitText(edit, 120);
                SendMessageW(edit, EM_SETCUEBANNER, TRUE, LPARAM(L"Город, страна или часовой пояс"));
                SetWindowSubclass(edit, keys, ID_SEARCH, 0);
                SetWindowSubclass(self->list, keys, ID_RESULTS, 0);
                RECT r{}, size{};
                GetWindowRect(self->anchor, &r);
                GetWindowRect(h, &size);
                MONITORINFO monitor{sizeof(MONITORINFO)};
                GetMonitorInfoW(MonitorFromWindow(self->anchor, MONITOR_DEFAULTTONEAREST), &monitor);
                auto height = size.bottom - size.top;
                int y = r.bottom + height <= monitor.rcWork.bottom ? r.bottom : r.top - height;
                SetWindowPos(h, HWND_TOP, r.left, y, 0, 0, SWP_NOSIZE);
                self->search();
                return TRUE;
            }
            if (!self) return FALSE;
            if ((msg == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) ||
                (msg == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
                self->close();
                return TRUE;
            }
            if (msg == WM_COMMAND && LOWORD(w) == ID_SEARCH && HIWORD(w) == EN_CHANGE) {
                self->search();
                return TRUE;
            }
            if (msg == WM_COMMAND && LOWORD(w) == IDOK) {
                int i = ListBox_GetCurSel(self->list);
                if (i != LB_ERR) {
                    self->choice = int(ListBox_GetItemData(self->list, i));
                    self->close();
                }
                return TRUE;
            }
        } catch (...) { EndDialog(h, 0); }
        return FALSE;
    }
    int choose() {
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_PICK), catalog.dialog, proc, LPARAM(this));
        return choice;
    }
};
