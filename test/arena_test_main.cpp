// Editor regression tests that drive the real arena code (src/arena.cpp)
// through its input handlers, without a window. Built with ASan/UBSan as
// arena_test_asan, so memory errors abort the run. List scenarios with
// `arena_test_asan --list` and run one with `arena_test_asan <name>`;
// test/test_arena.py runs each in turn.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../include/fpmath/fpmath.h"
#include "../src/arena.hpp"
#include "../src/design_check.h"
#include "../src/interval.h"

extern "C" {
#include "../include/box2d/b2Shape.h"
#include "../include/box2d/b2World.h"
#include "../src/arena.h"
#include "../src/design_file.h"
#include "../src/graph.h"
#include "../src/xml.h"
}

// The front ends provide these (src/timing.cpp natively, JS on the web); the
// tests have no event loop, as in src/run_single_design.cpp.
extern "C" {
int set_interval(void (*func)(void *arg), int delay, void *arg) { return 0; }
void clear_interval(int id) {}
double time_precise_ms() { return 0; }
}

// editor internals not exposed in arena.h
void mouse_down_tool(struct arena *arena, float x, float y);
void check_apply_leap(b2World *world, design *design);

// X11 key codes, as in arena_key_down_event
enum {
  KEY_R = 27,
  KEY_H = 43,
  KEY_SHIFT = 50,
  KEY_B = 56,
  KEY_M = 58,
  KEY_U = 30,
  KEY_CTRL = 37
};

static const char LEVEL_XML[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?><retrieveLevel><level>"
    "<levelBlocks></levelBlocks><playerBlocks></playerBlocks>"
    "<start><position><x>0</x><y>0</y></position>"
    "<width>2000</width><height>2000</height></start>"
    "<end><position><x>5000</x><y>5000</y></position>"
    "<width>10</width><height>10</height></end>"
    "</level><levelId>1</levelId></retrieveLevel>";

static void init(arena *a) {
  std::vector<char> xml(LEVEL_XML, LEVEL_XML + strlen(LEVEL_XML));
  arena_init(a, 800, 800, xml.data(), (int)xml.size());
}

static void press(arena *a, int key) {
  arena_key_down_event(a, key);
  arena_key_up_event(a, key);
}

// arena_mouse_move_event updates cursor_x/y after handling the move, so send
// it twice to leave the cursor at (x, y) as a real pointer would.
static void move(arena *a, int x, int y) {
  arena_mouse_move_event(a, x, y);
  arena_mouse_move_event(a, x, y);
}

// arena_mouse_button_down_event also hit-tests the UI buttons, which need the
// graphics state, so call the tool handler it dispatches to directly.
static void mouse_down(arena *a) {
  float x_world, y_world;
  pixel_to_world(&a->view, a->cursor_x, a->cursor_y, &x_world, &y_world);
  mouse_down_tool(a, x_world, y_world);
}

static void mouse_up(arena *a) { arena_mouse_button_up_event(a, 1); }

// what block_graphics_reset does to the editor state on each drawn frame
static void frame(arena *a) { arena_hit_test_update(a); }

// Draw a rod from (400, 400) to (500, 400), hover its free end so a frame
// caches that joint as a hit-test candidate, then ctrl+click to delete it.
// No frame is drawn after the delete, so the cache is stale (#148).
static void draw_hover_delete_rod(arena *a) {
  init(a);
  press(a, KEY_R);
  move(a, 400, 400);
  frame(a);
  mouse_down(a);
  move(a, 500, 400);
  mouse_up(a);
  frame(a);
  move(a, 500, 400);
  frame(a);
  arena_key_down_event(a, KEY_CTRL);
  mouse_down(a);
  mouse_up(a);
  arena_key_up_event(a, KEY_CTRL);
}

static int check_no_blocks(arena *a) {
  if (a->design.design_blocks.head != nullptr) {
    printf("expected the rod to be deleted\n");
    return 1;
  }
  return 0;
}

// #148: a mouse move before the next frame set hover_joint from the stale
// cache, and the next rod click attached the new rod to the freed joint.
static int rod_after_delete(arena *a) {
  draw_hover_delete_rod(a);
  move(a, 501, 400);
  if (a->hover_joint != nullptr) {
    printf("hover_joint should be NULL after its rod was deleted\n");
    return 1;
  }
  mouse_down(a);
  mouse_up(a);
  return 0;
}

// #148, same with the wheel tool
static int wheel_after_delete(arena *a) {
  draw_hover_delete_rod(a);
  press(a, KEY_U);
  move(a, 501, 400);
  mouse_down(a);
  mouse_up(a);
  return 0;
}

// #148: mouse_down_move read the stale cache directly when the click landed
// before the next frame.
static int move_after_delete(arena *a) {
  draw_hover_delete_rod(a);
  press(a, KEY_M);
  if (check_no_blocks(a))
    return 1;
  mouse_down(a);
  mouse_up(a);
  return 0;
}

static bool is_joint_in_list(design *d, joint *j) {
  for (joint *c = d->joints.head; c != nullptr; c = c->next) {
    if (c == j)
      return true;
  }
  return false;
}

// Pointers are compared by value only, so checking them before the original is
// freed never reads the stale memory a bad copy would hold. NULL is allowed:
// wheel inner joints are NULL when the radius is 20 or less.
static int check_joint(design *d, joint *j, const char *what) {
  if (j == nullptr || is_joint_in_list(d, j))
    return 0;
  printf("%s is not one of the copy's joints\n", what);
  return 1;
}

// An attach node must be in the attach list of its joint and point back at
// its block. Only checked once the joint itself has been accepted.
static int check_attach(design *d, block *owner, joint *j, attach_node *n,
                        const char *what) {
  if (j == nullptr || !is_joint_in_list(d, j))
    return 0;
  for (attach_node *c = j->att.head; c != nullptr; c = c->next) {
    if (c == n && n->block == owner)
      return 0;
  }
  printf("%s is not in its joint's attach list\n", what);
  return 1;
}

// number of joint and attach pointers in the design's shapes that are not
// the design's own
static int check_copy_shapes(design *d) {
  int bad = 0;
  for (block *b = d->design_blocks.head; b != nullptr; b = b->next) {
    switch (b->shape.type) {
    case SHAPE_BOX:
      bad += check_joint(d, b->shape.box.center, "box centre");
      for (int i = 0; i < 4; i++)
        bad += check_joint(d, b->shape.box.corners[i], "box corner");
      break;
    case SHAPE_ROD:
      bad += check_joint(d, b->shape.rod.from, "rod endpoint");
      bad += check_joint(d, b->shape.rod.to, "rod endpoint");
      bad += check_attach(d, b, b->shape.rod.from, b->shape.rod.from_att,
                          "rod start attach node");
      bad += check_attach(d, b, b->shape.rod.to, b->shape.rod.to_att,
                          "rod end attach node");
      break;
    case SHAPE_WHEEL:
      bad += check_joint(d, b->shape.wheel.center, "wheel centre");
      bad += check_attach(d, b, b->shape.wheel.center,
                          b->shape.wheel.center_att, "wheel attach node");
      for (int i = 0; i < 4; i++) {
        bad += check_joint(d, b->shape.wheel.spokes[i], "wheel spoke");
        bad += check_joint(d, b->shape.wheel.inner[i], "wheel inner joint");
      }
      break;
    default:
      break;
    }
  }
  return bad;
}

static bool has_shape(design *d, enum shape_type t) {
  for (block *b = d->design_blocks.head; b != nullptr; b = b->next) {
    if (b->shape.type == t)
      return true;
  }
  return false;
}

// a wheel of radius 30 (so it has inner joints), a free rod and a goal box
static const char SHAPES_XML[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?><retrieveLevel><level>"
    "<levelBlocks></levelBlocks><playerBlocks>"
    "<ClockwiseWheel><rotation>0</rotation>"
    "<position><x>0</x><y>0</y></position>"
    "<width>60</width><height>60</height></ClockwiseWheel>"
    "<SolidRod><rotation>0</rotation>"
    "<position><x>200</x><y>0</y></position>"
    "<width>100</width><height>8</height></SolidRod>"
    "<JointedDynamicRectangle><rotation>0</rotation>"
    "<position><x>-200</x><y>0</y></position>"
    "<width>60</width><height>60</height>"
    "<goalBlock>true</goalBlock></JointedDynamicRectangle>"
    "</playerBlocks>"
    "<start><position><x>0</x><y>0</y></position>"
    "<width>2000</width><height>2000</height></start>"
    "<end><position><x>5000</x><y>5000</y></position>"
    "<width>10</width><height>10</height></end>"
    "</level><levelId>1</levelId></retrieveLevel>";

// heap-allocated, so it can be freed separately from any arena
static design *load_shapes_design() {
  std::vector<char> xml(SHAPES_XML, SHAPES_XML + sizeof(SHAPES_XML) - 1);
  struct xml_level level;
  design *d = (design *)calloc(1, sizeof(design));
  xml_parse(xml.data(), (int)xml.size(), &level);
  convert_xml(&level, d);
  xml_free(&level);
  return d;
}

struct body_state {
  bool present;
  double x, y, rot;
};

static const int SIM_TICKS = 300;

// steps a world built from the design and returns each design block's body
// state, read before the world is freed
static std::vector<body_state> simulate(design *d) {
  b2World *world = gen_world(d);
  for (int i = 0; i < SIM_TICKS; i++)
    step(world);
  std::vector<body_state> states;
  for (block *b = d->design_blocks.head; b != nullptr; b = b->next) {
    body_state s = {b->body != nullptr, 0, 0, 0};
    if (b->body) {
      s.x = b->body->m_position.x;
      s.y = b->body->m_position.y;
      s.rot = b->body->m_rotation;
    }
    states.push_back(s);
  }
  free_world(world, d);
  return states;
}

static bool same_states(const std::vector<body_state> &a,
                        const std::vector<body_state> &b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); i++) {
    if (!a[i].present || !b[i].present || a[i].x != b[i].x ||
        a[i].y != b[i].y || a[i].rot != b[i].rot)
      return false;
  }
  return true;
}

