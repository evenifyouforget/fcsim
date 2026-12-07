use std::io::{ErrorKind, Read};

// serde won't give us the right data layout, so we'll define it ourselves
trait FCSerialize {
    // Self is unknown size so we can't return it directly
    // We could use a Box but that makes a heap allocation for every read
    // Instead we read into &mut self as the destination
    // Which requires Self to be initializable prior to reading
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
        *starting_from_index += 8;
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
        *starting_from_index += 4;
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
        *starting_from_index += 4;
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
        *starting_from_index += 1;
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

#[derive(Default, Debug)]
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

#[derive(Default, Debug)]
struct RectSize {
    width: f64,
    height: f64,
}

impl FCSerialize for RectSize {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        self.width.read(starting_from_index, buffer)?;
        self.height.read(starting_from_index, buffer)?;
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.width.write(buffer)?;
        self.height.write(buffer)?;
        Ok(())
    }
}

#[derive(Default, Debug)]
struct Area {
    center: Position,
    size: RectSize,
}

impl FCSerialize for Area {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        self.center.read(starting_from_index, buffer)?;
        self.size.read(starting_from_index, buffer)?;
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.center.write(buffer)?;
        self.size.write(buffer)?;
        Ok(())
    }
}

#[derive(Default, Debug)]
struct Joint {
    position: Position,
}

impl FCSerialize for Joint {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        self.position.read(starting_from_index, buffer)?;
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.position.write(buffer)?;
        Ok(())
    }
}

#[derive(Default, Debug)]
struct RefJoint {
    index: u32,
}

impl FCSerialize for RefJoint {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        self.index.read(starting_from_index, buffer)?;
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.index.write(buffer)?;
        Ok(())
    }
}

// Needs special handling because the enum tag is not located next to the contents
#[derive(Default, Debug)]
enum LevelShape {
    #[default] Invalid,
    Rect { size: RectSize, angle: f64 },
    Circle { radius: f64 },
}

#[derive(Default, Debug)]
struct LevelBlock {
    kind: u8,
    center: Position,
    shape: LevelShape,
}

impl FCSerialize for LevelBlock {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        self.kind.read(starting_from_index, buffer)?;
        self.center.read(starting_from_index, buffer)?;
        match self.kind {
            0 | 1 => {
            let mut size = RectSize::default();
            size.read(starting_from_index, buffer)?;
            let mut angle = f64::default();
            angle.read(starting_from_index, buffer)?;
            self.shape = LevelShape::Rect{size, angle};
            },
            2 | 3 => {
            let mut radius = f64::default();
            radius.read(starting_from_index, buffer)?;
            self.shape = LevelShape::Circle{radius};
            },
            _ => {
                return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "LevelBlock kind must be <= 3",
            ));
            }
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.kind.write(buffer)?;
        self.center.write(buffer)?;
        match self.shape {
            LevelShape::Invalid => {return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "LevelBlock kind was Invalid",
            ));}
            LevelShape::Rect{ref size, ref angle} => {size.write(buffer)?; angle.write(buffer)?;}
            LevelShape::Circle{ref radius} => {radius.write(buffer)?;}
        }
        Ok(())
    }
}

#[derive(Default, Debug)]
enum WheelDirection {
    #[default] Neutral,
    Clockwise,
    Counterclockwise,
}

impl FCSerialize for WheelDirection {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        let mut spin = u8::default();
        spin.read(starting_from_index, buffer)?;
        match spin {
            0 => {*self = WheelDirection::Neutral;}
            1 => {*self = WheelDirection::Clockwise;}
            2 => {*self = WheelDirection::Counterclockwise;}
            _ => {return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "WheelDirection must be <= 2",
            ));}
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        let spin: u8 = match self {
            WheelDirection::Neutral => 0,
            WheelDirection::Clockwise => 1,
            WheelDirection::Counterclockwise => 2
        };
        spin.write(buffer)?;
        Ok(())
    }
}

#[derive(Default, Debug)]
enum DesignShape {
    #[default] Invalid,
    GoalRect {
        center: Position,
        size: RectSize,
        angle: f64,
        joints: [RefJoint; 5],
    },
    Rod {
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

#[derive(Default, Debug)]
struct DesignBlock {
    kind: u8,
    shape: DesignShape,
}

impl <T: FCSerialize, const N: usize> FCSerialize for [T; N] {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        for index in 0..N {
            self[index].read(starting_from_index, buffer)?;
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        for index in 0..N {
            self[index].write(buffer)?;
        }
        Ok(())
    }
}

impl FCSerialize for DesignBlock {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        self.kind.read(starting_from_index, buffer)?;
        match self.kind {
            0 => {
                let mut center = Position::default();
                center.read(starting_from_index, buffer)?;
                let mut size = RectSize::default();
                size.read(starting_from_index, buffer)?;
                let mut angle = f64::default();
                angle.read(starting_from_index, buffer)?;
                let mut joints = <[RefJoint; 5]>::default();
                joints.read(starting_from_index, buffer)?;
                self.shape = DesignShape::GoalRect{center, size, angle, joints};
            },
            1 | 2 => {
                todo!();
            },
            3 => {
todo!();
            },
            _ => {
                return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "DesignBlock kind must be <= 3",
            ));
            }
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.kind.write(buffer)?;
        match self.shape {
            DesignShape::Invalid => {return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "DesignBlock kind was Invalid",
            ));},
            _ => {todo!();}
        }
        //Ok(())
    }
}

/*
 * A struct resembling the file format, not optimized for editing.
 */
#[derive(Default, Debug)]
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
