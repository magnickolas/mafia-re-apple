#pragma once

#ifdef __APPLE__
#define EXPORT
#define EXPORT_CDECL
#else
#define EXPORT __declspec(dllexport) __stdcall
#define EXPORT_CDECL __declspec(dllexport)
#endif

typedef unsigned char uchar;
typedef unsigned short ushort;
// unsigned int, as the PS2 build's mangled names have it (Ui; its one Ul is in a Sony library). On PC unsigned int and
// unsigned long compile the same, and no exported name has an integer parameter that would tell them apart.
typedef unsigned int uint;
// 64 bits, as long is in the PS2 build (the EE's long is 64-bit)
typedef unsigned __int64 ulong;

// VC6's vector iterators are raw pointers. The game also passes them to
// binary readers and uses them in pointer arithmetic.
#ifdef __APPLE__
#include <stdint.h>
typedef uintptr_t ptr_uint;
typedef intptr_t ptr_int;
template<class V> inline auto VectorData(V &v) { return v.data(); }
template<class V> inline auto VectorEnd(V &v) { return v.data() + v.size(); }
#else
typedef uint ptr_uint;
typedef int ptr_int;
#define VectorData(v) ((v).begin())
#define VectorEnd(v) ((v).end())
#endif
