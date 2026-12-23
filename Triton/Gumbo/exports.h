#ifndef TRITON_GUMBO_EXPORTS_H_
#define TRITON_GUMBO_EXPORTS_H_

// Triton.def defines the exports. Windows consumers import them through Triton.lib.
#if defined(_WIN32) && !defined(TRITON_EXPORTS)
#define TRITON_GUMBO_API __declspec(dllimport)
#else
#define TRITON_GUMBO_API
#endif

#endif // TRITON_GUMBO_EXPORTS_H_