// #199: clean_copy_design is a deep copy. Every joint and attach pointer in a
// copied shape must belong to the copy, so the copy must keep simulating the
// same way after the original is freed. Rods, wheels and goal boxes are the
// shape types that hold such pointers.
static int clean_copy_rod_joints(arena *) {
  design *orig = load_shapes_design();
  design *copy = clean_copy_design(orig);
  int res = 0;
  if (!has_shape(copy, SHAPE_ROD) || !has_shape(copy, SHAPE_WHEEL) ||
      !has_shape(copy, SHAPE_BOX)) {
    printf("expected the copy to contain a rod, a wheel and a goal box\n");
    res = 1;
  } else if (check_copy_shapes(copy) != 0) {
    res = 1;
  } else {
    std::vector<body_state> before = simulate(orig);
    free_design(orig);
    orig = nullptr;
    std::vector<body_state> after = simulate(copy);
    if (!same_states(before, after)) {
      printf("copy does not simulate the same as the original\n");
      res = 1;
    }
  }
  if (orig)
    free_design(orig);
  free_design(copy);
  return res;
}
// ---- #59: save/load round trip through XML -------------------------------

// A wheel (id 1, radius 30), a goal box (id 3), a rod (id 2) from the wheel
// centre to the box (a block can only be connected to earlier ones), a second
// rod (id 4) from the first rod's far end to a point that is not a joint, and a
// static level block. The rods are not axis-aligned, so the XML
// centre/length/angle form is lossy for them.
static const char JOINTED_XML[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?><retrieveLevel><level>"
    "<levelBlocks><StaticRectangle><rotation>0.3</rotation>"
    "<position><x>-500</x><y>100</y></position>"
    "<width>200</width><height>40</height></StaticRectangle></levelBlocks>"
    "<playerBlocks>"
    "<ClockwiseWheel id=\"1\"><rotation>0.1</rotation>"
    "<position><x>0</x><y>0</y></position>"
    "<width>60</width><height>60</height></ClockwiseWheel>"
    "<JointedDynamicRectangle id=\"3\"><rotation>0.2</rotation>"
    "<position><x>75.7</x><y>63.9</y></position>"
    "<width>60</width><height>60</height>"
    "<goalBlock>true</goalBlock></JointedDynamicRectangle>"
    "<SolidRod id=\"2\"><rotation>0.7</rotation>"
    "<position><x>38.3</x><y>32.1</y></position>"
    "<width>100.1</width><height>8</height>"
    "<joints><jointedTo>1</jointedTo><jointedTo>3</jointedTo></joints>"
    "</SolidRod>"
    "<HollowRod id=\"4\"><rotation>-1.1</rotation>"
    "<position><x>120.3</x><y>40.2</y></position>"
    "<width>88.8</width><height>4</height>"
    "<joints><jointedTo>3</jointedTo></joints></HollowRod>"
    "</playerBlocks>"
    "<start><position><x>0</x><y>0</y></position>"
    "<width>2000</width><height>2000</height></start>"
    "<end><position><x>5000</x><y>5000</y></position>"
    "<width>10</width><height>10</height></end>"
    "</level><levelId>7</levelId></retrieveLevel>";

static design *load_xml_design(const char *xml_text, size_t n) {
  std::vector<char> xml(xml_text, xml_text + n);
  struct xml_level level;
  design *d = (design *)calloc(1, sizeof(design));
  xml_parse(xml.data(), (int)xml.size(), &level);
  convert_xml(&level, d);
  xml_free(&level);
  return d;
}

// #59: a loaded rod saves its loaded centre, length and angle, but the
// simulation (get_shell) still derives them from the endpoints. Moving an
// endpoint makes the saved values derived too.
static int rod_saves_loaded_values(arena *) {
  design *d = load_xml_design(JOINTED_XML, sizeof(JOINTED_XML) - 1);
  int res = 0;
  block *rod = nullptr;
  for (block *b = d->design_blocks.head; b != nullptr; b = b->next) {
    if (b->shape.type == SHAPE_ROD) {
      rod = b;
      break;
    }
  }
  shell derived, saved;
  get_shell(&derived, &rod->shape);
  get_save_shell(&saved, &rod->shape);
  // the fixture's values (0.7 rad, 100.1 long, centre 38.3, 32.1)
  if (saved.angle != 0.7 || saved.rect.w != 100.1 || saved.x != 38.3 ||
      saved.y != 32.1) {
    printf("the rod should save the values it was loaded with\n");
    res = 1;
  }
  if (derived.angle == saved.angle && derived.rect.w == saved.rect.w &&
      derived.x == saved.x && derived.y == saved.y) {
    printf("the fixture is no use: the derived rod equals the loaded one\n");
    res = 1;
  }
  rod->shape.rod.to->x += 1;
  get_shell(&derived, &rod->shape);
  get_save_shell(&saved, &rod->shape);
  if (derived.angle != saved.angle || derived.rect.w != saved.rect.w ||
      derived.x != saved.x || derived.y != saved.y) {
    printf("a rod with a moved endpoint should save its derived values\n");
    res = 1;
  }
  free_design(d);
  return res;
}

// ---- #59: exact number parsing --------------------------------------------

// A tiny deterministic generator, so a failure repeats exactly
struct number_rng {
  uint64_t state;
  uint64_t next() {
    state = state * 6364136223846793005ull + 1442695040888963407ull;
    return state >> 20;
  }
};

static uint64_t double_bits(double d) {
  uint64_t b;
  memcpy(&b, &d, sizeof b);
  return b;
}

// fp_strtod_exact is correctly rounded, so it agrees with libc's strtod
static int exact_strtod_matches_libc(arena *) {
  number_rng r = {12345};
  int res = 0;
  for (int i = 0; i < 200000 && res < 5; i++) {
    char text[100];
    int digits = 1 + (int)(r.next() % 25), o = 0;
    if (r.next() & 1)
      text[o++] = '-';
    for (int k = 0; k < digits; k++)
      text[o++] = (char)('0' + r.next() % 10);
    if (r.next() & 1) {
      text[o++] = '.';
      for (int k = 0, f = 1 + (int)(r.next() % 20); k < f; k++)
        text[o++] = (char)('0' + r.next() % 10);
    }
    if (r.next() & 1)
      o += snprintf(text + o, sizeof text - o, "e%d",
                    (int)(r.next() % 700) - 350);
    text[o] = 0;
    double got = 0;
    if (fp_strtod_exact(text, o, &got) != 0 ||
        double_bits(got) != double_bits(strtod(text, nullptr))) {
      printf("%s: exact %.17g, libc %.17g\n", text, got, strtod(text, nullptr));
      res++;
    }
  }
  // values that need correct rounding: 29% of doubles don't read back from 17
  // digits with Flash's parser
  const char *hard[] = {"10.189189189189189",
                        "8.3e26",
                        "6.3876e-16",
                        "2.2250738585072011e-308",
                        "4.9406564584124654e-324",
                        "1.7976931348623157e308",
                        "9007199254740993"};
  for (const char *text : hard) {
    double got = 0;
    if (fp_strtod_exact(text, (int)strlen(text), &got) != 0 ||
        double_bits(got) != double_bits(strtod(text, nullptr))) {
      printf("%s: wrong\n", text);
      res++;
    }
  }
  return res != 0;
}

// anything that is not entirely a number is left to the caller (which falls
// back to the Flash-style parser)
static int exact_strtod_rejects_text(arena *) {
  const char *bad[] = {"", "abc", "1e", "1.2.3", "1 ", "--1", "1e+", "0x10"};
  double got = 0;
  int res = 0;
  for (const char *text : bad) {
    if (fp_strtod_exact(text, (int)strlen(text), &got) == 0) {
      printf("'%s' should not parse\n", text);
      res = 1;
    }
  }
  std::string too_long(600, '1');
  if (fp_strtod_exact(too_long.data(), (int)too_long.size(), &got) == 0) {
    printf("a 600 digit number should be left to the caller\n");
    res = 1;
  }
  return res;
}

// ---- #59: exact number writing --------------------------------------------

// fp_dtostr_exact writes the shortest decimal that reads back as the same
// double: it reads back, and the same number with one digit fewer (correctly
// rounded) does not
static int exact_dtostr_is_shortest(arena *) {
  number_rng r = {777};
  int res = 0;
  for (int i = 0; i < 400000 && res < 5; i++) {
    double v;
    switch (i % 4) {
    case 0: { // any finite value
      uint64_t b = r.next() << 20 ^ r.next();
      b &= ~(1ull << 62); // keep the exponent below the top
      memcpy(&v, &b, sizeof v);
      break;
    }
    case 1:
      v = (double)(int64_t)(r.next() >> (r.next() % 60));
      break;
    case 2:
      v = (double)(int64_t)(r.next() % 2000000) / (double)(1 + r.next() % 1000);
      break;
    default: { // subnormal
      uint64_t b = r.next() & 0x000fffffffffffffull;
      memcpy(&v, &b, sizeof v);
    }
    }
    if (v == 0 || v != v || v - v != 0)
      continue;
    char text[64];
    fp_dtostr_exact(text, v);
    double back = 0;
    if (fp_strtod_exact(text, (int)strlen(text), &back) != 0 ||
        double_bits(back) != double_bits(v) ||
        double_bits(strtod(text, nullptr)) != double_bits(v)) {
      printf("%s does not read back as %.17g\n", text, v);
      res++;
      continue;
    }
    int digits = 0; // significant digits of the text
    bool leading = true;
    for (const char *c = text; *c && *c != 'e'; c++) {
      if (*c < '0' || *c > '9')
        continue;
      if (leading && *c == '0')
        continue;
      leading = false;
      digits++;
    }
    while (digits > 1) { // trailing zeros of an integer are not significant
      size_t n = strlen(text);
      const char *e = strchr(text, 'e');
      if (e)
        break;
      if (strchr(text, '.') || text[n - 1] != '0')
        break;
      digits--;
      text[n - 1] = 0;
    }
    if (digits > 1) {
      char shorter[64];
      snprintf(shorter, sizeof shorter, "%.*e", digits - 2, v);
      if (double_bits(strtod(shorter, nullptr)) == double_bits(v)) {
        printf("%.17g has a shorter form: %s\n", v, shorter);
        res++;
      }
    }
  }
  return res != 0;
}

static int exact_dtostr_text(arena *) {
  struct {
    double v;
    const char *text;
  } cases[] = {
      {0.0, "0"},
      {-0.0, "-0"},
      {1.0, "1"},
      {0.1, "0.1"},
      {-2.5, "-2.5"},
      {100.0, "100"},
      {1e21, "1e21"},
      {1e-7, "0.0000001"},
      {1e-8, "1e-8"},
      {0.000001, "0.000001"},
      {123456.789, "123456.789"},
      {5e-324, "5e-324"},
      {1.7976931348623157e308, "1.7976931348623157e308"},
  };
  int res = 0;
  for (auto &c : cases) {
    char text[64];
    fp_dtostr_exact(text, c.v);
    if (strcmp(text, c.text) != 0) {
      printf("%.17g written as '%s', want '%s'\n", c.v, text, c.text);
      res = 1;
    }
  }
  return res;
}

// ---- #59: design comparator and the server step ---------------------------

// The comparator is in the library (design_check.cpp); the tests print what it
// finds, the first ten differences of each comparison.
static bool quiet_diffs = false;

struct diff_print {
  int count = 0;
};

static void print_diff(void *ctx, const char *what, int block, bool has_values,
                       double a, double b) {
  diff_print *p = (diff_print *)ctx;
  if (p->count++ >= 10)
    return;
  if (has_values)
    printf("   %.17g vs %.17g\n", a, b);
  printf("differs: %s (block %d)\n", what, block);
}

static int diff_designs(design *a, design *b) {
  if (quiet_diffs)
    return diff_designs(a, b, nullptr);
  diff_print p;
  diff_log log = {print_diff, &p};
  return diff_designs(a, b, &log);
}

// The comparator has to be able to fail, or the tests above prove nothing.
static int comparator_detects_differences(arena *) {
  design *a = load_xml_design(JOINTED_XML, sizeof(JOINTED_XML) - 1);
  design *b = clean_copy_design(a);
  int res = 0;
  quiet_diffs = true; // the differences below are expected
  if (diff_designs(a, b) != 0) {
    printf("a clean copy should compare equal\n");
    res = 1;
  }
  // flip the lowest bit of a joint coordinate
  uint64_t bits;
  memcpy(&bits, &b->joints.head->x, sizeof bits);
  bits ^= 1;
  memcpy(&b->joints.head->x, &bits, sizeof bits);
  if (diff_designs(a, b) == 0) {
    printf("a one-bit change in a joint went unnoticed\n");
    res = 1;
  }
  free_design(b);
  b = clean_copy_design(a);
  b->goal_area.expand += 1;
  if (diff_designs(a, b) == 0) {
    printf("a change in the goal area's expand went unnoticed\n");
    res = 1;
  }
  free_design(b);
  b = clean_copy_design(a);
  for (block *k = b->design_blocks.head; k != nullptr; k = k->next) {
    if (k->shape.type != SHAPE_ROD)
      continue;
    joint *saved = k->shape.rod.to;
    k->shape.rod.to = k->shape.rod.from; // repoint one rod end
    if (diff_designs(a, b) == 0) {
      printf("a repointed rod end went unnoticed\n");
      res = 1;
    }
    k->shape.rod.to = saved; // so free_design sees a consistent design
    break;
  }
  free_design(b);
  free_design(a);
  return res;
}

extern "C" char *export_design(struct design *design, char *user, char *name,
                               char *desc);

// What the server does between a save and the next load: the saved
// <saveDesign> document comes back as a <retrieveLevel> document.
static std::string server_translate(const std::string &saved) {
  size_t a = saved.find("<level>");
  size_t b = saved.find("</level>");
  size_t id_a = saved.find("<levelId>");
  size_t id_b = saved.find("</levelId>");
  std::string out =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?><retrieveLevel>" +
      saved.substr(a, b + 8 - a);
  if (id_a != std::string::npos && id_b > id_a + 9)
    out += saved.substr(id_a, id_b + 10 - id_a);
  else
    out += "<levelId>-1</levelId>";
  return out + "</retrieveLevel>";
}

// loadXML (1) -> design (2) -> saveXML (3) -> loadXML (4) -> design (5);
// (2) and (5) must be identical.
static int check_xml_round_trip(design *d2) {
  char user[] = "u", name[] = "n", desc[] = "d";
  int old_save = fp_exact_save, old_load = fp_exact_load;
  fp_exact_save = 1;
  char *saved = export_design(d2, user, name, desc);
  fp_exact_save = old_save;
  std::string xml = server_translate(saved);
  free(saved);
  fp_exact_load = 1;
  design *d5 = load_xml_design(xml.data(), xml.size());
  fp_exact_load = old_load;
  int res = diff_designs(d2, d5) != 0 ? 1 : 0;
  free_design(d5);
  return res;
}

static int xml_round_trip_shapes(arena *) {
  design *d = load_shapes_design();
  int res = check_xml_round_trip(d);
  free_design(d);
  return res;
}

static int xml_round_trip_jointed(arena *) {
  design *d = load_xml_design(JOINTED_XML, sizeof(JOINTED_XML) - 1);
  int res = check_xml_round_trip(d);
  free_design(d);
  return res;
}

static std::string read_file(const char *path) {
  std::string data;
  FILE *f = fopen(path, "rb");
  if (!f)
    return data;
  char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0)
    data.append(buf, n);
  fclose(f);
  return data;
}

