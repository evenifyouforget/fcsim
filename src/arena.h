#ifndef ARENA_H
#define ARENA_H

#include "graph.h"
#include "text.h"

#define NO_CHANGE -1
#define BASE_FPS_TABLE                                                         \
  { 30, 36 }
#define BASE_FPS_TABLE_SIZE 2
#ifdef __wasm__
#define MIN_MSPT 10
#else
#define MIN_MSPT 5
#endif

#define TAU 6.28318530718
#define EDITOR_HIT_TEST_REFRESH_PIXELS 20

struct view {
  float x;
  float y;
  float scale;
  float width;
  float height;
};

enum state {
  STATE_NORMAL,
  STATE_NORMAL_PAN,
  STATE_NEW_ROD,
  STATE_NEW_WHEEL,
  STATE_MOVE,
  STATE_RUNNING,
  STATE_RUNNING_PAN,
};

enum tool {
  TOOL_MOVE,
  TOOL_ROD,
  TOOL_SOLID_ROD,
  TOOL_WHEEL,
  TOOL_CW_WHEEL,
  TOOL_CCW_WHEEL,
  TOOL_DELETE,
};

enum leap_preview_mode_t {
  OPTION_ARROW,  // leap vector arrow
  OPTION_SHADOW, // shadow copies of pieces
  OPTION_CURSOR, // mirrored cursor
  OPTION_NOTHING,
  OPTION_MAX, // surely there's a better way to cycle enums?
};

struct arena {
  struct design design;
  b2World *world;

  int ival;
  int tick_ms;
  int tick_multiply;
  /* Real-time tick clock (#31): during normal playback, tick_func runs the
   * ticks that are due at _fcsim_target_tps since clock_origin_ms instead of
   * a fixed tick_multiply per timer callback, so the average rate is exact
   * whatever the timer's period or jitter. clock_synced is cleared to
   * restart the clock (speed change, pause, stepping). */
  bool clock_synced;
  double clock_origin_ms;
  double clock_target_tps;
  double clock_ticks; /* ticks run since clock_origin_ms */

  struct view view;

  int cursor_x;
  int cursor_y;
  bool shift;
  bool ctrl;
  int fine_adjustment_factor;

  enum tool tool;
  enum tool tool_hidden;
  enum state state;
  struct joint *hover_joint;
  struct block *hover_block;
  void *hit_test_state; /* actual type: hit_test_state_t* (arena.cpp) */

  /* MoveState* — C++-only type, stored as void* so this header stays valid C.
   * Follows the same pattern as block_graphics_v2. Initialised by
   * arena_move_init(); defined in arena.cpp. */
  /* Move operation state — see README §Move Operation State */
  void *move_state;
  float move_orig_x;
  float move_orig_y;
  struct joint *move_orig_joint;
  struct block *move_orig_block;

  struct block *new_block;

  // for game graphics
  void *block_graphics_v2; // actual type: block_graphics*
  // for ui graphics
  void *block_graphics_v2b; // actual type: block_graphics*

  uint64_t frame_counter;
  uint64_t tick;
  uint64_t tick_solve;
  // this text object has been repurposed for all text rendering
  struct text_stream tick_counter;
  bool has_won;
  int single_ticks_remaining; // -1 for normal playback, 0 to disable, positive
                              // for step n frames
  bool autostop_on_solve;

  bool preview_goal_piece_trajectory;
  struct design *preview_design;
  b2World *preview_world;
  void *preview_trail; // real type: multi_trail_t*
  bool preview_has_won;
  bool lock_if_preview_solves;

  // ui button templates
  void *ui_buttons; // actual type: ui_button_collection*
  bool ui_toolbar_opened;
  bool ui_speedbar_opened;

  // first time victory animation
  bool first_time_victory_triggered;
  double first_time_victory_timestamp_ms;

  // leap preview mode (cycles between options)
  enum leap_preview_mode_t leap_preview_mode;
};

extern bool ui_hide_all;
void set_ui_hide_all_flag(int should_ui_hide_all);

// used to detect design merges
extern int num_times_init_called;
bool arena_compile_shaders(void);
void arena_init(struct arena *arena, float w, float h, char *xml, int len);

void arena_show(struct arena *arena);
void arena_draw(struct arena *arena);

// test if any buttons are clicked, return true if clicked
bool arena_mouse_click_button(struct arena *arena);

void arena_key_up_event(struct arena *arena, int key);
void arena_key_down_event(struct arena *arena, int key);
void arena_mouse_move_event(struct arena *arena, int x, int y);
void arena_scroll_event(struct arena *arena, int delta);
void arena_mouse_button_up_event(struct arena *arena, int button);
void arena_mouse_button_down_event(struct arena *arena, int button);
void arena_size_event(struct arena *arena, float w, float h);

bool inside_area(struct area *area, double x, double y);
void pixel_to_world(struct view *view, int x, int y, float *x_world,
                    float *y_world);
bool flash_block_inside(struct block *block, double x0, double x1,
                               double y0, double y1);
double flash_twips(double v);

bool is_design_legal(struct design *design);

bool goal_blocks_inside_goal_area(struct design *design);
void tick_func(void *arg);

// recalculate checksum; store the value and return it
// 31-bit checksum, always a positive value
int recalculate_design_checksum(struct design *design);

int block_list_len(struct block_list *list);
int design_piece_count(struct block_list *list);

void start_stop(struct arena *arena);
bool is_running(struct arena *arena);
void update_tool(struct arena *arena);

extern GLuint block_program;
extern GLuint block_program_coord_attrib;
extern GLuint block_program_color_attrib;
extern GLuint block_program_scale_uniform;
extern GLuint block_program_shift_uniform;
extern GLuint joint_program;
extern GLuint joint_program_coord_attrib;

// c++ compat
void ui_buttons_init(struct arena *ar);
void regenerate_ui_buttons(struct arena *arena);
void block_graphics_init(struct arena *ar);
void arena_move_init(struct arena *arena);
void arena_hit_test_init(struct arena *arena);
void arena_hit_test_update(struct arena *arena);
#ifndef ARENA_C
extern int _fcsim_base_fps_mod;
extern double _fcsim_target_tps;
extern int _fcsim_speed_preset;
#endif
void change_speed_factor(struct arena *arena, double new_factor,
                         int new_base_fps_mod);
void change_speed_preset(struct arena *arena, int preset_index);

// entropy sources
void general_prng_add_entropy(uint64_t value);

#endif
