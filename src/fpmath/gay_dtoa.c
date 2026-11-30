/* David M. Gay's dtoa.c, unmodified (third_party/gay_dtoa/dtoa.c), configured
 * here. It gives a correctly rounded strtod and the shortest decimal string
 * that reads back as the same double (dtoa mode 0), for the exact number mode
 * of #59 (see fp_exact_load and fp_exact_save in fpmath.h).
 *
 * The names are changed so they can't clash with libc. Parsing and saving only
 * run on the main thread, so the file's global free list needs no locking. */
#define IEEE_8087       /* little-endian IEEE doubles: x86, arm, wasm */
#define NO_ERRNO        /* we don't use ERANGE */
#define NO_INFNAN_CHECK /* nan and inf are not numbers in a design */
#define NO_HEX_FP       /* nor are hexadecimal floats */

#define strtod gay_strtod
#define dtoa gay_dtoa
#define freedtoa gay_freedtoa

/* the file compares signed and unsigned sizes in a few places; that is fine */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "dtoa.c"
#pragma GCC diagnostic pop
