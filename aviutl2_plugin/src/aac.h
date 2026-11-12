#pragma once
// 16-bit PCM to an AAC .m4a with Windows' own encoder (Media Foundation), so no ffmpeg is needed.
// Its documentation says AAC-LC only, but it takes the HE-AAC and HE-AACv2 profile levels too (Windows 11, 2026-11).
#include <cstdint>
#include <string>
#include <vector>

struct IMFSinkWriter;

namespace celv2 {

// What the Media Foundation AAC encoder takes.
bool AacSupported(int sampleRate, int channels);

enum class AacKind { LC, HE, HEv2 };
struct AacChoice {
    AacKind kind;
    int kbps;
};
// The bitrates the encoder takes for each kind (stereo; HE-AAC and HE-AACv2 are coded as stereo), AAC 192 first.
const std::vector<AacChoice>& AacChoices();
bool AacChoiceValid(AacKind kind, int kbps);
std::wstring AacChoiceName(AacKind kind, int kbps);  // "HE-AACv2 32 kbps"

class AacWriter {
public:
    AacWriter() = default;
    AacWriter(const AacWriter&) = delete;
    AacWriter& operator=(const AacWriter&) = delete;
    ~AacWriter();

    // kind and kbps: one of AacChoices(). HE-AAC and HE-AACv2 take a mono source as stereo (the channel twice).
    bool Open(const std::wstring& m4a, int sampleRate, int channels, AacKind kind, int kbps, std::wstring* error);
    bool Write(const int16_t* interleaved, int frames, std::wstring* error);  // channels as given to Open
    bool Close(std::wstring* error);  // writes the file's index; without it the file is unusable

private:
    void Release();
    IMFSinkWriter* writer_ = nullptr;
    unsigned long stream_ = 0;
    int rate_ = 0, channels_ = 0;  // channels_: the encoder's
    bool upmix_ = false;           // a mono source to stereo
    std::vector<int16_t> stereo_;
    long long written_ = 0;  // frames
    bool mf_ = false, com_ = false;
};

}  // namespace celv2
