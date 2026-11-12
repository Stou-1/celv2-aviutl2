#include "mux.h"

#include <windows.h>
#include <io.h>

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace celv2 {

namespace {
std::wstring InFolder(std::wstring folder, const wchar_t* exe) {
    while (!folder.empty() && (folder.back() == L' ' || folder.back() == L'"')) folder.pop_back();
    while (!folder.empty() && (folder.front() == L' ' || folder.front() == L'"')) folder.erase(0, 1);
    if (folder.empty()) return L"";
    if (folder.back() != L'\\' && folder.back() != L'/') folder += L'\\';
    std::wstring p = folder + exe;
    DWORD a = GetFileAttributesW(p.c_str());
    return (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) ? p : L"";
}

uint32_t U32(const unsigned char* b) { return b[0] | (b[1] << 8) | (b[2] << 16) | (uint32_t(b[3]) << 24); }

struct FileCloser { void operator()(FILE* f) const { fclose(f); } };
using File = std::unique_ptr<FILE, FileCloser>;
}  // namespace

std::vector<std::wstring> ToolFolders(const std::wstring& configured, const std::wstring& dll) {
    std::vector<std::wstring> r;
    if (!dll.empty()) r = { dll + L"\\celv2", dll };
    if (!configured.empty()) r.push_back(configured);
    return r;
}

Tools FindTools(const std::wstring& configured, const std::wstring& dll) {
    for (const std::wstring& f : ToolFolders(configured, dll)) {
        Tools t{ InFolder(f, L"celv2enc.exe"), InFolder(f, L"av2_mux.exe") };
        if (!t.celv2enc.empty() && !t.av2mux.empty()) return t;
    }
    return {};
}

void IvfToObu(const std::wstring& ivf, const std::wstring& obu, int* rate, int* scale) {
    File in(_wfopen(ivf.c_str(), L"rb"));
    if (!in) throw std::runtime_error(u8"IVF ファイルを開けません");
    _fseeki64(in.get(), 0, SEEK_END);
    long long length = _ftelli64(in.get());
    _fseeki64(in.get(), 0, SEEK_SET);
    unsigned char h[32];
    if (fread(h, 1, 32, in.get()) != 32 || h[0] != 'D' || h[1] != 'K' || h[2] != 'I' || h[3] != 'F')
        throw std::runtime_error(u8"IVF ファイルではありません");
    int headerLen = h[6] | (h[7] << 8);
    uint32_t r = U32(h + 16), s = U32(h + 20);
    if (headerLen < 32 || headerLen > length) throw std::runtime_error(u8"IVF のヘッダーの長さが不正です");
    if (r == 0 || s == 0 || r > INT32_MAX || s > INT32_MAX) throw std::runtime_error(u8"IVF のフレームレートが不正です");
    _fseeki64(in.get(), headerLen, SEEK_SET);
    bool ok = false;
    {
        File out(_wfopen(obu.c_str(), L"wb"));
        if (!out) throw std::runtime_error(u8"OBU ファイルを作れません");
        std::unique_ptr<char[]> buf(new char[1 << 16]);
        for (;;) {
            unsigned char fh[12];
            size_t got = fread(fh, 1, 12, in.get());
            if (got == 0) { ok = true; break; }
            if (got != 12) break;
            long long size = U32(fh);
            if (size > length - _ftelli64(in.get())) break;
            while (size > 0) {
                size_t n = fread(buf.get(), 1, size_t(size < (1 << 16) ? size : (1 << 16)), in.get());
                if (n == 0 || fwrite(buf.get(), 1, n, out.get()) != n) break;
                size -= n;
            }
            if (size > 0) break;
        }
        if (ok && fflush(out.get()) != 0) ok = false;
    }
    if (!ok) {
        DeleteFileW(obu.c_str());
        throw std::runtime_error(u8"IVF ファイルが途中で切れています");
    }
    *rate = int(r);
    *scale = int(s);
}

std::wstring FpsText(int rate, int scale) {
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof buf, double(rate) / scale);
    return std::wstring(buf, res.ptr);
}

std::vector<std::wstring> Av2MuxArgs(const std::wstring& obu, const std::wstring& mp4, int rate, int scale) {
    return { obu, L"-o", mp4, L"--fps", FpsText(rate, scale), L"--colr-override", L"1:1:1:0" };
}

// --- the audio track (ISO/IEC 14496-12 boxes) ---

