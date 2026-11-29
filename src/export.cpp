#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <fpmath/fpmath.h>

extern "C" {
#include "graph.h"
}
#include "str.h"

void u64tostr(char *buf, uint64_t val) {
  char tmp[20];
  int l = 0;
  int i;

  do {
    tmp[l++] = '0' + (val % 10);
    val /= 10;
  } while (val > 0);

  for (i = 0; i < l; i++)
    buf[i] = tmp[l - 1 - i];

  buf[l] = 0;
}

char *dtostr_int(char *buf, double val) {
  u64tostr(buf, val); // TODO: handle big numbers

  while (*buf)
    buf++;

  return buf;
}

void dtostr_frac(char *buf, double val) {
  uint8_t tmp[18];
  uint64_t u;
  int l = 0;
  int i;

  u = val * 1e18;
  if (u == 0)
    return;

  for (i = 0; i < 18; i++) {
    tmp[i] = u % 10;
    u /= 10;
  }

  for (i = 0; i < 18;
       i++) { // compiler says remove the condition if it is always true
    if (tmp[i] != 0) {
      l = i;
      break;
    }
  }

  *buf++ = '.';
  for (i = 17; i >= l; i--)
    *buf++ = '0' + tmp[i];
  *buf = 0;
}

void dtostr(char *buf, double val) {
  double integer;
  double frac;

  if (fp_exact_save) {
    fp_dtostr_exact(buf, val);
    return;
  }

  if (val < 0) {
    *buf++ = '-';
    val = -val;
  }

  frac = modf(val, &integer);

  buf = dtostr_int(buf, integer);
  dtostr_frac(buf, frac);
}

void itostr(char *buf, int val) {
  if (val < 0) {
    *buf = '-';
    buf++;
    val = -val;
  }

  u64tostr(buf, val);
}

void append_int(struct str *str, int x) {
  char buf[12];

  itostr(buf, x);
  append_str(str, buf);
}

void append_double(struct str *str, double val) {
  char buf[50];

  dtostr(buf, val);
  append_str(str, buf);
}

void update_block_ids(struct design *design) {
  struct block *block;
  int cnt = 1;

  for (block = design->level_blocks.head; block; block = block->next)
    block->uid = -1;

  for (block = design->design_blocks.head; block; block = block->next)
    block->uid = cnt++;
}

char *get_block_name(struct block *block) {
  switch (block->shape.type) {
  case SHAPE_RECT:
    if (block->material->density == 0.0)
      return "StaticRectangle";
    else
      return "DynamicRectangle";
  case SHAPE_CIRC:
    if (block->material->density == 0.0)
      return "StaticCircle";
    else
      return "DynamicCircle";
  case SHAPE_BOX:
    return "JointedDynamicRectangle";
  case SHAPE_ROD:
    if (block->shape.rod.width <= 4.0)
      return "HollowRod";
    else
      return "SolidRod";
  case SHAPE_WHEEL:
    if (block->shape.wheel.spin == 0)
      return "NoSpinWheel";
    else if (block->shape.wheel.spin > 0)
      return "ClockwiseWheel";
    else
      return "CounterClockwiseWheel";
  }
  return NULL;
}

// The joint the loader (add_rod, add_wheel) picks at (x, y) when the XML lists
// these blocks: the nearest joint within 10 mm, the first of equals.
static struct joint *loader_pick(struct block **blocks, int n, double x,
                                 double y) {
  double best_dist = 10.0;
  struct joint *best = NULL;
  for (int k = 0; k < n; k++) {
    struct joint *joints[MAX_BLOCK_JOINTS];
    int count = get_block_joints(blocks[k], joints);
    for (int i = 0; i < count; i++) {
      double dx = x - joints[i]->x;
      double dy = y - joints[i]->y;
      double dist = sqrt(dx * dx + dy * dy);
      if (dist < best_dist) {
        best_dist = dist;
        best = joints[i];
      }
    }
  }
  return best;
}

static bool block_before(struct design *design, struct block *a,
                         struct block *b) {
  for (struct block *c = design->design_blocks.head; c; c = c->next) {
    if (c == a)
      return true;
    if (c == b)
      return false;
  }
  return false;
}

// share_block as the loader sees it: only the blocks before `block` exist yet
static bool earlier_block_has_both(struct design *design, struct block *block,
                                   struct joint *a, struct joint *b) {
  for (struct block *c = design->design_blocks.head; c && c != block;
       c = c->next) {
    struct joint *joints[MAX_BLOCK_JOINTS];
    int n = get_block_joints(c, joints);
    bool has_a = false, has_b = false;
    for (int i = 0; i < n; i++) {
      has_a = has_a || joints[i] == a;
      has_b = has_b || joints[i] == b;
    }
    if (has_a && has_b)
      return true;
  }
  return false;
}

