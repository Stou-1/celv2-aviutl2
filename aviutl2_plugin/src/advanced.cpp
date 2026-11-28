#include "advanced.h"

#include <commctrl.h>

#include <vector>

#include "resource.h"
#include "settings.h"

namespace celv2 {

namespace {
struct Row {
    const AdvancedOption* o;
    HWND label, control, hint;  // hint: edits only
    std::vector<std::wstring> values;  // combos: the value of each item; item 0 is "既定" = ""
};

struct State {
    std::map<std::wstring, std::wstring>* values;
    int firstTab;
    std::vector<Row> rows;
};

std::wstring GetText(HWND c) {
    std::wstring t(GetWindowTextLengthW(c) + 1, L'\0');
    t.resize(GetWindowTextW(c, &t[0], int(t.size())));
    return t;
}

void ShowTab(HWND dlg, State* st, int tab) {
    for (auto& r : st->rows) {
        int show = r.o->tab == tab ? SW_SHOW : SW_HIDE;
        ShowWindow(r.label, show);
        ShowWindow(r.control, show);
        if (r.hint) ShowWindow(r.hint, show);
    }
    TabCtrl_SetCurSel(GetDlgItem(dlg, IDC_TABS), tab);
}

// A child of the dialog at a place given in dialog units, in the dialog's font.
HWND Make(HWND dlg, DWORD exStyle, const wchar_t* cls, const std::wstring& text, DWORD style, int x, int y, int w, int h) {
    RECT r = { x, y, x + w, y + h };
    MapDialogRect(dlg, &r);
    HWND c = CreateWindowExW(exStyle, cls, text.c_str(), WS_CHILD | style, r.left, r.top, r.right - r.left, r.bottom - r.top,
                             dlg, nullptr, nullptr, nullptr);
    SendMessageW(c, WM_SETFONT, SendMessageW(dlg, WM_GETFONT, 0, 0), FALSE);
    return c;
}

void Init(HWND dlg, State* st) {
    HWND tabs = GetDlgItem(dlg, IDC_TABS);
    int i = 0;
    for (const wchar_t* name : AdvancedTabs()) {
        TCITEMW item = {};
        item.mask = TCIF_TEXT;
        item.pszText = const_cast<wchar_t*>(name);
        TabCtrl_InsertItem(tabs, i++, &item);
    }
    std::vector<int> used(AdvancedTabs().size());
    for (const auto& o : AdvancedOptions()) {
        int y = 26 + 16 * used[o.tab]++;
        auto it = st->values->find(o.name);
        std::wstring value = it == st->values->end() ? L"" : it->second;
        Row r{ &o, Make(dlg, 0, L"STATIC", o.label, SS_LEFT, 14, y + 1, 152, 15), nullptr, nullptr, {} };
        if (o.kind == OptKind::Int || o.kind == OptKind::Real || o.kind == OptKind::IntOrAuto) {
            r.control = Make(dlg, WS_EX_CLIENTEDGE, L"EDIT", value, WS_TABSTOP | ES_AUTOHSCROLL, 170, y, 80, 12);
            r.hint = Make(dlg, 0, L"STATIC", std::wstring(L"既定: ") + o.def, SS_LEFT, 256, y + 1, 92, 15);
        } else if (o.kind == OptKind::Check) {  // its text, the GUI's note, runs on to a second line (the tab's last row)
            r.control = Make(dlg, 0, L"BUTTON", ChoiceItems(o)[0].second, WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE | BS_TOP,
                             170, y, 176, 24);
            SendMessageW(r.control, BM_SETCHECK, value == L"1" ? BST_CHECKED : BST_UNCHECKED, 0);
        } else {
            r.control = Make(dlg, 0, L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 170, y - 1, 120, 100);
            r.values.push_back(L"");
            SendMessageW(r.control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>((std::wstring(L"既定（") + o.def + L"）").c_str()));
            for (auto& c : ChoiceItems(o)) {
                r.values.push_back(c.first);
                SendMessageW(r.control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(c.second.c_str()));
            }
            int sel = 0;
            for (size_t k = 1; k < r.values.size(); k++)
                if (r.values[k] == value) sel = int(k);
            SendMessageW(r.control, CB_SETCURSEL, sel, 0);
        }
        st->rows.push_back(r);
    }
    SetWindowPos(tabs, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);  // the rows draw over it
    ShowTab(dlg, st, st->firstTab);
}

// Takes the values into st->values unless one is wrong; then shows it and returns false.
bool Collect(HWND dlg, State* st) {
    std::map<std::wstring, std::wstring> out;
    for (auto& r : st->rows) {
        std::wstring v;
        if (r.hint) {
            v = GetText(r.control);
            std::wstring why = CheckAdvanced(*r.o, v);
            if (!why.empty()) {
                ShowTab(dlg, st, r.o->tab);
                MessageBoxW(dlg, (std::wstring(r.o->label) + L"\n" + why).c_str(), L"CelV2 の詳細設定", MB_OK | MB_ICONWARNING);
                SetFocus(r.control);
                return false;
            }
        } else if (r.o->kind == OptKind::Check) {
            if (SendMessageW(r.control, BM_GETCHECK, 0, 0) == BST_CHECKED) v = L"1";
        } else {
            LRESULT i = SendMessageW(r.control, CB_GETCURSEL, 0, 0);
            if (i > 0 && size_t(i) < r.values.size()) v = r.values[i];
        }
        size_t a = v.find_first_not_of(L" \t"), b = v.find_last_not_of(L" \t");
        if (a != std::wstring::npos) out[r.o->name] = v.substr(a, b - a + 1);
    }
    *st->values = out;
    return true;
}

INT_PTR CALLBACK Proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<State*>(GetWindowLongPtrW(dlg, DWLP_USER));
    switch (msg) {
        case WM_INITDIALOG:
            SetWindowLongPtrW(dlg, DWLP_USER, lp);
            Init(dlg, reinterpret_cast<State*>(lp));
            return TRUE;
        case WM_NOTIFY:
            if (reinterpret_cast<NMHDR*>(lp)->idFrom == IDC_TABS && reinterpret_cast<NMHDR*>(lp)->code == TCN_SELCHANGE)
                ShowTab(dlg, st, TabCtrl_GetCurSel(GetDlgItem(dlg, IDC_TABS)));
            return TRUE;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDC_RESET:
                    for (auto& r : st->rows) {
                        if (r.hint) SetWindowTextW(r.control, L"");
                        else if (r.o->kind == OptKind::Check) SendMessageW(r.control, BM_SETCHECK, BST_UNCHECKED, 0);
                        else SendMessageW(r.control, CB_SETCURSEL, 0, 0);
                    }
                    return TRUE;
                case IDOK:
                    if (Collect(dlg, st)) EndDialog(dlg, IDOK);
                    return TRUE;
                case IDCANCEL: EndDialog(dlg, IDCANCEL); return TRUE;
            }
            break;
    }
    return FALSE;
}
}  // namespace

bool ShowAdvancedDialog(HWND parent, HINSTANCE module, std::map<std::wstring, std::wstring>* values, int firstTab) {
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_TAB_CLASSES };
    InitCommonControlsEx(&icc);
    State st{ values, firstTab, {} };
    return DialogBoxParamW(module, MAKEINTRESOURCEW(IDD_ADVANCED), parent, Proc, reinterpret_cast<LPARAM>(&st)) == IDOK;
}

}  // namespace celv2
