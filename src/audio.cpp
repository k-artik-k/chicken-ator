#include "audio.h"
#include <algorithm>
#include <cstring>

bool AudioMixer::Init(const AssetPack* pack) {
    m_pack = pack;
    InitializeCriticalSection(&m_cs);
    m_hEvent = CreateEventW(NULL, FALSE, FALSE, NULL);

    WAVEFORMATEX wf = {};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = kSampleRate;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = kSampleRate * 4;

    if (waveOutOpen(&m_hWaveOut, WAVE_MAPPER, &wf, (DWORD_PTR)m_hEvent, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        m_hWaveOut = nullptr;
        return false;
    }

    m_running = true;
    for (int i = 0; i < kNumBufs; i++) {
        memset(&m_hdrs[i], 0, sizeof(WAVEHDR));
        m_hdrs[i].lpData = (LPSTR)m_bufs[i];
        m_hdrs[i].dwBufferLength = sizeof(m_bufs[i]);
        waveOutPrepareHeader(m_hWaveOut, &m_hdrs[i], sizeof(WAVEHDR));
        memset(m_bufs[i], 0, sizeof(m_bufs[i]));
        waveOutWrite(m_hWaveOut, &m_hdrs[i], sizeof(WAVEHDR));
    }

    m_hThread = CreateThread(NULL, 0, AudioThreadProc, this, 0, NULL);
    return true;
}

void AudioMixer::Shutdown() {
    m_running = false;
    if (m_hEvent) SetEvent(m_hEvent);
    if (m_hThread) {
        WaitForSingleObject(m_hThread, 1500);
        CloseHandle(m_hThread);
        m_hThread = nullptr;
    }
    if (m_hWaveOut) {
        waveOutReset(m_hWaveOut);
        for (int i = 0; i < kNumBufs; i++) {
            waveOutUnprepareHeader(m_hWaveOut, &m_hdrs[i], sizeof(WAVEHDR));
        }
        waveOutClose(m_hWaveOut);
        m_hWaveOut = nullptr;
    }
    if (m_hEvent) {
        CloseHandle(m_hEvent);
        m_hEvent = nullptr;
    }
    DeleteCriticalSection(&m_cs);
}

void AudioMixer::Play(uint16_t soundId, uint16_t loops, const std::vector<SoundEnvPt>& env) {
    if (!m_pack || !m_hWaveOut) return;
    auto it = m_pack->sounds.find(soundId);
    if (it == m_pack->sounds.end() || it->second.samples.empty()) return;

    Channel ch;
    ch.clip = &it->second;
    ch.pos = 0.0;
    ch.step = (double)ch.clip->sampleRate / (double)kSampleRate;
    ch.loopsLeft = (loops == 0) ? 1 : loops;
    ch.played44 = 0;
    ch.env = env;

    EnterCriticalSection(&m_cs);
    if (m_channels.size() < 32) {
        m_channels.push_back(std::move(ch));
    }
    LeaveCriticalSection(&m_cs);
}

void AudioMixer::StopAll() {
    if (!m_hWaveOut) return;
    EnterCriticalSection(&m_cs);
    m_channels.clear();
    LeaveCriticalSection(&m_cs);
}

void AudioMixer::SetMuted(bool muted) {
    m_muted = muted;
}

DWORD WINAPI AudioMixer::AudioThreadProc(LPVOID param) {
    AudioMixer* self = (AudioMixer*)param;
    while (self->m_running) {
        WaitForSingleObject(self->m_hEvent, 50);
        if (!self->m_running) break;
        for (int i = 0; i < kNumBufs; i++) {
            if (self->m_hdrs[i].dwFlags & WHDR_DONE) {
                self->MixBuffer(self->m_bufs[i], kBufFrames);
                waveOutWrite(self->m_hWaveOut, &self->m_hdrs[i], sizeof(WAVEHDR));
            }
        }
    }
    return 0;
}

void AudioMixer::MixBuffer(int16_t* outStereo, int frames) {
    int32_t acc[kBufFrames * 2];
    memset(acc, 0, sizeof(acc));

    EnterCriticalSection(&m_cs);
    if (!m_muted && !m_channels.empty()) {
        for (size_t c = 0; c < m_channels.size();) {
            Channel& ch = m_channels[c];
            const auto& smp = ch.clip->samples;
            size_t n = smp.size();
            bool alive = true;
            for (int f = 0; f < frames; f++) {
                size_t idx = (size_t)ch.pos;
                if (idx >= n) {
                    if (ch.loopsLeft > 1) {
                        if (ch.loopsLeft < 1000) ch.loopsLeft--;
                        ch.pos -= (double)n;
                        idx = (size_t)ch.pos;
                        if (idx >= n) idx = 0;
                    } else {
                        alive = false;
                        break;
                    }
                }
                size_t idx1 = (idx + 1 < n) ? idx + 1 : idx;
                float frac = (float)(ch.pos - (double)idx);
                float val = smp[idx] * (1.0f - frac) + smp[idx1] * frac;

                float lvol = 1.0f, rvol = 1.0f;
                if (!ch.env.empty()) {
                    uint64_t p44 = ch.played44;
                    if (p44 <= ch.env[0].pos44) {
                        lvol = ch.env[0].lvol;
                        rvol = ch.env[0].rvol;
                    } else if (p44 >= ch.env.back().pos44) {
                        lvol = ch.env.back().lvol;
                        rvol = ch.env.back().rvol;
                    } else {
                        for (size_t e = 1; e < ch.env.size(); e++) {
                            if (p44 <= ch.env[e].pos44) {
                                uint64_t span = ch.env[e].pos44 - ch.env[e-1].pos44;
                                float t = span ? (float)(p44 - ch.env[e-1].pos44) / (float)span : 1.0f;
                                lvol = ch.env[e-1].lvol + (ch.env[e].lvol - ch.env[e-1].lvol) * t;
                                rvol = ch.env[e-1].rvol + (ch.env[e].rvol - ch.env[e-1].rvol) * t;
                                break;
                            }
                        }
                    }
                }
                acc[f * 2]     += (int32_t)(val * lvol * 0.85f);
                acc[f * 2 + 1] += (int32_t)(val * rvol * 0.85f);
                ch.pos += ch.step;
                ch.played44 += 2; // 44100 / 22050 = 2
            }
            if (alive) {
                c++;
            } else {
                m_channels.erase(m_channels.begin() + c);
            }
        }
    }
    LeaveCriticalSection(&m_cs);

    for (int i = 0; i < frames * 2; i++) {
        int32_t s = acc[i];
        if (s > 32767) s = 32767;
        else if (s < -32768) s = -32768;
        outStereo[i] = (int16_t)s;
    }
}
