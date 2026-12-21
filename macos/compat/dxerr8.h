#pragma once
#include <windows.h>
inline const char *DXGetErrorString8(HRESULT hr) {
    static thread_local char text[32];
    snprintf(text, sizeof(text), "HRESULT 0x%08x", unsigned(hr));
    return text;
}
