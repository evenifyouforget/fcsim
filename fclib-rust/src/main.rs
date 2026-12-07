use std::io::{ErrorKind, Read};

// serde won't give us the right data layout, so we'll define it ourselves
trait FCSerialize {
    // destination is &mut self . This avoids heap allocations for small fixed-size objects
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()>;
    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()>;
}

impl FCSerialize for f64 {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        if *starting_from_index + 8 >= buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        *self = f64::from_le_bytes(
            buffer[*starting_from_index..*starting_from_index + 8]
                .try_into()
                .expect("Unable to convert slice to array"),
        );
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for i32 {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        if *starting_from_index + 4 >= buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        *self = i32::from_le_bytes(
            buffer[*starting_from_index..*starting_from_index + 4]
                .try_into()
                .expect("Unable to convert slice to array"),
        );
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for u32 {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        if *starting_from_index + 4 >= buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        *self = u32::from_le_bytes(
            buffer[*starting_from_index..*starting_from_index + 4]
                .try_into()
                .expect("Unable to convert slice to array"),
        );
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for u8 {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        if *starting_from_index + 1 >= buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        *self = buffer[0];
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

struct Position {
    x: f64,
    y: f64,
}

impl FCSerialize for Position {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        self.x.read(starting_from_index, buffer)?;
        self.y.read(starting_from_index, buffer)?;
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.x.write(buffer)?;
        self.y.write(buffer)?;
        Ok(())
    }
}

struct RectSize {
    width: f64,
    height: f64,
}

struct Area {
    center: Position,
    size: RectSize,
}

struct Joint {
    position: Position,
}

struct RefJoint {
    index: u32,
}

enum LevelShape {
    Rect { size: RectSize, angle: f64 },
    Circle { radius: f64 },
}

struct LevelBlock {
    center: Position,
    shape: LevelShape,
}

enum RodThickness {
    Water,
    Wood,
}

enum WheelDirection {
    Neutral,
    Clockwise,
    Counterclockwise,
}

enum DesignShape {
    GoalRect {
        center: Position,
        size: RectSize,
        angle: f64,
        joints: [RefJoint; 5],
    },
    Rod {
        thickness: RodThickness,
        center: Position,
        length: f64,
        angle: f64,
        left_end: Position,
        right_end: Position,
        from: RefJoint,
        to: RefJoint,
    },
    Wheel {
        radius: f64,
        angle: f64,
        spin: WheelDirection,
        is_goal: bool,
        core_joints: [RefJoint; 5],
        optional_joints: Option<[RefJoint; 4]>,
    },
}

// struct containing only an enum is redundant, but it matches the .fcd spec
struct DesignBlock {
    shape: DesignShape,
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
    if let Ok(_fcd_raw_in) = read_stdin_until_eof() {
    } else {
        eprintln!("Unable to read stdin");
        std::process::exit(exitcode::NOINPUT);
    }
}
