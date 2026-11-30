// Exact decimal <-> double conversion for exact save/load mode (#59).
//
// fp_strtod emulates Flash's number parser, which is not correctly rounded, so
// a double written as decimal text does not always read back as itself. In
// exact mode the numbers go through David Gay's dtoa.c (gay_dtoa.c), which
// parses correctly rounded (half to even).

#include <fpmath/fpmath.h>
#include <string.h>

extern "C" {

// gay_dtoa.c
double gay_strtod(const char *s, char **end);
}

extern "C" int fp_strtod_exact(const char *str, int len, double *res) {
  char text[512]; // gay_strtod needs a terminated string
  if (len <= 0 || len >= (int)sizeof text)
    return -1;
  memcpy(text, str, (size_t)len);
  text[len] = 0;
  char *end;
  double value = gay_strtod(text, &end);
  if (end != text + len) // not a plain number: leave it to the caller
    return -1;
  *res = value;
  return 0;
}
