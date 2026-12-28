#ifdef __wasm__
#include "stl_mock.h"
#else
#include "stl_compat.h"
#include <vector>
#endif

#define ARENA_C
extern "C" {
#include "arena.h"
#include "gen.h"
#include "gl.h"
#include "graph.h"
#include "interval.h"
#include "text.h"
#include "xml.h"
#include <box2d/b2Body.h>
#include <box2d/b2CMath.h>
#include <box2d/b2World.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
}
#include "arena.hpp"

/*
 * MoveState is a snapshot of the connected component being dragged, captured
 * at mousedown. orig_x/orig_y in each entry store the pre-drag position so
 * that the component can be snapped back if released in an invalid position.
 *
 *   blocks       — every block in the component; iterated to drive physics
 *                  body updates and to check for overlaps on mouseup.
 *   root_blocks  — boxes and circles, which own their own position and drive
 *                  the positions of everything connected to them. orig_x/orig_y
 *                  here are the reset targets for block-grabbed moves.
 *   root_joints  — free joints (joints with no gen block), which own their
 *                  own position independently of any block. orig_x/orig_y
 *                  here are the reset targets for joint-grabbed moves.
 *
 * All three vectors are populated by block_dfs/joint_dfs during mousedown and
 * cleared at the end of mouse_up_move. See mouse_up_move for an important note
 * on ordering.
 */
struct BlockMoveEntry {
  struct block *block;
  double orig_x;
  double orig_y;
};

struct JointMoveEntry {
  struct joint *joint;
  double orig_x;
  double orig_y;
};

struct MoveState {
  std::vector<struct block *> blocks;
  std::vector<BlockMoveEntry> root_blocks;
  std::vector<JointMoveEntry> root_joints;
};

void arena_move_init(struct arena *arena) {
  arena->move_state = _new<MoveState>();
}

extern "C" void arena_hit_test_init(struct arena *arena) {
  arena->hit_test_state = _new<hit_test_state_t>();
}

#define MAX_RENDER_TEXT_LENGTH 1000

const char *block_vertex_shader_src =
    "attribute vec2 a_coords;"
    "attribute vec3 a_color;"
    "varying vec3 v_color;"
    "uniform vec2 u_scale;"
    "uniform vec2 u_shift;"
    "void main() {"
    "gl_Position = vec4(a_coords * u_scale + u_shift, 0.0, 1.0);"
    "v_color = a_color;"
    "}";

const char *block_fragment_shader_src = "#ifdef GL_ES\n"
                                        "precision mediump float;\n"
                                        "#endif\n"
                                        "varying vec3 v_color;"
                                        "void main() {"
                                        "gl_FragColor = vec4(v_color, 1.0);\n"
                                        "}\n";

GLuint block_program;
GLuint block_program_coord_attrib;
GLuint block_program_color_attrib;
GLuint block_program_scale_uniform;
GLuint block_program_shift_uniform;

const char *joint_vertex_shader_src = "attribute vec2 a_coords;"
                                      "void main() {"
                                      "gl_Position = vec4(a_coords, 0.0, 1.0);"
                                      "}";

const char *joint_fragment_shader_src =
    "#ifdef GL_ES\n"
    "precision mediump float;\n"
    "#endif\n"
    "void main() {"
    "gl_FragColor = vec4(0.5, 0.5, 0.5, 1.0);\n"
    "}\n";

GLuint joint_program;
GLuint joint_program_coord_attrib;

void pixel_to_world(struct view *view, int x, int y, float *x_world,
                    float *y_world) {
  *x_world = view->x + view->scale * (2 * x - view->width);
  *y_world = view->y + view->scale * (2 * y - view->height);
}

void world_to_view(struct view *view, float x, float y, float *x_view,
                   float *y_view) {
  *x_view = (x - view->x) / (view->width * view->scale);
  *y_view = (view->y - y) / (view->height * view->scale);
}

bool arena_compile_shaders(void) {
  GLuint vertex_shader;
  GLuint fragment_shader;
  GLint value;

  vertex_shader = glCreateShader(GL_VERTEX_SHADER);
  glShaderSource(vertex_shader, 1, &block_vertex_shader_src, NULL);
  glCompileShader(vertex_shader);
  glGetShaderiv(vertex_shader, GL_COMPILE_STATUS, &value);
  if (!value)
    return false;

  fragment_shader = glCreateShader(GL_FRAGMENT_SHADER);
  glShaderSource(fragment_shader, 1, &block_fragment_shader_src, NULL);
  glCompileShader(fragment_shader);
  glGetShaderiv(fragment_shader, GL_COMPILE_STATUS, &value);
  if (!value)
    return false;

  block_program = glCreateProgram();
  glAttachShader(block_program, vertex_shader);
  glAttachShader(block_program, fragment_shader);
  glLinkProgram(block_program);
  glGetProgramiv(block_program, GL_LINK_STATUS, &value);
  if (!value)
    return false;

  glDeleteShader(vertex_shader);
  glDeleteShader(fragment_shader);

  block_program_coord_attrib = glGetAttribLocation(block_program, "a_coords");
  block_program_color_attrib = glGetAttribLocation(block_program, "a_color");
  block_program_scale_uniform = glGetUniformLocation(block_program, "u_scale");
  block_program_shift_uniform = glGetUniformLocation(block_program, "u_shift");

  vertex_shader = glCreateShader(GL_VERTEX_SHADER);
  glShaderSource(vertex_shader, 1, &joint_vertex_shader_src, NULL);
  glCompileShader(vertex_shader);
  glGetShaderiv(vertex_shader, GL_COMPILE_STATUS, &value);
  if (!value)
    return false;

  fragment_shader = glCreateShader(GL_FRAGMENT_SHADER);
  glShaderSource(fragment_shader, 1, &joint_fragment_shader_src, NULL);
  glCompileShader(fragment_shader);
  glGetShaderiv(fragment_shader, GL_COMPILE_STATUS, &value);
  if (!value)
    return false;

  joint_program = glCreateProgram();
  glAttachShader(joint_program, vertex_shader);
  glAttachShader(joint_program, fragment_shader);
  glLinkProgram(joint_program);
  glGetProgramiv(block_program, GL_LINK_STATUS, &value);
  if (!value)
    return false;

  glDeleteShader(vertex_shader);
  glDeleteShader(fragment_shader);

  joint_program_coord_attrib = glGetAttribLocation(joint_program, "a_coords");

  return true;
}

int num_times_init_called = 0;
void arena_init(struct arena *arena, float w, float h, char *xml, int len) {
  struct xml_level level;
  struct design tmp;

  /* on subsequent invocations we must clear old dynamic state */
  if (num_times_init_called > 0) {
    if (arena->world) {
      free_world(arena->world, &arena->design);
    }
    if (arena->preview_world) {
      free_world(arena->preview_world, arena->preview_design);
    }
    if (arena->preview_design) {
      free_design(arena->preview_design);
    }
  }

  /* parse incoming xml into a temporary design */
  memset(&tmp, 0, sizeof(tmp));
  xml_parse(xml, len, &level);
  convert_xml(&level, &tmp);
  xml_free(&level); /* avoid leak */

  if (num_times_init_called == 0) {
    /* first-time initialization of view/tools/etc. */
    arena->view.x = 0.0f;
    arena->view.y = 0.0f;
    arena->view.width = w;
    arena->view.height = h;
    arena->view.scale = 1.0f;
    arena->cursor_x = 0;
    arena->cursor_y = 0;

    arena->shift = false;
    arena->ctrl = false;
    arena->fine_adjustment_factor = 0;

    arena->tool = TOOL_MOVE;
    arena->tool_hidden = TOOL_MOVE;
    arena->state = STATE_NORMAL;
    arena->hover_joint = NULL;
    arena->hover_block = NULL;

    arena_move_init(arena);
    arena_hit_test_init(arena);

    /* first design replaces arena->design entirely */
    arena->design = tmp;

#ifndef CLI
    block_graphics_init(arena);
#endif

#ifndef CLI
    text_stream_create(&arena->tick_counter, MAX_RENDER_TEXT_LENGTH);
#endif
  } else {
    /* merge new data into existing design */
    merge_design(&arena->design, &tmp);
  }

  /* regenerate physics world based on current design */
  arena->world = gen_world(&arena->design);

  /* reset gameplay state (tick, win flag, preview flags) */
  arena->tick = 0;
  arena->has_won = false;
  arena->preview_goal_piece_trajectory = false;
  arena->preview_design = NULL;
  arena->preview_world = NULL;
  arena->preview_has_won = false;
  arena->lock_if_preview_solves = false;

  change_speed_preset(arena, 2);

  arena->design.expect_checksum = 0;
  arena->design.actual_checksum = 0;

  num_times_init_called++;
}

