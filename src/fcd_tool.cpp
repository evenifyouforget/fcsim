// Command line tool for the binary design file format (#179), used by the
// tests and for converting files. See docs/design-file-format.md.
//
//   fcd_tool dump FILE.fcd        print the text dump (exit 1: bad file)
//   fcd_tool xml-dump FILE.xml    load an XML design (exact numbers) and
//                                 print its text dump
//   fcd_tool from-xml IN.xml OUT  load an XML design (exact numbers) and
//                                 write a .fcd file
//   fcd_tool reencode IN.fcd OUT  read a .fcd file and write it again
//   fcd_tool ftlib-dump, from-ftlib
//                                 the same for ftlib's text format
//   fcd_tool check-xml, check-ftlib IN
//                                 design -> file -> design must change
//                                 nothing; exit 1 and say what differs if
//                                 it does
#include "design_check.h"

extern "C" {
#include "design_file.h"
#include "graph.h"
#include "xml.h"
}

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fpmath/fpmath.h>
#include <string>
#include <vector>

static bool read_file(const char *path, std::vector<uint8_t> &out) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return false;
  uint8_t buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0)
    out.insert(out.end(), buf, buf + n);
  bool ok = !ferror(f);
  fclose(f);
  return ok;
}

static bool write_file(const char *path, const uint8_t *data, size_t len) {
  FILE *f = fopen(path, "wb");
  if (!f)
    return false;
  bool ok = fwrite(data, 1, len, f) == len;
  return fclose(f) == 0 && ok;
}

static std::string hex(double v) {
  uint64_t bits;
  memcpy(&bits, &v, sizeof bits);
  char buf[17];
  snprintf(buf, sizeof buf, "%016llx", (unsigned long long)bits);
  return buf;
}

static int index_of(design *d, joint *j) {
  int i = 0;
  for (joint *c = d->joints.head; c; c = c->next, i++)
    if (c == j)
      return i;
  return -1;
}

// The text dump of the spec.
static std::string dump_design(design *d) {
  std::string s = "fcd 1\n";
  s += "level_id " + std::to_string(d->level_id) + "\n";
  for (int a = 0; a < 2; a++) {
    area &ar = a == 0 ? d->build_area : d->goal_area;
    s += std::string(a == 0 ? "build_area " : "goal_area ") + hex(ar.x) + " " +
         hex(ar.y) + " " + hex(ar.w) + " " + hex(ar.h) + "\n";
  }
  int n = 0;
  for (joint *j = d->joints.head; j; j = j->next)
    n++;
  s += "joints " + std::to_string(n) + "\n";
  n = 0;
  for (joint *j = d->joints.head; j; j = j->next, n++)
    s +=
        "joint " + std::to_string(n) + " " + hex(j->x) + " " + hex(j->y) + "\n";

  n = 0;
  for (block *b = d->level_blocks.head; b; b = b->next)
    n++;
  s += "level_blocks " + std::to_string(n) + "\n";
  n = 0;
  for (block *b = d->level_blocks.head; b; b = b->next, n++) {
    bool is_static = b->material == &static_env_material;
    if (b->shape.type == SHAPE_RECT) {
      rect &r = b->shape.rect;
      s += "level_block " + std::to_string(n) + " " + (is_static ? "0" : "1") +
           " " + hex(r.x) + " " + hex(r.y) + " " + hex(r.w) + " " + hex(r.h) +
           " " + hex(r.angle) + "\n";
    } else {
      circ &c = b->shape.circ;
      s += "level_block " + std::to_string(n) + " " + (is_static ? "2" : "3") +
           " " + hex(c.x) + " " + hex(c.y) + " " + hex(c.radius) + "\n";
    }
  }

  n = 0;
  for (block *b = d->design_blocks.head; b; b = b->next)
    n++;
  s += "design_blocks " + std::to_string(n) + "\n";
  n = 0;
  for (block *b = d->design_blocks.head; b; b = b->next, n++) {
    shape &sh = b->shape;
    std::string idx = std::to_string(n);
    if (sh.type == SHAPE_BOX) {
      box &x = sh.box;
      s += "goal_box " + idx + " " + hex(x.x) + " " + hex(x.y) + " " +
           hex(x.w) + " " + hex(x.h) + " " + hex(x.angle) + " " +
           std::to_string(index_of(d, x.center));
      for (int k = 0; k < 4; k++)
        s += " " + std::to_string(index_of(d, x.corners[k]));
      s += "\n";
    } else if (sh.type == SHAPE_ROD) {
      rod &x = sh.rod;
      s += "rod " + idx + " " + (x.width == 8.0 ? "8" : "4") + " " + hex(x.x) +
           " " + hex(x.y) + " " + hex(x.length) + " " + hex(x.angle);
      for (int k = 0; k < 4; k++)
        s += " " + hex(x.ends[k]);
      s += " " + std::to_string(index_of(d, x.from)) + " " +
           std::to_string(index_of(d, x.to)) + "\n";
    } else {
      wheel &x = sh.wheel;
      int spin = x.spin == 0 ? 0 : (x.spin == 5 ? 1 : 2);
      s += "wheel " + idx + " " + hex(x.radius) + " " + hex(x.angle) + " " +
           std::to_string(spin) + " " + (b->goal ? "1" : "0") + " " +
           std::to_string(index_of(d, x.center));
      for (int k = 0; k < 4; k++)
        s += " " + std::to_string(index_of(d, x.spokes[k]));
      if (x.inner[0]) {
        for (int k = 0; k < 4; k++)
          s += " " + std::to_string(index_of(d, x.inner[k]));
      } else {
        s += " -";
      }
      s += "\n";
    }
  }
  return s;
}

