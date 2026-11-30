#include "encode.h"

#include <mmreg.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>

#include "aac.h"
#include "child.h"
#include "convert.h"
#include "mux.h"

namespace celv2 {

namespace {
// output2.h's 'P''A''6''4' is a FOURCC: x264guiEx passes MAKEFOURCC('P', 'A', '6', '4'), not a multi-char literal.
constexpr DWORD kPa64 = MAKEFOURCC('P', 'A', '6', '4');

struct TempFiles {
    std::vector<std::wstring> paths;
    HANDLE hold = INVALID_HANDLE_VALUE;  // one of them kept open: RemoveStaleTemps then sees the run as going
    ~TempFiles() {
        if (hold != INVALID_HANDLE_VALUE) CloseHandle(hold);
        for (auto& p : paths) DeleteFileW(p.c_str());
    }
};

std::wstring Widen(const std::string& utf8) {
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), &w[0], int(w.size()));
    return w;
}

std::wstring NewGuid() {
    GUID g;
    CoCreateGuid(&g);
    wchar_t s[40];
    swprintf_s(s, L"%08lx%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x", g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1],
               g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return s;
}

std::wstring FolderOf(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? L"." : path.substr(0, p);
}

// <name>.audio.m4a next to <name>.mp4: where the audio stays when it cannot go into the MP4.
std::wstring AudioSideName(const std::wstring& out) {
    size_t dot = out.find_last_of(L'.'), slash = out.find_last_of(L"\\/");
    bool ext = dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash);
    return (ext ? out.substr(0, dot) : out) + L".audio.m4a";
}

// .celv2-<32 lowercase hex digits>.ivf / .obu / .m4a / .stats: the names Encode gives its temporary files, nothing else.
bool IsTempName(const std::wstring& n) {
    if (n.size() < 43 || n.compare(0, 7, L".celv2-") != 0) return false;
    for (size_t i = 7; i < 39; i++)
        if (!((n[i] >= L'0' && n[i] <= L'9') || (n[i] >= L'a' && n[i] <= L'f'))) return false;
    std::wstring ext = n.substr(39);
    return ext == L".ivf" || ext == L".obu" || ext == L".m4a" || ext == L".stats";
}

long long FileBytes(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
    return (static_cast<long long>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
}

std::string ReadText(const std::wstring& path) {
    std::string r;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return r;
    char buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) r.append(buf, n);
    fclose(f);
    return r;
}

std::wstring Fixed(double v, int decimals) {
    wchar_t b[64];
    swprintf_s(b, L"%.*f", decimals, v);
    return b;
}

std::wstring Failure(const wchar_t* tool, int code, const Child& c) {
    std::wstring tail = c.Tail(4);
    return std::wstring(tool) + L" が失敗しました（終了コード " + std::to_wstring(code) + L"）" +
           (tail.empty() ? L"" : L":\n" + tail);
}

// Hands the child's output to log line by line; progress (celv2enc --progress) goes to the status line.
// The child's reader thread calls it, so it must outlive the Child, and must not be copied.
struct LogFeed {
    Log* log;
    int frames;
    ULONGLONG t0;
    std::wstring stage;  // サイズ指定's run before the progress, e.g. "下調べ（1 回目） "; "" in one pass
    LineSplitter split{ [this](const std::string& l) { OnLine(l); } };
    void OnLine(const std::string& l) {
        if (l.rfind("progress frame=", 0) == 0) {
            SYSTEMTIME now;
            GetLocalTime(&now);
            log->Status(stage + ProgressText(atoi(l.c_str() + 15), frames, GetTickCount64() - t0, now));
        } else
            log->Line(Widen(l));
    }
};

// Starts the child with its command line and output going to log, if there is one.
bool StartLogged(Child& c, LogFeed* feed, const std::wstring& exe, const std::vector<std::wstring>& args, bool pipeStdin,
                 std::wstring* err) {
    if (feed->log) {
        feed->log->Line(L"> " + CommandLine(exe, args));
        c.OnOutput([feed](const char* p, size_t n) { feed->split.Feed(p, n); });
    }
    return c.Start(exe, args, pipeStdin, err);
}