namespace {
[[noreturn]] void Bad(const char* what) { throw std::runtime_error(std::string(u8"音声を MP4 に入れられません: ") + what); }

uint64_t Be(const uint8_t* p, int n) {
    uint64_t v = 0;
    for (int i = 0; i < n; i++) v = (v << 8) | p[i];
    return v;
}
void PutBe(uint8_t* p, uint64_t v, int n) {
    for (int i = n - 1; i >= 0; i--, v >>= 8) p[i] = uint8_t(v);
}
void Append(std::vector<uint8_t>& d, uint64_t v, int n) {
    d.resize(d.size() + n);
    PutBe(&d[d.size() - n], v, n);
}

// A box: containers on the way to what is changed are split into kids, the rest kept as bytes.
struct Box {
    std::string type;
    std::vector<uint8_t> data;  // payload after the header (non-containers)
    std::vector<Box> kids;
    bool container = false;
};

bool IsContainer(const std::string& t) {
    return t == "moov" || t == "trak" || t == "mdia" || t == "minf" || t == "stbl" || t == "edts";
}

std::vector<Box> ParseBoxes(const uint8_t* p, size_t n) {
    std::vector<Box> r;
    size_t pos = 0;
    while (pos < n) {
        if (n - pos < 8) Bad("box header");
        uint64_t size = Be(p + pos, 4);
        size_t hdr = 8;
        if (size == 1) {
            if (n - pos < 16) Bad("box header");
            size = Be(p + pos + 8, 8);
            hdr = 16;
        } else if (size == 0) {
            size = n - pos;
        }
        if (size < hdr || size > n - pos) Bad("box size");
        Box b;
        b.type.assign(reinterpret_cast<const char*>(p + pos + 4), 4);
        b.container = IsContainer(b.type);
        if (b.container) b.kids = ParseBoxes(p + pos + hdr, size_t(size - hdr));
        else b.data.assign(p + pos + hdr, p + pos + size);
        r.push_back(std::move(b));
        pos += size_t(size);
    }
    return r;
}

void WriteBox(const Box& b, std::vector<uint8_t>& out) {
    size_t at = out.size();
    out.resize(at + 8);
    memcpy(&out[at + 4], b.type.data(), 4);
    if (b.container) for (const Box& k : b.kids) WriteBox(k, out);
    else out.insert(out.end(), b.data.begin(), b.data.end());
    uint64_t size = out.size() - at;
    if (size > UINT32_MAX) Bad("moov too large");
    PutBe(&out[at], size, 4);
}

Box* Kid(Box& b, const char* type) {
    for (Box& k : b.kids)
        if (k.type == type) return &k;
    return nullptr;
}
Box& Need(Box* b, const char* what) {
    if (!b) Bad(what);
    return *b;
}
void NeedSize(const Box& b, size_t n) {
    if (b.data.size() < n) Bad(b.type.c_str());
}

// A top-level box of a file: where it starts, its header length and its whole size.
struct TopBox { std::string type; uint64_t at, hdr, size; };

std::vector<TopBox> ScanTop(FILE* f) {
    _fseeki64(f, 0, SEEK_END);
    const uint64_t length = uint64_t(_ftelli64(f));
    std::vector<TopBox> r;
    for (uint64_t pos = 0; pos < length;) {
        uint8_t h[16];
        _fseeki64(f, int64_t(pos), SEEK_SET);
        if (length - pos < 8 || fread(h, 1, 8, f) != 8) Bad("file header");
        uint64_t size = Be(h, 4), hdr = 8;
        if (size == 1) {
            if (length - pos < 16 || fread(h + 8, 1, 8, f) != 8) Bad("file header");
            size = Be(h + 8, 8);
            hdr = 16;
        } else if (size == 0) {
            size = length - pos;
        }
        if (size < hdr || size > length - pos) Bad("file box size");
        r.push_back({ std::string(reinterpret_cast<char*>(h + 4), 4), pos, hdr, size });
        pos += size;
    }
    return r;
}

const TopBox& Top(const std::vector<TopBox>& v, const char* type) {
    for (const TopBox& b : v)
        if (b.type == type) return b;
    Bad(type);
}

Box ReadMoov(FILE* f, const TopBox& t) {
    std::vector<uint8_t> b(size_t(t.size));
    _fseeki64(f, int64_t(t.at), SEEK_SET);
    if (fread(b.data(), 1, b.size(), f) != b.size()) Bad("moov read");
    std::vector<Box> v = ParseBoxes(b.data(), b.size());
    if (v.size() != 1) Bad("moov");
    return std::move(v[0]);
}

// mvhd / mdhd: the time scale; mvhd / tkhd: the duration (version 0: 32 bits, 1: 64 bits).
uint32_t Timescale(const Box& hd) {
    NeedSize(hd, 32);
    return uint32_t(Be(&hd.data[hd.data[0] == 1 ? 20 : 12], 4));
}
size_t DurationAt(const Box& b) {  // mvhd: after the time scale; tkhd: after track_ID and a reserved word
    bool v1 = b.data[0] == 1;
    return b.type == "mvhd" ? (v1 ? 24 : 16) : (v1 ? 28 : 20);
}
uint64_t Duration(const Box& b) {
    NeedSize(b, 36);
    return Be(&b.data[DurationAt(b)], b.data[0] == 1 ? 8 : 4);
}
// mvhd / tkhd version 0 -> 1: creation and modification time and the duration become 64 bits.
void ToVersion1(Box& b) {
    const size_t mid = b.type == "tkhd" ? 8 : 4;  // track_ID and a reserved word, or the time scale
    NeedSize(b, 16 + mid);
    const uint8_t* p = b.data.data();
    std::vector<uint8_t> d = { 1, p[1], p[2], p[3] };
    Append(d, Be(p + 4, 4), 8);
    Append(d, Be(p + 8, 4), 8);
    d.insert(d.end(), p + 12, p + 12 + mid);
    Append(d, Be(p + 12 + mid, 4), 8);
    d.insert(d.end(), p + 16 + mid, p + b.data.size());
    b.data = std::move(d);
}
void SetDuration(Box& b, uint64_t d) {
    if (b.data[0] != 1 && d > UINT32_MAX) ToVersion1(b);
    PutBe(&b.data[DurationAt(b)], d, b.data[0] == 1 ? 8 : 4);
}
uint64_t Rescale(uint64_t v, uint32_t from, uint32_t to) {
    return from == 0 ? 0 : (v * to + from / 2) / from;  // shortcut: overflows past ~1e19 / to; durations are far below
}
}  // namespace

