// Linux x86_64 compatibility shims for the SA-MP RakNet client sources.
// Force-included before every RakNet translation unit.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <alloca.h>
#include <unistd.h>
#include <strings.h>
#include <errno.h>

// The Types.h architecture list predates arm64; the target is little-endian.
#ifndef HOST_ENDIAN_IS_LITTLE
#define HOST_ENDIAN_IS_LITTLE
#endif
#ifndef LITTLE_ENDIAN
#define LITTLE_ENDIAN 1234
#endif

// MSVC extensions used by the 2007-era RakNet code.
#define __declspec(x) NET_DECLSPEC_##x
#define NET_DECLSPEC_selectany __attribute__((weak))
#define NET_DECLSPEC_dllexport
#define __forceinline inline __attribute__((always_inline))
#define __int64 long long
#define __int32 int
#define __int16 short
#define __int8 char
#define __cdecl
#define __stdcall
#define __fastcall

typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned int DWORD;
typedef int BOOL;
typedef unsigned int UINT;
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

int _stricmp(const char *a, const char *b);
int _strnicmp(const char *a, const char *b, size_t n);
#define stricmp _stricmp
#define strnicmp _strnicmp
#define _snprintf snprintf
#define _vsnprintf vsnprintf
