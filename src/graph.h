#ifndef GRAPH_H
#define GRAPH_H

#include <stdbool.h>
#include <stdint.h>

typedef struct b2Body b2Body;
struct b2Body;

typedef struct b2World b2World;
struct b2World;
struct color {
  float a;
  float r;
  float g;
  float b;
};

struct attach_node {
  struct attach_node *prev;
  struct attach_node *next;
  struct block *block;
};

struct attach_node *new_attach_node(struct block *block);

struct attach_list {
  struct attach_node *head;
  struct attach_node *tail;
};

void append_attach_node(struct attach_list *list, struct attach_node *node);
void remove_attach_node(struct attach_list *list, struct attach_node *node);

/* One element of a joint stack. See README §Joints and §Joint Stack.
 * Note: struct joint maps to a single point; the user-visible "joint"
 * is a joint stack (all joints connected by joint edges at the same location).
 */
struct joint {
  struct joint *prev;
  struct joint *next;
  struct block
      *gen; /* generating block: the block whose position drives this joint's
               position. NULL for free joints (wheel centres, rod endpoints).
               Will be removed when blocks own their joints. */
  double x, y;
  struct attach_list att; /* blocks that use this joint as a non-gen attachment
                             point (e.g. rods, wheel body for spokes) */
  bool in_drag_set;       /* true while this joint is in the affected set of an
                             in-progress move operation; see README §Move Operation
                             State */
  uint64_t
      _checksum_uid; /* scratch value used during design checksum computation;
                        encodes joint identity and neighbour topology across two
                        passes of _assign_joint_uid. Not meaningful outside of
                        checksum recalculation. */
};

struct joint *new_joint(struct block *gen, double x, double y);

struct joint_list {
  struct joint *head;
  struct joint *tail;
};

void append_joint(struct joint_list *list, struct joint *joint);
void remove_joint(struct joint_list *list, struct joint *joint);

struct rect {
  double x, y;
  double w, h;
  double angle;
};

struct circ {
  double x, y;
  double radius;
};

struct box {
  double x, y;
  double w, h;
  double angle;

  struct joint *center;
  struct joint *corners[4];
};

struct rod {
  struct joint *from; /* left-side joint (see README §Joints) */
  struct attach_node *from_att;
  struct joint *to; /* right-side joint */
  struct attach_node *to_att;
  double width; /* cross-section thickness (not length): 4.0 for water rods, 8.0
                   for solid rods */
  /* The rod's centre, length and angle (#59). A loaded rod keeps exactly the
   * values in the design, and a saved rod writes them, so saving and loading
   * does not change a rod. The simulation does not use them: it derives the
   * rod from its endpoints, as the original game does (get_shell).
   * `ends` (x0, y0, x1, y1) are the endpoints these values belong to. When the
   * endpoints are somewhere else the rod was edited, and normalize_design
   * recomputes the values. */
  double x, y, length, angle;
  double ends[4];
};

struct wheel {
  struct joint *center; /* centre joint; gen=NULL (free joint) — the wheel's
                           positional anchor */
  struct attach_node *center_att;
  double radius;
  double angle;
  int spin; /* 0 = no spin, 5 = clockwise, -5 = counter-clockwise */

  struct joint *spokes[4];
  /* Wheels with radius > 20 also have 4 joints fixed 20mm from the centre,
   * axis-aligned (not rotated with the wheel), as in the original game
   * (Wheel.as). NULL when absent. See README §Joints. */
  struct joint *inner[4];
};

enum shape_type {
  SHAPE_RECT,
  SHAPE_CIRC,
  SHAPE_BOX, /* goal rectangle — see README §Blocks */
  SHAPE_ROD,
  SHAPE_WHEEL,
};

struct shape {
  enum shape_type type;
  union {
    struct rect rect;
    struct circ circ;
    struct box box;
    struct rod rod;
    struct wheel wheel;
  };
};

#define ENV_COLLISION_BIT (1 << 0)
#define SOLID_COLLISION_BIT (1 << 1)
#define WATER_COLLISION_BIT (1 << 2)

#define ENV_COLLISION_MASK                                                     \
  (ENV_COLLISION_BIT | SOLID_COLLISION_BIT | WATER_COLLISION_BIT)
#define SOLID_COLLISION_MASK (ENV_COLLISION_BIT | SOLID_COLLISION_BIT)
#define WATER_COLLISION_MASK (ENV_COLLISION_BIT)

struct material {
  double density;
  double friction;
  double restitution;
  double linear_damping;
  double angular_damping;
  uint32_t collision_bit;
  uint32_t collision_mask;
};

extern struct material static_env_material;
extern struct material dynamic_env_material;
extern struct material solid_material;
extern struct material solid_rod_material;
extern struct material water_rod_material;

// mostly redundant
#define FCSIM_STAT_RECT 0
#define FCSIM_STAT_CIRCLE 1
#define FCSIM_DYN_RECT 2
#define FCSIM_DYN_CIRCLE 3
#define FCSIM_GOAL_RECT 4
#define FCSIM_GOAL_CIRCLE 5
#define FCSIM_CW_GOAL_CIRCLE 6
#define FCSIM_CCW_GOAL_CIRCLE 7
#define FCSIM_WHEEL 8
#define FCSIM_CW_WHEEL 9
#define FCSIM_CCW_WHEEL 10
#define FCSIM_ROD 11
#define FCSIM_SOLID_ROD 12
#define FCSIM_JOINT 13
#define FCSIM_BUILD_AREA 14
#define FCSIM_GOAL_AREA 15
#define FCSIM_SKY 16
#define FCSIM_UI_BUTTON 17
#define FCSIM_GOAL_RECT_OVERTURNED 18
#define FCSIM_HIT_TEST_CANDIDATE 19
#define FCSIM_HIT_TEST_SELECTED 20
#define FCSIM_GOAL_CIRCLE_JOINT 21 /* centre joint of goal circles (#25) */
#define FCSIM_LEAP_TARGET_AREA 22
#define FCSIM_LEAP_VECTOR 23
#define FCSIM_NUM_TYPES 24
#define FCSIM_NUM_PALETTES 3

