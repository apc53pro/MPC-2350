// pc_audio.c - pf_audio_* on Windows (WinMM waveOut).
//
// Follows the firmware's audio model: each program owns one voice; starting a
// sound replaces the one playing; WAVs are uncompressed PCM at 8/16/24/32
// bits, mono or stereo; PCM arrays are signed 16-bit interleaved, 1 or 2
// channels, 8000..192000 Hz, and stay owned by the caller; output is 48 kHz
// stereo; volume is a Q16-style gain from 0 to 4. The voice is resampled
// linearly. The audio device opens on first use.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.tch"

int pc_resolve(const char *name, char *out, int capacity);   // platform_pc.c

#define PCA_RATE 48000
#define PCA_BLOCK 512          // Frames per buffer: 10.7 ms
#define PCA_BUFFERS 6

static HWAVEOUT pcaOut;
static WAVEHDR pcaHeader[PCA_BUFFERS];
static short pcaData[PCA_BUFFERS][PCA_BLOCK * 2];
static HANDLE pcaEvent, pcaThread;
static volatile LONG pcaRunning;
static CRITICAL_SECTION pcaLock;
static int pcaState;           // 0 not opened, 1 open, -1 unavailable

// The voice.
static const short *pcaSamples;
static short *pcaOwned;        // WAV data the player decoded (freed on replace)
static unsigned pcaFrames, pcaChannels;
static double pcaPosition, pcaStep;
static int pcaActive, pcaPaused;
static float pcaVolume = 1.0f;

static void pca_fill(short *out) {
    EnterCriticalSection(&pcaLock);
    for (int i = 0; i < PCA_BLOCK; ++i) {
        float left = 0.0f, right = 0.0f;
        if (pcaActive && !pcaPaused) {
            unsigned i0 = (unsigned)pcaPosition;
            if (i0 >= pcaFrames) {
                pcaActive = 0;
            } else {
                unsigned i1 = i0 + 1 < pcaFrames ? i0 + 1 : i0;
                float t = (float)(pcaPosition - (double)i0);
                if (pcaChannels == 2) {
                    left = pcaSamples[i0 * 2] * (1.0f - t) + pcaSamples[i1 * 2] * t;
                    right = pcaSamples[i0 * 2 + 1] * (1.0f - t) + pcaSamples[i1 * 2 + 1] * t;
                } else {
                    left = right = pcaSamples[i0] * (1.0f - t) + pcaSamples[i1] * t;
                }
                left *= pcaVolume;
                right *= pcaVolume;
                pcaPosition += pcaStep;
            }
        }
        out[i * 2] = (short)(left > 32767.0f ? 32767 : (left < -32768.0f ? -32768 : (int)left));
        out[i * 2 + 1] = (short)(right > 32767.0f ? 32767 : (right < -32768.0f ? -32768 : (int)right));
    }
    LeaveCriticalSection(&pcaLock);
}

static DWORD WINAPI pca_thread(LPVOID unused) {
    (void)unused;
    while (pcaRunning) {
        WaitForSingleObject(pcaEvent, 50);
        for (int b = 0; b < PCA_BUFFERS; ++b) {
            if (pcaRunning && (pcaHeader[b].dwFlags & WHDR_DONE)) {
                pca_fill(pcaData[b]);
                pcaHeader[b].dwFlags &= ~WHDR_DONE;
                waveOutWrite(pcaOut, &pcaHeader[b], sizeof(WAVEHDR));
            }
        }
    }
    return 0;
}

