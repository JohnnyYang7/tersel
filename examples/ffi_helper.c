/* Tersel v0.7: minimal C helper for the extern (C ABI) AOT test (examples/test_v07_ffi.ail).
 * Plain C99, no dependencies, so CI can compile it with the same g++ driver (-x c).
 * Str returns point to static storage: Tersel copies the string immediately (ail_from_cstr).
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

int64_t c_add(int64_t a, int64_t b) { return a + b; }

double c_scale(double x, double k) { return x * k; }

int32_t c_clamp_i32(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

bool c_is_even(int64_t v) { return (v % 2) == 0; }

int64_t c_strlen(const char* s) { return s ? (int64_t)strlen(s) : -1; }

const char* c_greet(const char* name) {
    static char buf[128];
    const char* prefix = "hello, ";
    size_t pl = strlen(prefix);
    size_t nl = name ? strlen(name) : 0;
    if (pl + nl >= sizeof(buf)) nl = sizeof(buf) - pl - 1;
    memcpy(buf, prefix, pl);
    if (nl) memcpy(buf + pl, name, nl);
    buf[pl + nl] = '\0';
    return buf;
}

const char* c_null_str(void) { return NULL; }

static int64_t g_counter = 0;
void c_bump(int64_t d) { g_counter += d; }
int64_t c_counter(void) { return g_counter; }
