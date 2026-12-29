#ifdef __wasm__
#include "stddef.h"
#else
#include <cstddef>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#endif
#include "arena.hpp"
#include "interval.h"
#include "stl_compat.h"
#include <box2d/b2BroadPhase.h>
#include <box2d/b2World.h>

struct checksum_state_t {
  uint64_t value = 0;
  uint64_t joint_uid = 0;
};

uint64_t _checksum_value_combine(uint64_t x, uint64_t y) {
  x = x * 0x6a999a34a7c5df1bull + y + 0xd10dbc37a7c9b29bull;
  x ^= x >> 33;
  return x;
}

void _add_value_to_checksum(checksum_state_t &state, uint64_t x) {
  state.value = _checksum_value_combine(state.value, x);
}

void _add_value_to_checksum(checksum_state_t &state, double x) {
  union {
    double as_double;
    uint64_t as_uint64;
  } union_value;
  union_value.as_double = x;
  _add_value_to_checksum(state, union_value.as_uint64);
}

void _add_area_to_checksum(checksum_state_t &state, struct area *area) {
  _add_value_to_checksum(state, area->x);
  _add_value_to_checksum(state, area->y);
  _add_value_to_checksum(state, area->w);
  _add_value_to_checksum(state, area->h);
  //_add_value_to_checksum(state, area->expand);
}

void _add_joint_to_checksum(checksum_state_t &state, struct joint *joint) {
  if (joint == nullptr) {
    _add_value_to_checksum(state, (uint64_t)(0));
    return;
  }
  _add_value_to_checksum(state, (uint64_t)(joint->_checksum_uid));
}

void _assign_joint_uid(checksum_state_t &state, struct joint *joint,
                       int phase) {
  if (joint == nullptr) {
    return;
  }
  switch (phase) {
  case 0: {
    // set initial id
    joint->_checksum_uid = ++state.joint_uid;
    break;
  }
  case 1: {
    // count neighbours
    if (joint->prev != nullptr) {
      joint->_checksum_uid = _checksum_value_combine(joint->_checksum_uid, 1);
      joint->_checksum_uid = _checksum_value_combine(
          joint->_checksum_uid, joint->prev->_checksum_uid);
    }
    if (joint->next != nullptr) {
      joint->_checksum_uid = _checksum_value_combine(joint->_checksum_uid, 2);
      joint->_checksum_uid = _checksum_value_combine(
          joint->_checksum_uid, joint->next->_checksum_uid);
    }
    break;
  }
  }
}

void _add_block_to_checksum(checksum_state_t &state, struct block *block,
                            int phase) {
  switch (phase) {
  case 0:
  case 1: {
    // joint-only passes
    switch (block->shape.type) {
    case shape_type::SHAPE_BOX: {
      _assign_joint_uid(state, block->shape.box.center, phase);
      for (int i = 0; i < 4; ++i) {
        _assign_joint_uid(state, block->shape.box.corners[i], phase);
      }
      break;
    }
    case shape_type::SHAPE_ROD: {
      _assign_joint_uid(state, block->shape.rod.from, phase);
      _assign_joint_uid(state, block->shape.rod.to, phase);
      break;
    }
    case shape_type::SHAPE_WHEEL: {
      _assign_joint_uid(state, block->shape.wheel.center, phase);
      for (int i = 0; i < 4; ++i) {
        _assign_joint_uid(state, block->shape.wheel.spokes[i], phase);
      }
      for (int i = 0; i < 4; ++i) {
        _assign_joint_uid(state, block->shape.wheel.inner[i], phase);
      }
      break;
    }
    }
    break;
  }
  case 2: {
    // gather main hash
    _add_value_to_checksum(state, (uint64_t)(block->type_id));
    _add_value_to_checksum(state, (uint64_t)(block->shape.type));
    switch (block->shape.type) {
    case shape_type::SHAPE_RECT: {
      _add_value_to_checksum(state, block->shape.rect.x);
      _add_value_to_checksum(state, block->shape.rect.y);
      _add_value_to_checksum(state, block->shape.rect.w);
      _add_value_to_checksum(state, block->shape.rect.h);
      _add_value_to_checksum(state, block->shape.rect.angle);
      break;
    }
    case shape_type::SHAPE_CIRC: {
      _add_value_to_checksum(state, block->shape.circ.x);
      _add_value_to_checksum(state, block->shape.circ.y);
      _add_value_to_checksum(state, block->shape.circ.radius);
      break;
    }
    case shape_type::SHAPE_BOX: {
      _add_value_to_checksum(state, block->shape.box.x);
      _add_value_to_checksum(state, block->shape.box.y);
      _add_value_to_checksum(state, block->shape.box.w);
      _add_value_to_checksum(state, block->shape.box.h);
      _add_value_to_checksum(state, block->shape.box.angle);
      _add_joint_to_checksum(state, block->shape.box.center);
      for (int i = 0; i < 4; ++i) {
        _add_joint_to_checksum(state, block->shape.box.corners[i]);
      }
      break;
    }
    case shape_type::SHAPE_ROD: {
      _add_joint_to_checksum(state, block->shape.rod.from);
      _add_joint_to_checksum(state, block->shape.rod.to);
      _add_value_to_checksum(state, block->shape.rod.width);
      break;
    }
    case shape_type::SHAPE_WHEEL: {
      _add_joint_to_checksum(state, block->shape.wheel.center);
      _add_value_to_checksum(state, block->shape.wheel.radius);
      _add_value_to_checksum(state, block->shape.wheel.angle);
      //_add_value_to_checksum(state, (uint64_t)(block->shape.wheel.spin));
      for (int i = 0; i < 4; ++i) {
        _add_joint_to_checksum(state, block->shape.wheel.spokes[i]);
      }
      if (block->shape.wheel.inner[0]) {
        for (int i = 0; i < 4; ++i) {
          _add_joint_to_checksum(state, block->shape.wheel.inner[i]);
        }
      }
      break;
    }
    }
    // shell is theoretically redundant, but we add it anyway
    shell shell_normalized;
    get_shell(&shell_normalized, &block->shape);
    _add_value_to_checksum(state, shell_normalized.x);
    _add_value_to_checksum(state, shell_normalized.y);
    _add_value_to_checksum(state, shell_normalized.angle);
    _add_value_to_checksum(state, (uint64_t)(shell_normalized.type));
    switch (shell_normalized.type) {
    case SHELL_CIRC: {
      _add_value_to_checksum(state, shell_normalized.circ.radius);
      break;
    }
    case SHELL_RECT: {
      _add_value_to_checksum(state, shell_normalized.rect.w);
      _add_value_to_checksum(state, shell_normalized.rect.h);
      break;
    }
    }
    break;
  }
  }
}