// Blocks the loader could be told to look at to find `joint`, the joint's
// owner first. Only earlier blocks exist when the loader gets to `block`.
static int reference_candidates(struct design *design, struct block *block,
                                struct joint *joint, struct block **out,
                                int cap) {
  int n = 0;
  struct block *owner = joint->gen;
  if (!owner && joint->att.head)
    owner = joint->att.head->block;
  if (owner && owner != block && owner->uid != -1 && n < cap &&
      block_before(design, owner, block))
    out[n++] = owner;
  for (struct attach_node *a = joint->att.head; a; a = a->next) {
    struct block *c = a->block;
    bool seen = false;
    for (int i = 0; i < n; i++)
      seen = seen || out[i] == c;
    if (!seen && c != block && c->uid != -1 && n < cap &&
        block_before(design, c, block))
      out[n++] = c;
  }
  return n;
}

// Which blocks to list in <joints> so that the loader connects `block` to the
// joints it has now. Listing a joint's owner is not enough when the owner has
// another joint nearer to the rod end than the one the rod uses, or when that
// joint is shared with a block the loader would have listed first, so each
// choice is checked against the loader's own rule. Returns the block count.
static int choose_references(struct design *design, struct block *block,
                             struct block **refs) {
  struct joint *want[2] = {NULL, NULL};
  double px[2], py[2];
  int ends = 0;
  struct shell shell;

  if (block->shape.type == SHAPE_ROD) {
    want[0] = block->shape.rod.from;
    want[1] = block->shape.rod.to;
    ends = 2;
    get_save_shell(&shell, &block->shape);
    rod_endpoints(shell.x, shell.y, shell.rect.w, shell.angle, &px[0], &py[0],
                  &px[1], &py[1]);
  } else if (block->shape.type == SHAPE_WHEEL) {
    want[0] = block->shape.wheel.center;
    ends = 1;
    get_save_shell(&shell, &block->shape);
    px[0] = shell.x;
    py[0] = shell.y;
  } else {
    return 0;
  }

  struct block *cands[2][12];
  int ncand[2] = {0, 0};
  bool wants_ref[2] = {false, false};
  for (int e = 0; e < ends; e++) {
    ncand[e] = reference_candidates(design, block, want[e], cands[e], 12);
    wants_ref[e] = ncand[e] > 0;
  }

  // the loader's choice for a list of references; a rod's second joint is
  // dropped when it is the first one or already shares a block with it
  struct block *list[2];
  struct block *best[2] = {NULL, NULL};
  int nbest = -1;
  int total = (ncand[0] + 1) * (ends == 2 ? ncand[1] + 1 : 1);
  // the order of the two blocks matters when joints are equally near
  for (int attempt = 0; attempt < total * 2 && nbest < 0; attempt++) {
    int combo = attempt / 2;
    bool swapped = attempt % 2 == 1;
    int c0 = combo % (ncand[0] + 1);
    int c1 = ends == 2 ? combo / (ncand[0] + 1) : 0;
    // 0 means no reference; k means candidate k-1
    int n = 0;
    if (c0 > 0)
      list[n++] = cands[0][c0 - 1];
    if (ends == 2 && c1 > 0)
      list[n++] = cands[1][c1 - 1];
    if (swapped) {
      if (n < 2)
        continue; // same as the unswapped list
      struct block *t = list[0];
      list[0] = list[1];
      list[1] = t;
    }
    struct joint *p0 = loader_pick(list, n, px[0], py[0]);
    struct joint *p1 = ends == 2 ? loader_pick(list, n, px[1], py[1]) : NULL;
    if (p0 && p1 && (p0 == p1 || earlier_block_has_both(design, block, p0, p1)))
      p1 = NULL;
    bool ok0 = wants_ref[0] ? p0 == want[0] : p0 == NULL;
    bool ok1 = ends == 2 ? (wants_ref[1] ? p1 == want[1] : p1 == NULL) : true;
    if (ok0 && ok1) {
      nbest = n;
      for (int i = 0; i < n; i++)
        best[i] = list[i];
    }
  }
  if (nbest < 0) {
    // no list reproduces the joints (a design edited into a shape the loader
    // can't read back); list each end's owner
    nbest = 0;
    for (int e = 0; e < ends; e++)
      if (ncand[e] > 0)
        best[nbest++] = cands[e][0];
  }
  for (int i = 0; i < nbest; i++)
    refs[i] = best[i];
  return nbest;
}