void AddAudioTrack(const std::wstring& mp4, const std::wstring& m4a) {
    File a(_wfopen(m4a.c_str(), L"rb"));
    if (!a) Bad("m4a open");
    std::vector<TopBox> aTop = ScanTop(a.get());
    Box aMoov = ReadMoov(a.get(), Top(aTop, "moov"));
    const TopBox& aMdat = Top(aTop, "mdat");
    Box* aTrak = nullptr;
    for (Box& k : aMoov.kids) {
        if (k.type != "trak") continue;
        Box& hdlr = Need(Kid(Need(Kid(k, "mdia"), "mdia"), "hdlr"), "hdlr");
        NeedSize(hdlr, 12);
        if (memcmp(&hdlr.data[8], "soun", 4) == 0) { aTrak = &k; break; }
    }
    if (!aTrak) Bad("no sound track");
    const uint32_t aScale = Timescale(Need(Kid(aMoov, "mvhd"), "mvhd"));

    File v(_wfopen(mp4.c_str(), L"r+b"));
    if (!v) Bad("mp4 open");
    std::vector<TopBox> vTop = ScanTop(v.get());
    const TopBox vMoovAt = Top(vTop, "moov");
    Box moov = ReadMoov(v.get(), vMoovAt);
    Box& mvhd = Need(Kid(moov, "mvhd"), "mvhd");
    const uint32_t vScale = Timescale(mvhd);
    NeedSize(mvhd, 4);
    const uint32_t trackId = uint32_t(Be(&mvhd.data[mvhd.data.size() - 4], 4));  // next_track_ID

    // The audio's samples, copied whole from its mdat, start at the end of the mp4 after a new mdat header.
    _fseeki64(v.get(), 0, SEEK_END);
    const uint64_t vEnd = uint64_t(_ftelli64(v.get()));
    const uint64_t payload = aMdat.size - aMdat.hdr;
    const bool large = payload + 8 > UINT32_MAX;
    const uint64_t newStart = vEnd + (large ? 16 : 8), oldStart = aMdat.at + aMdat.hdr;

    Box trak = *aTrak;
    Box& tkhd = Need(Kid(trak, "tkhd"), "tkhd");
    NeedSize(tkhd, 36);
    PutBe(&tkhd.data[tkhd.data[0] == 1 ? 20 : 12], trackId, 4);
    const uint64_t aDur = Rescale(Duration(tkhd), aScale, vScale);
    SetDuration(tkhd, aDur);
    if (Box* edts = Kid(trak, "edts"))
        if (Box* elst = Kid(*edts, "elst")) {  // segment durations are in the movie's time scale
            NeedSize(*elst, 8);
            const bool v1 = elst->data[0] == 1;
            const size_t entry = v1 ? 20 : 12, n = size_t(Be(&elst->data[4], 4)), w = v1 ? 8 : 4;
            NeedSize(*elst, 8 + n * entry);
            std::vector<uint64_t> dur(n);
            bool wide = v1;  // version 1 (64-bit duration and media_time) once a duration needs it
            for (size_t i = 0; i < n; i++) {
                dur[i] = Rescale(Be(&elst->data[8 + i * entry], int(w)), aScale, vScale);
                wide |= dur[i] > UINT32_MAX;
            }
            std::vector<uint8_t> e(elst->data.begin(), elst->data.begin() + 8);
            e[0] = wide ? 1 : 0;
            for (size_t i = 0; i < n; i++) {
                const uint8_t* p = &elst->data[8 + i * entry];
                const int64_t mediaTime = v1 ? int64_t(Be(p + 8, 8)) : int64_t(int32_t(uint32_t(Be(p + 4, 4))));
                Append(e, dur[i], wide ? 8 : 4);
                Append(e, uint64_t(mediaTime), wide ? 8 : 4);
                e.insert(e.end(), p + 2 * w, p + entry);  // media_rate
            }
            elst->data = std::move(e);
        }
    Box& stbl = Need(Kid(Need(Kid(Need(Kid(trak, "mdia"), "mdia"), "minf"), "minf"), "stbl"), "stbl");
    Box* co = Kid(stbl, "stco");
    const bool wide = co == nullptr;
    if (wide) co = &Need(Kid(stbl, "co64"), "stco");
    NeedSize(*co, 8);
    const size_t n = size_t(Be(&co->data[4], 4)), w = wide ? 8 : 4;
    NeedSize(*co, 8 + n * w);
    std::vector<uint8_t> co64(8 + n * 8, 0);  // always co64: the offsets now lie past the video
    PutBe(&co64[4], n, 4);
    for (size_t i = 0; i < n; i++) {
        uint64_t off = Be(&co->data[8 + i * w], int(w));
        if (off < oldStart || off > aMdat.at + aMdat.size) Bad("chunk outside mdat");
        PutBe(&co64[8 + i * 8], off - oldStart + newStart, 8);
    }
    co->type = "co64";
    co->data = std::move(co64);

    if (aDur > Duration(mvhd)) SetDuration(mvhd, aDur);
    PutBe(&mvhd.data[mvhd.data.size() - 4], trackId + 1, 4);
    // After the last trak, before udta and the like.
    size_t at = 0;
    for (size_t i = 0; i < moov.kids.size(); i++)
        if (moov.kids[i].type == "trak") at = i + 1;
    moov.kids.insert(moov.kids.begin() + at, std::move(trak));
    std::vector<uint8_t> moovBytes;
    WriteBox(moov, moovBytes);

    // Appends: mdat header, the audio samples, the new moov; then the old moov is renamed free.
    uint8_t h[16];
    PutBe(h, large ? 1 : payload + 8, 4);
    memcpy(h + 4, "mdat", 4);
    if (large) PutBe(h + 8, payload + 16, 8);
    _fseeki64(v.get(), int64_t(vEnd), SEEK_SET);
    bool ok = fwrite(h, 1, large ? 16 : 8, v.get()) == (large ? 16u : 8u);
    _fseeki64(a.get(), int64_t(oldStart), SEEK_SET);
    std::unique_ptr<char[]> buf(new char[1 << 16]);
    for (uint64_t left = payload; ok && left > 0;) {
        size_t chunk = size_t(left < (1 << 16) ? left : (1 << 16));
        ok = fread(buf.get(), 1, chunk, a.get()) == chunk && fwrite(buf.get(), 1, chunk, v.get()) == chunk;
        left -= chunk;
    }
    ok = ok && fwrite(moovBytes.data(), 1, moovBytes.size(), v.get()) == moovBytes.size() && fflush(v.get()) == 0;
    ok = ok && _fseeki64(v.get(), int64_t(vMoovAt.at + 4), SEEK_SET) == 0 && fwrite("free", 1, 4, v.get()) == 4 &&
         fflush(v.get()) == 0;
    if (!ok) {  // back to the video-only file: the old moov, nothing after the video's end
        _fseeki64(v.get(), int64_t(vMoovAt.at + 4), SEEK_SET);
        fwrite("moov", 1, 4, v.get());
        fflush(v.get());
        _chsize_s(_fileno(v.get()), int64_t(vEnd));
        Bad("write");
    }
}

}  // namespace celv2
