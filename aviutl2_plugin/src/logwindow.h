#pragma once
// The information window: light text on black, like a console, showing what an output does.
// It runs on a thread of its own in AviUtl2's process, so it keeps updating while AviUtl2 waits on the output.
// Not a real console: closing one of those would end AviUtl2, and an unsaved project with it. Closing this one hides it.
#include <windows.h>

#include <atomic>
#include <deque>
#include <mutex>

#include "log.h"

namespace celv2 {

class LogWindow : public Log {
public:
    static LogWindow& Get();  // the one window, made on the first Open and kept until AviUtl2 ends
    void Open();              // shows the window, emptied
    void Line(const std::wstring& line) override;
    void Status(const std::wstring& status) override;
    HWND Window() const { return hwnd_; }
    std::wstring Text();  // what the window shows: the lines, then the status line

private:
    static DWORD WINAPI Thread(void* self);
    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void Changed();  // asks the window's thread to redraw, once until it has
    void Refresh();

    std::mutex mu_;
    std::deque<std::pair<std::wstring, bool>> lines_;  // true: in a celv2enc --profile summary, kept past kMaxLines
    bool inProfile_ = false;
    std::wstring status_;
    bool pending_ = false;
    std::atomic<HWND> hwnd_{ nullptr };
    HWND edit_ = nullptr;
    HMODULE module_ = nullptr;
    HANDLE ready_ = nullptr;
};

}  // namespace celv2
