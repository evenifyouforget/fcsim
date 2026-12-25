#include "arena.hpp"
#include "design_check.h"
#include "gl.h"
#include "text.h"
#include <fpmath/fpmath.h>

struct arena the_arena;

extern "C" char *export_design(struct design *design, char *user, char *name,
                               char *desc);

extern "C" {

void key_down(int key) { arena_key_down_event(&the_arena, key); }

void key_up(int key) { arena_key_up_event(&the_arena, key); }

void move(int x, int y) { arena_mouse_move_event(&the_arena, x, y); }

void button_down(int button) {
  arena_mouse_button_down_event(&the_arena, button);
}

void button_up(int button) { arena_mouse_button_up_event(&the_arena, button); }

void scroll(int delta) { arena_scroll_event(&the_arena, delta); }

void resize(int w, int h) {
  glViewport(0, 0, w, h);

  arena_size_event(&the_arena, w, h);
}

/* Exact numbers for loading and saving designs (#59). Call before init. */
void set_exact(int load, int save) {
  fp_exact_load = load;
  fp_exact_save = save;
}

void init(char *xml, int len, int expect_checksum) {
  bool res;

  res = arena_compile_shaders();
  res = text_compile_shaders();
  /*
  if (!res)
          exit(1);
  */

  arena_init(&the_arena, 800, 800, xml, len);
  the_arena.design.expect_checksum = expect_checksum;
}

int get_main_design_checksum() {
  return recalculate_design_checksum(&the_arena.design);
}

char *do_export(char *user, char *name, char *desc) {
  return export_design(&the_arena.design, user, name, desc);
}

/* #230: 1 if the design will load back the same after saving it (with exact
 * numbers), 0 if the online file format can't hold it. */
int export_round_trips() { return design_round_trips(&the_arena.design); }

void draw(void) { arena_draw(&the_arena); }

void call(void (*func)(void *arg), void *arg) { func(arg); }

} // extern "C"