static design *load_xml_exact(const char *path) {
  std::vector<uint8_t> raw;
  if (!read_file(path, raw))
    return nullptr;
  raw.push_back(0);
  xml_level level;
  fp_exact_load = 1;
  if (xml_parse((char *)raw.data(), (int)raw.size() - 1, &level) != 0)
    return nullptr;
  design *d = (design *)calloc(1, sizeof *d);
  convert_xml(&level, d);
  xml_free(&level);
  return d;
}

// ftlib's text format (what run_single_design reads on stdin, after the tick
// limit). Same conversion as run_single_design.cpp.
static int ftlib_xml_type(int t) {
  static const int map[11] = {0, 1, 2, 3, 4, 5, 5, 6, 7, 9, 8};
  return (t >= 0 && t <= 10) ? map[t] : 2;
}

static design *load_ftlib(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f)
    return nullptr;
  xml_level level;
  memset(&level, 0, sizeof level);
  level.level_id = -1;
  int max_ticks, num_blocks;
  xml_block *last_level = nullptr, *last_player = nullptr;
  if (fscanf(f, "%d %d", &max_ticks, &num_blocks) != 2) {
    fclose(f);
    return nullptr;
  }
  for (int i = 0; i < num_blocks; i++) {
    int type_id, id, j1, j2;
    double x, y, w, h, angle;
    if (fscanf(f, "%d %d %lf %lf %lf %lf %lf %d %d", &type_id, &id, &x, &y, &w,
               &h, &angle, &j1, &j2) != 9) {
      fclose(f);
      xml_free(&level);
      return nullptr;
    }
    xml_block *b = (xml_block *)calloc(1, sizeof *b);
    b->type = (decltype(b->type))ftlib_xml_type(type_id);
    b->id = id;
    b->position.x = x;
    b->position.y = y;
    b->width = (type_id == 1 || type_id == 3) ? w / 2.0 : w;
    b->height = (type_id == 1 || type_id == 3) ? h / 2.0 : h;
    b->rotation = angle;
    b->goal_block = (type_id == 4 || type_id == 5);
    if (j1 != -1) {
      xml_joint *j = (xml_joint *)calloc(1, sizeof *j);
      j->id = j1;
      b->joints = j;
    }
    if (j2 != -1) {
      xml_joint *j = (xml_joint *)calloc(1, sizeof *j);
      j->id = j2;
      j->next = b->joints;
      b->joints = j;
    }
    xml_block *&head = type_id <= 3 ? level.level_blocks : level.player_blocks;
    xml_block *&last = type_id <= 3 ? last_level : last_player;
    if (!head)
      head = b;
    else
      last->next = b;
    last = b;
  }
  if (fscanf(f, "%lf %lf %lf %lf", &level.start.position.x,
             &level.start.position.y, &level.start.width,
             &level.start.height) != 4 ||
      fscanf(f, "%lf %lf %lf %lf", &level.end.position.x, &level.end.position.y,
             &level.end.width, &level.end.height) != 4) {
    fclose(f);
    xml_free(&level);
    return nullptr;
  }
  fclose(f);
  design *d = (design *)calloc(1, sizeof *d);
  fp_exact_load = 1;
  convert_xml(&level, d);
  xml_free(&level);
  return d;
}