void append_joints(struct str *str, struct design *design,
                   struct block *block) {
  struct block *refs[2];
  int n = choose_references(design, block, refs);

  append_str(str, "<joints>");
  for (int i = 0; i < n; i++) {
    append_str(str, "<jointedTo>");
    append_int(str, refs[i]->uid);
    append_str(str, "</jointedTo>");
  }
  append_str(str, "</joints>");
}

void _append_block(struct str *str, struct design *design,
                   struct block *block) {
  char *name;
  struct shell shell;

  name = get_block_name(block);
  if (!name)
    return;

  get_save_shell(&shell, &block->shape);

  append_str(str, "<");
  append_str(str, name);
  if (block->uid != -1) {
    append_str(str, " id=\"");
    append_int(str, block->uid);
    append_str(str, "\"");
  }
  append_str(str, ">");

  append_str(str, "<rotation>");
  append_double(str, shell.angle);
  append_str(str, "</rotation>");

  append_str(str, "<position>");
  append_str(str, "<x>");
  append_double(str, shell.x);
  append_str(str, "</x>");
  append_str(str, "<y>");
  append_double(str, shell.y);
  append_str(str, "</y>");
  append_str(str, "</position>");

  append_str(str, "<width>");
  if (shell.type == SHELL_RECT)
    append_double(str, shell.rect.w);
  else if (block->shape.type == SHAPE_WHEEL)
    append_double(str, shell.circ.radius * 2);
  else
    append_double(str, shell.circ.radius);
  append_str(str, "</width>");

  append_str(str, "<height>");
  if (shell.type == SHELL_RECT)
    append_double(str, shell.rect.h);
  else if (block->shape.type == SHAPE_WHEEL)
    append_double(str, shell.circ.radius * 2);
  else
    append_double(str, shell.circ.radius);
  append_str(str, "</height>");

  append_str(str, "<goalBlock>");
  if (block->goal)
    append_str(str, "true");
  else
    append_str(str, "false");
  append_str(str, "</goalBlock>");

  append_joints(str, design, block);

  append_str(str, "</");
  append_str(str, name);
  append_str(str, ">");
}

void append_block_list(struct str *str, struct design *design,
                       struct block_list *list, char *name) {
  struct block *block;

  append_str(str, "<");
  append_str(str, name);
  append_str(str, ">");

  for (block = list->head; block; block = block->next)
    _append_block(str, design, block);

  append_str(str, "</");
  append_str(str, name);
  append_str(str, ">");
}

void append_area(struct str *str, struct area *area, char *name) {
  append_str(str, "<");
  append_str(str, name);
  append_str(str, ">");

  append_str(str, "<position>");
  append_str(str, "<x>");
  append_double(str, area->x);
  append_str(str, "</x>");
  append_str(str, "<y>");
  append_double(str, area->y);
  append_str(str, "</y>");
  append_str(str, "</position>");

  append_str(str, "<width>");
  append_double(str, area->w);
  append_str(str, "</width>");

  append_str(str, "<height>");
  append_double(str, area->h);
  append_str(str, "</height>");

  append_str(str, "</");
  append_str(str, name);
  append_str(str, ">");
}

extern "C" char *export_design(struct design *design, char *user, char *name,
                               char *desc) {
  struct str str;

  update_block_ids(design);

  make_str(&str, 16);
  append_str(&str, "<saveDesign>");
  append_str(&str, "<name>");
  append_str(&str, name);
  append_str(&str, "</name>");
  append_str(&str, "<description>");
  append_str(&str, desc);
  append_str(&str, "</description>");
  append_str(&str, "<userId>");
  append_str(&str, user);
  append_str(&str, "</userId>");
  append_str(&str, "<levelId>");
  if (design->level_id >= 0)
    append_int(&str, design->level_id);
  append_str(&str, "</levelId>");
  append_str(&str, "<isSolution>0</isSolution>");
  append_str(&str, "<level>");
  append_block_list(&str, design, &design->level_blocks, "levelBlocks");
  append_block_list(&str, design, &design->design_blocks, "playerBlocks");
  append_area(&str, &design->build_area, "start");
  append_area(&str, &design->goal_area, "end");
  append_str(&str, "</level>");
  append_str(&str, "</saveDesign>");

  return str.mem;
}