void update_tool(struct arena *arena) {
  if (arena->shift)
    arena->tool = TOOL_MOVE;
  else if (arena->ctrl)
    arena->tool = TOOL_DELETE;
  else
    arena->tool = arena->tool_hidden;
}

void arena_key_up_event(struct arena *arena, int key) {
  switch (key) {
  case 50: /* shift */
    arena->shift = false;
    break;
  case 37: /* ctrl */
    arena->ctrl = false;
    break;
  }

  update_tool(arena);
}

static int block_inside_area(struct block *block, struct area *area);

/* Win check as the original game does it: Player.hasWon(), which works on
 * Flash display-list values rather than physics values:
 *
 * - a block's x/y are DisplayObject.x/y, set from the body each tick
 *   (Block.updateFromPhysicsBody) and stored as integer twips (1/20 px,
 *   truncated toward zero);
 * - the goal area's centre is likewise its DisplayObject.x/y
 *   (StartZone.getPosition), while its width/height are plain Numbers;
 * - goal circles (Wheel) use x +- radius;
 * - goal rects use DisplayObject.width/height minus 4. That is the axis-
 *   aligned bounds of the block's foreground graphic after rotation. The
 *   foreground holds the fill and radius-3 anchor circles with a 2px stroke
 *   at the centre and corners (JointedDynamicRectangle.drawBlock,
 *   Block.drawTypedAnchor), so its local bounds are +-(w/2 + 4) x +-(h/2 + 4).
 *   The rotated bounds are the extent of the four transformed corners, each
 *   truncated to twips.
 *
 * Checked against ftlib's dataset of real FC results: see README §Win
 * condition.
 */
/* (the web build's libc has no trunc/fmod/INFINITY, so these avoid them) */
static double flash_twips(double v) {
  double t = v * 20.0;
  /* out of int32 range (or NaN): Flash stores 0x80000000 twips */
  if (!(t > -2147483648.0 && t < 2147483648.0))
    return -2147483648.0 / 20.0;
  /* in range, int conversion truncates toward zero, like trunc() */
  return (double)(int32_t)t / 20.0;
}

/* fmod(a, 360) for |a| < 2^31, exactly: the true remainder is always
 * representable, so a - q * 360 is exact once q is the right integer */
static double fmod360(double a) {
  double q = (double)(int32_t)(a / 360.0);
  double r = a - q * 360.0;
  if (a >= 0 ? r < 0 : r > 0)
    q += a >= 0 ? -1 : 1, r = a - q * 360.0;
  else if (r >= 360.0 || r <= -360.0)
    q += a >= 0 ? 1 : -1, r = a - q * 360.0;
  return r;
}

static bool flash_block_inside(struct block *block, double x0, double x1,
                               double y0, double y1) {
  struct shell shell;
  double ex, ey, x, y;

  get_shell(&shell, &block->shape);
  if (block->body) {
    shell.x = block->body->m_position.x;
    shell.y = block->body->m_position.y;
    shell.angle = block->body->m_rotation;
  }
  x = flash_twips(shell.x);
  y = flash_twips(shell.y);
  if (shell.type == SHELL_CIRC) {
    ex = ey = shell.circ.radius;
  } else {
    /* Block.updateFromPhysicsBody: rotation = m_rotation * (180 / pi) */
    double deg = shell.angle * (180 / 3.141592653589793);
    double rad, c, s, a, b, xmin = 0, xmax = 0, ymin = 0, ymax = 0;
    int sx, sy, first = 1;

    /* matches FC on the "huge rotation" test levels */
    if (fabs(deg) >= 32768)
      deg = -32768;
    /* DisplayObject.rotation keeps the angle in [-180, 180) */
    if (deg == deg) { /* not NaN */
      deg = fmod360(deg + 180);
      if (deg < 0)
        deg += 360;
      deg -= 180;
    }
    rad = deg * (3.141592653589793 / 180);
    c = fp_cos(rad);
    s = fp_sin(rad);
    a = shell.rect.w / 2 + 4;
    b = shell.rect.h / 2 + 4;
    for (sx = -1; sx <= 1; sx += 2) {
      for (sy = -1; sy <= 1; sy += 2) {
        double px = flash_twips(c * sx * a - s * sy * b);
        double py = flash_twips(s * sx * a + c * sy * b);
        if (first) {
          xmin = xmax = px;
          ymin = ymax = py;
          first = 0;
        }
        xmin = fmin(xmin, px);
        xmax = fmax(xmax, px);
        ymin = fmin(ymin, py);
        ymax = fmax(ymax, py);
      }
    }
    ex = ((xmax - xmin) - 4) / 2;
    ey = ((ymax - ymin) - 4) / 2;
  }

  return !(x - ex < x0 || x + ex > x1 || y - ey < y0 || y + ey > y1);
}

bool goal_blocks_inside_goal_area(struct design *design) {
  struct area *g = &design->goal_area;
  double gx = flash_twips(g->x), gy = flash_twips(g->y);
  double x0 = gx - g->w / 2, x1 = gx + g->w / 2;
  double y0 = gy - g->h / 2, y1 = gy + g->h / 2;
  struct block *block;
  bool any = false;

  if (!design->has_leaped) {
		bool leap = false;
		for (block = design->player_blocks.head; block; block = block->next) {
			if (block->goal) {
				if (block_inside_area(block, &design->goal_area))
					leap = true;
			}
		}
		if (leap) {
			design->has_leaped = true;
			const double leap_dx = design->goal_area.x - design->build_area.x;
			const double leap_dy = design->goal_area.y - design->build_area.y;
			for (block = design->player_blocks.head; block; block = block->next) {
				if (!block->goal) {
					// teleport
					block->body->m_position.x += leap_dx;
					block->body->m_position.y += leap_dy;
					// unsleep
					block->body->m_flags &= ~b2Body_e_sleepFlag;
				}
			}
		}
	}

  for (block = design->design_blocks.head; block; block = block->next) {
    if (block->goal) {
      any = true;
      if (!flash_block_inside(block, x0, x1, y0, y1))
        return false;
    }
  }

  return any;
}

void start(struct arena *arena) {
  free_world(arena->world, &arena->design);
  arena->world = gen_world(&arena->design);
  // arena->ival = set_interval(tick_func, arena->tick_ms, arena);
  arena->hover_joint = NULL;
  arena->tick = 0;
  arena->has_won = false;
}

void stop(struct arena *arena) {
  free_world(arena->world, &arena->design);
  arena->world = gen_world(&arena->design);
  // clear_interval(arena->ival);
  arena->first_time_victory_triggered = false; // let the screen trigger again
}

void change_speed(struct arena *arena, int ms, int multiply) {
  arena->tick_ms = ms;
  arena->tick_multiply = multiply;
  clear_interval(arena->ival);
  arena->ival = set_interval(tick_func, ms, arena);
}

