/* The binary design file format (#179). See docs/design-file-format.md, which
 * is the specification. This file follows it section by section. */

#include "design_file.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* The wasm build has no stdio and no realloc, so this file uses neither. */

#define FCD_MAGIC "FCDS"
#define FCD_VERSION 1

static void set_err(char err[FCD_ERR_MAX], const char *msg) {
  size_t n = strlen(msg);
  if (n > FCD_ERR_MAX - 1)
    n = FCD_ERR_MAX - 1;
  memcpy(err, msg, n);
  err[n] = '\0';
}

/* ---- CRC-32 (the zlib one) ---- */

static uint32_t crc32_zlib(const uint8_t *data, size_t len) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int k = 0; k < 8; k++)
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

/* ---- writing ---- */

struct writer {
  uint8_t *mem;
  size_t len;
  size_t cap;
  bool failed;
};

static void put_bytes(struct writer *w, const uint8_t *p, size_t n) {
  if (w->failed)
    return;
  if (w->len + n > w->cap) {
    size_t cap = w->cap ? w->cap * 2 : 256;
    while (cap < w->len + n)
      cap *= 2;
    uint8_t *mem = malloc(cap);
    if (!mem) {
      w->failed = true;
      return;
    }
    if (w->mem)
      memcpy(mem, w->mem, w->len);
    free(w->mem);
    w->mem = mem;
    w->cap = cap;
  }
  memcpy(w->mem + w->len, p, n);
  w->len += n;
}

static void put_u8(struct writer *w, unsigned v) {
  uint8_t b = (uint8_t)v;
  put_bytes(w, &b, 1);
}

static void put_u32(struct writer *w, uint32_t v) {
  uint8_t b[4];
  for (int i = 0; i < 4; i++)
    b[i] = (uint8_t)(v >> (8 * i));
  put_bytes(w, b, 4);
}

static void put_u16(struct writer *w, unsigned v) {
  uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)};
  put_bytes(w, b, 2);
}

static void put_f64(struct writer *w, double v) {
  uint64_t bits;
  uint8_t b[8];
  memcpy(&bits, &v, sizeof bits);
  for (int i = 0; i < 8; i++)
    b[i] = (uint8_t)(bits >> (8 * i));
  put_bytes(w, b, 8);
}

static void put_area(struct writer *w, const struct area *a) {
  put_f64(w, a->x);
  put_f64(w, a->y);
  put_f64(w, a->w);
  put_f64(w, a->h);
}

static size_t list_count(struct block_list *list) {
  size_t n = 0;
  for (struct block *b = list->head; b; b = b->next)
    n++;
  return n;
}

struct joint_index {
  struct joint **joints;
  size_t count;
};

/* position of a joint in the design's joint list, or -1 */
static int64_t joint_pos(const struct joint_index *ji, const struct joint *j) {
  for (size_t i = 0; i < ji->count; i++)
    if (ji->joints[i] == j)
      return (int64_t)i;
  return -1;
}

static bool put_ref(struct writer *w, const struct joint_index *ji,
                    const struct joint *j, char err[FCD_ERR_MAX]) {
  int64_t pos = joint_pos(ji, j);
  if (pos < 0) {
    set_err(err, "a block refers to a joint not in the design");
    return false;
  }
  put_u32(w, (uint32_t)pos);
  return true;
}

