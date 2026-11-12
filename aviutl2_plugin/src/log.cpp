#include "log.h"

namespace celv2 {

void LineSplitter::Feed(const char* p, size_t n) {
    rest_.append(p, n);
    size_t start = 0, nl;
    while ((nl = rest_.find('\n', start)) != std::string::npos) {
        size_t end = (nl > start && rest_[nl - 1] == '\r') ? nl - 1 : nl;
        line_(rest_.substr(start, end - start));
        start = nl + 1;
    }
    rest_.erase(0, start);
}

void LineSplitter::Flush() {
    if (!rest_.empty()) line_(rest_);
    rest_.clear();
}

std::wstring ElapsedText(ULONGLONG ms) {
    ULONGLONG s = ms / 1000;
    wchar_t t[32];
    if (s >= 3600) swprintf_s(t, L"%llu:%02llu:%02llu", s / 3600, s / 60 % 60, s % 60);
    else swprintf_s(t, L"%llu:%02llu", s / 60, s % 60);
    return t;
}

std::wstring ProgressText(int coded, int total, ULONGLONG elapsedMs, const SYSTEMTIME& now) {
    std::wstring t = L"符号化 " + std::to_wstring(coded) + L" / " + std::to_wstring(total) + L" フレーム（経過 " +
                     ElapsedText(elapsedMs);
    if (coded > 0 && coded < total) {
        ULONGLONG rest = elapsedMs * ULONGLONG(total - coded) / ULONGLONG(coded);
        FILETIME f;
        SystemTimeToFileTime(&now, &f);
        ULARGE_INTEGER u{ { f.dwLowDateTime, f.dwHighDateTime } };
        u.QuadPart += rest * 10000;  // 100 ns units
        f = { u.LowPart, u.HighPart };
        SYSTEMTIME end;
        FileTimeToSystemTime(&f, &end);
        bool nextDay = end.wDay != now.wDay || end.wMonth != now.wMonth || end.wYear != now.wYear;
        wchar_t clock[16];
        swprintf_s(clock, L"%u:%02u", end.wHour, end.wMinute);
        t += L"、残り約 " + ElapsedText(rest) + L"、終了予定 " + (nextDay ? L"翌日 " : L"") + clock;
    }
    return t + L"）";
}

}  // namespace celv2