double _fcsim_speed_factor = 2;
int _fcsim_base_fps_mod = 0;
int _fcsim_base_fps_table[] = BASE_FPS_TABLE;
double _fcsim_target_tps = 60;
int _fcsim_speed_preset = 2;
void change_speed_factor(struct arena *arena, double new_factor,
                         int new_base_fps_mod) {
  // only change values if not given NO_CHANGE
  if (new_factor != NO_CHANGE) {
    _fcsim_speed_factor = new_factor;
  }
  if (new_base_fps_mod != NO_CHANGE) {
    _fcsim_base_fps_mod = new_base_fps_mod;
  }
  // calculate new speed factor
  double factor = _fcsim_speed_factor;
  int base_fps = _fcsim_base_fps_table[_fcsim_base_fps_mod];
  if (factor < 1)
    factor = 1;
  _fcsim_target_tps = factor * base_fps;
  double mspt = 1000 / (base_fps * factor);
  long long int multiples = 1 + (long long int)(MIN_MSPT / mspt);
  long long int mspt_int =
      (long long int)(1000 * multiples / (base_fps * factor));
  change_speed(arena, (int)mspt_int, (int)multiples);
}

void change_speed_preset(struct arena *arena, int preset_index) {
  _fcsim_speed_preset = preset_index;
  double new_factor = 1;
  switch (preset_index) {
  case 1: {
    new_factor = 1;
    break;
  }
  case 2: {
    new_factor = 2;
    break;
  }
  case 3: {
    new_factor = 4;
    break;
  }
  case 4: {
    new_factor = 10;
    break;
  }
  case 5: {
    new_factor = 100;
    break;
  }
  case 6: {
    new_factor = 1000;
    break;
  }
  case 7: {
    new_factor = 1e4;
    break;
  }
  case 8: {
    new_factor = 1e5;
    break;
  }
  case 9: {
    new_factor = 2e9;
    break;
  }
  }
  change_speed_factor(arena, new_factor, NO_CHANGE);
}

void mouse_up_new_block(struct arena *arena);
void mouse_up_move(struct arena *arena);

bool ui_hide_all = false;

// called from main.js
extern "C" void set_ui_hide_all_flag(int should_ui_hide_all) {
  ui_hide_all = should_ui_hide_all;
}

bool is_running(struct arena *arena) {
  switch (arena->state) {
  case STATE_RUNNING:
  case STATE_RUNNING_PAN:
    return true;
  }
  return false;
}

void start_stop(struct arena *arena) {
  switch (arena->state) {
  case STATE_NORMAL:
    start(arena);
    arena->state = STATE_RUNNING;
    break;
  case STATE_NORMAL_PAN:
    start(arena);
    arena->state = STATE_RUNNING_PAN;
    break;
  case STATE_NEW_ROD:
  case STATE_NEW_WHEEL:
    mouse_up_new_block(arena);
    start(arena);
    arena->state = STATE_RUNNING_PAN;
    break;
  case STATE_MOVE:
    mouse_up_move(arena);
    start(arena);
    arena->state = STATE_RUNNING_PAN;
    break;
  case STATE_RUNNING:
    stop(arena);
    arena->state = STATE_NORMAL;
    break;
  case STATE_RUNNING_PAN:
    stop(arena);
    arena->state = STATE_NORMAL_PAN;
    break;
  }
  // also unpause
  arena->single_ticks_remaining = -1;

  hit_test_state_t *ht = (hit_test_state_t *)arena->hit_test_state;
  ht->sticky = false;
  ht->candidates.clear();
}

/*
 * The convention for key codes used here is X11, due to X11 key codes being
 * passed directly in the native build. The web build could technically be
 * anything, but since the native build is constrained to X11, we use the same
 * for web as well.
 */
void arena_key_down_event(struct arena *arena, int key) {
  switch (key) {
  case 65: /* space */
    start_stop(arena);
    break;
  case 27: /* R */
    arena->tool_hidden = TOOL_ROD;
    break;
  case 58: /* M */
    arena->tool_hidden = TOOL_MOVE;
    break;
  case 39: /* S */
    arena->tool_hidden = TOOL_SOLID_ROD;
    break;
  case 40: /* D */
    arena->tool_hidden = TOOL_DELETE;
    break;
  case 30: /* U */
    arena->tool_hidden = TOOL_WHEEL;
    break;
  case 25: /* W */
    arena->tool_hidden = TOOL_CW_WHEEL;
    break;
  case 54: /* C */
    arena->tool_hidden = TOOL_CCW_WHEEL;
    break;
  case 10: /* 1 */
    change_speed_preset(arena, 1);
    break;
  case 11: /* 2 */
    change_speed_preset(arena, 2);
    break;
  case 12: /* 3 */
    change_speed_preset(arena, 3);
    break;
  case 13: /* 4 */
    change_speed_preset(arena, 4);
    break;
  case 14: /* 5 */
    change_speed_preset(arena, 5);
    break;
  case 15: /* 6 */
    change_speed_preset(arena, 6);
    break;
  case 16: /* 7 */
    change_speed_preset(arena, 7);
    break;
  case 17: /* 8 */
    change_speed_preset(arena, 8);
    break;
  case 18: /* 9 */
    // maximum hyperspeed
    change_speed_preset(arena, 9);
    break;
  case 19: /* 0 */
    // cycle base speeds
    change_speed_factor(arena, NO_CHANGE,
                        (_fcsim_base_fps_mod + 1) % BASE_FPS_TABLE_SIZE);
    break;
  case 50: /* shift */
    arena->shift = true;
    break;
  case 37: /* ctrl */
    arena->ctrl = true;
    break;
  case 23: /* Tab */
    if (arena->state == STATE_NORMAL) {
      hit_test_state_t *ht = (hit_test_state_t *)arena->hit_test_state;
      /* Discard candidates if the design changed since they were collected. */
      if (arena->design.modcount != ht->last_modcount) {
        ht->sticky = false;
        ht->candidates.clear();
      }
      if (ht->candidates.size() != 0) {
        if (!ht->sticky) {
          ht->sticky = true;
          ht->ref_px = arena->cursor_x;
          ht->ref_py = arena->cursor_y;
          ht->sel_idx = 0;
        }
        ht->sel_idx = (ht->sel_idx + 1) % (int)ht->candidates.size();
        arena->hover_joint = ht->candidates[ht->sel_idx];
      }
    }
    break;
#ifndef __wasm__
  case 43: /* H */
    if (arena->shift && !arena->ctrl) {
      ui_hide_all = !ui_hide_all;
    }
    break;
#endif
  }

  update_tool(arena);
}

static float distance(float x0, float y0, float x1, float y1) {
  float dx = x1 - x0;
  float dy = y1 - y0;

  return sqrtf(dx * dx + dy * dy);
}

static const double EDITOR_JOINT_EDGE_MAX_DISTANCE = 8.0;

struct joint *joint_hit_test(struct arena *arena, float x, float y) {
  struct design *design = &arena->design;
  struct joint *best_joint = NULL;
  struct joint *joint;
  double best_dist = EDITOR_JOINT_EDGE_MAX_DISTANCE;
  double dist;

  for (joint = design->joints.head; joint; joint = joint->next) {
    dist = distance(x, y, joint->x, joint->y);
    if (dist < best_dist) {
      best_dist = dist;
      best_joint = joint;
    }
  }

  return best_joint;
}

