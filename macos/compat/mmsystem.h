#pragma once
#include <windows.h>
#pragma pack(push,1)
struct WAVEFORMATEX {
    WORD wFormatTag, nChannels;
    DWORD nSamplesPerSec, nAvgBytesPerSec;
    WORD nBlockAlign, wBitsPerSample, cbSize;
};
#pragma pack(pop)
DWORD timeGetTime();
#pragma pack(push,1)
struct PCMWAVEFORMAT {
    struct {
        WORD wFormatTag, nChannels;
        DWORD nSamplesPerSec, nAvgBytesPerSec;
        WORD nBlockAlign;
    } wf;
    WORD wBitsPerSample;
};
#pragma pack(pop)
#define WAVE_FORMAT_PCM 1