static int pca_open(void) {
    if (pcaState) return pcaState > 0;
    InitializeCriticalSection(&pcaLock);
    pcaEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    WAVEFORMATEX format;
    memset(&format, 0, sizeof format);
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 2;
    format.nSamplesPerSec = PCA_RATE;
    format.wBitsPerSample = 16;
    format.nBlockAlign = 4;
    format.nAvgBytesPerSec = PCA_RATE * 4;
    if (waveOutOpen(&pcaOut, WAVE_MAPPER, &format, (DWORD_PTR)pcaEvent, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        fprintf(stderr, "MPC3D: no audio output device; sounds are silent\n");
        pcaState = -1;
        return 0;
    }
    for (int b = 0; b < PCA_BUFFERS; ++b) {
        memset(&pcaHeader[b], 0, sizeof(WAVEHDR));
        pcaHeader[b].lpData = (LPSTR)pcaData[b];
        pcaHeader[b].dwBufferLength = sizeof pcaData[b];
        waveOutPrepareHeader(pcaOut, &pcaHeader[b], sizeof(WAVEHDR));
        pca_fill(pcaData[b]);
        waveOutWrite(pcaOut, &pcaHeader[b], sizeof(WAVEHDR));
    }
    pcaRunning = 1;
    pcaThread = CreateThread(NULL, 0, pca_thread, NULL, 0, NULL);
    pcaState = 1;
    return 1;
}

void pca_shutdown(void) {
    if (pcaState <= 0) return;
    pcaRunning = 0;
    SetEvent(pcaEvent);
    WaitForSingleObject(pcaThread, 1000);
    waveOutReset(pcaOut);
    for (int b = 0; b < PCA_BUFFERS; ++b) waveOutUnprepareHeader(pcaOut, &pcaHeader[b], sizeof(WAVEHDR));
    waveOutClose(pcaOut);
    pcaState = 0;
}

// Starts samples on the voice; takes ownership of `owned` (may be NULL).
static int pca_start(const short *samples, short *owned, unsigned frames, unsigned rate, unsigned channels) {
    if (!pca_open()) { free(owned); return -4; }
    EnterCriticalSection(&pcaLock);
    short *previous = pcaOwned;
    pcaSamples = samples;
    pcaOwned = owned;
    pcaFrames = frames;
    pcaChannels = channels;
    pcaPosition = 0.0;
    pcaStep = (double)rate / PCA_RATE;
    pcaActive = 1;
    pcaPaused = 0;   // A new track clears an explicit pause, as on the device.
    LeaveCriticalSection(&pcaLock);
    free(previous);
    return 0;
}

int pf_audio_play_pcm(const short *samples, unsigned frames, unsigned rate, unsigned channels) {
    if (!samples || !frames || (channels != 1 && channels != 2) || rate < 8000 || rate > 192000) return -2;
    return pca_start(samples, NULL, frames, rate, channels);
}

static unsigned pca_u16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned pca_u32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

int pf_audio_play_wav(const char *name) {
    char path[MAX_PATH];
    if (!pc_resolve(name, path, sizeof path)) return -2;
    FILE *f = fopen(path, "rb");
    if (!f) return -2;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *file = (unsigned char *)malloc(size > 0 ? (size_t)size : 1);
    size_t got = file ? fread(file, 1, (size_t)size, f) : 0;
    fclose(f);
    if (!file || got != (size_t)size || size < 12 || memcmp(file, "RIFF", 4) || memcmp(file + 8, "WAVE", 4)) {
        free(file);
        fprintf(stderr, "MPC3D: %s is not a WAV file\n", name);
        return -2;
    }
    unsigned formatTag = 0, channels = 0, rate = 0, bits = 0, dataBytes = 0;
    const unsigned char *data = NULL;
    for (long at = 12; at + 8 <= size;) {
        unsigned chunk = pca_u32(file + at + 4);
        const unsigned char *body = file + at + 8;
        if ((long)chunk > size - at - 8) chunk = (unsigned)(size - at - 8);
        if (!memcmp(file + at, "fmt ", 4) && chunk >= 16) {
            formatTag = pca_u16(body);
            channels = pca_u16(body + 2);
            rate = pca_u32(body + 4);
            bits = pca_u16(body + 14);
            if (formatTag == 0xFFFE && chunk >= 26) formatTag = pca_u16(body + 24);   // WAVE_FORMAT_EXTENSIBLE
        } else if (!memcmp(file + at, "data", 4)) {
            data = body;
            dataBytes = chunk;
        }
        at += 8 + chunk + (chunk & 1);
    }
    unsigned bytesPerSample = bits / 8;
    if (formatTag != 1 || (channels != 1 && channels != 2) || !data || rate < 1 ||
        (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
        free(file);
        fprintf(stderr, "MPC3D: %s is not uncompressed 8/16/24/32-bit mono or stereo PCM\n", name);
        return -2;
    }
    unsigned frames = dataBytes / (bytesPerSample * channels);
    if (!frames) { free(file); return -2; }
    short *pcm = (short *)malloc((size_t)frames * channels * sizeof(short));
    if (!pcm) { free(file); return -2; }
    for (unsigned i = 0; i < frames * channels; ++i) {
        const unsigned char *s = data + (size_t)i * bytesPerSample;
        // The top 16 bits of each sample; 8-bit WAV samples are unsigned.
        if (bits == 8) pcm[i] = (short)((s[0] - 128) << 8);
        else pcm[i] = (short)(s[bytesPerSample - 2] | (s[bytesPerSample - 1] << 8));
    }
    free(file);
    return pca_start(pcm, pcm, frames, rate, channels);
}

void pf_audio_stop(void) {
    if (pcaState <= 0) return;
    EnterCriticalSection(&pcaLock);
    pcaActive = 0;
    LeaveCriticalSection(&pcaLock);
}

void pf_audio_pause(int paused) {
    if (pcaState <= 0) return;
    EnterCriticalSection(&pcaLock);
    pcaPaused = paused != 0;
    LeaveCriticalSection(&pcaLock);
}

int pf_audio_playing(void) {
    if (pcaState <= 0) return 0;
    EnterCriticalSection(&pcaLock);
    int active = pcaActive;
    LeaveCriticalSection(&pcaLock);
    return active;
}

void pf_audio_volume(float volume) {
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 4.0f) volume = 4.0f;
    if (pcaState > 0) EnterCriticalSection(&pcaLock);
    pcaVolume = volume;
    if (pcaState > 0) LeaveCriticalSection(&pcaLock);
}
