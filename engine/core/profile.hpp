#pragma once

// ASan and TSan own the global allocation hooks, including Clang builds without GCC sanitizer macros.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
  #define ENGINE_SANITIZER_ALLOCATOR 1
#elif defined(__has_feature)
  #if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
    #define ENGINE_SANITIZER_ALLOCATOR 1
  #endif
#endif

// Optional compile-time Tracy profiler instrumentation seam.
// Zero-cost no-ops when ENGINE_ENABLE_TRACY is OFF.

#if defined(ENGINE_ENABLE_TRACY) && ENGINE_ENABLE_TRACY
  #include <tracy/Tracy.hpp>
  #define ENGINE_PROFILE_ZONE() ZoneScoped
  #define ENGINE_PROFILE_ZONE_NAMED(name) ZoneScopedN(name)
  #define ENGINE_PROFILE_FRAME_MARK() FrameMark
  #define ENGINE_PROFILE_ALLOC(ptr, size) TracyAlloc(ptr, size)
  #define ENGINE_PROFILE_FREE(ptr) TracyFree(ptr)
#else
  #define ENGINE_PROFILE_ZONE() ((void)0)
  #define ENGINE_PROFILE_ZONE_NAMED(name) ((void)(name))
  #define ENGINE_PROFILE_FRAME_MARK() ((void)0)
  #define ENGINE_PROFILE_ALLOC(ptr, size)                                                                              \
      do {                                                                                                             \
          (void)(ptr);                                                                                                 \
          (void)(size);                                                                                                \
      } while (0)
  #define ENGINE_PROFILE_FREE(ptr) ((void)(ptr))
#endif
