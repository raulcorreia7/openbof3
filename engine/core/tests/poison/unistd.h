// libstdc++ 14 includes unistd.h while defining its futex-backed atomic wait
// in <memory>. Direct includes both before and after that definition still fail.
#if defined(_GLIBCXX_ATOMIC_WAIT_H) && defined(_GLIBCXX_HAVE_LINUX_FUTEX) && !defined(_GLIBCXX_HAVE_PLATFORM_WAIT)
  #include_next <unistd.h>
#else
  #error "engine base primitives and io must not include host header <unistd.h>"
#endif
