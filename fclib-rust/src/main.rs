use std::io::Read;
use std::error::Error;

struct Position {
    x: f64,
    y: f64
}

struct RectSize {
    width: f64,
    height: f64
}

struct Area {
    center: Position,
    size: RectSize
}

struct Joint {
    position: Position
}

struct RefJoint {
    index: u32,
}

enum LevelShape {
    Rect{size: RectSize, angle: f64},
    Circle{radius: f64}
}

struct LevelBlock {
    center: Position,
    shape: LevelShape
}

enum RodThickness {
    Water,
    Wood
}

enum WheelDirection {
    Neutral,
    Clockwise,
    Counterclockwise
}

enum DesignShape {
    GoalRect{center: Position, size: RectSize, angle: f64, joints: [RefJoint; 5]},
    Rod{thickness: RodThickness, center: Position, length: f64, angle: f64, left_end: Position, right_end: Position, from: RefJoint, to: RefJoint},
    Wheel{radius: f64, angle: f64, spin: WheelDirection, is_goal: bool, core_joints: [RefJoint; 5], optional_joints: Option<[RefJoint; 4]>}
}

// struct containing only an enum is redundant, but it matches the .fcd spec
struct DesignBlock {
    shape: DesignShape
}

/*
 * A struct resembling the file format, not optimized for editing.
 */
struct FrozenDesign {
    level_id: i32,
    build_area: Area,
    goal_area: Area,
    joints: Vec<Joint>,
    level_blocks: Vec<LevelBlock>,
    design_blocks: Vec<DesignBlock>,
}

fn read_stdin_until_eof() -> std::io::Result<Vec<u8>> {
    let mut buf = Vec::new();
    std::io::stdin().lock().read_to_end(&mut buf)?;
    Ok(buf)
}

/*
 * Takes a .fcd file contents in stdin
 * Exits with code DATAERR if input file was invalid
 * Prints the text version to stdout
 * Asserts that re-serializing produces the same bytes
 */
fn main() {
    if let Ok(fcd_raw_in) = read_stdin_until_eof() {} else {
        eprintln!("Unable to read stdin");
        std::process::exit(exitcode::NOINPUT);
    }
}
