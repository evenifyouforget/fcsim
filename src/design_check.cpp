// Comparing designs, and checking that a design survives being saved (#59,
// #230).

#include <fpmath/fpmath.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "arena.h"
#include "graph.h"
#include "xml.h"
}
#include "design_check.h"
#include "str.h"

// Structural comparison, in list order. Doubles are compared as bit patterns
// so -0.0 and NaN payloads count. Joints are compared by their index in the
// design's joint list, so sharing between blocks has to match too. Returns
// the number of differences; each one is passed to `log` if there is one.
namespace {

struct design_diff {
  int count = 0;
  const diff_log *log = nullptr;
  void report(const char *what, int block, double a = 0, double b = 0,
              bool has_values = false) {
    if (log)
      log->note(log->ctx, what, block, has_values, a, b);
    count++;
  }
  void dbl(double a, double b, const char *what, int block) {
    if (memcmp(&a, &b, sizeof a) != 0)
      report(what, block, a, b, true);
  }
};

static int joint_index(design *d, joint *j) {
  if (j == nullptr)
    return -1;
  int i = 0;
  for (joint *c = d->joints.head; c != nullptr; c = c->next, i++) {
    if (c == j)
      return i;
  }
  return -2; // not one of the design's joints
}

static void diff_joint_ref(design_diff &df, design *a, joint *ja, design *b,
                           joint *jb, const char *what, int block) {
  int ia = joint_index(a, ja), ib = joint_index(b, jb);
  if (ia != ib)
    df.report(what, block, ia, ib, true); // the joints' list indexes
}

static void diff_areas(design_diff &df, const area &a, const area &b,
                       const char *what) {
  df.dbl(a.x, b.x, what, -1);
  df.dbl(a.y, b.y, what, -1);
  df.dbl(a.w, b.w, what, -1);
  df.dbl(a.h, b.h, what, -1);
  df.dbl(a.expand, b.expand, what, -1);
}

static void diff_block_list(design_diff &df, design *da, block *a, design *db,
                            block *b) {
  int i = 0;
  for (; a != nullptr && b != nullptr; a = a->next, b = b->next, i++) {
    if (a->shape.type != b->shape.type || a->type_id != b->type_id ||
        a->goal != b->goal || a->material != b->material) {
      df.report("block kind", i);
      continue;
    }
    // what the simulation and the XML export actually use
    shell sha, shb, sva, svb;
    get_shell(&sha, &a->shape);
    get_shell(&shb, &b->shape);
    get_save_shell(&sva, &a->shape);
    get_save_shell(&svb, &b->shape);
    df.dbl(sva.x, svb.x, "saved x", i);
    df.dbl(sva.y, svb.y, "saved y", i);
    df.dbl(sva.angle, svb.angle, "saved angle", i);
    if (sva.type == SHELL_RECT && svb.type == SHELL_RECT)
      df.dbl(sva.rect.w, svb.rect.w, "saved length", i);
    df.dbl(sha.x, shb.x, "shell x", i);
    df.dbl(sha.y, shb.y, "shell y", i);
    df.dbl(sha.angle, shb.angle, "shell angle", i);
    if (sha.type == shb.type && sha.type == SHELL_RECT) {
      df.dbl(sha.rect.w, shb.rect.w, "shell w", i);
      df.dbl(sha.rect.h, shb.rect.h, "shell h", i);
    } else if (sha.type == shb.type) {
      df.dbl(sha.circ.radius, shb.circ.radius, "shell radius", i);
    }
    const shape &sa = a->shape, &sb = b->shape;
    switch (sa.type) {
    case SHAPE_RECT:
      df.dbl(sa.rect.x, sb.rect.x, "rect x", i);
      df.dbl(sa.rect.y, sb.rect.y, "rect y", i);
      df.dbl(sa.rect.w, sb.rect.w, "rect w", i);
      df.dbl(sa.rect.h, sb.rect.h, "rect h", i);
      df.dbl(sa.rect.angle, sb.rect.angle, "rect angle", i);
      break;
    case SHAPE_CIRC:
      df.dbl(sa.circ.x, sb.circ.x, "circ x", i);
      df.dbl(sa.circ.y, sb.circ.y, "circ y", i);
      df.dbl(sa.circ.radius, sb.circ.radius, "circ radius", i);
      break;
    case SHAPE_BOX:
      df.dbl(sa.box.x, sb.box.x, "box x", i);
      df.dbl(sa.box.y, sb.box.y, "box y", i);
      df.dbl(sa.box.w, sb.box.w, "box w", i);
      df.dbl(sa.box.h, sb.box.h, "box h", i);
      df.dbl(sa.box.angle, sb.box.angle, "box angle", i);
      diff_joint_ref(df, da, sa.box.center, db, sb.box.center, "box centre", i);
      for (int k = 0; k < 4; k++)
        diff_joint_ref(df, da, sa.box.corners[k], db, sb.box.corners[k],
                       "box corner", i);
      break;
    case SHAPE_ROD:
      df.dbl(sa.rod.width, sb.rod.width, "rod width", i);
      // the rod's own values, also when they are stale (#179)
      df.dbl(sa.rod.x, sb.rod.x, "rod x", i);
      df.dbl(sa.rod.y, sb.rod.y, "rod y", i);
      df.dbl(sa.rod.length, sb.rod.length, "rod length", i);
      df.dbl(sa.rod.angle, sb.rod.angle, "rod angle", i);
      for (int k = 0; k < 4; k++)
        df.dbl(sa.rod.ends[k], sb.rod.ends[k], "rod ends", i);
      diff_joint_ref(df, da, sa.rod.from, db, sb.rod.from, "rod from", i);
      diff_joint_ref(df, da, sa.rod.to, db, sb.rod.to, "rod to", i);
      break;
    case SHAPE_WHEEL:
      df.dbl(sa.wheel.radius, sb.wheel.radius, "wheel radius", i);
      df.dbl(sa.wheel.angle, sb.wheel.angle, "wheel angle", i);
      if (sa.wheel.spin != sb.wheel.spin)
        df.report("wheel spin", i);
      diff_joint_ref(df, da, sa.wheel.center, db, sb.wheel.center,
                     "wheel centre", i);
      for (int k = 0; k < 4; k++) {
        diff_joint_ref(df, da, sa.wheel.spokes[k], db, sb.wheel.spokes[k],
                       "wheel spoke", i);
        diff_joint_ref(df, da, sa.wheel.inner[k], db, sb.wheel.inner[k],
                       "wheel inner joint", i);
      }
      break;
    }
  }
  if (a != nullptr || b != nullptr)
    df.report("block count", i);
}

} // namespace