extern uint32_t piece_color_table[FCSIM_NUM_TYPES][2 * FCSIM_NUM_PALETTES];
extern uint32_t piece_color_palette_offset;

// does the host user prefer dark mode?
int is_dark_mode();

/* See README §Blocks. */
struct block {
  struct block *prev;
  struct block *next;
  struct shape shape;
  struct material *material;
  bool goal;
  bool overlap; /* true if this block currently intersects another block (set by
                   mark_overlaps) */
  bool in_drag_set; /* true while this block is in the affected set of an
                       in-progress move operation; see README §Move Operation
                       State */
  int uid;          /* unique ID; see README §Blocks. NOTE: not initialised for
                       interactively created blocks — TODO known bug, may violate
                       ordering invariant if merge_design is called before export
                       reassigns UIDs */
  uint8_t type_id;
  b2Body *body;
  bool is_leap_target; // if true, used to calculate leap vector, and doesn't
                       // generate a box2d body
};

void get_color_by_type(int, int, struct color *);
void get_color_by_block(struct block *, int, struct color *);

struct block_list {
  struct block *head;
  struct block *tail;
};

void append_block(struct block_list *list, struct block *block);
void remove_block(struct block_list *list, struct block *block);

/* See README §Areas. */
struct area {
  double x, y;
  double w, h;
  double
      expand; /* outward tolerance (mm) applied symmetrically to both dimensions
                 during containment checks. 4.0 for the build area, 0.0 for the
                 goal area — matches original FC game behaviour. */
};

/* See README §Designs. */
struct design {
  struct joint_list joints;
  struct block_list level_blocks;
  struct block_list
      design_blocks; /* all design blocks (both player blocks and goal blocks,
                        distinguished by block->goal); corresponds to
                        <playerBlocks> in XML */
  struct area build_area;
  struct area goal_area;
  int level_id; /* numeric FC level ID read from <levelID> in the XML; preserved
                   and re-exported. -1 if absent (design not tied to a level).
                 */
  int modcount; /* cache invalidation counter; see README §Designs (Modcount) */
  int expect_checksum; /* checksum from the ?checksum= URL parameter; 0 if
                          absent. User flow: export produces a share link
                          containing this value; opening that link re-loads the
                          design and compares against actual_checksum to verify
                          the save/load cycle was lossless. */
  int actual_checksum; /* design checksum computed by
                          recalculate_design_checksum(); 0 until first
                          recalculation. Shown as base-36 in the debug overlay
                          alongside [OK] (matches expect) or [!] (mismatch). */
  double leap_dx;      // cached leap vector
  double leap_dy;
  // this really belongs on the sim state but I wasn't sure how to add it there
  bool design_has_leaped_in_playback;
};

enum shell_type {
  SHELL_CIRC,
  SHELL_RECT,
};

struct shell_circ {
  double radius;
};

struct shell_rect {
  double w, h;
};

struct shell {
  enum shell_type type;
  union {
    struct shell_circ circ;
    struct shell_rect rect;
  };
  double x, y;
  double angle;
};

struct xml_level;

void convert_xml(struct xml_level *xml_level, struct design *design);
void free_design(struct design *design);

// merge additional design pieces from `src` into `dst` according to the
// conservative policy used by arena_init when multiple XML loads occur.
// See comments in arena.c for behaviour; only rods/wheels that are not goals
// are imported, their IDs offset, and all other data in `src` discarded.
void merge_design(struct design *dst, struct design *src);

b2World *gen_world(struct design *design);
void free_world(b2World *world, struct design *design);

void step(struct b2World *world);
void get_shell(struct shell *shell, struct shape *shape);
/* the two ends of a rod of this centre, length and angle, as the loader
 * computes them */
void rod_endpoints(double x, double y, double length, double rotation,
                   double *x0, double *y0, double *x1, double *y1);
/* get_shell, but a rod gives its stored centre, length and angle (#59) */
void get_save_shell(struct shell *shell, struct shape *shape);
/* Call after every edit. Recomputes the stored values of rods whose endpoints
 * moved, puts each free rod end exactly where loading the saved design would
 * put it, and puts the joint list in the order loading creates, so that save
 * followed by load changes nothing (#59). */
void normalize_design(struct design *design);
void reorder_joints(struct design *design);
/* take a rod's values from its current endpoints */
void rod_set_geometry_from_ends(struct rod *rod);
/* offsets of a wheel's inner joints from its centre, in inner[] order */
extern const double wheel_inner_dx[4];
extern const double wheel_inner_dy[4];
/* Create a wheel's inner joints (if radius > 20) from its centre and append
 * them to the design's joint list. Sets inner[] to NULL otherwise. */
void add_wheel_inner_joints(struct design *design, struct block *block);

/* max joints per block: wheel centre + 4 spokes + 4 inner joints */
#define MAX_BLOCK_JOINTS 9
int get_block_joints(struct block *block, struct joint **res);
bool share_block(struct design *design, struct joint *j1, struct joint *j2);

// deep copy, except all b2body are set to nullptr
struct design *clean_copy_design(struct design *);

bool is_design_leaping(struct design *);

#endif