uint8_t *design_to_fcd(struct design *design, size_t *len,
                       char err[FCD_ERR_MAX]) {
  struct writer w = {NULL, 0, 0, false};
  struct joint_index ji = {NULL, 0};
  uint8_t *result = NULL;

  for (struct joint *j = design->joints.head; j; j = j->next)
    ji.count++;
  ji.joints = malloc((ji.count + 1) * sizeof *ji.joints);
  if (!ji.joints) {
    set_err(err, "out of memory");
    return NULL;
  }
  size_t n = 0;
  for (struct joint *j = design->joints.head; j; j = j->next)
    ji.joints[n++] = j;

  put_bytes(&w, (const uint8_t *)FCD_MAGIC, 4);
  put_u16(&w, FCD_VERSION);
  put_u32(&w, (uint32_t)(int32_t)design->level_id);
  put_area(&w, &design->build_area);
  put_area(&w, &design->goal_area);

  put_u32(&w, (uint32_t)ji.count);
  for (size_t i = 0; i < ji.count; i++) {
    put_f64(&w, ji.joints[i]->x);
    put_f64(&w, ji.joints[i]->y);
  }

  put_u32(&w, (uint32_t)list_count(&design->level_blocks));
  for (struct block *b = design->level_blocks.head; b; b = b->next) {
    if (b->material != &static_env_material &&
        b->material != &dynamic_env_material) {
      set_err(err, "a level block has an unknown material");
      goto fail;
    }
    bool is_static = b->material == &static_env_material;
    switch (b->shape.type) {
    case SHAPE_RECT:
      put_u8(&w, is_static ? 0 : 1);
      put_f64(&w, b->shape.rect.x);
      put_f64(&w, b->shape.rect.y);
      put_f64(&w, b->shape.rect.w);
      put_f64(&w, b->shape.rect.h);
      put_f64(&w, b->shape.rect.angle);
      break;
    case SHAPE_CIRC:
      put_u8(&w, is_static ? 2 : 3);
      put_f64(&w, b->shape.circ.x);
      put_f64(&w, b->shape.circ.y);
      put_f64(&w, b->shape.circ.radius);
      break;
    default:
      set_err(err, "a level block has an unknown shape");
      goto fail;
    }
  }

  put_u32(&w, (uint32_t)list_count(&design->design_blocks));
  for (struct block *b = design->design_blocks.head; b; b = b->next) {
    struct shape *s = &b->shape;
    switch (s->type) {
    case SHAPE_BOX:
      put_u8(&w, 0);
      put_f64(&w, s->box.x);
      put_f64(&w, s->box.y);
      put_f64(&w, s->box.w);
      put_f64(&w, s->box.h);
      put_f64(&w, s->box.angle);
      if (!put_ref(&w, &ji, s->box.center, err))
        goto fail;
      for (int k = 0; k < 4; k++)
        if (!put_ref(&w, &ji, s->box.corners[k], err))
          goto fail;
      break;
    case SHAPE_ROD:
      if (s->rod.width == 8.0)
        put_u8(&w, 1);
      else if (s->rod.width == 4.0)
        put_u8(&w, 2);
      else {
        set_err(err, "a rod is neither solid nor water");
        goto fail;
      }
      put_f64(&w, s->rod.x);
      put_f64(&w, s->rod.y);
      put_f64(&w, s->rod.length);
      put_f64(&w, s->rod.angle);
      for (int k = 0; k < 4; k++)
        put_f64(&w, s->rod.ends[k]);
      if (!put_ref(&w, &ji, s->rod.from, err) ||
          !put_ref(&w, &ji, s->rod.to, err))
        goto fail;
      break;
    case SHAPE_WHEEL: {
      unsigned spin;
      if (s->wheel.spin == 0)
        spin = 0;
      else if (s->wheel.spin == 5)
        spin = 1;
      else if (s->wheel.spin == -5)
        spin = 2;
      else {
        set_err(err, "a wheel has an unknown spin");
        goto fail;
      }
      put_u8(&w, 3);
      put_f64(&w, s->wheel.radius);
      put_f64(&w, s->wheel.angle);
      put_u8(&w, spin);
      put_u8(&w, b->goal ? 1 : 0);
      if (!put_ref(&w, &ji, s->wheel.center, err))
        goto fail;
      for (int k = 0; k < 4; k++)
        if (!put_ref(&w, &ji, s->wheel.spokes[k], err))
          goto fail;
      bool has_inner = s->wheel.inner[0] != NULL;
      for (int k = 1; k < 4; k++) {
        if ((s->wheel.inner[k] != NULL) != has_inner) {
          set_err(err, "a wheel has partially missing inner joints");
          goto fail;
        }
      }
      if (has_inner) {
        put_u8(&w, 1);
        for (int k = 0; k < 4; k++)
          if (!put_ref(&w, &ji, s->wheel.inner[k], err))
            goto fail;
      } else {
        put_u8(&w, 0);
      }
      break;
    }
    default:
      set_err(err, "a player block has an unknown shape");
      goto fail;
    }
  }

  if (!w.failed)
    put_u32(&w, crc32_zlib(w.mem, w.len));
  if (w.failed) {
    set_err(err, "out of memory");
    goto fail;
  }
  /* Never hand out a file the reader would reject (a non-finite number, a
   * wheel whose inner joints do not match its radius, ...). */
  struct design *back = design_from_fcd(w.mem, w.len, err);
  if (!back)
    goto fail;
  free_design(back);
  *len = w.len;
  result = w.mem;
  w.mem = NULL;
fail:
  free(w.mem);
  free(ji.joints);
  return result;
}

/* ---- reading ---- */