static std::vector<struct joint *> joint_hit_test_multi(struct arena *arena,
                                                        float x, float y) {
  std::vector<std::pair<double, struct joint *>> with_dist;
  for (struct joint *j = arena->design.joints.head; j; j = j->next) {
    double d = distance(x, y, j->x, j->y);
    if (d < EDITOR_JOINT_EDGE_MAX_DISTANCE)
      with_dist.push_back(std::make_pair(d, j));
  }
  /* Insertion sort — candidate count is tiny (typically 1-5). */
  for (int i = 1; i < (int)with_dist.size(); i++) {
    std::pair<double, struct joint *> key = with_dist[i];
    int k = i - 1;
    while (k >= 0 && with_dist[k].first > key.first) {
      with_dist[k + 1] = with_dist[k];
      k--;
    }
    with_dist[k + 1] = key;
  }
  std::vector<struct joint *> result;
  for (int i = 0; i < (int)with_dist.size(); i++)
    result.push_back(with_dist[i].second);
  return result;
}

struct joint *joint_hit_test_exclude_rod(struct arena *arena, float x, float y,
                                         struct rod *rod, bool attached) {
  struct design *design = &arena->design;
  struct joint *best_joint = NULL;
  struct joint *joint;
  double best_dist = EDITOR_JOINT_EDGE_MAX_DISTANCE;
  double dist;

  for (joint = design->joints.head; joint; joint = joint->next) {
    if (joint == rod->from)
      continue;
    if (!attached && joint == rod->to)
      continue;
    if (!attached && share_block(design, rod->from, joint))
      continue;
    dist = distance(x, y, joint->x, joint->y);
    if (dist < best_dist) {
      best_dist = dist;
      best_joint = joint;
    }
  }

  return best_joint;
}

bool has_wheel(struct joint *joint, struct wheel *not_this_one) {
  struct attach_node *node;

  if (joint->gen && joint->gen->shape.type == SHAPE_WHEEL)
    return true;

  for (node = joint->att.head; node; node = node->next) {
    if (node->block->shape.type == SHAPE_WHEEL &&
        &node->block->shape.wheel != not_this_one)
      return true;
  }

  return false;
}

struct joint *joint_hit_test_exclude_wheel(struct arena *arena, float x,
                                           float y, struct wheel *wheel,
                                           bool attached) {
  struct design *design = &arena->design;
  struct joint *best_joint = NULL;
  struct joint *joint;
  double best_dist = EDITOR_JOINT_EDGE_MAX_DISTANCE;
  double dist;

  for (joint = design->joints.head; joint; joint = joint->next) {
    if (!attached && joint == wheel->center)
      continue;
    if (joint == wheel->spokes[0])
      continue;
    if (joint == wheel->spokes[1])
      continue;
    if (joint == wheel->spokes[2])
      continue;
    if (joint == wheel->spokes[3])
      continue;
    if (joint == wheel->inner[0] || joint == wheel->inner[1] ||
        joint == wheel->inner[2] || joint == wheel->inner[3])
      continue;
    if (has_wheel(joint, wheel))
      continue;
    dist = distance(x, y, joint->x, joint->y);
    if (dist < best_dist) {
      best_dist = dist;
      best_joint = joint;
    }
  }

  return best_joint;
}

bool rect_is_hit(struct shell *shell, float x, float y) {
  float dx = shell->x - x;
  float dy = shell->y - y;
  float s = sinf(shell->angle);
  float c = cosf(shell->angle);
  float dx_t = dx * c + dy * s;
  float dy_t = -dx * s + dy * c;

  shell->rect.w += 8.0 * 2;
  shell->rect.h += 8.0 * 2;

  return fabsf(dx_t) < shell->rect.w / 2 && fabsf(dy_t) < shell->rect.h / 2;
}

bool circ_is_hit(struct shell *shell, float x, float y) {
  float dx = shell->x - x;
  float dy = shell->y - y;
  float r = shell->circ.radius + 8.0;

  return dx * dx + dy * dy < r * r;
}

bool block_is_hit(struct block *block, float x, float y) {
  struct shell shell;

  get_shell(&shell, &block->shape);
  if (shell.type == SHELL_CIRC)
    return circ_is_hit(&shell, x, y);
  else
    return rect_is_hit(&shell, x, y);
}

struct block *block_hit_test(struct arena *arena, float x, float y) {
  struct design *design = &arena->design;
  struct block *block;

  for (block = design->design_blocks.tail; block; block = block->prev) {
    if (block_is_hit(block, x, y))
      return block;
  }

  return NULL;
}

static void get_rect_bb(struct shell *shell, struct area *area) {
  // replicate truncation weirdness
  float angle_degrees = shell->angle * 57.295779513082320876763;
  if (fabs(angle_degrees) >= 32768) {
    angle_degrees = -32768;
  } else {
    // likewise with ftlib, we're not sure enough truncation is a good change
    // angle_degrees = (int)angle_degrees;
  }
  float angle_radians = angle_degrees * 0.017453292519943295769245;

  float sina = fp_sin(angle_radians);
  float cosa = fp_cos(angle_radians);
  float wc = shell->rect.w * cosa;
  float ws = shell->rect.w * sina;
  float hc = shell->rect.h * cosa;
  float hs = shell->rect.h * sina;

  area->x = shell->x;
  area->y = shell->y;
  area->w = fabs(wc) + fabs(hs);
  area->h = fabs(ws) + fabs(hc);
  area->expand = 0;
}

static void get_circ_bb(struct shell *shell, struct area *area) {
  area->x = shell->x;
  area->y = shell->y;
  area->w = shell->circ.radius * 2;
  area->h = shell->circ.radius * 2;
  area->expand = 0;
}

static void get_block_bb(struct block *block, struct area *area) {
  struct shell shell;

  get_shell(&shell, &block->shape);
  if (block->body) {
    shell.x = block->body->m_position.x;
    shell.y = block->body->m_position.y;
    shell.angle = block->body->m_rotation;
  }

  if (shell.type == SHELL_CIRC)
    get_circ_bb(&shell, area);
  else
    get_rect_bb(&shell, area);
}

static int block_inside_area(struct block *block, struct area *area) {
  struct area bb;

  get_block_bb(block, &bb);

  const double modified_w = area->w + area->expand;
  const double modified_h = area->h + area->expand;

  return bb.x - bb.w / 2 >= area->x - modified_w / 2 &&
         bb.x + bb.w / 2 <= area->x + modified_w / 2 &&
         bb.y - bb.h / 2 >= area->y - modified_h / 2 &&
         bb.y + bb.h / 2 <= area->y + modified_h / 2;
}

void mark_overlaps(struct arena *arena) {
  b2Contact *contact;
  struct block *block;

  b2ContactManager_CleanContactList(&arena->world->m_contactManager);
  b2World_CleanBodyList(arena->world);
  b2ContactManager_Collide(&arena->world->m_contactManager);

  for (block = arena->design.design_blocks.head; block; block = block->next) {
    block->overlap = false;
    if (!block_inside_area(block, &arena->design.build_area))
      block->overlap = true;
  }

  for (contact = arena->world->m_contactList; contact;
       contact = contact->m_next) {
    if (contact->m_manifoldCount > 0) {
      block = (struct block *)contact->m_shape1->m_userData;
      block->overlap = true;
      block = (struct block *)contact->m_shape2->m_userData;
      block->overlap = true;
    }
  }

  for (block = arena->design.design_blocks.head; block; block = block->next) {
    if (!block->in_drag_set && block != arena->new_block)
      block->overlap = false;
  }

  for (block = arena->design.level_blocks.head; block; block = block->next)
    block->overlap = false;
}

void delete_rod_joints(struct design *design, struct rod *rod) {
  remove_attach_node(&rod->from->att, rod->from_att);
  free(rod->from_att);
  if (!rod->from->att.head && !rod->from->gen) {
    remove_joint(&design->joints, rod->from);
    free(rod->from);
  }

  remove_attach_node(&rod->to->att, rod->to_att);
  free(rod->to_att);
  if (!rod->to->att.head && !rod->to->gen) {
    remove_joint(&design->joints, rod->to);
    free(rod->to);
  }
}

