#pragma once
// A minimal test harness: CHECK / CHECK_EQ print the failing line and count it; main returns the count.
#include <cstdio>
#include <sstream>
#include <string>

inline int& CheckFailureCount() { static int n = 0; return n; }
inline int CheckFailures() { return CheckFailureCount(); }

inline std::string CheckShow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s += (c < 128) ? char(c) : '?';
    return s;
}
inline std::string CheckShow(const std::string& s) { return s; }
inline std::string CheckShow(const char* s) { return s; }
template <class T> std::string CheckShow(const T& v) { std::ostringstream o; o << v; return o.str(); }

inline void CheckFail(const char* file, int line, const std::string& what) {
    std::printf("FAIL %s:%d: %s\n", file, line, what.c_str());
    ++CheckFailureCount();
}

#define CHECK(cond) do { if (!(cond)) CheckFail(__FILE__, __LINE__, #cond); } while (0)
#define CHECK_EQ(a, b) do { auto&& ca_ = (a); auto&& cb_ = (b); if (!(ca_ == cb_)) \
    CheckFail(__FILE__, __LINE__, std::string(#a " == " #b ": ") + CheckShow(ca_) + " vs " + CheckShow(cb_)); } while (0)