// The designs from #59 that change checksum when resaved without exact mode
// (the first four) and the ones that don't (the last three). Each is saved and
// loaded back three times in exact mode and must not change at all.
static int xml_round_trip_designs(arena *) {
  static const char *const FILES[] = {
      "test/designs/D12483401.xml", "test/designs/D12707232.xml",
      "test/designs/D12729426.xml", "test/designs/D12707965.xml",
      "test/designs/D12729495.xml", "test/designs/D12729498.xml",
      "test/designs/D12729507.xml",
  };
  int res = 0;
  for (const char *path : FILES) {
    std::string xml = read_file(path);
    if (xml.empty()) {
      printf("cannot read %s (run from the repository root)\n", path);
      return 1;
    }
    design *d = load_xml_design(xml.data(), xml.size());
    if (d->design_blocks.head == nullptr) {
      printf("%s loaded as an empty design\n", path);
      res = 1;
    }
    printf("%s:\n", path);
    for (int pass = 0; pass < 3 && !res; pass++)
      res |= check_xml_round_trip(d);
    free_design(d);
  }
  return res;
}

// ---- #59: exact load flag ------------------------------------------------

// A block at x = 10.189189189189189, which Flash's parser reads one ulp low
static const char FLAG_XML[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?><retrieveLevel><level>"
    "<levelBlocks></levelBlocks><playerBlocks>"
    "<ClockwiseWheel id=\"1\"><rotation>0</rotation>"
    "<position><x>10.189189189189189</x><y>0</y></position>"
    "<width>60</width><height>60</height></ClockwiseWheel>"
    "</playerBlocks>"
    "<start><position><x>0</x><y>0</y></position>"
    "<width>2000</width><height>2000</height></start>"
    "<end><position><x>5000</x><y>5000</y></position>"
    "<width>10</width><height>10</height></end>"
    "</level><levelId>7</levelId></retrieveLevel>";

static double flag_design_x(int exact) {
  int old = fp_exact_load;
  fp_exact_load = exact;
  design *d = load_xml_design(FLAG_XML, sizeof(FLAG_XML) - 1);
  fp_exact_load = old;
  double x = d->design_blocks.head->shape.wheel.center->x;
  free_design(d);
  return x;
}

static int exact_load_flag(arena *) {
  double libc = strtod("10.189189189189189", nullptr);
  int res = 0;
  if (flag_design_x(1) != libc) {
    printf("exact load should read the number correctly rounded\n");
    res = 1;
  }
  if (flag_design_x(0) == libc) {
    printf("the fixture is no use: Flash's parser already reads it right\n");
    res = 1;
  }
  return res;
}

// ---- #59: exact save flag ------------------------------------------------

static std::string save_text(design *d, int exact) {
  char user[] = "u", name[] = "n", desc[] = "d";
  int old = fp_exact_save;
  fp_exact_save = exact;
  char *saved = export_design(d, user, name, desc);
  fp_exact_save = old;
  std::string text = saved;
  free(saved);
  return text;
}

// With the flag on, every number in the saved XML reads back as the same
// double; with it off the old format is unchanged
static int exact_save_flag(arena *) {
  fp_exact_load = 1; // so the loaded x is the exact 10.189189189189189
  design *d = load_xml_design(FLAG_XML, sizeof(FLAG_XML) - 1);
  fp_exact_load = 0;
  int res = 0;
  std::string exact = save_text(d, 1), plain = save_text(d, 0);
  // the shortest text that reads back as the loaded x (not the 17 digits the
  // fixture happens to use)
  char shortest[64];
  fp_dtostr_exact(shortest, strtod("10.189189189189189", nullptr));
  const std::string tag = std::string("<x>") + shortest + "</x>";
  if (exact.find(tag) == std::string::npos) {
    printf("exact save should write the shortest form of x\n");
    res = 1;
  }
  if (plain.find(tag) != std::string::npos) {
    printf("the fixture is no use: the old format already writes it\n");
    res = 1;
  }
  free_design(d);
  return res;
}
// ---- #59: saving and loading must commute with editing -------------------
//
//   design1 -> edit1 -> design2 -> edit2 -> design3
//     | saveload1         | saveload2         | saveload3
//   design1 -> edit1 -> design2 -> edit2 -> design3
//
// N is an exact save followed by an exact load. Two things are tested: N
// leaves every design the editor can reach unchanged, and a chain of edits
// ends in the same design wherever a save and load is put into it.

// In this section `a` is always the arena the editor runs in, as in the rest
// of this file.

static std::string saved_text(design *source) {
  char user[] = "u", name[] = "n", desc[] = "d";
  int old_save = fp_exact_save;
  fp_exact_save = 1;
  char *saved = export_design(source, user, name, desc);
  fp_exact_save = old_save;
  std::string text = saved;
  free(saved);
  return text;
}

// exact save then exact load: the design the next session would see
static design *save_and_load(design *source) {
  std::string xml = server_translate(saved_text(source));
  int old_load = fp_exact_load;
  fp_exact_load = 1;
  design *loaded = load_xml_design(xml.data(), xml.size());
  fp_exact_load = old_load;
  return loaded;
}

// replaces the arena's design (taking ownership of replacement)
static void install_design(arena *a, design *replacement) {
  int modcount = a->design.modcount;
  if (a->world)
    free_world(a->world, &a->design);
  design *old_design = (design *)malloc(sizeof(design));
  *old_design = a->design;
  free_design(old_design);
  a->design = *replacement;
  free(replacement);
  // the hit test refreshes when the count differs from the one it last saw
  a->design.modcount = modcount + 1;
  a->world = gen_world(&a->design);
  a->hover_joint = nullptr;
  a->hover_block = nullptr;
  a->new_block = nullptr;
  a->move_orig_joint = nullptr;
  a->move_orig_block = nullptr;
  a->state = STATE_NORMAL;
}

// the editor state a chain of edits starts from (panning moves the view, so a
// chain must not inherit the previous chain's)
static void reset_editor_view(arena *a) {
  a->view.x = 0;
  a->view.y = 0;
  a->view.scale = 0.5f;
}

static void to_pixel(arena *a, double world_x, double world_y, int *pixel_x,
                     int *pixel_y) {
  *pixel_x = (int)(((world_x - a->view.x) / a->view.scale + a->view.width) / 2);
  *pixel_y =
      (int)(((world_y - a->view.y) / a->view.scale + a->view.height) / 2);
}

struct edit_rng {
  uint64_t state;
  uint64_t next() {
    state = state * 6364136223846793005ull + 1442695040888963407ull;
    return state >> 20;
  }
  double range(double lo, double hi) {
    return lo + (hi - lo) * (double)(next() % 100000) / 100000.0;
  }
};

// the joint at position (pick modulo the joint count) of the design's list
static joint *nth_joint(design *d, uint64_t pick) {
  int count = 0;
  for (joint *j = d->joints.head; j; j = j->next)
    count++;
  if (count == 0)
    return nullptr;
  int index = (int)(pick % count);
  joint *j = d->joints.head;
  while (index-- > 0)
    j = j->next;
  return j;
}

static block *nth_block(design *d, uint64_t pick) {
  int count = 0;
  for (block *b = d->design_blocks.head; b; b = b->next)
    count++;
  if (count == 0)
    return nullptr;
  int index = (int)(pick % count);
  block *b = d->design_blocks.head;
  while (index-- > 0)
    b = b->next;
  return b;
}

// a point to start an edit at: an existing joint, a block, or open ground.
// Always four draws, so the same seed makes the same choices in any design.
static void pick_point(arena *a, edit_rng &rng, double *x, double *y) {
  uint64_t kind = rng.next() % 10, pick = rng.next();
  *x = rng.range(-300, 300); // open ground, unless a joint or block is chosen
  *y = rng.range(-300, 300);
  if (kind < 5) {
    if (joint *j = nth_joint(&a->design, pick)) {
      *x = j->x;
      *y = j->y;
    }
  } else if (kind < 8) {
    if (block *b = nth_block(&a->design, pick)) {
      shell center;
      get_shell(&center, &b->shape);
      *x = center.x;
      *y = center.y;
    }
  }
}

// The editor attaches a rod end only to a joint close under the cursor, but
// loading snaps a rod end to any joint of a block the rod is attached to
// within 10 units. So a rod with one end on a block and the other end left
// free within 10 units of another joint of that block can't be saved: it
// would load with that end attached. That's a limit of the file format and
// the editor's attach radius, independent of #59, so such designs are skipped.
static bool near_block_joint(block *other, joint *end) {
  joint *block_joints[MAX_BLOCK_JOINTS];
  int count = get_block_joints(other, block_joints);
  for (int i = 0; i < count; i++) {
    joint *candidate = block_joints[i];
    if (!candidate || candidate == end)
      continue;
    double dx = candidate->x - end->x, dy = candidate->y - end->y;
    if (dx * dx + dy * dy <= 100.0)
      return true;
  }
  return false;
}

static bool loader_would_snap(design *d) {
  for (block *rod = d->design_blocks.head; rod; rod = rod->next) {
    if (rod->shape.type != SHAPE_ROD)
      continue;
    joint *ends[2] = {rod->shape.rod.from, rod->shape.rod.to};
    for (joint *free_end : ends) {
      // blocks the rod is attached to through either of its ends
      for (joint *attached_end : ends) {
        block *generator = attached_end->gen;
        if (generator && generator != rod &&
            near_block_joint(generator, free_end))
          return true;
        for (attach_node *node = attached_end->att.head; node;
             node = node->next)
          if (node->block != rod && near_block_joint(node->block, free_end))
            return true;
      }
    }
  }
  return false;
}

enum edit_op { OP_ROD, OP_WHEEL, OP_MOVE, OP_DELETE, OP_COUNT };

// press `key` to choose a tool, then drag from one pixel to another
static void drag_with_tool(arena *a, int key, int from_x, int from_y, int to_x,
                           int to_y) {
  press(a, key);
  move(a, from_x, from_y);
  frame(a);
  mouse_down(a);
  move(a, to_x, to_y);
  mouse_up(a);
}

static void click_delete(arena *a, int x, int y) {
  arena_key_down_event(a, KEY_CTRL);
  move(a, x, y);
  frame(a);
  mouse_down(a);
  mouse_up(a);
  arena_key_up_event(a, KEY_CTRL);
}

static void apply_edit(arena *a, edit_rng &rng) {
  // editor state that isn't part of the design (which joint was hovered, the
  // sticky hit-test candidates) must not decide what an edit does
  a->hover_joint = nullptr;
  a->hover_block = nullptr;
  a->design.modcount++;
  edit_op op = (edit_op)(rng.next() % OP_COUNT);
  double x, y;
  pick_point(a, rng, &x, &y);
  double drag_x = rng.range(-90, 90), drag_y = rng.range(-90, 90);
  if (getenv("EDIT_TRACE")) {
    static const char *const NAMES[] = {"rod", "wheel", "move", "delete"};
    printf("  edit: %s at (%.1f, %.1f) by (%.1f, %.1f)\n", NAMES[op], x, y,
           drag_x, drag_y);
  }
  int from_x, from_y, to_x, to_y;
  to_pixel(a, x, y, &from_x, &from_y);
  to_pixel(a, x + drag_x, y + drag_y, &to_x, &to_y);
  switch (op) {
  case OP_ROD:
    drag_with_tool(a, KEY_R, from_x, from_y, to_x, to_y);
    break;
  case OP_WHEEL:
    drag_with_tool(a, KEY_U, from_x, from_y, to_x, to_y);
    break;
  case OP_MOVE:
    drag_with_tool(a, KEY_M, from_x, from_y, to_x, to_y);
    break;
  case OP_DELETE:
    click_delete(a, from_x, from_y);
    break;
  case OP_COUNT:
    break;
  }
  frame(a);
}

struct edit_base {
  const char *name;
  const char *file; // null: the built-in fixture
};

static const edit_base EDIT_BASES[] = {
    {"jointed fixture", nullptr},
    {"D12729426", "test/designs/D12729426.xml"},
    {"D12707965", "test/designs/D12707965.xml"},
};

static design *load_edit_base(const edit_base &base) {
  if (!base.file)
    return load_xml_design(JOINTED_XML, sizeof(JOINTED_XML) - 1);
  std::string xml = read_file(base.file);
  return load_xml_design(xml.data(), xml.size());
}

static int same_design(design *first, design *second, const char *what,
                       int seed, int step) {
  if (diff_designs(first, second) != 0) {
    printf("%s (seed %d, edit %d): designs differ\n", what, seed, step);
    return 1;
  }
  return 0;
}

// EDIT_SEEDS=n and EDIT_STEPS=n search harder than the default, for local runs
static int env_int(const char *name, int fallback) {
  const char *value = getenv(name);
  return value ? atoi(value) : fallback;
}

// N changes nothing in a design the editor produced
static int edit_save_is_fixed(arena *a) {
  init(a);
  int res = 0;
  int unsavable_seen = 0;
  for (const edit_base &base : EDIT_BASES) {
    for (int seed = 1; seed <= env_int("EDIT_SEEDS", 12) && !res; seed++) {
      reset_editor_view(a);
      install_design(a, load_edit_base(base));
      if (getenv("EDIT_TRACE"))
        printf("== %s seed %d\n", base.name, seed);
      edit_rng rng = {(uint64_t)seed * 7919};
      for (int step = 1; step <= env_int("EDIT_STEPS", 6) && !res; step++) {
        apply_edit(a, rng);
        design *edited = clean_copy_design(&a->design);
        // the check that warns on save only fails for designs the test
        // already knows the loader can change (its rule is a cautious one, so
        // it may also flag designs that do round trip)
        bool snaps = loader_would_snap(edited);
        bool round_trips = design_round_trips(edited);
        if (!round_trips && !snaps) {
          printf("%s (seed %d, edit %d): design_round_trips fails for a "
                 "design that doesn't snap\n",
                 base.name, seed, step);
          res = 1;
        }
        if (snaps) {
          if (!round_trips)
            unsavable_seen++;
          free_design(edited);
          break;
        }
        design *reloaded = save_and_load(edited);
        res |= same_design(edited, reloaded, base.name, seed, step);
        if (!res && saved_text(edited) != saved_text(reloaded)) {
          printf("%s (seed %d, edit %d): saving again gave different text\n",
                 base.name, seed, step);
          res = 1;
        }
        free_design(reloaded);
        free_design(edited);
      }
    }
  }
  if (getenv("EDIT_TRACE"))
    printf("designs the file format can't hold: %d\n", unsavable_seen);
  return res;
}

// Runs `edits` edits from the base design, doing a save and load before edit
// number `save_load_at` (0-based; `edits` means after the last one; -1 never).
// A copy of the design after each edit goes into `snapshots` if given. Returns
// the final design, or null if an edit made a design the format can't hold.
static design *run_chain(arena *a, const edit_base &base, int seed, int edits,
                         int save_load_at,
                         std::vector<design *> *snapshots = nullptr) {
  reset_editor_view(a);
  install_design(a, load_edit_base(base));
  edit_rng rng = {(uint64_t)seed * 104729};
  for (int step = 0; step <= edits; step++) {
    if (step == save_load_at) {
      design *before = clean_copy_design(&a->design);
      install_design(a, save_and_load(before));
      free_design(before);
    }
    if (step < edits) {
      apply_edit(a, rng);
      if (snapshots)
        snapshots->push_back(clean_copy_design(&a->design));
      if (loader_would_snap(&a->design))
        return nullptr;
    }
  }
  return clean_copy_design(&a->design);
}

static void free_designs(std::vector<design *> &designs) {
  for (design *d : designs)
    free_design(d);
  designs.clear();
}

static bool designs_differ_quietly(design *first, design *second) {
  quiet_diffs = true;
  bool differ = diff_designs(first, second) != 0;
  quiet_diffs = false;
  return differ;
}

// prints the first edit after which the two chains' designs differ
static void report_first_difference(std::vector<design *> &plain,
                                    std::vector<design *> &with_save_load,
                                    int save_load_at) {
  for (size_t i = 0; i < plain.size() && i < with_save_load.size(); i++) {
    if (designs_differ_quietly(plain[i], with_save_load[i])) {
      printf("first difference after edit %zu, save/load at %d\n", i,
             save_load_at);
      diff_designs(plain[i], with_save_load[i]);
      return;
    }
  }
}

// the chains of the diagram: the end result doesn't depend on where, or
// whether, a save and load happened
static int edit_save_commutes(arena *a) {
  init(a);
  int res = 0;
  const int EDITS = env_int("EDIT_STEPS", 4);
  for (const edit_base &base : EDIT_BASES) {
    for (int seed = 1; seed <= env_int("EDIT_SEEDS", 8) && !res; seed++) {
      std::vector<design *> plain_snapshots;
      design *plain = run_chain(a, base, seed, EDITS, -1, &plain_snapshots);
      for (int at = 0; at <= EDITS && !res; at++) {
        std::vector<design *> snapshots;
        design *with = run_chain(a, base, seed, EDITS, at, &snapshots);
        if (plain && with && designs_differ_quietly(plain, with))
          report_first_difference(plain_snapshots, snapshots, at);
        if (!plain != !with) {
          printf("%s (seed %d, at %d): only one chain was skipped\n", base.name,
                 seed, at);
          res = 1;
        } else if (plain) {
          res |= same_design(plain, with, base.name, seed, at);
        }
        free_designs(snapshots);
        if (with)
          free_design(with);
      }
      free_designs(plain_snapshots);
      if (plain)
        free_design(plain);
    }
  }
  return res;
}

// #230: a rod with its second end on a block and its first end left free 8
// units from another joint of that block can't be saved: loading attaches the
// first end and drops the second. (With the free end second, the loader leaves
// it alone because both ends are on the same block.) The
// check behind the save warning has to see that, and has to pass the same
// design before the end is dragged there.
// Edits the arena's design into the #230 design described above and returns a
// copy of it, or null if the editor didn't do what was expected.
static design *draw_unsavable_design(arena *a) {
  // Draw a rod from the open to one corner of the jointed rectangle. The rod
  // is saved with its free end first, and when both ends find a joint on
  // loading the loader drops the second, so it is the free first end that
  // matters here.
  block *box = nullptr;
  for (block *b = a->design.design_blocks.head; b; b = b->next)
    if (b->shape.type == SHAPE_BOX)
      box = b;
  joint *corner = box->shape.box.corners[1];
  joint *other_corner = box->shape.box.corners[3];
  int from_x, from_y, to_x, to_y;
  to_pixel(a, corner->x + 150, corner->y - 40, &from_x, &from_y);
  to_pixel(a, corner->x, corner->y, &to_x, &to_y);
  drag_with_tool(a, KEY_R, from_x, from_y, to_x, to_y);
  frame(a);
  block *rod = a->design.design_blocks.head;
  while (rod->next)
    rod = rod->next;
  if (rod->shape.type != SHAPE_ROD || rod->shape.rod.to != corner) {
    printf("expected a new rod ending at the corner\n");
    return nullptr;
  }
  joint *free_end = rod->shape.rod.from;
  // drag the free end to 8 units from the opposite corner, another joint of
  // the rectangle
  to_pixel(a, free_end->x, free_end->y, &from_x, &from_y);
  to_pixel(a, other_corner->x + 8, other_corner->y, &to_x, &to_y);
  drag_with_tool(a, KEY_M, from_x, from_y, to_x, to_y);
  frame(a);
  return clean_copy_design(&a->design);
}

static int unsavable_design_is_detected(arena *a) {
  init(a);
  reset_editor_view(a);
  install_design(a, load_xml_design(JOINTED_XML, sizeof(JOINTED_XML) - 1));
  int res = 0;
  if (!design_round_trips(&a->design)) {
    printf("the fixture should round trip\n");
    res = 1;
  }
  design *edited = draw_unsavable_design(a);
  if (!edited)
    return 1;
  design *reloaded = save_and_load(edited);
  if (!loader_would_snap(edited) ||
      diff_designs(edited, reloaded, nullptr) == 0) {
    printf("the dragged design should load back differently\n");
    res = 1;
  }
  if (design_round_trips(edited)) {
    printf("design_round_trips should fail for it\n");
    res = 1;
  }
  free_design(reloaded);
  free_design(edited);
  return res;
}

// ---- the binary design file (#179) ----
//
// The online format can't hold every design (the loader snaps and drops
// things), so the tests above skip the designs where that happens. The local
// file refers to joints by index, so it has to hold every design the editor
// can make: the tests below skip nothing.

// design -> file -> design. Returns null and says why if the file can't be
// written or read, or if writing the result gives different bytes.
static design *file_round_trip(design *d, const char *what) {
  char err[FCD_ERR_MAX];
  size_t len = 0, len2 = 0;
  uint8_t *bytes = design_to_fcd(d, &len, err);
  if (!bytes) {
    printf("%s: can't write the file: %s\n", what, err);
    return nullptr;
  }
  design *back = design_from_fcd(bytes, len, err);
  if (!back) {
    printf("%s: can't read the file back: %s\n", what, err);
  } else {
    uint8_t *again = design_to_fcd(back, &len2, err);
    if (!again || len != len2 || memcmp(bytes, again, len) != 0) {
      printf("%s: writing the loaded design gave different bytes\n", what);
      free_design(back);
      back = nullptr;
    }
    free(again);
  }
  free(bytes);
  return back;
}

// design -> file -> design changes nothing, after every edit, including the
// designs the online format can't hold
static int edit_file_is_fixed(arena *a) {
  init(a);
  int res = 0;
  int online_unsavable_seen = 0;
  int designs = 0;
  for (const edit_base &base : EDIT_BASES) {
    for (int seed = 1; seed <= env_int("EDIT_SEEDS", 12) && !res; seed++) {
      reset_editor_view(a);
      install_design(a, load_edit_base(base));
      edit_rng rng = {(uint64_t)seed * 7919};
      for (int step = 1; step <= env_int("EDIT_STEPS", 6) && !res; step++) {
        apply_edit(a, rng);
        design *edited = clean_copy_design(&a->design);
        if (!design_round_trips(edited))
          online_unsavable_seen++;
        designs++;
        design *back = file_round_trip(edited, base.name);
        if (!back)
          res = 1;
        else
          res |= same_design(edited, back, base.name, seed, step);
        if (back)
          free_design(back);
        free_design(edited);
      }
    }
  }
  if (getenv("EDIT_TRACE"))
    printf("%d designs, %d the online format can't hold\n", designs,
           online_unsavable_seen);
  // The random edits rarely make a design the online format can't hold (none
  // in the default search); unsavable_design_fits_in_file covers one that is.
  return res;
}

// as run_chain, but saving and loading goes through the file, and no design is
// skipped. Null means the file could not hold a design.
static design *run_file_chain(arena *a, const edit_base &base, int seed,
                              int edits, int save_load_at,
                              std::vector<design *> *snapshots = nullptr) {
  reset_editor_view(a);
  install_design(a, load_edit_base(base));
  edit_rng rng = {(uint64_t)seed * 104729};
  for (int step = 0; step <= edits; step++) {
    if (step == save_load_at) {
      design *before = clean_copy_design(&a->design);
      design *back = file_round_trip(before, base.name);
      free_design(before);
      if (!back)
        return nullptr;
      install_design(a, back);
    }
    if (step < edits) {
      apply_edit(a, rng);
      if (snapshots)
        snapshots->push_back(clean_copy_design(&a->design));
    }
  }
  return clean_copy_design(&a->design);
}

// the end result of editing doesn't depend on where, or whether, the design
// went through a file
static int edit_file_commutes(arena *a) {
  init(a);
  int res = 0;
  const int EDITS = env_int("EDIT_STEPS", 4);
  for (const edit_base &base : EDIT_BASES) {
    for (int seed = 1; seed <= env_int("EDIT_SEEDS", 8) && !res; seed++) {
      std::vector<design *> plain_snapshots;
      design *plain =
          run_file_chain(a, base, seed, EDITS, -1, &plain_snapshots);
      for (int at = 0; at <= EDITS && !res; at++) {
        std::vector<design *> snapshots;
        design *with = run_file_chain(a, base, seed, EDITS, at, &snapshots);
        if (!plain || !with) {
          printf("%s (seed %d, at %d): the file could not hold a design\n",
                 base.name, seed, at);
          res = 1;
        } else {
          if (designs_differ_quietly(plain, with))
            report_first_difference(plain_snapshots, snapshots, at);
          res |= same_design(plain, with, base.name, seed, at);
        }
        free_designs(snapshots);
        if (with)
          free_design(with);
      }
      free_designs(plain_snapshots);
      if (plain)
        free_design(plain);
    }
  }
  return res;
}

// the design of #230, which the online format can't hold, is held by the file
static int unsavable_design_fits_in_file(arena *a) {
  init(a);
  reset_editor_view(a);
  install_design(a, load_xml_design(JOINTED_XML, sizeof(JOINTED_XML) - 1));
  design *edited = draw_unsavable_design(a);
  if (!edited)
    return 1;
  int res = 0;
  if (!loader_would_snap(edited) || design_round_trips(edited)) {
    printf("the design should be one the online format can't hold\n");
    res = 1;
  }
  design *back = file_round_trip(edited, "unsavable design");
  if (!back)
    res = 1;
  else {
    res |= same_design(edited, back, "unsavable design", 0, 0);
    free_design(back);
  }
  free_design(edited);
  return res;
}

static int expect_fcd_write_fails(design *d, const char *substr,
                                  const char *label) {
  char err[FCD_ERR_MAX];
  size_t len = 0;
  uint8_t *bytes = design_to_fcd(d, &len, err);
  if (bytes) {
    free(bytes);
    printf("%s: expected design_to_fcd to fail\n", label);
    return 1;
  }
  if (strstr(err, substr) == nullptr) {
    printf("%s: expected error containing '%s', got '%s'\n", label, substr,
           err);
    return 1;
  }
  return 0;
}

static block *find_block_by_shape(design *d, enum shape_type t) {
  for (block *b = d->design_blocks.head; b != nullptr; b = b->next) {
    if (b->shape.type == t)
      return b;
  }
  return nullptr;
}

// design_to_fcd refuses invalid in-memory designs cleanly instead of writing
// corrupt or unreadable files (#240, #243)
static int fcd_writer_rejects_bad_designs(arena *a) {
  (void)a;
  int res = 0;

  // 1. NULL joint reference
  {
    design *d = load_shapes_design();
    block *rb = find_block_by_shape(d, SHAPE_ROD);
    joint *saved = rb->shape.rod.from;
    rb->shape.rod.from = nullptr;
    res |= expect_fcd_write_fails(d, "not in the design", "null joint ref");
    rb->shape.rod.from = saved;
    free_design(d);
  }
  // 2. Joint pointer not belonging to design->joints
  {
    design *d = load_shapes_design();
    block *rb = find_block_by_shape(d, SHAPE_ROD);
    joint *orphan = new_joint(nullptr, 0.0, 0.0);
    joint *saved = rb->shape.rod.from;
    rb->shape.rod.from = orphan;
    res |= expect_fcd_write_fails(d, "not in the design", "orphan joint ref");
    rb->shape.rod.from = saved;
    free(orphan);
    free_design(d);
  }
  // 3. Invalid rod width
  {
    design *d = load_shapes_design();
    find_block_by_shape(d, SHAPE_ROD)->shape.rod.width = 6.0;
    res |= expect_fcd_write_fails(d, "solid nor water", "bad rod width");
    free_design(d);
  }
  // 4. Invalid wheel spin
  {
    design *d = load_shapes_design();
    find_block_by_shape(d, SHAPE_WHEEL)->shape.wheel.spin = 1;
    res |= expect_fcd_write_fails(d, "unknown spin", "bad wheel spin");
    free_design(d);
  }
  // 5. Unknown player block shape
  {
    design *d = load_shapes_design();
    block *rb = find_block_by_shape(d, SHAPE_ROD);
    rb->shape.type = SHAPE_RECT;
    res |= expect_fcd_write_fails(d, "unknown shape", "bad player shape");
    rb->shape.type = SHAPE_ROD;
    free_design(d);
  }
  // 6. Unknown level block shape and unknown level block material
  {
    design *d = load_shapes_design();
    block *lb = (block *)calloc(1, sizeof *lb);
    lb->material = &static_env_material;
    lb->shape.type = SHAPE_ROD;
    append_block(&d->level_blocks, lb);
    res |= expect_fcd_write_fails(d, "unknown shape", "bad level shape");
    lb->shape.type = SHAPE_RECT;
    lb->material = &solid_material;
    res |= expect_fcd_write_fails(d, "unknown material", "bad level material");
    free_design(d);
  }
  // 7. Non-finite coordinates (INFINITY and NAN)
  {
    design *d = load_shapes_design();
    block *wb = find_block_by_shape(d, SHAPE_WHEEL);
    wb->shape.wheel.radius = INFINITY;
    res |= expect_fcd_write_fails(d, "not finite", "inf radius");
    wb->shape.wheel.radius = NAN;
    res |= expect_fcd_write_fails(d, "not finite", "nan radius");
    free_design(d);
  }
  // 8. Unused joint
  {
    design *d = load_shapes_design();
    append_joint(&d->joints, new_joint(nullptr, 1.0, 2.0));
    res |= expect_fcd_write_fails(d, "used by nothing", "unused joint");
    free_design(d);
  }
  // 9. Joint owned twice within a block
  {
    design *d = load_shapes_design();
    block *bb = find_block_by_shape(d, SHAPE_BOX);
    joint *saved = bb->shape.box.corners[0];
    bb->shape.box.corners[0] = bb->shape.box.center;
    res |= expect_fcd_write_fails(d, "owned twice", "double-owned joint");
    bb->shape.box.corners[0] = saved;
    free_design(d);
  }
  // 10. All remaining put_ref error paths (box center/corner, rod to, wheel
  // center/spoke/inner)
  {
    design *d = load_shapes_design();
    block *bb = find_block_by_shape(d, SHAPE_BOX);
    joint *saved = bb->shape.box.center;
    bb->shape.box.center = nullptr;
    res |= expect_fcd_write_fails(d, "not in the design", "null box center");
    bb->shape.box.center = saved;
    saved = bb->shape.box.corners[2];
    bb->shape.box.corners[2] = nullptr;
    res |= expect_fcd_write_fails(d, "not in the design", "null box corner");
    bb->shape.box.corners[2] = saved;

    block *rb = find_block_by_shape(d, SHAPE_ROD);
    saved = rb->shape.rod.to;
    rb->shape.rod.to = nullptr;
    res |= expect_fcd_write_fails(d, "not in the design", "null rod to");
    rb->shape.rod.to = saved;

    block *wb = find_block_by_shape(d, SHAPE_WHEEL);
    saved = wb->shape.wheel.center;
    wb->shape.wheel.center = nullptr;
    res |= expect_fcd_write_fails(d, "not in the design", "null wheel center");
    wb->shape.wheel.center = saved;
    saved = wb->shape.wheel.spokes[1];
    wb->shape.wheel.spokes[1] = nullptr;
    res |= expect_fcd_write_fails(d, "not in the design", "null wheel spoke");
    wb->shape.wheel.spokes[1] = saved;

    joint *orphan = new_joint(nullptr, 0.0, 0.0);
    saved = wb->shape.wheel.inner[2];
    wb->shape.wheel.inner[2] = orphan;
    res |= expect_fcd_write_fails(d, "not in the design", "orphan wheel inner");
    wb->shape.wheel.inner[2] = saved;
    free(orphan);
    free_design(d);
  }
  // 11. Wheel inner/radius mismatch and partially-NULL inner joints
  {
    design *d = load_shapes_design();
    block *wb = find_block_by_shape(d, SHAPE_WHEEL);
    double saved_r = wb->shape.wheel.radius;
    wb->shape.wheel.radius = 10.0; // still has inner joints from SHAPES_XML
    res |= expect_fcd_write_fails(d, "match its radius", "inner mismatch");
    wb->shape.wheel.radius = saved_r;
    joint *saved_inner0 = wb->shape.wheel.inner[0];
    wb->shape.wheel.inner[0] = nullptr;
    res |= expect_fcd_write_fails(d, "partially missing", "partial inner 0");
    wb->shape.wheel.inner[0] = saved_inner0;
    joint *saved_inner3 = wb->shape.wheel.inner[3];
    wb->shape.wheel.inner[3] = nullptr;
    res |= expect_fcd_write_fails(d, "partially missing", "partial inner 3");
    wb->shape.wheel.inner[3] = saved_inner3;
    free_design(d);
  }
  return res;
}

// #262: hiding the UI must block clicks immediately (even before the next
// frame clears ui_buttons), stop regenerating buttons until unhidden, and
// toggle via Shift+H on native builds while ignoring Ctrl+Shift+H or bare H.
static int ui_hide_all_blocks_clicks_and_toggles(arena *a) {
  init(a);
  ui_buttons_init(a);
  set_ui_hide_all_flag(0);
  regenerate_ui_buttons(a);

  // Baseline: toolbar toggle button at (75, vh) -> cursor_y = 5 -> cy = vh - 5
  move(a, 75, 5);
  if (!arena_mouse_click_button(a) || !a->ui_toolbar_opened) {
    printf("expected toolbar button click when UI is visible\n");
    return 1;
  }
  a->ui_toolbar_opened = false;
  regenerate_ui_buttons(a);

  // Hiding blocks clicks immediately before regenerate_ui_buttons runs.
  set_ui_hide_all_flag(1);
  move(a, 75, 5);
  if (arena_mouse_click_button(a) || a->ui_toolbar_opened) {
    printf("hidden UI intercepted stale button click before frame redraw\n");
    set_ui_hide_all_flag(0);
    return 1;
  }

  // Click over Start/Stop button area (30, vh - 30 -> cursor_y = 30) should
  // pass through to the build area instead of starting simulation.
  press(a, KEY_R);
  move(a, 30, 30);
  arena_mouse_button_down_event(a, 1);
  if (is_running(a) || a->state != STATE_NEW_ROD) {
    printf("expected click under hidden Start button to draw a rod\n");
    set_ui_hide_all_flag(0);
    return 1;
  }
  move(a, 80, 30);
  mouse_up(a);

  // After regenerate_ui_buttons, hidden UI remains unclickable.
  regenerate_ui_buttons(a);
  move(a, 75, 5);
  if (arena_mouse_click_button(a) || a->ui_toolbar_opened) {
    printf("hidden UI intercepted button click after regenerate\n");
    set_ui_hide_all_flag(0);
    return 1;
  }

  // Unhiding before regenerate_ui_buttons still has empty buttons until frame.
  set_ui_hide_all_flag(0);
  if (arena_mouse_click_button(a)) {
    printf("expected no click before regenerate_ui_buttons rebuilds buttons\n");
    return 1;
  }
  regenerate_ui_buttons(a);
  if (!arena_mouse_click_button(a) || !a->ui_toolbar_opened) {
    printf("expected toolbar button click after unhiding and regenerating\n");
    return 1;
  }

  // Native Shift+H toggle and modifier filtering.
  press(a, KEY_H);
  if (ui_hide_all) {
    printf("bare H should not toggle ui_hide_all\n");
    set_ui_hide_all_flag(0);
    return 1;
  }
  arena_key_down_event(a, KEY_CTRL);
  arena_key_down_event(a, KEY_SHIFT);
  press(a, KEY_H);
  arena_key_up_event(a, KEY_SHIFT);
  arena_key_up_event(a, KEY_CTRL);
  if (ui_hide_all) {
    printf("Ctrl+Shift+H should not toggle ui_hide_all\n");
    set_ui_hide_all_flag(0);
    return 1;
  }
  arena_key_down_event(a, KEY_SHIFT);
  press(a, KEY_H);
  arena_key_up_event(a, KEY_SHIFT);
  if (!ui_hide_all) {
    printf("Shift+H should enable ui_hide_all\n");
    set_ui_hide_all_flag(0);
    return 1;
  }
  arena_key_down_event(a, KEY_SHIFT);
  press(a, KEY_H);
  arena_key_up_event(a, KEY_SHIFT);
  if (ui_hide_all) {
    printf("second Shift+H should disable ui_hide_all\n");
    set_ui_hide_all_flag(0);
    return 1;
  }

  set_ui_hide_all_flag(0);
  return 0;
}

static const char BLEAP_TARGET_FILTER_XML[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?><retrieveLevel><level>"
    "<levelBlocks>"
    // 1. StaticRectangle matching build size: must NOT become leap target
    "<StaticRectangle><rotation>0</rotation>"
    "<position><x>50</x><y>0</y></position>"
    "<width>200</width><height>200</height></StaticRectangle>"
    // 2. Rotated DynamicRectangle matching build size: must NOT become target
    "<DynamicRectangle><rotation>0.1</rotation>"
    "<position><x>150</x><y>0</y></position>"
    "<width>200</width><height>200</height></DynamicRectangle>"
    // 3. Wrong-size DynamicRectangle: must NOT become target
    "<DynamicRectangle><rotation>0</rotation>"
    "<position><x>250</x><y>0</y></position>"
    "<width>200</width><height>180</height></DynamicRectangle>"
    // 4. Zero-offset DynamicRectangle at build center: skipped (keeps physics)
    "<DynamicRectangle><rotation>0</rotation>"
    "<position><x>0</x><y>0</y></position>"
    "<width>200</width><height>200</height></DynamicRectangle>"
    // 5. First valid leap target at (500, -100)
    "<DynamicRectangle><rotation>0</rotation>"
    "<position><x>500</x><y>-100</y></position>"
    "<width>200</width><height>200</height></DynamicRectangle>"
    // 6. Second valid DynamicRectangle: remains normal dynamic level block
    "<DynamicRectangle><rotation>0</rotation>"
    "<position><x>800</x><y>0</y></position>"
    "<width>200</width><height>200</height></DynamicRectangle>"
    "</levelBlocks><playerBlocks></playerBlocks>"
    "<start><position><x>0</x><y>0</y></position>"
    "<width>200</width><height>200</height></start>"
    "<end><position><x>-400</x><y>120</y></position>"
    "<width>100</width><height>100</height></end>"
    "</level><levelId>1</levelId></retrieveLevel>";

static const char BLEAP_SIM_XML[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?><retrieveLevel><level>"
    "<levelBlocks>"
    // Build-area floor: top at y = 40, spans x in [-100, 200]
    "<StaticRectangle><rotation>0</rotation>"
    "<position><x>50</x><y>50</y></position>"
    "<width>300</width><height>20</height></StaticRectangle>"
    // Landing catch shelf under wheel 2's post-leap pose: top at y = -60
    "<StaticRectangle><rotation>0</rotation>"
    "<position><x>600</x><y>-50</y></position>"
    "<width>120</width><height>20</height></StaticRectangle>"
    // Leap target at (500, -100) -> leap_dx = 500, leap_dy = -100
    "<DynamicRectangle><rotation>0</rotation>"
    "<position><x>500</x><y>-100</y></position>"
    "<width>200</width><height>200</height></DynamicRectangle>"
    "</levelBlocks><playerBlocks>"
    // Wheel 1 rests on build floor at (0, 20); leaps into open air (500, -80)
    "<NoSpinWheel><rotation>0</rotation>"
    "<position><x>0</x><y>20</y></position>"
    "<width>40</width><height>40</height></NoSpinWheel>"
    // Wheel 2 rests on build floor at (100, 20); leaps onto catch shelf
    "<NoSpinWheel><rotation>0</rotation>"
    "<position><x>100</x><y>20</y></position>"
    "<width>40</width><height>40</height></NoSpinWheel>"
    // Goal box starts above goal area so wheels settle & sleep before leap
    "<JointedDynamicRectangle><rotation>0</rotation>"
    "<position><x>-400</x><y>-140</y></position>"
    "<width>20</width><height>20</height>"
    "<goalBlock>true</goalBlock></JointedDynamicRectangle>"
    "</playerBlocks>"
    "<start><position><x>0</x><y>0</y></position>"
    "<width>200</width><height>200</height></start>"
    "<end><position><x>-400</x><y>120</y></position>"
    "<width>100</width><height>100</height></end>"
    "</level><levelId>1</levelId></retrieveLevel>";

static const char BLEAP_FROZEN_WEIGHT_XML[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?><retrieveLevel><level>"
    "<levelBlocks>"
    "<DynamicRectangle><rotation>0</rotation>"
    "<position><x>500</x><y>-100</y></position>"
    "<width>200</width><height>200</height></DynamicRectangle>"
    "</levelBlocks><playerBlocks>"
    "<NoSpinWheel id=\"1\"><rotation>0</rotation>"
    "<position><x>0</x><y>0</y></position>"
    "<width>40</width><height>40</height></NoSpinWheel>"
    "<NoSpinWheel id=\"2\"><rotation>0</rotation>"
    "<position><x>0</x><y>100</y></position>"
    "<width>40</width><height>40</height></NoSpinWheel>"
    "<SolidRod id=\"3\"><rotation>1.5707963267948966</rotation>"
    "<position><x>0</x><y>50</y></position>"
    "<width>100</width><height>8</height>"
    "<joints><jointedTo>1</jointedTo><jointedTo>2</jointedTo></joints>"
    "</SolidRod>"
    "<JointedDynamicRectangle id=\"4\"><rotation>0</rotation>"
    "<position><x>-400</x><y>0</y></position>"
    "<width>20</width><height>20</height>"
    "<goalBlock>true</goalBlock></JointedDynamicRectangle>"
    "</playerBlocks>"
    "<start><position><x>0</x><y>0</y></position>"
    "<width>200</width><height>200</height></start>"
    "<end><position><x>-400</x><y>0</y></position>"
    "<width>100</width><height>100</height></end>"
    "</level><levelId>1</levelId></retrieveLevel>";

static int check_leap_metadata(design *d, const char *label) {
  if (!is_design_leaping(d) || d->leap_dx != 500.0 || d->leap_dy != -100.0) {
    printf("%s: unexpected leap offset (%g, %g)\n", label, d->leap_dx,
           d->leap_dy);
    return 1;
  }
  int target_count = 0;
  int idx = 0;
  int target_idx = -1;
  for (block *b = d->level_blocks.head; b != nullptr; b = b->next, idx++) {
    if (b->is_leap_target) {
      target_count++;
      target_idx = idx;
    }
  }
  if (target_count != 1 || target_idx != 4) {
    printf(
        "%s: expected only level block #4 as leap target (count=%d idx=%d)\n",
        label, target_count, target_idx);
    return 1;
  }
  b2World *w = gen_world(d);
  idx = 0;
  int body_mismatch = 0;
  for (block *b = d->level_blocks.head; b != nullptr; b = b->next, idx++) {
    bool want_body = idx != 4;
    if ((b->body != nullptr) != want_body) {
      printf("%s: level block #%d body presence=%d want=%d\n", label, idx,
             b->body != nullptr, want_body);
      body_mismatch = 1;
    }
  }
  free_world(w, d);
  return body_mismatch;
}

// #270 QA: verify leap target selection/resets, .fcd & XML preservation,
// leap_preview_mode initialization & cycling, sleeping-body wake, and
// immediate shape/broadphase synchronization on leap.
static int bleap_target_and_apply_leap(arena *a) {
  // 1. Target detection, gen_world omission, clean_copy, XML, .fcd round-trip
  design *filtered = load_xml_design(BLEAP_TARGET_FILTER_XML,
                                     sizeof(BLEAP_TARGET_FILTER_XML) - 1);
  if (check_leap_metadata(filtered, "xml")) {
    free_design(filtered);
    return 1;
  }

  design *copied = clean_copy_design(filtered);
  if (check_leap_metadata(copied, "clean_copy")) {
    free_design(copied);
    free_design(filtered);
    return 1;
  }
  free_design(copied);

  design *xml_rt = save_and_load(filtered);
  if (check_leap_metadata(xml_rt, "xml_roundtrip")) {
    free_design(xml_rt);
    free_design(filtered);
    return 1;
  }
  free_design(xml_rt);

  size_t fcd_len = 0;
  char fcd_err[FCD_ERR_MAX] = {0};
  uint8_t *fcd_bytes = design_to_fcd(filtered, &fcd_len, fcd_err);
  if (!fcd_bytes) {
    printf("design_to_fcd failed: %s\n", fcd_err);
    free_design(filtered);
    return 1;
  }
  design *fcd_rt = design_from_fcd(fcd_bytes, fcd_len, fcd_err);
  free(fcd_bytes);
  if (!fcd_rt) {
    printf("design_from_fcd failed: %s\n", fcd_err);
    free_design(filtered);
    return 1;
  }
  if (check_leap_metadata(fcd_rt, "fcd_roundtrip")) {
    free_design(fcd_rt);
    free_design(filtered);
    return 1;
  }
  free_design(fcd_rt);
  free_design(filtered);

  // Verify set_leap_attributes resets stale leap_dx/leap_dy on non-leap XML
  design stale = {};
  stale.leap_dx = 123.0;
  stale.leap_dy = -456.0;
  std::vector<char> non_leap_xml(LEVEL_XML, LEVEL_XML + strlen(LEVEL_XML));
  xml_level lvl;
  xml_parse(non_leap_xml.data(), (int)non_leap_xml.size(), &lvl);
  convert_xml(&lvl, &stale);
  xml_free(&lvl);
  bool stale_failed =
      stale.leap_dx != 0.0 || stale.leap_dy != 0.0 || is_design_leaping(&stale);
  // free_design expects heap-allocated struct design, free lists cleanly
  // instead
  design *stale_heap = (design *)calloc(1, sizeof(design));
  *stale_heap = stale;
  free_design(stale_heap);
  if (stale_failed) {
    printf("expected convert_xml/set_leap_attributes to reset stale leap "
           "vector\n");
    return 1;
  }

  // 2. arena_init initializes leap_preview_mode and KEY_B cycles all 4 modes
  a->leap_preview_mode = (leap_preview_mode_t)99;
  std::vector<char> sim_xml(BLEAP_SIM_XML,
                            BLEAP_SIM_XML + sizeof(BLEAP_SIM_XML) - 1);
  arena_init(a, 800, 800, sim_xml.data(), (int)sim_xml.size());
  if (a->leap_preview_mode != OPTION_ARROW) {
    printf(
        "expected arena_init to initialize leap_preview_mode=OPTION_ARROW\n");
    return 1;
  }
  const leap_preview_mode_t cycle[4] = {OPTION_SHADOW, OPTION_CURSOR,
                                        OPTION_NOTHING, OPTION_ARROW};
  for (int i = 0; i < 4; i++) {
    press(a, KEY_B);
    if (a->leap_preview_mode != cycle[i]) {
      printf("KEY_B step %d gave mode %d want %d\n", i,
             (int)a->leap_preview_mode, (int)cycle[i]);
      return 1;
    }
  }

  // 3. apply_leap simulation: wake sleeping bodies, sync shapes/broadphase,
  //    avoid phantom contact torque, collide at landing spot, and leap once
  block *wheel1 = a->design.design_blocks.head;
  block *wheel2 = wheel1 ? wheel1->next : nullptr;
  block *goal = wheel2 ? wheel2->next : nullptr;
  if (!wheel1 || !wheel2 || !goal || !goal->goal) {
    printf("unexpected BLEAP_SIM_XML block layout\n");
    return 1;
  }

  start_stop(a);
  bool saw_sleeping_wheels = false;
  bool leaped = false;
  for (int t = 0; t < 180; t++) {
    a->single_ticks_remaining = 1;
    tick_func(a);
    if (a->world->design_has_leaped) {
      leaped = true;
      break;
    }
    if (b2Body_IsSleeping(wheel1->body) && b2Body_IsSleeping(wheel2->body)) {
      saw_sleeping_wheels = true;
    }
  }
  if (!saw_sleeping_wheels) {
    printf("wheels did not fall asleep before leap trigger\n");
    return 1;
  }
  if (!leaped) {
    printf("expected goal entering goal_area to trigger leap\n");
    return 1;
  }

  if (b2Body_IsSleeping(wheel1->body) || b2Body_IsSleeping(wheel2->body)) {
    printf("expected sleeping player pieces to wake up on leap\n");
    return 1;
  }
  if (fabs(wheel1->body->m_position.x - 500.0) > 1.0 ||
      fabs(wheel1->body->m_position.y - (-80.0)) > 1.0) {
    printf("unexpected wheel1 post-leap pos (%g, %g)\n",
           wheel1->body->m_position.x, wheel1->body->m_position.y);
    return 1;
  }
  if (fabs(goal->body->m_position.x - (-400.0)) > 1.0) {
    printf("goal block should not leap (x=%g)\n", goal->body->m_position.x);
    return 1;
  }
  if (fabs(wheel1->body->m_shapeList->m_position.x -
           wheel1->body->m_position.x) > 1e-9 ||
      fabs(wheel1->body->m_shapeList->m_position.y -
           wheel1->body->m_position.y) > 1e-9) {
    printf("shape position was not synchronized immediately on leap\n");
    return 1;
  }

  double y1_after_leap = wheel1->body->m_position.y;
  for (int i = 0; i < 10; i++) {
    a->single_ticks_remaining = 1;
    tick_func(a);
  }
  double w1_fall = wheel1->body->m_position.y - y1_after_leap;
  if (w1_fall <= 15.0) {
    printf("expected woken wheel1 to fall in open air (dy=%g)\n", w1_fall);
    return 1;
  }
  if (fabs(wheel1->body->m_angularVelocity) > 0.01) {
    printf("unexpected post-leap angular velocity %g (stale contact?)\n",
           wheel1->body->m_angularVelocity);
    return 1;
  }
  if (fabs(wheel2->body->m_position.y - (-80.0)) > 1.0) {
    printf("expected wheel2 to be caught by landing shelf (y=%g)\n",
           wheel2->body->m_position.y);
    return 1;
  }
  if (fabs(wheel1->body->m_position.x - 500.0) > 1.0) {
    printf("design leaped more than once (x=%g)\n", wheel1->body->m_position.x);
    return 1;
  }

  // 4. Frozen (physics-barrier) counterweight stays attached & leaps with
  //    the rest of the contraption while preserving its frozen state
  design *fd = load_xml_design(BLEAP_FROZEN_WEIGHT_XML,
                               sizeof(BLEAP_FROZEN_WEIGHT_XML) - 1);
  b2World *fw = gen_world(fd);
  block *w_top = fd->design_blocks.head;
  block *w_weight = w_top ? w_top->next : nullptr;
  block *rod = w_weight ? w_weight->next : nullptr;
  block *f_goal = rod ? rod->next : nullptr;
  if (!w_top || !w_weight || !rod || !f_goal || !f_goal->goal) {
    printf("unexpected BLEAP_FROZEN_WEIGHT_XML layout\n");
    free_world(fw, fd);
    free_design(fd);
    return 1;
  }
  int joints_before = fw->m_jointCount;
  if (joints_before < 2) {
    printf("expected counterweight to be jointed (joints=%d)\n", joints_before);
    free_world(fw, fd);
    free_design(fd);
    return 1;
  }
  b2Body_Freeze(w_weight->body);
  if (!b2Body_IsFrozen(w_weight->body) ||
      w_weight->body->m_shapeList->m_proxyId != b2_nullProxy) {
    printf("expected b2Body_Freeze to freeze weight and drop proxy\n");
    free_world(fw, fd);
    free_design(fd);
    return 1;
  }
  step(fw);
  check_apply_leap(fw, fd);
  if (!fw->design_has_leaped || fabs(w_top->body->m_position.x - 500.0) > 1.0 ||
      fabs(w_weight->body->m_position.x - 500.0) > 1.0 ||
      !b2Body_IsFrozen(w_weight->body) ||
      w_weight->body->m_shapeList->m_proxyId != b2_nullProxy) {
    printf("expected frozen weight to leap with contraption and stay frozen\n");
    free_world(fw, fd);
    free_design(fd);
    return 1;
  }
  for (int i = 0; i < 5; i++) {
    step(fw);
  }
  if (fw->m_jointCount != joints_before ||
      fabs(w_top->body->m_position.x - 500.0) > 5.0 ||
      fabs(w_weight->body->m_position.x - 500.0) > 5.0 ||
      fabs((w_weight->body->m_position.y - w_top->body->m_position.y) - 100.0) >
          5.0) {
    printf("expected frozen weight to stay attached across post-leap steps "
           "(joints=%d->%d, top=(%g,%g), weight=(%g,%g))\n",
           joints_before, fw->m_jointCount, w_top->body->m_position.x,
           w_top->body->m_position.y, w_weight->body->m_position.x,
           w_weight->body->m_position.y);
    free_world(fw, fd);
    free_design(fd);
    return 1;
  }
  free_world(fw, fd);
  free_design(fd);
  return 0;
}

struct scenario {
  const char *name;
  int (*fn)(arena *);
};

static const scenario SCENARIOS[] = {
    {"rod_after_delete", rod_after_delete},
    {"wheel_after_delete", wheel_after_delete},
    {"move_after_delete", move_after_delete},
    {"clean_copy_rod_joints", clean_copy_rod_joints},
    {"rod_saves_loaded_values", rod_saves_loaded_values},
    {"exact_strtod_matches_libc", exact_strtod_matches_libc},
    {"exact_strtod_rejects_text", exact_strtod_rejects_text},
    {"exact_dtostr_is_shortest", exact_dtostr_is_shortest},
    {"exact_dtostr_text", exact_dtostr_text},
    {"comparator_detects_differences", comparator_detects_differences},
    {"exact_load_flag", exact_load_flag},
    {"exact_save_flag", exact_save_flag},
    {"xml_round_trip_shapes", xml_round_trip_shapes},
    {"xml_round_trip_jointed", xml_round_trip_jointed},
    {"xml_round_trip_designs", xml_round_trip_designs},
    {"edit_save_is_fixed", edit_save_is_fixed},
    {"edit_save_commutes", edit_save_commutes},
    {"unsavable_design_is_detected", unsavable_design_is_detected},
    {"edit_file_is_fixed", edit_file_is_fixed},
    {"edit_file_commutes", edit_file_commutes},
    {"unsavable_design_fits_in_file", unsavable_design_fits_in_file},
    {"fcd_writer_rejects_bad_designs", fcd_writer_rejects_bad_designs},
    {"ui_hide_all_blocks_clicks_and_toggles",
     ui_hide_all_blocks_clicks_and_toggles},
    {"bleap_target_and_apply_leap", bleap_target_and_apply_leap},
};

int main(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "--list") == 0) {
    for (const scenario &s : SCENARIOS)
      printf("%s\n", s.name);
    return 0;
  }
  // arena_init keeps global state across calls, so each scenario runs in its
  // own process
  if (argc != 2) {
    printf("usage: %s --list | <scenario>\n", argv[0]);
    return 2;
  }
  for (const scenario &s : SCENARIOS) {
    if (strcmp(argv[1], s.name) != 0)
      continue;
    static arena a;
    int res = s.fn(&a);
    printf("%s  %s\n", res ? "FAIL" : "PASS", s.name);
    return res ? 1 : 0;
  }
  printf("unknown scenario %s\n", argv[1]);
  return 2;
}
