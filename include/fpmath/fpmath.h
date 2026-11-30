#ifndef __FPMATH_H__
#define __FPMATH_H__

#ifdef __cplusplus
extern "C" {
#endif

double fp_sin(double x);
double fp_cos(double x);
double fp_atan2(double y, double x);
int fp_strtod(const char *str, int len, double *res);

/* Exact number parsing (#59), used by exact load mode. */
/* correctly rounded (round half to even); returns -1 if str is not entirely a
 * plain number, so the caller can fall back */
int fp_strtod_exact(const char *str, int len, double *res);
/* writes the shortest decimal that fp_strtod_exact reads back as v; buf needs
 * 40 bytes. Returns the length. */
int fp_dtostr_exact(char *buf, double v);

#ifdef __cplusplus
}
#endif

#endif
