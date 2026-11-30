#include "child.h"

namespace celv2 {

std::wstring QuoteArg(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
    std::wstring q = L"\"";
    for (size_t i = 0;; i++) {
        size_t slashes = 0;
        while (i < a.size() && a[i] == L'\\') { i++; slashes++; }
        if (i == a.size()) { q.append(slashes * 2, L'\\'); break; }  // before the closing quote
        if (a[i] == L'"') q.append(slashes * 2 + 1, L'\\');
        else q.append(slashes, L'\\');
        q += a[i];
    }
    return q + L"\"";
}

std::wstring CommandLine(const std::wstring& exe, const std::vector<std::wstring>& args) {
    std::wstring cmd = QuoteArg(exe);
    for (const auto& a : args) cmd += L" " + QuoteArg(a);
    return cmd;
}

namespace {
void CloseHandleIf(HANDLE& h) {
    if (h) CloseHandle(h);
    h = nullptr;
}

std::wstring LastErrorText(const std::wstring& what) {
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   GetLastError(), 0, reinterpret_cast<wchar_t*>(&msg), 0, nullptr);
    std::wstring r = what + (msg ? L": " + std::wstring(msg) : L"");
    LocalFree(msg);
    while (!r.empty() && (r.back() == L'\n' || r.back() == L'\r')) r.pop_back();
    return r;
}
}  // namespace

Child::~Child() {
    if (process_ && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT) Kill();
    CloseStdin();
    if (process_) Wait();
    CloseHandleIf(process_);
    CloseHandleIf(out_);
}

bool Child::Start(const std::wstring& exe, const std::vector<std::wstring>& args, bool pipeStdin, std::wstring* error) {
    SECURITY_ATTRIBUTES sa = { sizeof sa, nullptr, TRUE };
    HANDLE childIn = nullptr, childOut = nullptr;
    auto fail = [&](const wchar_t* what) {
        *error = LastErrorText(what);
        CloseHandleIf(childIn);
        CloseHandleIf(childOut);
        CloseHandleIf(stdin_);
        CloseHandleIf(out_);
        return false;
    };
    if (pipeStdin) {
        if (!CreatePipe(&childIn, &stdin_, &sa, 1 << 20)) return fail(L"パイプを作れません");
        SetHandleInformation(stdin_, HANDLE_FLAG_INHERIT, 0);
    } else {
        childIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        if (childIn == INVALID_HANDLE_VALUE) { childIn = nullptr; return fail(L"NUL を開けません"); }
    }
    if (!CreatePipe(&out_, &childOut, &sa, 0)) return fail(L"パイプを作れません");
    SetHandleInformation(out_, HANDLE_FLAG_INHERIT, 0);

    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> attrBuf(size);
    auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    HANDLE inherit[2] = { childIn, childOut };
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &size) ||
        !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr))
        return fail(L"子プロセスの準備に失敗しました");

    STARTUPINFOEXW si = {};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = childIn;
    si.StartupInfo.hStdOutput = childOut;
    si.StartupInfo.hStdError = childOut;
    si.lpAttributeList = attrs;
    std::wstring cmd = CommandLine(exe, args);
    PROCESS_INFORMATION pi = {};
    BOOL ok = CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                             nullptr, nullptr, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attrs);
    if (!ok) return fail((exe + L" を起動できません").c_str());
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    CloseHandleIf(childIn);
    CloseHandleIf(childOut);
    reader_ = std::thread([this] {
        char buf[4096];
        DWORD n;
        while (ReadFile(out_, buf, sizeof buf, &n, nullptr) && n > 0) {
            {
                std::lock_guard<std::mutex> lock(mu_);
                text_.append(buf, n);
            }
            if (onOutput_) onOutput_(buf, n);
        }
    });
    return true;
}

bool Child::Write(const void* data, size_t bytes) {
    const char* p = static_cast<const char*>(data);
    while (bytes > 0) {
        DWORD n = 0;
        DWORD want = DWORD(bytes < (1u << 30) ? bytes : (1u << 30));
        if (!stdin_ || !WriteFile(stdin_, p, want, &n, nullptr)) return false;
        p += n;
        bytes -= n;
    }
    return true;
}

void Child::CloseStdin() { CloseHandleIf(stdin_); }

int Child::Wait(bool (*abort)(), bool* aborted) {
    DWORD code = DWORD(-1);
    if (aborted) *aborted = false;
    if (process_) {
        for (;;) {
            if (abort && abort()) {  // checked first, so an abort already pressed always wins
                Kill();
                WaitForSingleObject(process_, INFINITE);
                if (aborted) *aborted = true;
                break;
            }
            if (WaitForSingleObject(process_, abort ? 200 : INFINITE) != WAIT_TIMEOUT) break;
        }
        GetExitCodeProcess(process_, &code);
    }
    if (reader_.joinable()) reader_.join();
    return int(code);
}

void Child::Kill() {
    if (process_) TerminateProcess(process_, 1);
}

std::string Child::Output() const {
    std::lock_guard<std::mutex> lock(mu_);
    return text_;
}

// The output as lines, without their \r.
static std::vector<std::wstring> Lines(const std::string& s) {
    // celv2enc and av2_mux run with the UTF-8 code page (their manifests); other tools may write ANSI.
    UINT cp = CP_UTF8;
    int n = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    if (n == 0 && !s.empty()) n = MultiByteToWideChar(cp = CP_ACP, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(cp, 0, s.data(), int(s.size()), &w[0], n);
    std::vector<std::wstring> r;
    for (size_t start = 0; start < w.size();) {
        size_t end = w.find(L'\n', start);
        if (end == std::wstring::npos) end = w.size();
        std::wstring line = w.substr(start, end - start);
        while (!line.empty() && line.back() == L'\r') line.pop_back();
        r.push_back(line);
        start = end + 1;
    }
    return r;
}

std::wstring Child::Tail(int lines) const {
    const std::vector<std::wstring> all = Lines(Output());
    std::vector<std::wstring> kept;
    bool inProfile = false;  // going backwards: from an end marker to its begin marker
    for (size_t i = all.size(); i-- > 0 && int(kept.size()) < lines;) {
        const std::wstring& line = all[i];
        if (line == L"celv2: profile end") inProfile = true;
        const bool timing =
            inProfile || line.rfind(L"celv2enc: profile:", 0) == 0 || line.rfind(L"celv2enc: vk-times:", 0) == 0;
        if (line == L"celv2: profile begin") inProfile = false;
        if (!line.empty() && !timing) kept.insert(kept.begin(), line);
    }
    std::wstring r;
    for (const auto& l : kept) r += (r.empty() ? L"" : L"\n") + l;
    return r;
}

std::wstring Child::LastLine(const std::wstring& prefix) const {
    const std::vector<std::wstring> all = Lines(Output());
    for (size_t i = all.size(); i-- > 0;)
        if (all[i].rfind(prefix, 0) == 0) return all[i];
    return L"";
}

}  // namespace celv2
