// VS2008 compatibility for the vendored Gumbo implementation.
#ifndef TRITON_GUMBO_COMPAT_H_
#define TRITON_GUMBO_COMPAT_H_

#include <stddef.h>
#include <limits.h>
#include <string.h>

#if defined(_MSC_VER) && _MSC_VER < 1600
typedef unsigned char uint8_t;
typedef unsigned int uint32_t;
typedef unsigned __int64 uint64_t;
#else
#include <stdint.h>
#endif

#ifdef _MSC_VER
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#endif

#endif // TRITON_GUMBO_COMPAT_H_