int diff_designs(design *a, design *b, const diff_log *log) {
  design_diff df;
  df.log = log;
  diff_block_list(df, a, a->level_blocks.head, b, b->level_blocks.head);
  diff_block_list(df, a, a->design_blocks.head, b, b->design_blocks.head);
  diff_areas(df, a->build_area, b->build_area, "build area");
  diff_areas(df, a->goal_area, b->goal_area, "goal area");
  if (a->level_id != b->level_id)
    df.report("level id", -1);
  joint *ja = a->joints.head, *jb = b->joints.head;
  int i = 0;
  for (; ja != nullptr && jb != nullptr; ja = ja->next, jb = jb->next, i++) {
    df.dbl(ja->x, jb->x, "joint x", i);
    df.dbl(ja->y, jb->y, "joint y", i);
    if ((ja->gen == nullptr) != (jb->gen == nullptr))
      df.report("joint owner", i);
    int na = 0, nb = 0;
    for (attach_node *n = ja->att.head; n != nullptr; n = n->next)
      na++;
    for (attach_node *n = jb->att.head; n != nullptr; n = n->next)
      nb++;
    if (na != nb)
      df.report("joint attachments", i);
  }
  if (ja != nullptr || jb != nullptr)
    df.report("joint count", i);
  int ca = recalculate_design_checksum(a);
  int cb = recalculate_design_checksum(b);
  if (ca != cb)
    df.report("checksum", -1, ca, cb, true);
  return df.count;
}

// What the server does between a save and the next load: the saved
// <saveDesign> document comes back as a <retrieveLevel> document containing
// the <level> and the level id (-1 when there is none).
static char *find_text(char *text, const char *what) {
  size_t n = strlen(what);
  for (; *text; text++)
    if (memcmp(text, what, n) == 0)
      return text;
  return nullptr;
}

static void append_range(struct str *out, char *begin, char *end) {
  char saved = *end;
  *end = 0;
  append_str(out, begin);
  *end = saved;
}

static char *server_translate(char *saved) {
  struct str out;
  char *level_a = find_text(saved, "<level>");
  char *level_b = find_text(saved, "</level>");
  char *id_a = find_text(saved, "<levelId>");
  char *id_b = find_text(saved, "</levelId>");

  char head[] = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><retrieveLevel>";
  char no_level[] = "<levelId>-1</levelId>";
  char tail[] = "</retrieveLevel>";

  make_str(&out, 16);
  append_str(&out, head);
  append_range(&out, level_a, level_b + 8);
  if (id_a && id_b > id_a + 9)
    append_range(&out, id_a, id_b + 10);
  else
    append_str(&out, no_level);
  append_str(&out, tail);
  return out.mem;
}

int design_round_trips(design *source) {
  char user[] = "u", name[] = "n", desc[] = "d";
  int old_save = fp_exact_save, old_load = fp_exact_load;

  fp_exact_save = 1;
  char *saved = export_design(source, user, name, desc);
  fp_exact_save = old_save;
  char *xml = server_translate(saved);
  free(saved);

  struct xml_level level;
  struct design *loaded = (struct design *)calloc(1, sizeof(struct design));
  fp_exact_load = 1;
  xml_parse(xml, (int)strlen(xml), &level);
  convert_xml(&level, loaded);
  xml_free(&level);
  fp_exact_load = old_load;
  free(xml);

  // which level the design belongs to is not about the file format
  loaded->level_id = source->level_id;
  int same = diff_designs(source, loaded, nullptr) == 0;
  free_design(loaded);
  return same;
}
