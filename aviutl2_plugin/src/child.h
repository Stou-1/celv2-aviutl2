#pragma once
// A child process (celv2enc, av2_mux) with stdin as a pipe and stdout + stderr captured.
#include <windows.h>

#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace celv2 {

// One argument quoted by the rules CommandLineToArgvW and the CRT read back.
std::wstring QuoteArg(const std::wstring& a);
// exe and args, each quoted, as CreateProcessW gets them.
std::wstring CommandLine(const std::wstring& exe, const std::vector<std::wstring>& args);

class Child {
public:
    Child() = default;
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    ~Child();  // kills a child still running

    // stdin is a pipe when pipeStdin, else NUL. stdout and stderr go to one pipe read by a thread.
    // No console window. Only the child's ends of the pipes are inherited.
    // Called on the reader thread with each piece of output, as it comes; set before Start.
    void OnOutput(std::function<void(const char*, size_t)> f) { onOutput_ = std::move(f); }
    bool Start(const std::wstring& exe, const std::vector<std::wstring>& args, bool pipeStdin, std::wstring* error);
    bool Write(const void* data, size_t bytes);  // false once the child no longer reads (it exited)
    void CloseStdin();
    // The exit code; also waits for the output to be read. When abort (polled every 200 ms) says so, the child
    // is killed and *aborted set.
    int Wait(bool (*abort)() = nullptr, bool* aborted = nullptr);
    void Kill();
    std::string Output() const;
    // The last non-empty lines, joined by "\n"; UTF-8, else the ANSI code page. celv2enc --profile's timing (its
    // "celv2: profile begin".."end" summary, "celv2enc: profile:" and "celv2enc: vk-times:") is left out, so a
    // failure shows the error, not the timing printed after it.
    std::wstring Tail(int lines) const;
    std::wstring LastLine(const std::wstring& prefix) const;  // the last line starting with prefix, of all the output

private:
    HANDLE process_ = nullptr, stdin_ = nullptr, out_ = nullptr;
    std::thread reader_;
    mutable std::mutex mu_;
    std::string text_;
    std::function<void(const char*, size_t)> onOutput_;
};

}  // namespace celv2