// Runs a tool without stdin to its end; on failure reports and returns false, on abort just returns false.
bool RunTool(const std::wstring& exe, const wchar_t* name, const std::vector<std::wstring>& args, bool (*abort)(),
             Report report, Log* log, ULONGLONG t0) {
    LogFeed feed{ log, 0, t0 };
    Child c;
    std::wstring err;
    if (!StartLogged(c, &feed, exe, args, false, &err)) { report(err, true); return false; }
    bool aborted = false;
    int code = c.Wait(abort, &aborted);
    feed.split.Flush();
    if (aborted) return false;
    if (code != 0) { report(Failure(name, code, c), true); return false; }
    return true;
}

// One celv2enc run over the whole timeline: the frames piped in (AviUtl2's progress shows it as run `index` of
// `count`), then flush() (the audio) while celv2enc codes its last frames. False when aborted or failed (reported;
// flush reports its own failures), else *code is celv2enc's exit code. feed must outlive enc.
bool RunEncoder(OUTPUT_INFO* oip, Child& enc, LogFeed& feed, const std::wstring& exe, const std::vector<std::wstring>& args,
                int index, int count, const std::function<bool()>& flush, Report report, int* code) {
    std::wstring err;
    if (!StartLogged(enc, &feed, exe, args, true, &err)) { report(err, true); return false; }
    const int w = oip->w, h = oip->h;
    std::string header = Y4mHeader(w, h, oip->rate, oip->scale);
    bool piped = enc.Write(header.data(), header.size());
    std::vector<uint16_t> frame(I010FrameBytes(w, h) / 2);
    for (int i = 0; i < oip->n && piped; i++) {
        if (oip->func_is_abort()) { enc.Kill(); enc.Wait(); return false; }
        oip->func_rest_time_disp(index * oip->n + i, count * oip->n);
        auto* pa64 = static_cast<const uint16_t*>(oip->func_get_video(i, kPa64));
        if (!pa64) {
            enc.Kill(); enc.Wait();
            report(L"フレーム " + std::to_wstring(i) + L" を AviUtl2 から受け取れませんでした（PA64）。", true);
            return false;
        }
        Pa64ToI010(pa64, w, h, frame.data());
        piped = enc.Write("FRAME\n", 6) && enc.Write(frame.data(), frame.size() * 2);
    }
    enc.CloseStdin();
    if (piped && !flush()) { enc.Kill(); enc.Wait(); return false; }

    bool aborted = false;
    *code = enc.Wait(oip->func_is_abort, &aborted);  // celv2enc still codes its last frames here
    feed.split.Flush();
    if (aborted) return false;
    if (!piped) { report(Failure(L"celv2enc", *code, enc), true); return false; }
    return true;
}

bool EncodeBody(OUTPUT_INFO* oip, const Settings& s, const std::wstring& dllFolder, Report report, Log* log, ULONGLONG t0);
}  // namespace

bool Encode(OUTPUT_INFO* oip, const Settings& s, const std::wstring& dllFolder, Report report, Log* log) {
    const ULONGLONG t0 = GetTickCount64();
    bool failed = false;
    Report both = [&](const std::wstring& m, bool error) {
        failed |= error;
        if (log) log->Line((error ? L"エラー: " : L"注意: ") + m);
        report(m, error);
    };
    if (log)
        log->Line(L"CelV2 (AV2): " + std::wstring(oip->savefile) + L"（" + std::to_wstring(oip->w) + L"×" +
                  std::to_wstring(oip->h) + L"、" + std::to_wstring(oip->n) + L" フレーム）");
    bool ok = false;
    // Nothing may be thrown back into AviUtl2: it would take the editor, and an unsaved project, down.
    try {
        ok = EncodeBody(oip, s, dllFolder, both, log, t0);
    } catch (const std::exception& e) {
        both(L"出力中に内部エラーが起きました: " + Widen(e.what()), true);
    } catch (...) {
        both(L"出力中に内部エラーが起きました。", true);
    }
    if (!ok) DeleteFileW(oip->savefile);
    if (log)
        log->Line((ok ? L"完了" : failed ? L"失敗しました" : L"中止しました") + std::wstring(L"（経過 ") +
                  ElapsedText(GetTickCount64() - t0) + L"）");
    return ok;
}

