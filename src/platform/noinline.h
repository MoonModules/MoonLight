#pragma once

/// Keep a function out of line, so its callers share one copy rather than each inlining its own; a compiler fact, so a leaf header carries it, spelled for each compiler the tree builds with.
#if defined(_MSC_VER)
  #define MM_NOINLINE __declspec(noinline)
#else
  #define MM_NOINLINE __attribute__((noinline))
#endif

/// Put a function's body in every caller, so code that runs from internal memory (an interrupt handler through a cache-off window) keeps a shared helper there with it.
#if defined(_MSC_VER)
  #define MM_ALWAYS_INLINE __forceinline
#else
  #define MM_ALWAYS_INLINE __attribute__((always_inline)) inline
#endif
