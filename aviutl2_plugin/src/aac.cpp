#include "aac.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <cstring>

namespace celv2 {

namespace {
template <class T> void SafeRelease(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

bool Failed(HRESULT hr, const wchar_t* what, std::wstring* error) {
    if (SUCCEEDED(hr)) return false;
    wchar_t code[16];
    swprintf_s(code, L"%08X", unsigned(hr));
    *error = std::wstring(L"AAC の変換に失敗しました（") + what + L", 0x" + code + L"）";
    return true;
}

// MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION: AAC Profile L2, High Efficiency v1 / v2 AAC Profile L2.
UINT32 ProfileLevel(AacKind k) { return k == AacKind::HEv2 ? 0x30 : k == AacKind::HE ? 0x2C : 0x29; }

HRESULT AudioType(const GUID& subtype, int rate, int channels, UINT32 avgBytes, IMFMediaType** out, UINT32 profile = 0) {
    IMFMediaType* t = nullptr;
    HRESULT hr = MFCreateMediaType(&t);
    if (SUCCEEDED(hr)) hr = t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    if (SUCCEEDED(hr)) hr = t->SetGUID(MF_MT_SUBTYPE, subtype);
    if (SUCCEEDED(hr)) hr = t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    if (SUCCEEDED(hr)) hr = t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
    if (SUCCEEDED(hr)) hr = t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, channels);
    if (SUCCEEDED(hr)) hr = t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, avgBytes);
    if (SUCCEEDED(hr) && subtype == MFAudioFormat_PCM) hr = t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, channels * 2);
    if (SUCCEEDED(hr) && profile) hr = t->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, profile);
    if (FAILED(hr)) SafeRelease(t);
    *out = t;
    return hr;
}
}  // namespace

bool AacSupported(int sampleRate, int channels) {
    return (sampleRate == 44100 || sampleRate == 48000) && (channels == 1 || channels == 2);
}

// Found by trying each rate on Windows 11 (44.1 and 48 kHz stereo alike); the LC ones are the documented four.
const std::vector<AacChoice>& AacChoices() {
    static const std::vector<AacChoice> c = {
        { AacKind::LC, 192 }, { AacKind::LC, 160 }, { AacKind::LC, 128 }, { AacKind::LC, 96 },
        { AacKind::HE, 96 },  { AacKind::HE, 64 },  { AacKind::HE, 48 },  { AacKind::HE, 32 },
        { AacKind::HE, 24 },  { AacKind::HE, 16 },  { AacKind::HEv2, 48 }, { AacKind::HEv2, 32 }, { AacKind::HEv2, 24 },
    };
    return c;
}

bool AacChoiceValid(AacKind kind, int kbps) {
    for (auto& c : AacChoices())
        if (c.kind == kind && c.kbps == kbps) return true;
    return false;
}

std::wstring AacChoiceName(AacKind kind, int kbps) {
    return std::wstring(kind == AacKind::HEv2 ? L"HE-AACv2 " : kind == AacKind::HE ? L"HE-AAC " : L"AAC ") +
           std::to_wstring(kbps) + L" kbps";
}

AacWriter::~AacWriter() { Release(); }

void AacWriter::Release() {
    SafeRelease(writer_);
    if (mf_) MFShutdown();
    if (com_) CoUninitialize();
    mf_ = com_ = false;
}

bool AacWriter::Open(const std::wstring& m4a, int sampleRate, int channels, AacKind kind, int kbps, std::wstring* error) {
    upmix_ = kind != AacKind::LC && channels == 1;  // the encoder takes HE-AAC (v2) in stereo only
    if (upmix_) channels = 2;
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    com_ = SUCCEEDED(co);  // RPC_E_CHANGED_MODE: the thread already has COM (AviUtl2's), which is fine
    if (Failed(MFStartup(MF_VERSION, MFSTARTUP_LITE), L"MFStartup", error)) return false;
    mf_ = true;
    rate_ = sampleRate;
    channels_ = channels;
    written_ = 0;

    IMFAttributes* attrs = nullptr;
    IMFMediaType *outType = nullptr, *inType = nullptr;
    HRESULT hr = MFCreateAttributes(&attrs, 1);
    if (SUCCEEDED(hr)) hr = attrs->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    if (SUCCEEDED(hr)) hr = MFCreateSinkWriterFromURL(m4a.c_str(), nullptr, attrs, &writer_);
    if (SUCCEEDED(hr)) hr = AudioType(MFAudioFormat_AAC, sampleRate, channels, kbps * 1000 / 8, &outType, ProfileLevel(kind));
    if (SUCCEEDED(hr)) hr = writer_->AddStream(outType, &stream_);
    if (SUCCEEDED(hr)) hr = AudioType(MFAudioFormat_PCM, sampleRate, channels, sampleRate * channels * 2, &inType);
    if (SUCCEEDED(hr)) hr = writer_->SetInputMediaType(stream_, inType, nullptr);
    if (SUCCEEDED(hr)) hr = writer_->BeginWriting();
    SafeRelease(attrs);
    SafeRelease(outType);
    SafeRelease(inType);
    if (Failed(hr, L"開始", error)) {
        Release();
        DeleteFileW(m4a.c_str());
        return false;
    }
    return true;
}

bool AacWriter::Write(const int16_t* pcm, int frames, std::wstring* error) {
    if (!writer_) return false;
    if (upmix_) {
        stereo_.resize(size_t(frames) * 2);
        for (int i = 0; i < frames; i++) stereo_[2 * i] = stereo_[2 * i + 1] = pcm[i];
        pcm = stereo_.data();
    }
    DWORD bytes = DWORD(frames) * channels_ * 2;
    IMFMediaBuffer* buf = nullptr;
    IMFSample* sample = nullptr;
    HRESULT hr = MFCreateMemoryBuffer(bytes, &buf);
    BYTE* p = nullptr;
    if (SUCCEEDED(hr)) hr = buf->Lock(&p, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        std::memcpy(p, pcm, bytes);
        buf->Unlock();
        hr = buf->SetCurrentLength(bytes);
    }
    if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buf);
    // Times in 100 ns from the frames written, so they never drift.
    if (SUCCEEDED(hr)) hr = sample->SetSampleTime(written_ * 10000000 / rate_);
    if (SUCCEEDED(hr)) hr = sample->SetSampleDuration((written_ + frames) * 10000000 / rate_ - written_ * 10000000 / rate_);
    if (SUCCEEDED(hr)) hr = writer_->WriteSample(stream_, sample);
    SafeRelease(buf);
    SafeRelease(sample);
    written_ += frames;
    return !Failed(hr, L"書き込み", error);
}

bool AacWriter::Close(std::wstring* error) {
    if (!writer_) return false;
    HRESULT hr = writer_->Finalize();
    Release();
    return !Failed(hr, L"終了", error);
}

}  // namespace celv2
