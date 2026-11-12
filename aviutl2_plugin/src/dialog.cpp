// The settings dialog: CelV2 folder, quality, device, tune, 詳細設定, extra options and the information window.
#include "dialog.h"

#include <shobjidl.h>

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

// The devices celv2enc in the chosen folder can use, by name; keep stays selected.
void FillDevices(HWND dlg, State* st, const std::wstring& keep) {
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    std::vector<Device> list;
    Tools t = FindTools(GetText(dlg, IDC_FOLDER), DllFolder());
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

std::wstring SelectedDevice(HWND dlg, State* st) {
    LRESULT i = SendDlgItemMessageW(dlg, IDC_DEVICE, CB_GETCURSEL, 0, 0);
    return (i >= 0 && size_t(i) < st->devices.size()) ? st->devices[i] : L"";
}

void Browse(HWND dlg, State* st) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IFileOpenDialog* fd = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fd)))) {
        DWORD opts = 0;
        fd->GetOptions(&opts);
        fd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        fd->SetTitle(L"CelV2 のフォルダ（celv2enc.exe と av2_mux.exe のあるフォルダ）");
        IShellItem* item = nullptr;
        if (SUCCEEDED(fd->Show(dlg)) && SUCCEEDED(fd->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                std::wstring keep = SelectedDevice(dlg, st);
                SetDlgItemTextW(dlg, IDC_FOLDER, path);
                CoTaskMemFree(path);
                FillDevices(dlg, st, keep);
            }
            item->Release();
        }
        fd->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
}

INT_PTR CALLBACK Proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<State*>(GetWindowLongPtrW(dlg, DWLP_USER));
    switch (msg) {
        case WM_INITDIALOG: {
            st = reinterpret_cast<State*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);
            SetDlgItemTextW(dlg, IDC_FOLDER, st->s->folder.c_str());
            AddItems(dlg, IDC_QUALITY, { L"高画質", L"標準", L"小容量" }, int(st->s->quality));
            AddItems(dlg, IDC_TUNE, { L"なし", L"アニメ", L"実写", L"静止画多め" }, int(st->s->tune));
            for (auto& c : AacChoices()) {
                LRESULT i = SendDlgItemMessageW(dlg, IDC_AUDIOKBPS, CB_ADDSTRING, 0,
                                                reinterpret_cast<LPARAM>(AacChoiceName(c.kind, c.kbps).c_str()));
                if (c.kind == st->s->aacKind && c.kbps == st->s->audioKbps)
                    SendDlgItemMessageW(dlg, IDC_AUDIOKBPS, CB_SETCURSEL, i, 0);
            }
            SetDlgItemTextW(dlg, IDC_EXTRA, st->s->extra.c_str());
            CheckDlgButton(dlg, IDC_SHOWLOG, st->s->showLog ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(dlg, IDC_MAXEFFORT, st->s->maxEffort ? BST_CHECKED : BST_UNCHECKED);
            FillDevices(dlg, st, st->s->device);
            return TRUE;
        }
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDC_BROWSE: Browse(dlg, st); return TRUE;
                case IDC_ADVANCED: ShowAdvancedDialog(dlg, st->module, &st->advanced); return TRUE;
                case IDC_FOLDER:
                    if (HIWORD(wp) == EN_KILLFOCUS) FillDevices(dlg, st, SelectedDevice(dlg, st));
                    return TRUE;
                case IDOK:
                    st->s->folder = GetText(dlg, IDC_FOLDER);
                    st->s->quality = Quality(SendDlgItemMessageW(dlg, IDC_QUALITY, CB_GETCURSEL, 0, 0));
                    st->s->device = SelectedDevice(dlg, st);
                    st->s->tune = Tune(SendDlgItemMessageW(dlg, IDC_TUNE, CB_GETCURSEL, 0, 0));
                    st->s->extra = GetText(dlg, IDC_EXTRA);
                    st->s->showLog = IsDlgButtonChecked(dlg, IDC_SHOWLOG) == BST_CHECKED;
                    st->s->maxEffort = IsDlgButtonChecked(dlg, IDC_MAXEFFORT) == BST_CHECKED;
                    st->s->advanced = st->advanced;
                    {
                        LRESULT a = SendDlgItemMessageW(dlg, IDC_AUDIOKBPS, CB_GETCURSEL, 0, 0);
                        const AacChoice& c = AacChoices()[a >= 0 && size_t(a) < AacChoices().size() ? a : 0];
                        st->s->aacKind = c.kind;
                        st->s->audioKbps = c.kbps;
                    }
                    EndDialog(dlg, IDOK);
                    return TRUE;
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