void delete_wheel_joints(struct design *design, struct wheel *wheel) {
  int i;

  remove_attach_node(&wheel->center->att, wheel->center_att);
  free(wheel->center_att);
  if (!wheel->center->att.head && !wheel->center->gen) {
    remove_joint(&design->joints, wheel->center);
    free(wheel->center);
  }

  for (i = 0; i < 4; i++) {
    if (wheel->spokes[i]->att.head) {
      wheel->spokes[i]->gen = NULL;
    } else {
      remove_joint(&design->joints, wheel->spokes[i]);
      free(wheel->spokes[i]);
    }
  }

  for (i = 0; i < 4; i++) {
    if (!wheel->inner[i])
      continue;
    if (wheel->inner[i]->att.head) {
      wheel->inner[i]->gen = NULL;
    } else {
      remove_joint(&design->joints, wheel->inner[i]);
      free(wheel->inner[i]);
    }
  }
}

void delete_block(struct arena *arena, struct block *block) {
  struct design *design = &arena->design;
  struct shape *shape = &block->shape;

  switch (shape->type) {
  case SHAPE_ROD:
    delete_rod_joints(design, &shape->rod);
    break;
  case SHAPE_WHEEL:
    delete_wheel_joints(design, &shape->wheel);
  }

  b2World_DestroyBody(arena->world, block->body);
  remove_block(&design->design_blocks, block);
  free(block);

  mark_overlaps(arena);

  design->modcount++;
}

// Returns true if all player blocks are legal (not overlapping and inside build
// area)
bool is_design_legal(struct design *design) {
  struct block *block;
  // Check all player blocks for overlap or being outside build area
  for (block = design->design_blocks.head; block; block = block->next) {
    if (block->overlap) {
      return false;
    }
  }
  return true;
}

void action_pan(struct arena *arena, int x, int y) {
  float dx_world;
  float dy_world;

  dx_world = (x - arena->cursor_x) * arena->view.scale * 2;
  dy_world = (y - arena->cursor_y) * arena->view.scale * 2;

  arena->view.x -= dx_world;
  arena->view.y -= dy_world;
}

void arena_hit_test_update(struct arena *arena) {
  float x_world, y_world;
  hit_test_state_t *ht = (hit_test_state_t *)arena->hit_test_state;

  if (arena->state == STATE_RUNNING || arena->state == STATE_RUNNING_PAN ||
      arena->state == STATE_MOVE)
    return;

  if (ht->sticky) {
    float dx = (float)(arena->cursor_x - ht->ref_px);
    float dy = (float)(arena->cursor_y - ht->ref_py);
    bool mouse_moved =
        (dx * dx + dy * dy) > (float)(EDITOR_HIT_TEST_REFRESH_PIXELS *
                                      EDITOR_HIT_TEST_REFRESH_PIXELS);
    bool design_changed = (arena->design.modcount != ht->last_modcount);
    if (mouse_moved || design_changed) {
      ht->sticky = false;
      ht->candidates.clear();
    }
  }

  if (!ht->sticky) {
    pixel_to_world(&arena->view, arena->cursor_x, arena->cursor_y, &x_world,
                   &y_world);
    ht->candidates = joint_hit_test_multi(arena, x_world, y_world);
    ht->sel_idx = 0;
    ht->last_modcount = arena->design.modcount;
  }
}

/* Candidates are refreshed once per drawn frame by arena_hit_test_update, but
 * input events can arrive between frames. If the design changed since the
 * candidates were collected, they may point at freed joints (#148), so
 * recollect them at (x_world, y_world) before they are read. */
static void hit_test_refresh_if_stale(struct arena *arena, float x_world,
                                      float y_world) {
  hit_test_state_t *ht = (hit_test_state_t *)arena->hit_test_state;
  if (arena->design.modcount == ht->last_modcount)
    return;
  ht->sticky = false;
  ht->candidates = joint_hit_test_multi(arena, x_world, y_world);
  ht->sel_idx = 0;
  ht->last_modcount = arena->design.modcount;
}

void action_none(struct arena *arena, int x, int y) {
  float x_world, y_world;
  struct block *block;
  hit_test_state_t *ht = (hit_test_state_t *)arena->hit_test_state;

  if (arena->state == STATE_RUNNING || arena->state == STATE_RUNNING_PAN)
    return;

  pixel_to_world(&arena->view, x, y, &x_world, &y_world);
  hit_test_refresh_if_stale(arena, x_world, y_world);

  /* Candidates are maintained by arena_hit_test_update (called every frame).
   * Just read from the hit test state here. */
  if (ht->candidates.size() != 0) {
    arena->hover_joint = ht->candidates[ht->sel_idx];
    arena->hover_block = NULL;
    return;
  }

  block = block_hit_test(arena, x_world, y_world);
  if (block) {
    arena->hover_joint = NULL;
    arena->hover_block = block;
    return;
  }

  arena->hover_joint = NULL;
  arena->hover_block = NULL;
}

void move_joint(struct arena *arena, struct joint *joint, double x, double y);

void update_wheel_joints2(struct wheel *wheel) {
  double a[4] = {
      0.0,
      3.141592653589793 / 2,
      3.141592653589793,
      4.71238898038469,
  };
  double x, y;
  int i;

  x = wheel->center->x;
  y = wheel->center->y;

  for (i = 0; i < 4; i++) {
    wheel->spokes[i]->x = x + fp_cos(wheel->angle + a[i]) * wheel->radius;
    wheel->spokes[i]->y = y + fp_sin(wheel->angle + a[i]) * wheel->radius;
  }

  for (i = 0; i < 4; i++) {
    if (!wheel->inner[i])
      continue;
    wheel->inner[i]->x = x + wheel_inner_dx[i];
    wheel->inner[i]->y = y + wheel_inner_dy[i];
  }
}

void update_box_joints2(struct box *box) {
  double x = box->x;
  double y = box->y;
  double w_half = box->w / 2;
  double h_half = box->h / 2;

  double x0 = fp_cos(box->angle) * w_half;
  double y0 = fp_sin(box->angle) * w_half;
  double x1 = fp_sin(box->angle) * h_half;
  double y1 = -fp_cos(box->angle) * h_half;

  box->center->x = x;
  box->center->y = y;

  box->corners[0]->x = x + x0 + x1;
  box->corners[0]->y = y + y0 + y1;

  box->corners[1]->x = x - x0 + x1;
  box->corners[1]->y = y - y0 + y1;

  box->corners[2]->x = x + x0 - x1;
  box->corners[2]->y = y + y0 - y1;

  box->corners[3]->x = x - x0 - x1;
  box->corners[3]->y = y - y0 - y1;
}

void update_joints2(struct block *block) {
  struct shape *shape = &block->shape;

  switch (shape->type) {
  case SHAPE_BOX:
    update_box_joints2(&shape->box);
    break;
  case SHAPE_WHEEL:
    update_wheel_joints2(&shape->wheel);
    break;
  }
}

void update_wheel_joints(struct arena *arena, struct wheel *wheel) {
  double a[4] = {
      0.0,
      3.141592653589793 / 2,
      3.141592653589793,
      4.71238898038469,
  };
  double spoke_x, spoke_y;
  double x, y;
  int i;

  x = wheel->center->x;
  y = wheel->center->y;

  for (i = 0; i < 4; i++) {
    spoke_x = x + fp_cos(wheel->angle + a[i]) * wheel->radius;
    spoke_y = y + fp_sin(wheel->angle + a[i]) * wheel->radius;
    move_joint(arena, wheel->spokes[i], spoke_x, spoke_y);
  }

  for (i = 0; i < 4; i++) {
    if (!wheel->inner[i])
      continue;
    move_joint(arena, wheel->inner[i], x + wheel_inner_dx[i],
               y + wheel_inner_dy[i]);
  }
}

void update_joints(struct arena *arena, struct block *block) {
  struct shape *shape = &block->shape;

  switch (shape->type) {
  case SHAPE_WHEEL:
    update_wheel_joints(arena, &shape->wheel);
    break;
  }
}

