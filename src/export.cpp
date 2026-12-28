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

// What a block asks the loader to find: the joints it uses and where the loader
// will look for them. A rod has two ends; a wheel only has its centre.
struct reference_goal {
  struct joint *want[2];
  double x[2], y[2];
  int ends; // 0 for blocks that don't reference other blocks
};

static void describe_goal(struct block *block, struct reference_goal *goal) {
  struct shell shell;

  goal->ends = 0;
  if (block->shape.type == SHAPE_ROD) {
    goal->want[0] = block->shape.rod.from;
    goal->want[1] = block->shape.rod.to;
    goal->ends = 2;
    get_save_shell(&shell, &block->shape);
    rod_endpoints(shell.x, shell.y, shell.rect.w, shell.angle, &goal->x[0],
                  &goal->y[0], &goal->x[1], &goal->y[1]);
  } else if (block->shape.type == SHAPE_WHEEL) {
    goal->want[0] = block->shape.wheel.center;
    goal->ends = 1;
    get_save_shell(&shell, &block->shape);
    goal->x[0] = shell.x;
    goal->y[0] = shell.y;
  }
}

#define MAX_REFERENCE_CANDIDATES 12

// the blocks that could be listed to reach each end's joint; none if the
// joint belongs to this block alone
struct end_candidates {
  struct block *blocks[2][MAX_REFERENCE_CANDIDATES];
  int count[2];
};

// The list of blocks to try for attempt number `attempt`. The attempts go
// through every way of listing no block or one candidate per end, each in both
// orders (the order matters when two joints are equally near). Returns the
// length of the list, or -1 when the attempt repeats an earlier list.
static int attempt_list(const struct end_candidates *cands, int ends,
                        int attempt, struct block **list) {
  int combo = attempt / 2;
  bool swapped = attempt % 2 == 1;
  // 0 means no reference; k means candidate k-1
  int pick0 = combo % (cands->count[0] + 1);
  int pick1 = ends == 2 ? combo / (cands->count[0] + 1) : 0;
  int n = 0;

  if (pick0 > 0)
    list[n++] = cands->blocks[0][pick0 - 1];
  if (ends == 2 && pick1 > 0)
    list[n++] = cands->blocks[1][pick1 - 1];
  if (swapped) {
    if (n < 2)
      return -1; // same as the unswapped list
    struct block *first = list[0];
    list[0] = list[1];
    list[1] = first;
  }
  return n;
}

// Does the loader, given this list, connect the block to the goal's joints? A
// rod's second joint is dropped when it is the first one or already shares a
// block with it.
static bool list_gives_goal(struct design *design, struct block *block,
                            const struct reference_goal *goal,
                            const struct end_candidates *cands,
                            struct block **list, int n) {
  struct joint *pick0 = loader_pick(list, n, goal->x[0], goal->y[0]);
  struct joint *pick1 =
      goal->ends == 2 ? loader_pick(list, n, goal->x[1], goal->y[1]) : NULL;

  if (pick0 && pick1 &&
      (pick0 == pick1 || earlier_block_has_both(design, block, pick0, pick1)))
    pick1 = NULL;
  bool ok0 = cands->count[0] > 0 ? pick0 == goal->want[0] : pick0 == NULL;
  bool ok1 = goal->ends == 2 ? (cands->count[1] > 0 ? pick1 == goal->want[1]
                                                    : pick1 == NULL)
                             : true;
  return ok0 && ok1;
}

// Which blocks to list in <joints> so that the loader connects `block` to the
// joints it has now. Listing a joint's owner is not enough when the owner has
// another joint nearer to the rod end than the one the rod uses, or when that
// joint is shared with a block the loader would have listed first, so each
// choice is checked against the loader's own rule. Returns the block count.
static int choose_references(struct design *design, struct block *block,
                             struct block **refs) {
  struct reference_goal goal;
  struct end_candidates cands = {{{NULL}}, {0, 0}};

  describe_goal(block, &goal);
  if (goal.ends == 0)
    return 0;
  for (int e = 0; e < goal.ends; e++)
    cands.count[e] = reference_candidates(
        design, block, goal.want[e], cands.blocks[e], MAX_REFERENCE_CANDIDATES);

  int total = (cands.count[0] + 1) * (goal.ends == 2 ? cands.count[1] + 1 : 1);
  for (int attempt = 0; attempt < total * 2; attempt++) {
    struct block *list[2];
    int n = attempt_list(&cands, goal.ends, attempt, list);
    if (n < 0 || !list_gives_goal(design, block, &goal, &cands, list, n))
      continue;
    for (int i = 0; i < n; i++)
      refs[i] = list[i];
    return n;
  }

  // no list reproduces the joints (a design edited into a shape the loader
  // can't read back); list each end's owner
  int n = 0;
  for (int e = 0; e < goal.ends; e++)
    if (cands.count[e] > 0)
      refs[n++] = cands.blocks[e][0];
  return n;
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
