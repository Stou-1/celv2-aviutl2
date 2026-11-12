#pragma once
// The information window's feed: what an output does, the tools' output line by line, and a status line.
#include <windows.h>

#include <functional>
#include <string>

namespace celv2 {

// Where Encode writes as it goes. Calls may come from a tool's reader thread.
struct Log {
    virtual ~Log() = default;
    virtual void Line(const std::wstring& line) = 0;
    virtual void Status(const std::wstring& status) = 0;  // one line kept below the others, replaced each time
};

// Splits a byte stream into lines (\n or \r\n); each line is handed over once its end has come.
class LineSplitter {
public:
    explicit LineSplitter(std::function<void(const std::string&)> line) : line_(std::move(line)) {}
    void Feed(const char* p, size_t n);
    void Flush();  // hands over a last line without \n

private:
    std::function<void(const std::string&)> line_;
    std::string rest_;
};

std::wstring ElapsedText(ULONGLONG ms);  // "1:05", "1:02:03"

// "符号化 100 / 300 フレーム（経過 1:00、残り約 2:00、終了予定 15:42）": the rest from the average time per frame
// so far, so it starts high (celv2enc's start-up counts) and settles; none before the first frame or after the last.
std::wstring ProgressText(int coded, int total, ULONGLONG elapsedMs, const SYSTEMTIME& now);

}  // namespace celv2
