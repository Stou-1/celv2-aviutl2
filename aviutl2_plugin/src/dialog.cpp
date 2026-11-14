// The settings dialog: quality, tune, speed, サイズ指定, device, audio, 詳細設定, extra options and the information window,
// named as in the CelV2 GUI. The encoder is the bundled one (Plugin\celv2), so there is no folder to choose.
#include "dialog.h"

#include "aac.h"
#include "advanced.h"
#include "child.h"
#include "encode.h"
#include "mux.h"
#include "resource.h"

namespace celv2 {

namespace {
struct State {
    Settings* s;
    HINSTANCE module;
    std::vector<std::wstring> devices;  // --device values, in the combo's order; "" = auto
    std::map<std::wstring, std::wstring> advanced;  // the 詳細設定 dialog's values, kept on OK
};

std::wstring GetText(HWND dlg, int id) {
    HWND c = GetDlgItem(dlg, id);
    std::wstring t(GetWindowTextLengthW(c) + 1, L'\0');
    t.resize(GetWindowTextW(c, &t[0], int(t.size())));
    return t;
}

void AddItems(HWND dlg, int id, std::initializer_list<const wchar_t*> items, int selected) {
    for (auto i : items) SendDlgItemMessageW(dlg, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(i));
    SendDlgItemMessageW(dlg, id, CB_SETCURSEL, selected, 0);
}

// The devices the bundled celv2enc can use, by name; keep stays selected.
void FillDevices(HWND dlg, State* st, const std::wstring& keep) {
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    std::vector<Device> list;
    Tools t = FindTools(DllFolder());
    if (!t.celv2enc.empty()) {
        Child c;
        std::wstring err;
        if (c.Start(t.celv2enc, { L"--list-devices" }, false, &err) && c.Wait() == 0) list = ParseDeviceList(c.Output());
    }
    if (list.empty())
        for (const wchar_t* v : { L"gpu", L"cpu", L"vulkan", L"vulkan2" }) list.push_back({ v, v });
    list.insert(list.begin(), { L"", L"自動" });
    bool found = false;
    for (auto& d : list) found |= d.value == keep;
    if (!found) list.push_back({ keep, keep });
    SendDlgItemMessageW(dlg, IDC_DEVICE, CB_RESETCONTENT, 0, 0);
    st->devices.clear();
    for (auto& d : list) {
        SendDlgItemMessageW(dlg, IDC_DEVICE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.name.c_str()));
        if (d.value == keep) SendDlgItemMessageW(dlg, IDC_DEVICE, CB_SETCURSEL, st->devices.size(), 0);
        st->devices.push_back(d.value);
    }
    SetCursor(old);
}

// The GUI's note next to サイズ指定 (gui/CelV2.Ui/MainForm.cs UpdateTargetNote): pass 2 picks the qindex.
void UpdateTargetNote(HWND dlg) {
    SetDlgItemTextW(dlg, IDC_TARGETNOTE, ParseTargetSizeMB(GetText(dlg, IDC_TARGETSIZE)) > 0 ? L"画質の qindex はサイズで決めます" : L"");
}

std::wstring SelectedDevice(HWND dlg, State* st) {
    LRESULT i = SendDlgItemMessageW(dlg, IDC_DEVICE, CB_GETCURSEL, 0, 0);
    return (i >= 0 && size_t(i) < st->devices.size()) ? st->devices[i] : L"";
}

INT_PTR CALLBACK Proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<State*>(GetWindowLongPtrW(dlg, DWLP_USER));
    switch (msg) {
        case WM_INITDIALOG: {
            st = reinterpret_cast<State*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);
            AddItems(dlg, IDC_QUALITY, { L"高画質", L"標準", L"小容量" }, int(st->s->quality));
            AddItems(dlg, IDC_TUNE, { L"なし", L"アニメ", L"実写", L"静止画多め" }, int(st->s->tune));
            AddItems(dlg, IDC_SPEED, { L"標準", L"とても遅い（小さく）" }, st->s->maxEffort ? 1 : 0);
            for (auto& c : AacChoices()) {
                LRESULT i = SendDlgItemMessageW(dlg, IDC_AUDIOKBPS, CB_ADDSTRING, 0,
                                                reinterpret_cast<LPARAM>(AacChoiceName(c.kind, c.kbps).c_str()));
                if (c.kind == st->s->aacKind && c.kbps == st->s->audioKbps)
                    SendDlgItemMessageW(dlg, IDC_AUDIOKBPS, CB_SETCURSEL, i, 0);
            }
            SetDlgItemTextW(dlg, IDC_TARGETSIZE, MbText(st->s->targetSizeMB).c_str());
            UpdateTargetNote(dlg);
            SetDlgItemTextW(dlg, IDC_EXTRA, st->s->extra.c_str());
            CheckDlgButton(dlg, IDC_SHOWLOG, st->s->showLog ? BST_CHECKED : BST_UNCHECKED);
            FillDevices(dlg, st, st->s->device);
            return TRUE;
        }
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDC_ADVANCED: ShowAdvancedDialog(dlg, st->module, &st->advanced); return TRUE;
                case IDC_TARGETSIZE:
                    if (HIWORD(wp) == EN_CHANGE) UpdateTargetNote(dlg);
                    return TRUE;
                case IDOK: {
                    const double mb = ParseTargetSizeMB(GetText(dlg, IDC_TARGETSIZE));
                    if (mb < 0) {
                        MessageBoxW(dlg, L"サイズ指定には 0（オフ）か 0.1〜100000 の数（MB、0.1 MB 単位）を入れてください。", L"CelV2 (AV2)",
                                    MB_OK | MB_ICONWARNING);
                        SetFocus(GetDlgItem(dlg, IDC_TARGETSIZE));
                        return TRUE;
                    }
                    st->s->targetSizeMB = mb;
                    st->s->quality = Quality(SendDlgItemMessageW(dlg, IDC_QUALITY, CB_GETCURSEL, 0, 0));
                    st->s->device = SelectedDevice(dlg, st);
                    st->s->tune = Tune(SendDlgItemMessageW(dlg, IDC_TUNE, CB_GETCURSEL, 0, 0));
                    st->s->extra = GetText(dlg, IDC_EXTRA);
                    st->s->showLog = IsDlgButtonChecked(dlg, IDC_SHOWLOG) == BST_CHECKED;
                    st->s->maxEffort = SendDlgItemMessageW(dlg, IDC_SPEED, CB_GETCURSEL, 0, 0) == 1;
                    st->s->advanced = st->advanced;
                    {
                        LRESULT a = SendDlgItemMessageW(dlg, IDC_AUDIOKBPS, CB_GETCURSEL, 0, 0);
                        const AacChoice& c = AacChoices()[a >= 0 && size_t(a) < AacChoices().size() ? a : 0];
                        st->s->aacKind = c.kind;
                        st->s->audioKbps = c.kbps;
                    }
                    EndDialog(dlg, IDOK);
                    return TRUE;
                }
                case IDCANCEL: EndDialog(dlg, IDCANCEL); return TRUE;
            }
            break;
    }
    return FALSE;
}
}  // namespace

bool ShowConfigDialog(HWND parent, HINSTANCE module, Settings* s) {
    State st{ s, module, {}, s->advanced };
    return DialogBoxParamW(module, MAKEINTRESOURCEW(IDD_CONFIG), parent, Proc, reinterpret_cast<LPARAM>(&st)) == IDOK;
}

}  // namespace celv2