void update_body(struct arena *arena, struct block *block) {
  b2World_DestroyBody(arena->world, block->body);
  gen_block(arena->world, block);

  arena->design.modcount++;
}

/* does this rod place the joint when a design is loaded? The first block
 * attached to a free joint is the one that creates it (see export.cpp) */
static bool rod_owns_joint(struct block *block, struct joint *joint) {
  return joint->gen == NULL && joint->att.head &&
         joint->att.head->block == block;
}

// a rod moved a free joint: whatever is derived from it moves with it
static void set_owned_joint(struct joint *joint, double x, double y) {
  if (joint->x == x && joint->y == y)
    return;
  joint->x = x;
  joint->y = y;
  for (struct attach_node *n = joint->att.head; n; n = n->next) {
    if (n->block->shape.type == SHAPE_WHEEL &&
        n->block->shape.wheel.center == joint)
      update_wheel_joints2(&n->block->shape.wheel);
  }
}

extern "C" void normalize_design(struct design *design) {
  for (struct block *block = design->design_blocks.head; block;
       block = block->next) {
    if (block->shape.type != SHAPE_ROD)
      continue;
    struct rod *rod = &block->shape.rod;
    double e[4];
    if (rod->from->x != rod->ends[0] || rod->from->y != rod->ends[1] ||
        rod->to->x != rod->ends[2] || rod->to->y != rod->ends[3])
      rod_set_geometry_from_ends(rod);
    // where loading puts the ends of a rod with these values
    rod_endpoints(rod->x, rod->y, rod->length, rod->angle, &e[0], &e[1], &e[2],
                  &e[3]);
    if (rod_owns_joint(block, rod->from))
      set_owned_joint(rod->from, e[0], e[1]);
    if (rod_owns_joint(block, rod->to))
      set_owned_joint(rod->to, e[2], e[3]);
    rod->ends[0] = rod->from->x;
    rod->ends[1] = rod->from->y;
    rod->ends[2] = rod->to->x;
    rod->ends[3] = rod->to->y;
  }
  reorder_joints(design);
}

void move_joint(struct arena *arena, struct joint *joint, double x, double y) {
  struct attach_node *node;

  joint->x = x;
  joint->y = y;

  for (node = joint->att.head; node; node = node->next) {
    update_joints(arena, node->block);
    update_body(arena, node->block);
  }
}

void move_root_block(struct block *block, double x, double y) {
  if (block->shape.type == SHAPE_BOX) {
    block->shape.box.x = x;
    block->shape.box.y = y;
  }
}

void update_move(struct arena *arena, double dx, double dy) {
  MoveState *ms = static_cast<MoveState *>(arena->move_state);

  for (JointMoveEntry &e : ms->root_joints) {
    e.joint->x = e.orig_x + dx;
    e.joint->y = e.orig_y + dy;
  }

  for (BlockMoveEntry &e : ms->root_blocks)
    move_root_block(e.block, e.orig_x + dx, e.orig_y + dy);

  for (struct block *b : ms->blocks)
    update_joints2(b);

  for (struct block *b : ms->blocks)
    update_body(arena, b);

  mark_overlaps(arena);

  arena->design.modcount++;
}

void action_move(struct arena *arena, int x, int y) {
  if (arena->lock_if_preview_solves && arena->preview_has_won) {
    return;
  }

  float x_world;
  float y_world;
  float dx;
  float dy;

  float adjustment_mult = 1;
  for (int i = arena->fine_adjustment_factor; i < 0; i++) {
    adjustment_mult *= 0.5;
  }

  pixel_to_world(&arena->view, x, y, &x_world, &y_world);

  dx = x_world - arena->move_orig_x;
  dy = y_world - arena->move_orig_y;
  dx *= adjustment_mult;
  dy *= adjustment_mult;

  update_move(arena, dx, dy);
}

bool new_rod_attached(struct rod *rod) {
  return rod->to->gen || rod->to_att->prev;
}

void attach_new_rod(struct design *design, struct block *block,
                    struct joint *joint) {
  struct rod *rod = &block->shape.rod;

  remove_joint(&design->joints, rod->to);
  free(rod->to);
  free(rod->to_att);

  rod->to = joint;
  rod->to_att = new_attach_node(block);
  append_attach_node(&joint->att, rod->to_att);
}

void attach_new_wheel(struct arena *arena, struct block *block,
                      struct joint *joint) {
  struct design *design = &arena->design;
  struct wheel *wheel = &block->shape.wheel;

  remove_joint(&design->joints, wheel->center);
  free(wheel->center);
  free(wheel->center_att);

  wheel->center = joint;
  wheel->center_att = new_attach_node(block);
  append_attach_node(&joint->att, wheel->center_att);

  update_joints(arena, block);
}

void detach_new_rod(struct design *design, struct block *block, double x,
                    double y) {
  struct rod *rod = &block->shape.rod;

  remove_attach_node(&rod->to->att, rod->to_att);
  free(rod->to_att);
  if (!rod->to->att.head && !rod->to->gen) {
    remove_joint(&design->joints, rod->to);
    free(rod->to);
  }

  rod->to = new_joint(NULL, x, y);
  append_joint(&design->joints, rod->to);
  rod->to_att = new_attach_node(block);
  append_attach_node(&rod->to->att, rod->to_att);
}

void detach_new_wheel(struct arena *arena, struct block *block, double x,
                      double y) {
  struct design *design = &arena->design;
  struct wheel *wheel = &block->shape.wheel;

  remove_attach_node(&wheel->center->att, wheel->center_att);
  free(wheel->center_att);
  if (!wheel->center->att.head && !wheel->center->gen) {
    remove_joint(&design->joints, wheel->center);
    free(wheel->center);
  }

  wheel->center = new_joint(NULL, x, y);
  append_joint(&design->joints, wheel->center);
  wheel->center_att = new_attach_node(block);
  append_attach_node(&wheel->center->att, wheel->center_att);

  update_joints(arena, block);
}

void adjust_new_rod(struct rod *rod) {
  double dx = rod->to->x - rod->from->x;
  double dy = rod->to->y - rod->from->y;
  double len = sqrt(dx * dx + dy * dy);

  if (len >= 10.0)
    return;

  if (len == 0.0) {
    dx = 10.0;
    dy = 0.0;
  } else {
    dx *= 10.0 / len;
    dy *= 10.0 / len;
  }
  rod->to->x = rod->from->x + dx;
  rod->to->y = rod->from->y + dy;
}

void action_new_rod(struct arena *arena, int x, int y) {
  if (arena->lock_if_preview_solves && arena->preview_has_won) {
    return;
  }

  struct rod *rod = &arena->new_block->shape.rod;
  float x_world;
  float y_world;
  struct joint *joint;
  bool attached;

  pixel_to_world(&arena->view, x, y, &x_world, &y_world);

  attached = new_rod_attached(rod);

  joint = joint_hit_test_exclude_rod(arena, x_world, y_world, rod, attached);

  if (!attached) {
    if (joint) {
      attach_new_rod(&arena->design, arena->new_block, joint);
    } else {
      rod->to->x = x_world;
      rod->to->y = y_world;
      adjust_new_rod(rod);
    }
  } else {
    if (!joint) {
      detach_new_rod(&arena->design, arena->new_block, x_world, y_world);
    } else if (joint != rod->to) {
      detach_new_rod(&arena->design, arena->new_block, x_world, y_world);
      attach_new_rod(&arena->design, arena->new_block, joint);
    }
  }

  update_body(arena, arena->new_block);
  mark_overlaps(arena);

  arena->hover_joint = joint_hit_test(arena, x_world, y_world);
}