namespace {
bool EncodeBody(OUTPUT_INFO* oip, const Settings& s, const std::wstring& dllFolder, Report report, Log* log, ULONGLONG t0) {
    const int w = oip->w, h = oip->h;
    if (w % 2 != 0 || h % 2 != 0) {
        report(L"幅と高さ（" + std::to_wstring(w) + L"×" + std::to_wstring(h) +
               L"）を偶数にしてください。CelV2 は 4:2:0 で符号化するため、奇数の大きさは出力できません。", true);
        return false;
    }
    Tools tools = FindTools(dllFolder);
    if (tools.celv2enc.empty()) {
        std::wstring where;
        for (const std::wstring& f : ToolFolders(dllFolder)) where += L"\n  " + f;
        report(L"celv2enc.exe と av2_mux.exe が見つかりません（2 つが同じフォルダにある必要があります）。\n探した場所（この順）:" +
               where + L"\nzip の celv2 フォルダごと Plugin フォルダに入れてください。", true);
        return false;
    }

    const std::wstring out = oip->savefile;
    const std::wstring stem = FolderOf(out) + L"\\.celv2-" + NewGuid();
    const std::wstring ivf = stem + L".ivf", obu = stem + L".obu", m4a = stem + L".m4a", stats = stem + L".stats";
    const std::wstring keptAudio = AudioSideName(out);
    const long long target = TargetBytes(s);
    // celv2enc and av2_mux take paths without the \\?\ prefix: every file of the run must stay under MAX_PATH.
    const size_t longest = std::max({ out.size(), (target ? stats : ivf).size(), keptAudio.size() });
    if (longest >= MAX_PATH) {
        report(L"出力先のパスが長すぎます（一時ファイルを含めて最長 " + std::to_wstring(longest) + L" 文字、" +
               std::to_wstring(MAX_PATH - 1) + L" 文字まで）。\nフォルダ名やファイル名を短くしてください: " + out, true);
        return false;
    }
    FILETIME start;
    GetSystemTimeAsFileTime(&start);
    RemoveStaleTemps(FolderOf(out), start);
    TempFiles temps{ { ivf, obu, m4a, stats } };
    DeleteFileW(out.c_str());  // AviUtl2 has asked about overwriting; a stale file must not pass for a result

    // The audio is encoded while celv2enc finishes its last frames (with サイズ指定, those of pass 1).
    std::wstring warning, err;
    bool audio = false;
    const bool wantAudio = (oip->flag & OUTPUT_INFO::FLAG_AUDIO) && oip->audio_n > 0;
    int kbps = s.audioKbps;
    if (target && wantAudio && AacSupported(oip->audio_rate, oip->audio_ch)) {
        int k = AudioKbpsForSize(target, double(oip->audio_n) / oip->audio_rate, s.aacKind, s.audioKbps);
        if (k) {
            kbps = k;
            if (log) log->Line(L"音声 " + AacChoiceName(s.aacKind, k) + L"（サイズ指定に合わせて）");
        }
    }
    auto makeAudio = [&]() -> bool {
        if (!wantAudio) return true;
        if (!AacSupported(oip->audio_rate, oip->audio_ch)) {
            warning = L"音声（" + std::to_wstring(oip->audio_rate) + L" Hz, " + std::to_wstring(oip->audio_ch) +
                      L" ch）は AAC にできないため付けませんでした（44100 / 48000 Hz、1 / 2 ch に対応）。";
            return true;
        }
        AacWriter aac;
        if (!aac.Open(m4a, oip->audio_rate, oip->audio_ch, s.aacKind, kbps, &err)) { report(err, true); return false; }
        for (int pos = 0; pos < oip->audio_n;) {
            if (oip->func_is_abort()) return false;
            int readed = 0;
            auto* pcm = static_cast<const int16_t*>(
                oip->func_get_audio(pos, std::min(oip->audio_rate, oip->audio_n - pos), &readed, WAVE_FORMAT_PCM));
            if (!pcm || readed <= 0) break;
            if (!aac.Write(pcm, readed, &err)) { report(err, true); return false; }
            pos += readed;
        }
        if (!aac.Close(&err)) { report(err, true); return false; }
        audio = true;
        return true;
    };
    // The IVF to the MP4, and the audio into it. False on a failure (reported) or an abort.
    auto mux = [&]() -> bool {
        int rate = 0, scale = 0;
        try {
            IvfToObu(ivf, obu, &rate, &scale);
        } catch (const std::runtime_error& e) {
            report(Widen(e.what()), true);
            return false;
        }
        if (!RunTool(tools.av2mux, L"av2_mux", Av2MuxArgs(obu, out, rate, scale), oip->func_is_abort, report, log, t0)) {
            DeleteFileW(out.c_str());
            return false;
        }
        if (GetFileAttributesW(out.c_str()) == INVALID_FILE_ATTRIBUTES) {
            report(L"av2_mux が " + out + L" を書きませんでした。", true);
            return false;
        }
        if (audio) {
            try {
                AddAudioTrack(out, m4a);
                if (log) log->Line(L"音声を MP4 に入れました");
            } catch (const std::exception& e) {  // the video-only MP4 stays; the audio is kept next to it
                bool kept = MoveFileExW(m4a.c_str(), keptAudio.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
                warning = L"音声を MP4 に入れられなかったため、映像だけの MP4 を書き出しました（" + Widen(e.what()) + L"）。\n" +
                          (kept ? L"音声（AAC）は次のファイルに残しました: " + keptAudio : std::wstring(L"音声のファイルも残せませんでした。"));
                audio = false;
            }
        }
        return true;
    };

    if (!target) {
        LogFeed feed{ log, oip->n, t0 };
        Child enc;
        int code = 0;
        if (!RunEncoder(oip, enc, feed, tools.celv2enc, EncoderArgs(s, ivf), 0, 1, makeAudio, report, &code)) return false;
        if (code != 0) { report(Failure(L"celv2enc", code, enc), true); return false; }
        if (!mux()) return false;
        if (!warning.empty()) report(warning, false);
        return true;
    }

    // サイズ指定, as the GUI's EncodeJob.EncodeToSize: pass 1, the audio, then pass 2 at the video's budget. The MP4 is
    // measured (after celv2enc's exit 3 too); over the target, the budget goes down (RetryBudget) and pass 2 runs again,
    // 3 times at most.
    // AviUtl2 renders the timeline once for each run. No tool has a file of the run open between the runs, so the stats
    // file is held open from here to the end (shared: celv2enc writes and reads it), or another export into the same
    // folder could take this run's files for an old run's.
    temps.hold = CreateFileW(stats.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             CREATE_ALWAYS, 0, nullptr);
    {
        const std::wstring stage = L"下調べ（1 回目）";
        if (log) log->Line(stage);
        LogFeed feed{ log, oip->n, GetTickCount64(), stage + L" " };
        Child enc;
        int code = 0;
        if (!RunEncoder(oip, enc, feed, tools.celv2enc, EncoderArgs(s, ivf, { 1, stats, 0 }), 0, 2, makeAudio, report, &code))
            return false;
        if (code != 0) { report(Failure(L"celv2enc", code, enc), true); return false; }
    }
    DeleteFileW(ivf.c_str());  // pass 1's video is not used
    const long long audioBytes = audio ? FileBytes(m4a) : 0;
    if (audioBytes >= target) {
        report(L"音声だけで指定サイズを超えます（音声 " + std::to_wstring(audioBytes) + L" バイト、指定 " + std::to_wstring(target) +
               L" バイト）。", true);
        return false;
    }
    long long budget = target - audioBytes - ContainerBytes(oip->n), last = 0;
    if (budget <= 0) {
        report(L"指定サイズが小さすぎます: 音声（" + std::to_wstring(audioBytes) + L" バイト）と MP4 自体の入れ物（約 " +
               std::to_wstring(ContainerBytes(oip->n)) + L" バイト）だけで指定の " + std::to_wstring(target) +
               L" バイトに達し、映像に使える分が残りません。指定サイズを大きくしてください。", true);
        return false;
    }
    // The coarsest video less the IVF's own headers (32 + 12 a frame) against all but the audio: the MP4 holds at least
    // that payload and the whole m4a (its boxes only add), so only this is surely too big. ContainerBytes, a guess on
    // the safe side, is left to pass 2, whose MP4 is measured.
    const long long coarsest = CoarsestBytes(ReadText(stats)) - 32 - 12LL * oip->n;
    if (coarsest > target - audioBytes) {  // pass 2 would only find it out at the end
        report(L"指定サイズに収まりません: いちばん粗い画質（qindex 255）でも映像が約 " + Fixed(coarsest / 1e6, 2) +
               L" MB になる見込みで、映像に使える " + Fixed((target - audioBytes) / 1e6, 2) +
               L" MB を超えます。指定サイズを大きくするか、動画を短くしてください。", true);
        return false;
    }
    for (int retry = 0; retry <= 3 && budget > 0; retry++) {
        const std::wstring stage = retry == 0 ? L"本番（2 回目）" : L"本番（2 回目、やり直し " + std::to_wstring(retry) + L"）";
        if (log) log->Line(stage + L"、映像 " + std::to_wstring(budget) + L" バイトまで");
        LogFeed feed{ log, oip->n, GetTickCount64(), stage + L" " };
        Child enc;
        int code = 0;
        if (!RunEncoder(oip, enc, feed, tools.celv2enc, EncoderArgs(s, ivf, { 2, stats, budget }), 1, 2, [] { return true; },
                        report, &code))
            return false;
        // --profile prints its timing after the over line, so it is looked for in all the output.
        const std::wstring overLine = code == 3 ? enc.LastLine(L"celv2enc: over --target-size") : L"";
        const bool over = !overLine.empty();
        if (code != 0 && !over) { report(Failure(L"celv2enc", code, enc), true); return false; }
        // Over the budget is not yet over the target (the budget counts ContainerBytes, a guess on the safe side): the MP4
        // is made and measured either way.
        const long long video = FileBytes(ivf);
        if (!mux()) return false;
        last = FileBytes(out);
        if (last <= target) {
            if (log)
                log->Line(L"サイズ指定: " + Fixed(last / 1e6, 2) + L" MB（指定の " + Fixed(100.0 * last / target, 1) +
                          L"%）、映像 " + std::to_wstring(video) + L" バイト、音声 " + std::to_wstring(audioBytes) +
                          L" バイト、MP4 " + std::to_wstring(last) + L" バイト");
            if (!warning.empty()) report(warning, false);
            return true;
        }
        DeleteFileW(out.c_str());
        if (overLine.find(L"even at qindex 255") != std::wstring::npos) {
            report(L"指定サイズに収まりませんでした: いちばん粗い画質（qindex 255）でも映像が " + std::to_wstring(video) +
                   L" バイト、MP4 が " + std::to_wstring(last) + L" バイトになり、指定の " + std::to_wstring(target) +
                   L" バイトを超えます。", true);
            return false;
        }
        budget = RetryBudget(budget, over ? video - budget : last - target);  // celv2enc's excess when it has one, as the GUI
    }
    report(L"指定サイズに収まりませんでした（最後の MP4: " + std::to_wstring(last) + L" バイト、指定 " +
           std::to_wstring(target) + L" バイト）。", true);
    return false;
}
}  // namespace

void RemoveStaleTemps(const std::wstring& folder, const FILETIME& before) {
    std::map<std::wstring, std::vector<std::wstring>> stale;  // by the run's GUID
    std::set<std::wstring> busy;  // a run that may still be going: one of its files is new or open
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((folder + L"\\.celv2-*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring n = f.cFileName;
        if (!IsTempName(n) || (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        const std::wstring guid = n.substr(7, 32), p = folder + L"\\" + n;
        HANDLE x = CompareFileTime(&f.ftLastWriteTime, &before) < 0
                       ? CreateFileW(p.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr)
                       : INVALID_HANDLE_VALUE;
        if (x == INVALID_HANDLE_VALUE) { busy.insert(guid); continue; }
        CloseHandle(x);
        stale[guid].push_back(p);
    } while (FindNextFileW(h, &f));
    FindClose(h);
    for (const auto& run : stale)
        if (!busy.count(run.first))
            for (const std::wstring& p : run.second) DeleteFileW(p.c_str());
}

std::wstring DllFolder() {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&DllFolder), &m);
    wchar_t p[MAX_PATH];
    DWORD n = GetModuleFileNameW(m, p, MAX_PATH);
    return FolderOf(std::wstring(p, n));
}

}  // namespace celv2
