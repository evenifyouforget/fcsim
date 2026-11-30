#ifndef __FPMATH_H__
#define __FPMATH_H__

#ifdef __cplusplus
extern "C" {
#endif

double fp_sin(double x);
double fp_cos(double x);
double fp_atan2(double y, double x);
int fp_strtod(const char *str, int len, double *res);

/* Exact number mode (#59). With fp_exact_load set, fp_strtod is correctly
 * rounded instead of emulating Flash; with fp_exact_save set, the XML export
 * writes the shortest decimal that reads back as the same double. Both off by
 * default, which matches the original game. */
extern int fp_exact_load;
extern int fp_exact_save;

/* These two are plain C functions in the style of fp_strtod, not C++ ones:
 * this header is included from C files (xml.c, graph.c), and the wasm build has
 * no C++ standard library, so there is no std::string, std::optional or tuple
 * to return. */

/* Reads the number in str[0..len) correctly rounded (round half to even), as
 * libc's strtod and Python's float() would.
 *
 * Returns 0 and stores the value in *res if the whole of str is a number.
 * Returns -1 and leaves *res alone if it is not (empty, trailing text such as
 * "1e", more than 511 characters), so that fp_strtod can fall back to its
 * Flash-style reader. The value comes back through the pointer because the
 * return value is the success flag: every double is a valid result, so there is
 * no value that could mean "failed".
 *
 * str is not NUL-terminated and len says how long it is, because the XML
 * parser hands out pieces of one big buffer (see xml.c). */
int fp_strtod_exact(const char *str, int len, double *res);

/* Writes the shortest decimal text that fp_strtod_exact reads back as exactly v
 * (the digits Python's repr gives, e.g. 0.1, not 0.10000000000000001), as a
 * NUL-terminated string into buf, and returns its length without the NUL.
 *
 * The caller provides buf so nothing is allocated (callers use a stack
 * buffer). The text is at most 26 characters, so 40 bytes is plenty. Numbers
 * from 1e-7 up to just below 1e21 are written plainly (123.5, 0.0000001),
 * others with an exponent (1e21, 1.5e-8). Zero is "0" ("-0" for negative zero);
 * infinities and NaN are not numbers a design can hold, so they are written as
 * "0". */
int fp_dtostr_exact(char *buf, double v);

#ifdef __cplusplus
}
#endif

#endif
