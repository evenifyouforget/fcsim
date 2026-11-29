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
