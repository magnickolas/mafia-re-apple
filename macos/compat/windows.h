#pragma once

// Win32 types in serialized data must keep their Windows widths on LP64.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <pthread.h>

using BYTE = uint8_t;
using WORD = uint16_t;
using DWORD = uint32_t;
using LONG = int32_t;
using UINT = unsigned;
using BOOL = int;
using HANDLE = void *;
using HWND = void *;
using HINSTANCE = void *;
using CRITICAL_SECTION = pthread_mutex_t;
struct _FILETIME { DWORD dwLowDateTime, dwHighDateTime; };
using FILETIME = _FILETIME;

#define TRUE 1
#define FALSE 0
#define WINAPI
#define CALLBACK
#define MAX_PATH 260
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define NO_ERROR 0
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1
#define FILE_ATTRIBUTE_READONLY 1
#define FILE_ATTRIBUTE_HIDDEN 2
#define FILE_ATTRIBUTE_DIRECTORY 16
#define FILE_ATTRIBUTE_NORMAL 128
#define FILE_FLAG_RANDOM_ACCESS 0x10000000
#define INVALID_FILE_ATTRIBUTES 0xffffffffu
#define INVALID_SET_FILE_POINTER 0xffffffffu
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define FILE_BEGIN SEEK_SET
#define FILE_CURRENT SEEK_CUR
#define FILE_END SEEK_END
#define MB_OK 0
#define MB_ICONERROR 16
#define wsprintfA sprintf
#define stricmp strcasecmp
#define strnicmp strncasecmp
#define _stricmp strcasecmp
#define _strnicmp strncasecmp

inline char *strupr(char *s) {
    for (char *p = s; *p; ++p) *p = std::toupper((unsigned char)*p);
    return s;
}
inline char *strlwr(char *s) {
    for (char *p = s; *p; ++p) *p = std::tolower((unsigned char)*p);
    return s;
}

inline void InitializeCriticalSection(CRITICAL_SECTION *cs) {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(cs, &attr);
    pthread_mutexattr_destroy(&attr);
}
inline void DeleteCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_destroy(cs); }
inline void EnterCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_lock(cs); }
inline void LeaveCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_unlock(cs); }

HANDLE CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
BOOL CloseHandle(HANDLE);
BOOL ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
DWORD SetFilePointer(HANDLE, LONG, LONG *, DWORD);
DWORD GetLastError();
BOOL GetFileTime(HANDLE, FILETIME *, FILETIME *, FILETIME *);
DWORD GetFileAttributesA(const char *);
BOOL SetFileAttributesA(const char *, DWORD);
BOOL DeleteFileA(const char *);
BOOL CopyFileA(const char *, const char *, BOOL);
BOOL MoveFileA(const char *, const char *);
BOOL CreateDirectory(const char *, void *);
int MessageBoxA(HWND, const char *, const char *, UINT);
#define MessageBox MessageBoxA
#define CreateFile CreateFileA
#define GetFileAttributes GetFileAttributesA
#define DeleteFile DeleteFileA

using FLOAT = float;
using INT = int;
using HRESULT = LONG;
using WCHAR = char16_t;
using HMENU = void *;
using HMODULE = void *;
using LPVOID = void *;
using LPSTR = char *;
using LPCSTR = const char *;
using ULONG = uint32_t;
using LPARAM = intptr_t;
using WPARAM = uintptr_t;
using LRESULT = intptr_t;
struct GUID { DWORD Data1; WORD Data2, Data3; BYTE Data4[8]; };
struct RECT { LONG left, top, right, bottom; };
struct POINT { LONG x, y; };
union LARGE_INTEGER { struct { DWORD LowPart; LONG HighPart; }; int64_t QuadPart; };
#define S_OK 0
#define FAILED(hr) ((HRESULT)(hr) < 0)
#define SUCCEEDED(hr) ((HRESULT)(hr) >= 0)
inline BOOL SetRect(RECT *r, int l, int t, int right, int b) { *r = {l,t,right,b}; return TRUE; }
#define _vsnprintf vsnprintf
#define _snprintf snprintf

#include <algorithm>
using std::min;
using std::max;
#define lstrcpy strcpy
#define strcmpi strcasecmp
#define _strcmpi strcasecmp
#define _strupr strupr
#define _strlwr strlwr
#define _getcwd getcwd
#define CP_ACP 0
#define MB_OKCANCEL 1
#define MB_YESNOCANCEL 3
#define MB_YESNO 4
#define MB_RETRYCANCEL 5
#define IDOK 1
#define IDCANCEL 2
#define IDRETRY 4
#define IDYES 6
#define IDNO 7
#define DEFINE_GUID(name, a,b,c, ...) inline constexpr GUID name = {a,b,c,{__VA_ARGS__}}
inline BOOL CopyRect(RECT *to, const RECT *from) { *to = *from; return true; }
struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };
void GetLocalTime(SYSTEMTIME *);
DWORD GetTickCount();
BOOL QueryPerformanceFrequency(LARGE_INTEGER *);
BOOL QueryPerformanceCounter(LARGE_INTEGER *);
BOOL MessageBeep(UINT);
int WideCharToMultiByte(UINT, DWORD, const wchar_t *, int, char *, int, const char *, BOOL *);
#define MB_SYSTEMMODAL 0x1000
#define MB_ICONSTOP MB_ICONERROR
#define HRESULT_CODE(x) ((x) & 0xffff)
#define MAKELONG(low, high) ((LONG)(WORD(low) | (DWORD(WORD(high)) << 16)))
struct SIZE { LONG cx, cy; };
inline BOOL EqualRect(const RECT *a, const RECT *b) { return !memcmp(a,b,sizeof(RECT)); }
inline LONG CompareFileTime(const FILETIME *a, const FILETIME *b) {
    auto x = (uint64_t(a->dwHighDateTime) << 32) | a->dwLowDateTime;
    auto y = (uint64_t(b->dwHighDateTime) << 32) | b->dwLowDateTime;
    return (x > y) - (x < y);
}
inline void *_aligned_malloc(size_t size, size_t align) {
    void *ptr = nullptr;
    return posix_memalign(&ptr, align, size) ? nullptr : ptr;
}
#define _aligned_free free
int ShowCursor(BOOL);
#pragma pack(push,2)
struct BITMAPFILEHEADER {
    WORD bfType;
    DWORD bfSize;
    WORD bfReserved1, bfReserved2;
    DWORD bfOffBits;
};
#pragma pack(pop)
struct BITMAPINFOHEADER {
    DWORD biSize;
    LONG biWidth, biHeight;
    WORD biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
};
struct RGBQUAD { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; };
#define BI_RGB 0
inline BOOL IntersectRect(RECT *out, const RECT *a, const RECT *b) {
    *out = {max(a->left,b->left), max(a->top,b->top), min(a->right,b->right), min(a->bottom,b->bottom)};
    if (out->left < out->right && out->top < out->bottom) return true;
    *out = {};
    return false;
}
void Sleep(DWORD);
char *itoa(int, char *, int);
struct WIN32_FIND_DATA { DWORD dwFileAttributes; char cFileName[MAX_PATH]; };
HANDLE FindFirstFile(const char *, WIN32_FIND_DATA *);
BOOL FindNextFile(HANDLE, WIN32_FIND_DATA *);
void FindClose(HANDLE);
void _strdate(char *);
void _strtime(char *);