extern "C" int recalculate_design_checksum(struct design *design) {
  checksum_state_t state;
  struct block *block;
  for (int phase = 0; phase < 3; ++phase) {
    for (block = design->level_blocks.head; block; block = block->next)
      _add_block_to_checksum(state, block, phase);

    for (block = design->design_blocks.head; block; block = block->next)
      _add_block_to_checksum(state, block, phase);
  }
  _add_area_to_checksum(state, &design->build_area);
  _add_area_to_checksum(state, &design->goal_area);
  int result = (int)(state.value & 0x7fffffff);
  // require not 0
  if (result == 0) {
    result = 1;
  }
  design->actual_checksum = result;
  return result;
}

// How many ticks normal playback should run in this callback (#31). Timer
// callbacks come at whole-millisecond periods and are delayed by the browser
// (e.g. lined up with display frames), so a fixed number of ticks per
// callback never averages to the target rate. Instead count the ticks due
// at the target rate since the clock started.
static int64_t ticks_due(arena *the_arena, double now) {
  // at most this much backlog is caught up; beyond it (the simulation can't
  // keep up, e.g. hyperspeed) the clock restarts instead of bursting
  const double MAX_BACKLOG_MS = 250;
  if (!the_arena->clock_synced ||
      the_arena->clock_target_tps != _fcsim_target_tps) {
    the_arena->clock_synced = true;
    the_arena->clock_origin_ms = now;
    the_arena->clock_target_tps = _fcsim_target_tps;
    // the first tick is due immediately
    the_arena->clock_ticks = -1;
  }
  double due_total =
      (now - the_arena->clock_origin_ms) * the_arena->clock_target_tps / 1000.0;
  double due = due_total - the_arena->clock_ticks;
  if (due * 1000.0 / the_arena->clock_target_tps > MAX_BACKLOG_MS) {
    // run this callback's usual batch (all the time budget allows, at
    // hyperspeed) and count from here
    the_arena->clock_origin_ms = now;
    the_arena->clock_ticks = 0;
    return the_arena->tick_multiply;
  }
  return due < 1 ? 0 : (int64_t)due;
}

void apply_leap(b2World *world, design *design) {
  world->design_has_leaped = true;

  for (block *block = design->design_blocks.head; block; block = block->next) {
    if (!block->goal && block->body != NULL && !b2Body_IsFrozen(block->body)) {
      b2Body *body = block->body;
      body->m_position.x += design->leap_dx;
      body->m_position.y += design->leap_dy;
      body->m_position0 = body->m_position;
      body->m_rotation0 = body->m_rotation;
      b2Body_WakeUp(body);
      b2Body_SynchronizeShapes(body);
    }
  }
  b2BroadPhase_Commit(world->m_broadPhase);
}

// apply after step()
void check_apply_leap(b2World *world, design *design) {
  if (design == NULL || world == NULL || world->design_has_leaped ||
      !is_design_leaping(design)) {
    return;
  }

  struct area *g = &design->goal_area;
  double gx = flash_twips(g->x), gy = flash_twips(g->y);
  double x0 = gx - g->w / 2, x1 = gx + g->w / 2;
  double y0 = gy - g->h / 2, y1 = gy + g->h / 2;
  struct block *block;

  for (block = design->design_blocks.head; block; block = block->next) {
    if (block->goal) {
      if (flash_block_inside(block, x0, x1, y0, y1)) {
        // there is a goal piece in the goal area. trigger leap
        apply_leap(world, design);
        return;
      }
    }
  }
}