static design *load_fcd(const char *path) {
  std::vector<uint8_t> raw;
  char err[FCD_ERR_MAX];
  if (!read_file(path, raw)) {
    fprintf(stderr, "cannot read %s\n", path);
    return nullptr;
  }
  design *d = design_from_fcd(raw.data(), raw.size(), err);
  if (!d)
    fprintf(stderr, "%s\n", err);
  return d;
}

static int write_design(design *d, const char *out) {
  char err[FCD_ERR_MAX];
  size_t len;
  uint8_t *bytes = design_to_fcd(d, &len, err);
  if (!bytes) {
    fprintf(stderr, "%s\n", err);
    return 1;
  }
  bool ok = write_file(out, bytes, len);
  free(bytes);
  return ok ? 0 : 1;
}

// design -> file -> design must change nothing (diff_designs, down to the
// bits), and the second file must be the same bytes as the first.
static int check_design(design *d) {
  char err[FCD_ERR_MAX];
  size_t len1, len2;
  uint8_t *f1 = design_to_fcd(d, &len1, err);
  if (!f1) {
    fprintf(stderr, "write: %s\n", err);
    return 1;
  }
  design *back = design_from_fcd(f1, len1, err);
  if (!back) {
    fprintf(stderr, "read back: %s\n", err);
    free(f1);
    return 1;
  }
  diff_log log;
  log.ctx = nullptr;
  log.note = [](void *, const char *what, int block, bool has_values, double a,
                double b) {
    if (has_values)
      fprintf(stderr, "differs: %s (block %d) %g vs %g\n", what, block, a, b);
    else
      fprintf(stderr, "differs: %s (block %d)\n", what, block);
  };
  int status = diff_designs(d, back, &log) == 0 ? 0 : 1;
  uint8_t *f2 = design_to_fcd(back, &len2, err);
  if (!f2 || len1 != len2 || memcmp(f1, f2, len1) != 0) {
    fprintf(stderr, "differs: the second file is not the first\n");
    status = 1;
  }
  free(f1);
  free(f2);
  free_design(back);
  return status;
}

static void print_usage() {
  fprintf(stderr, "usage: fcd_tool dump|xml-dump|ftlib-dump|from-xml|"
                  "from-ftlib|reencode|check-xml|check-ftlib IN [OUT]\n");
}

int main(int argc, char **argv) {
  if (argc < 3) {
    print_usage();
    return 2;
  }
  std::string cmd = argv[1];
  design *d = nullptr;
  if (cmd == "dump" || cmd == "reencode")
    d = load_fcd(argv[2]);
  else if (cmd == "xml-dump" || cmd == "from-xml" || cmd == "check-xml")
    d = load_xml_exact(argv[2]);
  else if (cmd == "ftlib-dump" || cmd == "from-ftlib" || cmd == "check-ftlib")
    d = load_ftlib(argv[2]);
  else {
    fprintf(stderr, "unknown command %s\n", argv[1]);
    return 2;
  }
  if (!d)
    return 1;

  int status = 0;
  if (cmd == "dump" || cmd == "xml-dump" || cmd == "ftlib-dump")
    fputs(dump_design(d).c_str(), stdout);
  else if (cmd == "check-xml" || cmd == "check-ftlib")
    status = check_design(d);
  else if (argc >= 4)
    status = write_design(d, argv[3]);
  else {
    print_usage();
    status = 2;
  }
  free_design(d);
  return status;
}

// stubs - functions that are called somewhere and therefore require linking
// but don't have any effect on this CLI use case
extern "C" {

int set_interval(void (*func)(void *arg), int delay, void *arg) { return 0; }

void clear_interval(int id) {}

double time_precise_ms() { return 0; }
}