void action_new_wheel(struct arena *arena, int x, int y) {
  if (arena->lock_if_preview_solves && arena->preview_has_won) {
    return;
  }

  struct wheel *wheel = &arena->new_block->shape.wheel;
  float x_world;
  float y_world;
  struct joint *joint;
  bool attached;

  pixel_to_world(&arena->view, x, y, &x_world, &y_world);

  attached = wheel->center->gen || wheel->center_att->prev;

  joint =
      joint_hit_test_exclude_wheel(arena, x_world, y_world, wheel, attached);

  if (!attached) {
    if (joint) {
      attach_new_wheel(arena, arena->new_block, joint);
    } else {
      move_joint(arena, wheel->center, x_world, y_world);
    }
  } else {
    if (!joint) {
      detach_new_wheel(arena, arena->new_block, x_world, y_world);
    } else if (joint != wheel->center) {
      detach_new_wheel(arena, arena->new_block, x_world, y_world);
      attach_new_wheel(arena, arena->new_block, joint);
    }
  }

  update_body(arena, arena->new_block);
  mark_overlaps(arena);

  arena->hover_joint = joint_hit_test(arena, x_world, y_world);
}

void mouse_down_delete(struct arena *arena, float x, float y) {
  struct block *block;

  block = block_hit_test(arena, x, y);
  if (block && !block->goal) {
    delete_block(arena, block);
    arena->hover_joint = joint_hit_test(arena, x, y);
  }
}

void arena_mouse_move_event(struct arena *arena, int x, int y) {
  switch (arena->state) {
  case STATE_NORMAL_PAN:
  case STATE_RUNNING_PAN:
    action_pan(arena, x, y);
    break;
  case STATE_NORMAL:
  case STATE_RUNNING:
    action_none(arena, x, y);
    break;
  case STATE_MOVE:
    action_move(arena, x, y);
    break;
  case STATE_NEW_ROD:
    action_new_rod(arena, x, y);
    break;
  case STATE_NEW_WHEEL:
    action_new_wheel(arena, x, y);
    break;
  }

  arena->cursor_x = x;
  arena->cursor_y = y;

  general_prng_add_entropy(x);
  general_prng_add_entropy(y);
}

void joint_dfs(struct arena *arena, struct joint *joint, bool value, bool all);
void block_dfs(struct arena *arena, struct block *block, bool value, bool all);

void mouse_up_move(struct arena *arena) {
  MoveState *ms = static_cast<MoveState *>(arena->move_state);
  bool overlap = false;

  for (struct block *b : ms->blocks) {
    if (b->overlap) {
      overlap = true;
      break;
    }
  }

  if (overlap)
    update_move(arena, 0.0, 0.0);

  /* Reset visited flags on all blocks and joints in the component so that
   * future DFS traversals work correctly.
   *
   * Ordering note: this must come AFTER the overlap check and update_move
   * above. block_dfs/joint_dfs unconditionally push_back into MoveState on
   * every node they visit, so calling them here repopulates the vectors with
   * the current positions as new orig_x/orig_y values. If update_move(0,0)
   * were called after this point, it would "reset" each piece to wherever it
   * already is — a no-op — leaving an illegally placed piece in place. */
  if (arena->move_orig_joint)
    joint_dfs(arena, arena->move_orig_joint, false, true);
  else
    block_dfs(arena, arena->move_orig_block, false, true);

  arena->move_orig_joint = NULL;
  arena->move_orig_block = NULL;

  ms->blocks.clear();
  ms->root_blocks.clear();
  ms->root_joints.clear();
}

void mouse_up_new_block(struct arena *arena) {
  if (arena->new_block->overlap) {
    delete_block(arena, arena->new_block);
    arena->hover_joint = NULL;
  }
}

void arena_mouse_button_up_event(struct arena *arena, int button) {
  if (button != 1) /* left */
    return;

  switch (arena->state) {
  case STATE_NORMAL_PAN:
    arena->state = STATE_NORMAL;
    break;
  case STATE_MOVE:
    mouse_up_move(arena);
    arena->state = STATE_NORMAL;
    normalize_design(&arena->design); // (#59)
    break;
  case STATE_NEW_ROD:
  case STATE_NEW_WHEEL:
    mouse_up_new_block(arena);
    arena->state = STATE_NORMAL;
    normalize_design(&arena->design); // (#59)
    break;
  case STATE_RUNNING_PAN:
    arena->state = STATE_RUNNING;
    break;
  }
}

/* block_dfs and joint_dfs traverse the connected component reachable from the
 * given block/joint, visiting each node exactly once (guarded by the visited
 * flag). On every visited node they push into MoveState unconditionally —
 * meaning they populate MoveState both when called with value=true (mousedown,
 * building the snapshot) and when called with value=false (mouseup, resetting
 * visited flags). See mouse_up_move for why this matters for ordering. */
void block_dfs(struct arena *arena, struct block *block, bool value, bool all) {
  struct shape *shape = &block->shape;
  MoveState *ms = static_cast<MoveState *>(arena->move_state);
  int i;

  if (block->in_drag_set == value)
    return;
  block->in_drag_set = value;

  ms->blocks.push_back(block);

  switch (shape->type) {
  case SHAPE_BOX: {
    BlockMoveEntry e;
    e.block = block;
    e.orig_x = block->shape.box.x;
    e.orig_y = block->shape.box.y;
    ms->root_blocks.push_back(e);
    joint_dfs(arena, shape->box.center, value, all);
    for (i = 0; i < 4; i++)
      joint_dfs(arena, shape->box.corners[i], value, all);
    break;
  }
  case SHAPE_ROD:
    if (all) {
      joint_dfs(arena, shape->rod.from, value, all);
      joint_dfs(arena, shape->rod.to, value, all);
    }
    break;
  case SHAPE_WHEEL:
    if (all)
      joint_dfs(arena, shape->wheel.center, value, all);
    for (i = 0; i < 4; i++)
      joint_dfs(arena, shape->wheel.spokes[i], value, all);
    for (i = 0; i < 4; i++)
      if (shape->wheel.inner[i])
        joint_dfs(arena, shape->wheel.inner[i], value, all);
    break;
  }

  arena->design.modcount++;
}

void joint_dfs(struct arena *arena, struct joint *joint, bool value, bool all) {
  struct attach_node *node;
  MoveState *ms = static_cast<MoveState *>(arena->move_state);

  if (joint->in_drag_set == value)
    return;
  joint->in_drag_set = value;

  if (!joint->gen) {
    JointMoveEntry e;
    e.joint = joint;
    e.orig_x = joint->x;
    e.orig_y = joint->y;
    ms->root_joints.push_back(e);
  }

  if (all && joint->gen)
    block_dfs(arena, joint->gen, value, all);

  for (node = joint->att.head; node; node = node->next)
    block_dfs(arena, node->block, value, all);

  arena->design.modcount++;
}

void resolve_joint(struct arena *arena, struct joint *joint) {
  struct block *block;

  while (joint->gen) {
    block = joint->gen;
    if (block->shape.type == SHAPE_BOX) {
      arena->move_orig_block = block;
      return;
    } else if (block->shape.type == SHAPE_WHEEL) {
      joint = block->shape.wheel.center;
    }
  }

  arena->move_orig_joint = joint;
}

void mouse_down_move(struct arena *arena, float x, float y) {
  hit_test_state_t *ht = (hit_test_state_t *)arena->hit_test_state;
  arena->move_orig_joint = NULL;
  arena->move_orig_block = NULL;

  hit_test_refresh_if_stale(arena, x, y);
  if (ht->candidates.size() != 0) {
    resolve_joint(arena, ht->candidates[ht->sel_idx]);
    arena->state = STATE_MOVE;
    arena->move_orig_x = x;
    arena->move_orig_y = y;
    if (arena->move_orig_joint)
      joint_dfs(arena, arena->move_orig_joint, true, false);
    else
      block_dfs(arena, arena->move_orig_block, true, false);
  } else if (arena->hover_block) {
    arena->state = STATE_MOVE;
    arena->move_orig_x = x;
    arena->move_orig_y = y;
    arena->move_orig_block = arena->hover_block;
    block_dfs(arena, arena->hover_block, true, true);
  } else {
    arena->state = STATE_NORMAL_PAN;
  }
}