extern "C" void tick_func(void *arg) {
  arena *the_arena = (arena *)arg;

  double time_start = time_precise_ms();
  // normal playback follows the real-time clock; stepping (and the CLI,
  // which steps one tick per call) runs tick_multiply ticks as before
  bool clocked = the_arena->single_ticks_remaining < 0;
  int64_t max_ticks = the_arena->tick_multiply;
  if (clocked && is_running(the_arena))
    max_ticks = ticks_due(the_arena, time_start);
  else
    the_arena->clock_synced = false;
  for (int64_t i = 0; is_running(the_arena) &&
                      the_arena->single_ticks_remaining != 0 && i < max_ticks;
       ++i) {
    if (the_arena->single_ticks_remaining > 0)
      the_arena->single_ticks_remaining--;
#ifdef CLI
    // log all blocks just before step, only if FCSIM_TRACE is set: it costs
    // a flushed line per block per tick, which makes runs several times slower
    static const bool trace = std::getenv("FCSIM_TRACE") != nullptr;
    if (trace) {
      std::cerr << std::setprecision(17);
      std::cerr << "Tick " << the_arena->tick << std::endl;
      for (block *block_ptr = the_arena->design.design_blocks.head; block_ptr;
           block_ptr = block_ptr->next) {
        b2Body *body_ptr = block_ptr->body;
        std::cerr << "- ID = " << block_ptr->uid
                  << ", Type = " << (int)block_ptr->type_id << ", Pos = ("
                  << body_ptr->m_position.x << ", " << body_ptr->m_position.y
                  << "), Vel = (" << body_ptr->m_linearVelocity.x << ", "
                  << body_ptr->m_linearVelocity.y
                  << "), Ang = " << body_ptr->m_rotation
                  << ", AngVel = " << body_ptr->m_angularVelocity << std::endl;
      }
    }
#endif
    step(the_arena->world);
    check_apply_leap(the_arena->world, &the_arena->design);
    the_arena->tick++;
    if (clocked)
      the_arena->clock_ticks++;
    if (!the_arena->has_won &&
        goal_blocks_inside_goal_area(&the_arena->design)) {
      the_arena->has_won = true;
      the_arena->tick_solve = the_arena->tick;
      if (!the_arena->first_time_victory_triggered) {
        the_arena->first_time_victory_timestamp_ms = time_start;
        the_arena->first_time_victory_triggered = true;
      }
      if (the_arena->autostop_on_solve) {
        the_arena->autostop_on_solve = false;
        the_arena->single_ticks_remaining = 0;
        break;
      }
    }
    double time_end = time_precise_ms();
    if (time_end - time_start >= the_arena->tick_ms)
      break;
  }

  if (the_arena->preview_goal_piece_trajectory) {
    // use remaining time budget for preview hyperspeed
    if (the_arena->preview_trail == nullptr) {
      the_arena->preview_trail = _new<multi_trail_t>();
    }
    multi_trail_t *all_trails = (multi_trail_t *)the_arena->preview_trail;
    if (the_arena->preview_design == nullptr ||
        the_arena->preview_design->modcount != the_arena->design.modcount) {
      // refresh preview design
      // manually clear old data
      the_arena->preview_has_won = false;
      if (the_arena->preview_world) {
        free_world(the_arena->preview_world, the_arena->preview_design);
      }
      the_arena->preview_world = nullptr;
      if (the_arena->preview_design) {
        free_design(the_arena->preview_design);
      }
      the_arena->preview_design = nullptr;
      // populate new data from clone
      the_arena->preview_design = clean_copy_design(&the_arena->design);
      the_arena->preview_world = gen_world(the_arena->preview_design);
      // clear trails
      all_trails->trails.clear();
    }
    bool is_preview_design_legal = is_design_legal(the_arena->preview_design);
    // tick until time budget is exhausted
    while (all_trails->accepting()) {
      all_trails->submit_frame(the_arena->preview_design);
      step(the_arena->preview_world);
      check_apply_leap(the_arena->preview_world, the_arena->preview_design);
      if (is_preview_design_legal &&
          goal_blocks_inside_goal_area(the_arena->preview_design)) {
        the_arena->preview_has_won = true;
      }
      double time_end = time_precise_ms();
      if (time_end - time_start >= the_arena->tick_ms)
        break;
    }
  }
}

bool multi_trail_t::accepting() {
  const size_t PREVIEW_TICK_LIMIT = 10000;
  return trails.size() == 0 || trails[0].datapoints.size() < PREVIEW_TICK_LIMIT;
}

void multi_trail_t::submit_frame(design *current_design) {
  // scan for goal pieces
  size_t trail_index = 0;
  for (block *the_block = current_design->design_blocks.head; the_block;
       the_block = the_block->next) {
    if (the_block->goal) {
      // record position in the corresponding location
      while (trails.size() <= trail_index) {
        trails.emplace_back();
      }
      const b2Vec2 position = the_block->body->m_position;
      trails[trail_index].datapoints.push_back(position);
      trail_index++;
    }
  }
}
