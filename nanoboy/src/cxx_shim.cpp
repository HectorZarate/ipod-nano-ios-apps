/*
 * cxx_shim.cpp -- the few C++ runtime pieces the cores need. iPhone OS 3 has
 * GNU libstdc++, while the SDK's headers are libc++, so the cores are built
 * without exceptions or RTTI and with libc++'s templates instantiated locally
 * (_LIBCPP_DISABLE_EXTERN_TEMPLATE); what is left is provided here. GPL-2.0.
 */
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>

void *operator new(std::size_t n) { void *p = std::malloc(n ? n : 1); if (!p) std::abort(); return p; }
void *operator new[](std::size_t n) { return operator new(n); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }

/* Function-local statics. NanoBoy runs the cores on the main thread only. */
extern "C" int __cxa_guard_acquire(long long *g) { return !*(char *)g; }
extern "C" void __cxa_guard_release(long long *g) { *(char *)g = 1; }
extern "C" void __cxa_guard_abort(long long *) { }
extern "C" void __cxa_pure_virtual(void) { std::abort(); }

namespace std { inline namespace __1 {
/* What libc++ calls when a container would overflow (exceptions are off). */
[[noreturn]] void __libcpp_verbose_abort(const char *fmt, ...) noexcept { std::fputs(fmt, stderr); std::abort(); }
} }

/* libc++ keeps a few std::string members in its dylib even with the extern
 * templates disabled; instantiating the class here gives the cores their own. */
#include <string>
template class std::basic_string<char>;
