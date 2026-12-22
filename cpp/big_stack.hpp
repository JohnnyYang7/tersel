#pragma once
// Runs a function on a thread with a 256 MB stack (reserved, committed as used), so that the recursion
// limit is the same on every platform. AOT programs carry the same code: see CppCodegen::generate.
#define TERSEL_MAX_DEPTH 10000
#define TERSEL_BIG_STACK_SRC(...) __VA_ARGS__ namespace ailang { constexpr const char* big_stack_src = #__VA_ARGS__; }

#ifndef _WIN32
#include <pthread.h>
#endif

#ifdef _WIN32
TERSEL_BIG_STACK_SRC(
extern "C" __declspec(dllimport) void* __stdcall CreateThread(void*, size_t, unsigned long(__stdcall*)(void*), void*, unsigned long, unsigned long*);
extern "C" __declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void*, unsigned long);
struct TerselMain { int (*fn)(int, char**); int argc; char** argv; int rc; };
static unsigned long __stdcall tersel_thread(void* p) { auto* m = static_cast<TerselMain*>(p); m->rc = m->fn(m->argc, m->argv); return 0; }
static int run_on_big_stack(int (*fn)(int, char**), int argc, char** argv) {
    TerselMain m{fn, argc, argv, 0};
    void* t = CreateThread(nullptr, size_t(256) << 20, tersel_thread, &m, 0x10000, nullptr);
    if (!t) return fn(argc, argv);
    WaitForSingleObject(t, 0xFFFFFFFFul);
    return m.rc;
})
#else
TERSEL_BIG_STACK_SRC(
struct TerselMain { int (*fn)(int, char**); int argc; char** argv; int rc; };
static void* tersel_thread(void* p) { auto* m = static_cast<TerselMain*>(p); m->rc = m->fn(m->argc, m->argv); return nullptr; }
static int run_on_big_stack(int (*fn)(int, char**), int argc, char** argv) {
    TerselMain m{fn, argc, argv, 0};
    pthread_attr_t a;
    pthread_t t;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, size_t(256) << 20);
    if (pthread_create(&t, &a, tersel_thread, &m) != 0) return fn(argc, argv);
    pthread_join(t, nullptr);
    return m.rc;
})
#endif
