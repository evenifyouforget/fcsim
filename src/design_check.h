#ifndef DESIGN_CHECK_H
#define DESIGN_CHECK_H

extern "C" {
#include "graph.h"
}

// Called for each difference diff_designs finds. `block` is the block's index
// in its list, or -1 if the difference isn't in a block. When has_values is
// set, a and b are the two values that differ.
struct diff_log {
  void (*note)(void *ctx, const char *what, int block, bool has_values,
               double a, double b);
  void *ctx;
};

// Structural comparison of two designs, down to the bit patterns of every
// number. Returns the number of differences.
int diff_designs(struct design *a, struct design *b, const diff_log *log);

// Does saving the design (with exact numbers), the server's translation and
// loading it back (with exact numbers) give the same design? False for the
// designs the online file format can't express (#230). Doesn't change the
// design.
int design_round_trips(struct design *source);

// what export.cpp provides
extern "C" char *export_design(struct design *design, char *user, char *name,
                               char *desc);

#endif