void mouse_down_rod(struct arena *arena, float x, float y) {
  struct design *design = &arena->design;
  struct block *block;
  struct joint *j0, *j1;
  struct attach_node *att0, *att1;
  bool solid = arena->tool == TOOL_SOLID_ROD;

  block = (struct block *)malloc(sizeof(*block));
  /* TODO: block->uid not initialised here; known bug — may violate UID ordering
   * invariant if merge_design is called on this design before export reassigns
   * UIDs */
  block->prev = NULL;
  block->next = NULL;

  j0 = arena->hover_joint;
  if (!j0) {
    j0 = new_joint(NULL, x, y);
    append_joint(&design->joints, j0);
  }
  att0 = new_attach_node(block);
  append_attach_node(&j0->att, att0);

  j1 = new_joint(NULL, x, y);
  append_joint(&design->joints, j1);
  att1 = new_attach_node(block);
  append_attach_node(&j1->att, att1);

  block->shape.type = SHAPE_ROD;
  block->shape.rod.from = j0;
  block->shape.rod.from_att = att0;
  block->shape.rod.to = j1;
  block->shape.rod.to_att = att1;
  block->shape.rod.width = solid ? 8.0 : 4.0;
  adjust_new_rod(&block->shape.rod);
  rod_set_geometry_from_ends(&block->shape.rod); // (#59)

  block->material = solid ? &solid_rod_material : &water_rod_material;
  block->type_id = solid ? FCSIM_SOLID_ROD : FCSIM_ROD;
  block->goal = false;
  block->overlap = false;
  block->in_drag_set = false;

  arena->new_block = block;

  gen_block(arena->world, block);

  append_block(&design->design_blocks, block);

  arena->hover_joint = j0;

  arena->state = STATE_NEW_ROD;

  mark_overlaps(arena);

  design->modcount++;
}

void mouse_down_wheel(struct arena *arena, float x, float y) {
  struct design *design = &arena->design;
  struct block *block;
  struct joint *j0;
  struct attach_node *att0;

  block = (struct block *)malloc(sizeof(*block));
  /* TODO: block->uid not initialised here; known bug — may violate UID ordering
   * invariant if merge_design is called on this design before export reassigns
   * UIDs */
  block->prev = NULL;
  block->next = NULL;

  j0 = arena->hover_joint;
  if (!j0 || has_wheel(j0, NULL)) {
    j0 = new_joint(NULL, x, y);
    append_joint(&design->joints, j0);
  }
  att0 = new_attach_node(block);
  append_attach_node(&j0->att, att0);

  block->shape.type = SHAPE_WHEEL;
  block->shape.wheel.center = j0;
  block->shape.wheel.center_att = att0;
  block->shape.wheel.radius = 20.0;
  block->shape.wheel.angle = 0.0;

  switch (arena->tool) {
  case TOOL_WHEEL:
    block->shape.wheel.spin = 0;
    break;
  case TOOL_CW_WHEEL:
    block->shape.wheel.spin = 5;
    break;
  case TOOL_CCW_WHEEL:
    block->shape.wheel.spin = -5;
    break;
  }

  double a[4] = {
      0.0,
      3.141592653589793 / 2,
      3.141592653589793,
      4.71238898038469,
  };
  double spoke_x, spoke_y;
  int i;

  for (i = 0; i < 4; i++) {
    spoke_x = j0->x + fp_cos(a[i]) * 20.0;
    spoke_y = j0->y + fp_sin(a[i]) * 20.0;
    block->shape.wheel.spokes[i] = new_joint(block, spoke_x, spoke_y);
    append_joint(&design->joints, block->shape.wheel.spokes[i]);
  }
  /* radius 20: sets no inner joints (they need radius > 20) */
  add_wheel_inner_joints(design, block);

  block->material = &solid_material;
  block->goal = false;
  block->overlap = false;
  block->in_drag_set = false;

  switch (arena->tool) {
  case TOOL_WHEEL:
    block->type_id = FCSIM_WHEEL;
    break;
  case TOOL_CW_WHEEL:
    block->type_id = FCSIM_CW_WHEEL;
    break;
  case TOOL_CCW_WHEEL:
    block->type_id = FCSIM_CCW_WHEEL;
    break;
  }

  arena->new_block = block;

  gen_block(arena->world, block);

  append_block(&design->design_blocks, block);

  arena->hover_joint = j0;

  arena->state = STATE_NEW_WHEEL;

  mark_overlaps(arena);

  design->modcount++;
}

bool inside_area(struct area *area, double x, double y) {
  double w_half = (area->w + area->expand) / 2;
  double h_half = (area->h + area->expand) / 2;

  return x > area->x - w_half && x < area->x + w_half && y > area->y - h_half &&
         y < area->y + h_half;
}

int block_list_len(struct block_list *list) {
  struct block *block;
  int res = 0;

  for (block = list->head; block; block = block->next)
    res++;

  return res;
}

int design_piece_count(struct block_list *list) {
  struct block *block;
  int res = 0;

  for (block = list->head; block; block = block->next)
    if (!block->goal)
      res++;

  return res;
}

const int MAX_PIECES_HARD_CAP = 300;
static void mouse_down_tool_edit(struct arena *arena, float x, float y) {
  if (arena->tool == TOOL_MOVE) {
    mouse_down_move(arena, x, y);
    return;
  }

  if (arena->tool == TOOL_DELETE) {
    mouse_down_delete(arena, x, y);
    return;
  }

  if (block_list_len(&arena->design.design_blocks) >= MAX_PIECES_HARD_CAP)
    return;

  if (arena->tool == TOOL_ROD || arena->tool == TOOL_SOLID_ROD) {
    mouse_down_rod(arena, x, y);
    return;
  }

  if (arena->tool == TOOL_WHEEL || arena->tool == TOOL_CW_WHEEL ||
      arena->tool == TOOL_CCW_WHEEL) {
    mouse_down_wheel(arena, x, y);
    return;
  }
}

void mouse_down_tool(struct arena *arena, float x, float y) {
  mouse_down_tool_edit(arena, x, y);
  normalize_design(&arena->design); // (#59)
}

void arena_mouse_button_down_event(struct arena *arena, int button) {
  int x = arena->cursor_x;
  int y = arena->cursor_y;
  float x_world;
  float y_world;

  if (button != 1) // left
    return;

  pixel_to_world(&arena->view, x, y, &x_world, &y_world);

  if (arena_mouse_click_button(arena))
    return;

  switch (arena->state) {
  case STATE_NORMAL:
    if (inside_area(&arena->design.build_area, x_world, y_world))
      mouse_down_tool(arena, x_world, y_world);
    else
      arena->state = STATE_NORMAL_PAN;
    break;
  case STATE_RUNNING:
    arena->state = STATE_RUNNING_PAN;
    break;
  }
}

void arena_scroll_event(struct arena *arena, int delta) {
  if (arena->shift) {
    // sign only
    delta = (delta > 0) ? 1 : -1;
    // change fine adjustment factor
    arena->fine_adjustment_factor += delta;
    // clamp in the range (-50, 0)
    if (arena->fine_adjustment_factor < -50) {
      arena->fine_adjustment_factor = -50;
    } else if (arena->fine_adjustment_factor > 0) {
      arena->fine_adjustment_factor = 0;
    }
  } else {
    // zoom
    arena->view.scale *= (1.0f - delta * 0.05f);
  }
}

void arena_size_event(struct arena *arena, float width, float height) {
  arena->view.width = width;
  arena->view.height = height;
}
