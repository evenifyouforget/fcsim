#include "test_framework.h"

// The wasm build's string functions (src/arch/wasm/string.cpp), compiled
// natively under fcsim_ names so they don't replace the host libc that the
// sanitizer runtimes use.
#define strlen fcsim_strlen
#define strcmp fcsim_strcmp
#define memset fcsim_memset
#define memcpy fcsim_memcpy
#define memmove fcsim_memmove
#define memcmp fcsim_memcmp
#include "../src/arch/wasm/string.cpp"
#undef strlen
#undef strcmp
#undef memset
#undef memcpy
#undef memmove
#undef memcmp

static int sign(int x) { return (x > 0) - (x < 0); }

TEST_GROUP(WasmStringTests){};

// strcmp/memcmp compare bytes as unsigned char, as the C standard requires
// (#156). Bytes >= 0x80 catch a signed comparison where char is signed, as
// on wasm32 and the x86 CI.
TEST(WasmStringTests, MemcmpUnsigned) {
  CHECK_EQUAL(1, sign(fcsim_memcmp("\x80", "\x01", 1)));
  CHECK_EQUAL(-1, sign(fcsim_memcmp("\x01", "\x80", 1)));
  CHECK_EQUAL(1, sign(fcsim_memcmp("a\xff", "a\x7f", 2)));
  CHECK_EQUAL(0, sign(fcsim_memcmp("abc", "abc", 3)));
}

TEST(WasmStringTests, StrcmpUnsigned) {
  CHECK_EQUAL(1, sign(fcsim_strcmp("\x80", "\x01")));
  CHECK_EQUAL(1, sign(fcsim_strcmp("\xc3\xa9", "z")));
  CHECK_EQUAL(-1, sign(fcsim_strcmp("abc", "abd")));
  CHECK_EQUAL(-1, sign(fcsim_strcmp("ab", "abc")));
  CHECK_EQUAL(0, sign(fcsim_strcmp("abc", "abc")));
}

// A 0 byte is data to memcmp and the end of the string to strcmp (#194). A
// memcmp that stops at the first 0 byte, like a strcmp, would pass every test
// above, since none of their data has bytes after a 0.
TEST(WasmStringTests, MemcmpPastZeroByte) {
  CHECK_EQUAL(-1, sign(fcsim_memcmp("a\0b", "a\0c", 3)));
  CHECK_EQUAL(1, sign(fcsim_memcmp("a\0c", "a\0b", 3)));
  CHECK_EQUAL(0, sign(fcsim_memcmp("a\0b", "a\0b", 3)));
  // a 0 byte on one side only
  CHECK_EQUAL(-1, sign(fcsim_memcmp("\0", "\x01", 1)));
  CHECK_EQUAL(1, sign(fcsim_memcmp("\x01", "\0", 1)));
  CHECK_EQUAL(0, sign(fcsim_memcmp("\0", "\0", 1)));
  // the length limits the comparison, not the 0 byte
  CHECK_EQUAL(0, sign(fcsim_memcmp("a\0b", "a\0c", 2)));
}

TEST(WasmStringTests, StrcmpStopsAtZeroByte) {
  CHECK_EQUAL(0, sign(fcsim_strcmp("a\0b", "a\0c")));
  CHECK_EQUAL(-1, sign(fcsim_strcmp("", "a")));
  CHECK_EQUAL(1, sign(fcsim_strcmp("a", "")));
  CHECK_EQUAL(0, sign(fcsim_strcmp("", "")));
}