struct reader {
  const uint8_t *data;
  size_t len;
  size_t pos;
  const char *error;
};

static bool fail_read(struct reader *r, const char *why) {
  if (!r->error)
    r->error = why;
  return false;
}

static bool get_bytes(struct reader *r, size_t n, const uint8_t **out) {
  if (r->error)
    return false;
  if (n > r->len - r->pos)
    return fail_read(r, "the file ends too early");
  *out = r->data + r->pos;
  r->pos += n;
  return true;
}

static uint8_t get_u8(struct reader *r) {
  const uint8_t *p;
  return get_bytes(r, 1, &p) ? p[0] : 0;
}

static uint32_t get_u32(struct reader *r) {
  const uint8_t *p;
  if (!get_bytes(r, 4, &p))
    return 0;
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

static double get_f64(struct reader *r) {
  const uint8_t *p;
  uint64_t bits = 0;
  double v;
  if (!get_bytes(r, 8, &p))
    return 0;
  for (int i = 0; i < 8; i++)
    bits |= (uint64_t)p[i] << (8 * i);
  /* finite: the exponent bits must not be all ones */
  if (((bits >> 52) & 0x7FF) == 0x7FF) {
    fail_read(r, "a number is not finite");
    return 0;
  }
  memcpy(&v, &bits, sizeof v);
  return v;
}

/* a count of items that each take at least `min_size` bytes must fit */
static uint32_t get_count(struct reader *r, size_t min_size) {
  uint32_t n = get_u32(r);
  if (!r->error && (size_t)n > (r->len - r->pos) / min_size)
    fail_read(r, "a count does not fit in the file");
  return r->error ? 0 : n;
}

static uint32_t get_ref(struct reader *r, uint32_t table_len) {
  uint32_t v = get_u32(r);
  if (!r->error && v >= table_len)
    fail_read(r, "a joint reference is past the end of the table");
  return r->error ? 0 : v;
}

static struct area get_area(struct reader *r) {
  struct area a;
  a.x = get_f64(r);
  a.y = get_f64(r);
  a.w = get_f64(r);
  a.h = get_f64(r);
  a.expand = 0;
  return a;
}

/* one design block as it is in the file */
struct file_block {
  uint8_t kind;
  double x, y, w, h, angle;
  double length;
  double ends[4];
  double radius;
  uint8_t spin, is_goal;
  uint32_t center;
  uint32_t corners[4]; /* box corners, or wheel spokes */
  uint32_t from, to;
  bool has_inner;
  uint32_t inner[4];
};

struct file_level {
  uint8_t kind;
  double x, y, w, h, angle; /* w is the radius for circles */
};

static struct material *level_material(unsigned kind) {
  return (kind == 0 || kind == 2) ? &static_env_material
                                  : &dynamic_env_material;
}

static const uint8_t level_type_ids[4] = {FCSIM_STAT_RECT, FCSIM_DYN_RECT,
                                          FCSIM_STAT_CIRCLE, FCSIM_DYN_CIRCLE};

struct design *design_from_fcd(const uint8_t *data, size_t len,
                               char err[FCD_ERR_MAX]) {
  struct reader r = {data, len, 0, NULL};
  struct design *design = NULL;
  struct file_level *levels = NULL;
  struct file_block *blocks = NULL;
  double(*jpos)[2] = NULL;
  int *owner = NULL;    /* joint -> index of the block that owns it, or -1 */
  uint8_t *used = NULL; /* joint is owned or attached to */
  struct block **made = NULL;
  struct joint **joints = NULL;
  struct area build, goal;
  int32_t level_id = 0;
  uint32_t njoints = 0, nlevel = 0, nblocks = 0;

  const uint8_t *magic;
  if (get_bytes(&r, 4, &magic) && memcmp(magic, FCD_MAGIC, 4) != 0)
    fail_read(&r, "wrong magic");
  const uint8_t *vp;
  if (get_bytes(&r, 2, &vp) && (vp[0] != FCD_VERSION || vp[1] != 0))
    fail_read(&r, "unsupported version");
  level_id = (int32_t)get_u32(&r);
  build = get_area(&r);
  goal = get_area(&r);

  njoints = get_count(&r, 16);
  jpos = calloc((size_t)njoints + 1, sizeof *jpos);
  owner = malloc(((size_t)njoints + 1) * sizeof *owner);
  used = calloc((size_t)njoints + 1, 1);
  if (!jpos || !owner || !used)
    fail_read(&r, "out of memory");
  for (uint32_t i = 0; i < njoints && !r.error; i++) {
    jpos[i][0] = get_f64(&r);
    jpos[i][1] = get_f64(&r);
    owner[i] = -1;
  }

  nlevel = get_count(&r, 25);
  levels = calloc((size_t)nlevel + 1, sizeof *levels);
  if (!levels)
    fail_read(&r, "out of memory");
  for (uint32_t i = 0; i < nlevel && !r.error; i++) {
    struct file_level *l = &levels[i];
    l->kind = get_u8(&r);
    if (l->kind > 3) {
      fail_read(&r, "unknown level block kind");
      break;
    }
    l->x = get_f64(&r);
    l->y = get_f64(&r);
    l->w = get_f64(&r);
    if (l->kind <= 1) {
      l->h = get_f64(&r);
      l->angle = get_f64(&r);
    }
  }

  nblocks = get_count(&r, 40);
  blocks = calloc((size_t)nblocks + 1, sizeof *blocks);
  if (!blocks)
    fail_read(&r, "out of memory");
  for (uint32_t i = 0; i < nblocks && !r.error; i++) {
    struct file_block *b = &blocks[i];
    b->kind = get_u8(&r);
    switch (b->kind) {
    case 0:
      b->x = get_f64(&r);
      b->y = get_f64(&r);
      b->w = get_f64(&r);
      b->h = get_f64(&r);
      b->angle = get_f64(&r);
      b->center = get_ref(&r, njoints);
      for (int k = 0; k < 4; k++)
        b->corners[k] = get_ref(&r, njoints);
      break;
    case 1:
    case 2:
      b->x = get_f64(&r);
      b->y = get_f64(&r);
      b->length = get_f64(&r);
      b->angle = get_f64(&r);
      for (int k = 0; k < 4; k++)
        b->ends[k] = get_f64(&r);
      b->from = get_ref(&r, njoints);
      b->to = get_ref(&r, njoints);
      break;
    case 3: {
      b->radius = get_f64(&r);
      b->angle = get_f64(&r);
      b->spin = get_u8(&r);
      b->is_goal = get_u8(&r);
      if (!r.error && (b->spin > 2 || b->is_goal > 1))
        fail_read(&r, "a wheel has an unknown spin or goal flag");
      b->center = get_ref(&r, njoints);
      for (int k = 0; k < 4; k++)
        b->corners[k] = get_ref(&r, njoints);
      uint8_t present = get_u8(&r);
      if (!r.error && present > 1)
        fail_read(&r, "a wheel's inner joint flag is not 0 or 1");
      b->has_inner = present == 1;
      if (b->has_inner)
        for (int k = 0; k < 4; k++)
          b->inner[k] = get_ref(&r, njoints);
      if (!r.error && b->has_inner != (b->radius > 20))
        fail_read(&r, "a wheel's inner joints do not match its radius");
      break;
    }
    default:
      fail_read(&r, "unknown design block kind");
    }
  }

  /* the checksum is the last four bytes; nothing may follow it */
  uint32_t stored = get_u32(&r);
  if (!r.error && r.pos != r.len)
    fail_read(&r, "extra bytes after the checksum");
  if (!r.error && crc32_zlib(data, len - 4) != stored)
    fail_read(&r, "the checksum does not match");

  /* which blocks own and use which joints */
  for (uint32_t i = 0; i < nblocks && !r.error; i++) {
    struct file_block *b = &blocks[i];
    uint32_t owns[9];
    int nowns = 0;
    if (b->kind == 0) {
      owns[nowns++] = b->center;
      for (int k = 0; k < 4; k++)
        owns[nowns++] = b->corners[k];
    } else if (b->kind == 3) {
      for (int k = 0; k < 4; k++)
        owns[nowns++] = b->corners[k];
      if (b->has_inner)
        for (int k = 0; k < 4; k++)
          owns[nowns++] = b->inner[k];
      used[b->center] = 1;
    } else {
      used[b->from] = 1;
      used[b->to] = 1;
    }
    for (int k = 0; k < nowns; k++) {
      if (owner[owns[k]] != -1) {
        fail_read(&r, "a joint is owned twice");
        break;
      }
      owner[owns[k]] = (int)i;
      used[owns[k]] = 1;
    }
  }
  for (uint32_t i = 0; i < njoints && !r.error; i++)
    if (!used[i])
      fail_read(&r, "a joint is used by nothing");

  if (r.error) {
    set_err(err, r.error);
    goto done;
  }

  /* build the design */
  design = calloc(1, sizeof *design);
  made = calloc((size_t)nblocks + 1, sizeof *made);
  joints = calloc((size_t)njoints + 1, sizeof *joints);
  if (!design || !made || !joints) {
    set_err(err, "out of memory");
    free(design);
    design = NULL;
    goto done;
  }
  design->build_area = build;
  design->build_area.expand = 4.0;
  design->goal_area = goal;
  design->goal_area.expand = 0.0;
  design->level_id = level_id;

  for (uint32_t i = 0; i < nlevel; i++) {
    struct file_level *l = &levels[i];
    struct block *b = calloc(1, sizeof *b);
    if (l->kind <= 1) {
      b->shape.type = SHAPE_RECT;
      b->shape.rect.x = l->x;
      b->shape.rect.y = l->y;
      b->shape.rect.w = l->w;
      b->shape.rect.h = l->h;
      b->shape.rect.angle = l->angle;
    } else {
      b->shape.type = SHAPE_CIRC;
      b->shape.circ.x = l->x;
      b->shape.circ.y = l->y;
      b->shape.circ.radius = l->w;
    }
    b->material = level_material(l->kind);
    b->type_id = level_type_ids[l->kind];
    b->goal = false;
    b->uid = -1;
    append_block(&design->level_blocks, b);
  }
  set_leap_attributes(design);

  for (uint32_t i = 0; i < nblocks; i++)
    made[i] = calloc(1, sizeof **made);

  for (uint32_t i = 0; i < njoints; i++) {
    struct block *gen = owner[i] >= 0 ? made[owner[i]] : NULL;
    joints[i] = new_joint(gen, jpos[i][0], jpos[i][1]);
    append_joint(&design->joints, joints[i]);
  }

  for (uint32_t i = 0; i < nblocks; i++) {
    struct file_block *f = &blocks[i];
    struct block *b = made[i];
    struct shape *s = &b->shape;
    switch (f->kind) {
    case 0:
      s->type = SHAPE_BOX;
      s->box.x = f->x;
      s->box.y = f->y;
      s->box.w = f->w;
      s->box.h = f->h;
      s->box.angle = f->angle;
      s->box.center = joints[f->center];
      for (int k = 0; k < 4; k++)
        s->box.corners[k] = joints[f->corners[k]];
      b->material = &solid_material;
      b->goal = true;
      b->type_id = FCSIM_GOAL_RECT;
      break;
    case 1:
    case 2:
      s->type = SHAPE_ROD;
      s->rod.from = joints[f->from];
      s->rod.to = joints[f->to];
      s->rod.from_att = new_attach_node(b);
      append_attach_node(&s->rod.from->att, s->rod.from_att);
      s->rod.to_att = new_attach_node(b);
      append_attach_node(&s->rod.to->att, s->rod.to_att);
      s->rod.width = f->kind == 1 ? 8.0 : 4.0;
      s->rod.x = f->x;
      s->rod.y = f->y;
      s->rod.length = f->length;
      s->rod.angle = f->angle;
      for (int k = 0; k < 4; k++)
        s->rod.ends[k] = f->ends[k];
      b->material = f->kind == 1 ? &solid_rod_material : &water_rod_material;
      b->goal = false;
      b->type_id = f->kind == 1 ? FCSIM_SOLID_ROD : FCSIM_ROD;
      break;
    default:
      s->type = SHAPE_WHEEL;
      s->wheel.center = joints[f->center];
      s->wheel.center_att = new_attach_node(b);
      append_attach_node(&s->wheel.center->att, s->wheel.center_att);
      s->wheel.radius = f->radius;
      s->wheel.angle = f->angle;
      s->wheel.spin = f->spin == 0 ? 0 : (f->spin == 1 ? 5 : -5);
      for (int k = 0; k < 4; k++) {
        s->wheel.spokes[k] = joints[f->corners[k]];
        s->wheel.inner[k] = f->has_inner ? joints[f->inner[k]] : NULL;
      }
      b->material = &solid_material;
      b->goal = f->is_goal != 0;
      b->type_id = (uint8_t)(FCSIM_WHEEL - 3 * (b->goal ? 1 : 0) +
                             (f->spin == 1) + 2 * (f->spin == 2));
      break;
    }
    b->uid = (int)i + 1;
    append_block(&design->design_blocks, b);
  }

done:
  free(levels);
  free(blocks);
  free(jpos);
  free(owner);
  free(used);
  free(made);
  free(joints);
  return design;
}
