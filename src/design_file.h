#ifndef DESIGN_FILE_H
#define DESIGN_FILE_H

/* The binary design file format (#179). The format is specified in
 * docs/design-file-format.md; that file is the authority, not this one. */

#include "graph.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FCD_ERR_MAX 96

/* Writes the design as a .fcd file. Returns a malloc'd buffer and sets *len,
 * or returns NULL and writes a reason to `err` when the design can't be
 * represented or when the written file is rejected by design_from_fcd (e.g.
 * non-finite numbers, unused or double-owned joints, wheel inner/radius
 * mismatch). */
uint8_t *design_to_fcd(struct design *design, size_t *len,
                       char err[FCD_ERR_MAX]);

/* Reads a .fcd file. Returns a new design (free it with free_design), or NULL
 * and a reason in `err` if the file breaks any rule of the format. */
struct design *design_from_fcd(const uint8_t *data, size_t len,
                               char err[FCD_ERR_MAX]);

#ifdef __cplusplus
}
#endif

#endif
