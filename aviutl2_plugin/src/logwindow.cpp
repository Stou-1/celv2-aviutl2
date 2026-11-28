#include "logwindow.h"

#include <algorithm>

namespace celv2 {

namespace {
const wchar_t kClass[] = L"CelV2Aviutl2LogWindow";
constexpr UINT kRefresh = WM_APP, kShow = WM_APP + 1;
constexpr size_t kMaxLines = 3000;
const COLORREF kText = RGB(204, 204, 204), kBack = RGB(12, 12, 12);
}  // namespace

LogWindow& LogWindow::Get() {
    static LogWindow* w = new LogWindow;  // never deleted: its thread may run until the process ends
    return *w;
}

void LogWindow::Open() {
    if (!hwnd_) {
        // The thread holds a reference to this DLL, so AviUtl2 freeing the plugin cannot unload code it runs.
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&LogWindow::Thread), &self);
        module_ = self;
        ready_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE t = ready_ ? CreateThread(nullptr, 0, Thread, this, 0, nullptr) : nullptr;
        if (t) {
            WaitForSingleObject(ready_, 5000);
            CloseHandle(t);
        } else if (self) {
            FreeLibrary(self);
        }
        if (ready_) CloseHandle(ready_);
        ready_ = nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        lines_.clear();
        inProfile_ = false;
        status_.clear();
    }
    Changed();
    if (HWND h = hwnd_) PostMessageW(h, kShow, 0, 0);
}

void LogWindow::Line(const std::wstring& line) {
    std::wstring l;
    for (wchar_t c : line) {  // the edit control breaks lines only at \r\n
        if (c == L'\r') continue;
        if (c == L'\n') l += L'\r';
        l += c;
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (line == L"celv2: profile begin") inProfile_ = true;
        lines_.push_back({ l, inProfile_ });
        if (line == L"celv2: profile end") inProfile_ = false;
        if (lines_.size() > kMaxLines) {
            // The oldest line but those of a summary (サイズ指定's pass 1 has one, followed by pass 2's frame lines).
            auto old = std::find_if(lines_.begin(), lines_.end(), [](const auto& x) { return !x.second; });
            lines_.erase(old == lines_.end() ? lines_.begin() : old);
        }
    }
    Changed();
}

void LogWindow::Status(const std::wstring& status) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_ = status;
    }
    Changed();
}

void LogWindow::Changed() {
    HWND h = hwnd_;
    if (!h) return;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (pending_) return;
        pending_ = true;
    }
    PostMessageW(h, kRefresh, 0, 0);
}

std::wstring LogWindow::Text() {
    std::lock_guard<std::mutex> lock(mu_);
    std::wstring text;
    for (auto& l : lines_) text += l.first + L"\r\n";
    return text + status_;
}

void LogWindow::Refresh() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        pending_ = false;
    }
    SetWindowTextW(edit_, Text().c_str());
    int n = GetWindowTextLengthW(edit_);
    SendMessageW(edit_, EM_SETSEL, n, n);
    SendMessageW(edit_, EM_SCROLLCARET, 0, 0);
}

DWORD WINAPI LogWindow::Thread(void* p) {
    auto* w = static_cast<LogWindow*>(p);
    HMODULE module = w->module_;
    WNDCLASSW wc = {};
    wc.lpfnWndProc = Proc;
    wc.hInstance = module;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    RegisterClassW(&wc);  // fails harmlessly when an earlier thread registered it
    HDC dc = GetDC(nullptr);
    int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(nullptr, dc);
    HWND h = CreateWindowExW(0, kClass, L"CelV2 (AV2) の情報", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             MulDiv(760, dpi, 96), MulDiv(420, dpi, 96), nullptr, nullptr, module, w);
    if (h) {
        HFONT font = CreateFontW(-MulDiv(10, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                                 L"MS Gothic");
        // No horizontal scrolling: long lines (command lines, paths) wrap.
        w->edit_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                                   0, 0, 0, 0, h, nullptr, module, nullptr);
        SendMessageW(w->edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        SendMessageW(w->edit_, EM_SETLIMITTEXT, 0, 0);
        RECT r;
        GetClientRect(h, &r);
        MoveWindow(w->edit_, 0, 0, r.right, r.bottom, FALSE);
        w->hwnd_ = h;
    }
    SetEvent(w->ready_);
    if (h) {
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    FreeLibraryAndExitThread(module, 0);
}

LRESULT CALLBACK LogWindow::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* w = reinterpret_cast<LogWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    static HBRUSH back = CreateSolidBrush(kBack);
    switch (msg) {
        case WM_SIZE:
            if (w && w->edit_) MoveWindow(w->edit_, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
            return 0;
        case WM_CTLCOLORSTATIC:  // a read-only edit control asks this
        case WM_CTLCOLOREDIT:
            SetTextColor(reinterpret_cast<HDC>(wp), kText);
            SetBkColor(reinterpret_cast<HDC>(wp), kBack);
            return reinterpret_cast<LRESULT>(back);
        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        case kRefresh:
            if (w) w->Refresh();
            return 0;
        case kShow:
            if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace celv2
