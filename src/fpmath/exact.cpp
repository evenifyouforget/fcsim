// Exact decimal <-> double conversion for exact save/load mode (#59).
//
// fp_strtod emulates Flash's number parser, which is not correctly rounded, so
// a double written as decimal text does not always read back as itself. In
// exact mode the numbers go through David Gay's dtoa.c (gay_dtoa.c), which
// parses correctly rounded (half to even) and writes the shortest decimal
// that reads back as the same double, as Python's repr does.

#include <fpmath/fpmath.h>
#include <stdint.h>
#include <string.h>

extern "C" {
int fp_exact_load = 0;
int fp_exact_save = 0;

// gay_dtoa.c
double gay_strtod(const char *s, char **end);
char *gay_dtoa(double d, int mode, int ndigits, int *decpt, int *sign,
               char **rve);
void gay_freedtoa(char *s);
}

namespace {

// formats digits c (p digits, value 0.c * 10^x) as text
int format_digits(char *buf, const char *c, int p, int x) {
  while (p > 1 && c[p - 1] == '0')
    p--;
  char *o = buf;
  if (x > 0 && x <= 21) {
    for (int i = 0; i < x; i++)
      *o++ = i < p ? c[i] : '0';
    if (p > x) {
      *o++ = '.';
      for (int i = x; i < p; i++)
        *o++ = c[i];
    }
  } else if (x <= 0 && x > -7) {
    *o++ = '0';
    *o++ = '.';
    for (int i = 0; i < -x; i++)
      *o++ = '0';
    for (int i = 0; i < p; i++)
      *o++ = c[i];
  } else {
    *o++ = c[0];
    if (p > 1) {
      *o++ = '.';
      for (int i = 1; i < p; i++)
        *o++ = c[i];
    }
    *o++ = 'e';
    int ex = x - 1;
    if (ex < 0) {
      *o++ = '-';
      ex = -ex;
    }
    char tmp[8];
    int t = 0;
    do {
      tmp[t++] = (char)('0' + ex % 10);
      ex /= 10;
    } while (ex);
    while (t)
      *o++ = tmp[--t];
  }
  *o = 0;
  return (int)(o - buf);
}

} // namespace

// See fpmath.h for what the arguments and the return value mean.
extern "C" int fp_strtod_exact(const char *str, int len, double *res) {
  // gay_strtod wants a NUL-terminated string, and ours is a piece of a larger
  // buffer, so it is copied. Real numbers in designs are far shorter than
  // this; anything longer is left to the caller (-1).
  char text[512];
  if (len <= 0 || len >= (int)sizeof text)
    return -1;
  memcpy(text, str, (size_t)len);
  text[len] = 0;
  char *end;
  double value = gay_strtod(text, &end);
  // gay_strtod reads as much of the text as is a number and says where it
  // stopped. If that is not the end, there was something else in the text.
  if (end != text + len) // not a plain number: leave it to the caller
    return -1;
  *res = value;
  return 0;
}

// See fpmath.h for what the arguments and the return value mean.
extern "C" int fp_dtostr_exact(char *buf, double v) {
  uint64_t bits;
  memcpy(&bits, &v, sizeof bits);
  char *o = buf;
  if (bits >> 63)
    *o++ = '-';
  if (v == 0 || v - v != 0) { // zero, or not a finite number: nothing to write
    *o++ = '0';
    *o = 0;
    return (int)(o - buf);
  }
  // gay_dtoa mode 0 returns the shortest digit string that reads back as the
  // same double, with no sign, point or exponent, in memory it allocates
  // (released with gay_freedtoa). `decpt` is where the decimal point goes:
  // the value is 0.DIGITS * 10^decpt. `end` points past the last digit.
  int decpt, sign;
  char *end;
  char *digits = gay_dtoa(v < 0 ? -v : v, 0, 0, &decpt, &sign, &end);
  o += format_digits(o, digits, (int)(end - digits), decpt);
  gay_freedtoa(digits);
  return (int)(o - buf);
}
