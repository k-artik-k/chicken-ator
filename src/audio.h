#pragma once
#include "assets.h"
#include <windows.h>
#include <mmsystem.h>
#include <vector>

class AudioMixer {
public:
    bool Init(const AssetPack* pack);
    void Shutdown();
    void Play(uint16_t soundId, uint16_t loops = 1, const std::vector<SoundEnvPt>& env = {});
    void StopAll();
    void SetMuted(bool muted);
    bool IsMuted() const { return m_muted; }

private:
    struct Channel {
        const SoundClip* clip = nullptr;
        double pos = 0.0;
        double step = 1.0;
        uint32_t loopsLeft = 1;
        uint64_t played44 = 0;
        std::vector<SoundEnvPt> env;
    };

    static DWORD WINAPI AudioThreadProc(LPVOID param);
    void MixBuffer(int16_t* outStereo, int frames);

    const AssetPack* m_pack = nullptr;
    HWAVEOUT m_hWaveOut = nullptr;
    HANDLE m_hEvent = nullptr;
    HANDLE m_hThread = nullptr;
    CRITICAL_SECTION m_cs;
    volatile bool m_running = false;
    volatile bool m_muted = false;
    std::vector<Channel> m_channels;

    static constexpr int kSampleRate = 22050;
    static constexpr int kBufFrames = 512;
    static constexpr int kNumBufs = 4;
    WAVEHDR m_hdrs[kNumBufs] = {};
    int16_t m_bufs[kNumBufs][kBufFrames * 2] = {};
};
