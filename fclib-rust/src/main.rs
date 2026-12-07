use std::io::{ErrorKind, Read};

// serde won't give us the right data layout, so we'll define it ourselves
trait FCSerialize {
    // Self is unknown size so we can't return it directly
    // We could use a Box but that makes a heap allocation for every read
    // Instead we read into &mut self as the destination
    // Which rPartialEquires Self to be initializable prior to reading
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()>;
    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()>;
}

impl FCSerialize for f64 {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        if *starting_from_index + 8 > buffer.len() {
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
        // a general serialization library would not assert this, but .fcd requires finite
        if !self.is_finite() {
            return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "f64 must be finite",
            ));
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for i32 {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        if *starting_from_index + 4 > buffer.len() {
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
        if *starting_from_index + 4 > buffer.len() {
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

impl FCSerialize for u16 {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        if *starting_from_index + 2 > buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        *self = u16::from_le_bytes(
            buffer[*starting_from_index..*starting_from_index + 2]
                .try_into()
                .expect("Unable to convert slice to array"),
        );
        *starting_from_index += 2;
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for u8 {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        if *starting_from_index + 1 > buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        *self = buffer[*starting_from_index];
        *starting_from_index += 1;
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for bool {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        if *starting_from_index + 1 > buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        match buffer[*starting_from_index] {
            0 => {
                *self = false;
            }
            1 => {
                *self = true;
            }
            _ => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "bool must be 0 or 1",
                ));
            }
        }
        *starting_from_index += 1;
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.push(if *self { 1 } else { 0 });
        Ok(())
    }
}

#[derive(Default, Debug, PartialEq)]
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

#[derive(Default, Debug, PartialEq)]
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

#[derive(Default, Debug, PartialEq)]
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

#[derive(Default, Debug, PartialEq)]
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

#[derive(Default, Debug, PartialEq, Clone)]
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
#[derive(Default, Debug, PartialEq)]
enum LevelShape {
    #[default]
    Invalid,
    Rect {
        size: RectSize,
        angle: f64,
    },
    Circle {
        radius: f64,
    },
}

#[derive(Default, Debug, PartialEq)]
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
                self.shape = LevelShape::Rect { size, angle };
            }
            2 | 3 => {
                let mut radius = f64::default();
                radius.read(starting_from_index, buffer)?;
                self.shape = LevelShape::Circle { radius };
            }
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
            LevelShape::Invalid => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "LevelBlock kind was Invalid",
                ));
            }
            LevelShape::Rect {
                ref size,
                ref angle,
            } => {
                size.write(buffer)?;
                angle.write(buffer)?;
            }
            LevelShape::Circle { ref radius } => {
                radius.write(buffer)?;
            }
        }
        Ok(())
    }
}

#[derive(Default, Debug, PartialEq)]
enum WheelDirection {
    #[default]
    Neutral,
    Clockwise,
    Counterclockwise,
}

impl FCSerialize for WheelDirection {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        let mut spin = u8::default();
        spin.read(starting_from_index, buffer)?;
        match spin {
            0 => {
                *self = WheelDirection::Neutral;
            }
            1 => {
                *self = WheelDirection::Clockwise;
            }
            2 => {
                *self = WheelDirection::Counterclockwise;
            }
            _ => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "WheelDirection must be <= 2",
                ));
            }
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        let spin: u8 = match self {
            WheelDirection::Neutral => 0,
            WheelDirection::Clockwise => 1,
            WheelDirection::Counterclockwise => 2,
        };
        spin.write(buffer)?;
        Ok(())
    }
}

#[derive(Default, Debug, PartialEq)]
enum DesignShape {
    #[default]
    Invalid,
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
        left_joint: RefJoint,
        right_joint: RefJoint,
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

#[derive(Default, Debug, PartialEq)]
struct DesignBlock {
    kind: u8,
    shape: DesignShape,
}

impl<T: FCSerialize, const N: usize> FCSerialize for [T; N] {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        for element in self {
            element.read(starting_from_index, buffer)?;
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        for element in self {
            element.write(buffer)?;
        }
        Ok(())
    }
}

impl<T: FCSerialize + Default> FCSerialize for Vec<T> {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        self.clear();
        let mut num_elements = u32::default();
        num_elements.read(starting_from_index, buffer)?;
        for _ in 0..num_elements {
            let mut element = T::default();
            element.read(starting_from_index, buffer)?;
            self.push(element);
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        if let Ok(num_elements) = TryInto::<u32>::try_into(self.len()) {
            num_elements.write(buffer)?;
        } else {
            return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "Vec too large to be written",
            ));
        }
        for element in self {
            element.write(buffer)?;
        }
        Ok(())
    }
}

impl<T: FCSerialize + Default> FCSerialize for Option<T> {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        let mut is_some = bool::default();
        is_some.read(starting_from_index, buffer)?;
        if is_some {
            let mut inner = T::default();
            inner.read(starting_from_index, buffer)?;
            *self = Some(inner);
        } else {
            *self = None;
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        match self {
            Some(inner) => {
                true.write(buffer)?;
                inner.write(buffer)?;
            }
            None => {
                false.write(buffer)?;
            }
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
                self.shape = DesignShape::GoalRect {
                    center,
                    size,
                    angle,
                    joints,
                };
            }
            1 | 2 => {
                let mut center = Position::default();
                center.read(starting_from_index, buffer)?;
                let mut length = f64::default();
                length.read(starting_from_index, buffer)?;
                let mut angle = f64::default();
                angle.read(starting_from_index, buffer)?;
                let mut left_end = Position::default();
                left_end.read(starting_from_index, buffer)?;
                let mut right_end = Position::default();
                right_end.read(starting_from_index, buffer)?;
                let mut left_joint = RefJoint::default();
                left_joint.read(starting_from_index, buffer)?;
                let mut right_joint = RefJoint::default();
                right_joint.read(starting_from_index, buffer)?;
                self.shape = DesignShape::Rod {
                    center,
                    length,
                    angle,
                    left_end,
                    right_end,
                    left_joint,
                    right_joint,
                };
            }
            3 => {
                let mut radius = f64::default();
                radius.read(starting_from_index, buffer)?;
                let mut angle = f64::default();
                angle.read(starting_from_index, buffer)?;
                let mut spin = WheelDirection::default();
                spin.read(starting_from_index, buffer)?;
                let mut is_goal = bool::default();
                is_goal.read(starting_from_index, buffer)?;
                let mut core_joints = <[RefJoint; 5]>::default();
                core_joints.read(starting_from_index, buffer)?;
                let mut optional_joints = Option::<[RefJoint; 4]>::default();
                optional_joints.read(starting_from_index, buffer)?;
                if optional_joints.is_some() != (radius > 20.0) {
                    return Err(std::io::Error::new(
                        ErrorKind::InvalidData,
                        "Constraint violated: (inner.present == 1) == (radius > 20)",
                    ));
                }
                self.shape = DesignShape::Wheel {
                    radius,
                    angle,
                    spin,
                    is_goal,
                    core_joints,
                    optional_joints,
                };
            }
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
            DesignShape::Invalid => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "DesignBlock kind was Invalid",
                ));
            }
            DesignShape::GoalRect {
                ref center,
                ref size,
                ref angle,
                ref joints,
            } => {
                center.write(buffer)?;
                size.write(buffer)?;
                angle.write(buffer)?;
                joints.write(buffer)?;
            }
            DesignShape::Rod {
                ref center,
                ref length,
                ref angle,
                ref left_end,
                ref right_end,
                ref left_joint,
                ref right_joint,
            } => {
                center.write(buffer)?;
                length.write(buffer)?;
                angle.write(buffer)?;
                left_end.write(buffer)?;
                right_end.write(buffer)?;
                left_joint.write(buffer)?;
                right_joint.write(buffer)?;
            }
            DesignShape::Wheel {
                ref radius,
                ref angle,
                ref spin,
                ref is_goal,
                ref core_joints,
                ref optional_joints,
            } => {
                radius.write(buffer)?;
                angle.write(buffer)?;
                spin.write(buffer)?;
                is_goal.write(buffer)?;
                core_joints.write(buffer)?;
                optional_joints.write(buffer)?;
            }
        }
        Ok(())
    }
}

/*
 * A struct resembling the file format, not optimized for editing.
 */
#[derive(Default, Debug, PartialEq)]
struct FrozenDesign {
    level_id: i32,
    build_area: Area,
    goal_area: Area,
    joints: Vec<Joint>,
    level_blocks: Vec<LevelBlock>,
    design_blocks: Vec<DesignBlock>,
}

impl FCSerialize for FrozenDesign {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        let start_of_file = *starting_from_index;
        let mut magic = <[u8; 4]>::default();
        magic.read(starting_from_index, buffer)?;
        if magic != [0x46, 0x43, 0x44, 0x53] {
            return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "Magic bytes do not match FCDS exactly",
            ));
        }
        let mut version = u16::default();
        version.read(starting_from_index, buffer)?;
        if version != 1 {
            return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "Only version 1 is supported",
            ));
        }
        self.level_id.read(starting_from_index, buffer)?;
        self.build_area.read(starting_from_index, buffer)?;
        self.goal_area.read(starting_from_index, buffer)?;
        self.joints.read(starting_from_index, buffer)?;
        self.level_blocks.read(starting_from_index, buffer)?;
        self.design_blocks.read(starting_from_index, buffer)?;
        let start_of_checksum = *starting_from_index;
        let mut checksum_in_file = u32::default();
        checksum_in_file.read(starting_from_index, buffer)?;
        let checksum_computed = crc32fast::hash(&buffer[start_of_file..start_of_checksum]);
        if checksum_in_file != checksum_computed {
            return Err(std::io::Error::new(
                ErrorKind::InvalidData,
                "Computed CRC32 does not match CRC32 at end of file",
            ));
        }
        // joint checks
        // repeating the same check code 3 times is ugly,
        // but they all need to borrow joint_used and joint_owned mutably,
        // so I didn't see a better way.
        let mut joint_used = vec![false; self.joints.len()];
        let mut joint_owned = vec![0; self.joints.len()];
        for block in &self.design_blocks {
            match &block.shape {
                DesignShape::Invalid => {
                    return Err(std::io::Error::new(
                        ErrorKind::InvalidData,
                        "DesignShape was Invalid",
                    ));
                }
                DesignShape::GoalRect {
                    center: _,
                    size: _,
                    angle: _,
                    joints,
                } => {
                    for joint in joints {
                        if let Ok(index) = TryInto::<usize>::try_into(joint.index) {
                            if index >= self.joints.len() {
                                return Err(std::io::Error::new(
                                    ErrorKind::InvalidData,
                                    "JointRef index out of range",
                                ));
                            }
                            if let Some(value) = joint_used.get_mut(index) {
                                *value = true;
                            }
                            if let Some(value) = joint_owned.get_mut(index) {
                                *value += 1;
                            }
                        } else {
                            return Err(std::io::Error::new(
                                ErrorKind::InvalidData,
                                "Failed to cast u32 to usize",
                            ));
                        }
                    }
                }
                DesignShape::Rod {
                    center: _,
                    length: _,
                    angle: _,
                    left_end: _,
                    right_end: _,
                    left_joint,
                    right_joint,
                } => {
                    let joints = [left_joint, right_joint];
                    for joint in joints {
                        if let Ok(index) = TryInto::<usize>::try_into(joint.index) {
                            if index >= self.joints.len() {
                                return Err(std::io::Error::new(
                                    ErrorKind::InvalidData,
                                    "JointRef index out of range",
                                ));
                            }
                            if let Some(value) = joint_used.get_mut(index) {
                                *value = true;
                            }
                        } else {
                            return Err(std::io::Error::new(
                                ErrorKind::InvalidData,
                                "Failed to cast u32 to usize",
                            ));
                        }
                    }
                }
                DesignShape::Wheel {
                    radius: _,
                    angle: _,
                    spin: _,
                    is_goal: _,
                    core_joints,
                    optional_joints,
                } => {
                    let mut joints = Vec::from(core_joints);
                    if let Some(optional_joints_content) = optional_joints {
                        joints.append(&mut Vec::from(optional_joints_content));
                    }
                    for joint in joints {
                        if let Ok(index) = TryInto::<usize>::try_into(joint.index) {
                            if index >= self.joints.len() {
                                return Err(std::io::Error::new(
                                    ErrorKind::InvalidData,
                                    "JointRef index out of range",
                                ));
                            }
                            if let Some(value) = joint_used.get_mut(index) {
                                *value = true;
                            }
                            if let Some(value) = joint_owned.get_mut(index) {
                                *value += 1;
                            }
                        } else {
                            return Err(std::io::Error::new(
                                ErrorKind::InvalidData,
                                "Failed to cast u32 to usize",
                            ));
                        }
                    }
                }
            }
        }
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        let magic: [u8; 4] = [0x46, 0x43, 0x44, 0x53];
        magic.write(buffer)?;
        let version: u16 = 1;
        version.write(buffer)?;
        self.level_id.write(buffer)?;
        self.build_area.write(buffer)?;
        self.goal_area.write(buffer)?;
        self.joints.write(buffer)?;
        self.level_blocks.write(buffer)?;
        self.design_blocks.write(buffer)?;
        let checksum = crc32fast::hash(&buffer[..]);
        checksum.write(buffer)?;
        Ok(())
    }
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
    if let Ok(fcd_raw_in) = read_stdin_until_eof() {
        let mut design = FrozenDesign::default();
        let mut starting_from_index = 0;
        if let Err(err) = design.read(&mut starting_from_index, &fcd_raw_in[..]) {
            eprintln!("Invalid file: {err}");
            std::process::exit(exitcode::DATAERR);
        }
        // assert that we reached the end of the file
        if starting_from_index != fcd_raw_in.len() {
            eprintln!("Invalid file: there were excess bytes after the design data");
            std::process::exit(exitcode::DATAERR);
        }
        let mut fcd_raw_out = Vec::<u8>::default();
        if let Err(err) = design.write(&mut fcd_raw_out) {
            eprintln!("Invalid file: {err}");
            std::process::exit(exitcode::SOFTWARE);
        }
        assert_eq!(&fcd_raw_out, &fcd_raw_in);
        // print text format
        if let Err(err) = print_design(design) {
            eprintln!("Failed to print text form of design: {err}");
            std::process::exit(exitcode::SOFTWARE);
        }
    } else {
        eprintln!("Unable to read stdin");
        std::process::exit(exitcode::NOINPUT);
    }
}

trait FCTextFormat {
    fn to_fc_text(&self) -> String;
}

impl FCTextFormat for f64 {
    fn to_fc_text(&self) -> String {
        let as_bytes = self.to_le_bytes();
        let as_int = u64::from_le_bytes(as_bytes);
        format!("{as_int:016x}")
    }
}

impl FCTextFormat for Position {
    fn to_fc_text(&self) -> String {
        let x = self.x.to_fc_text();
        let y = self.y.to_fc_text();
        format!("{x} {y}")
    }
}

impl FCTextFormat for RectSize {
    fn to_fc_text(&self) -> String {
        let width = self.width.to_fc_text();
        let height = self.height.to_fc_text();
        format!("{width} {height}")
    }
}

impl FCTextFormat for Area {
    fn to_fc_text(&self) -> String {
        let center = self.center.to_fc_text();
        let size = self.size.to_fc_text();
        format!("{center} {size}")
    }
}

impl FCTextFormat for RefJoint {
    fn to_fc_text(&self) -> String {
        let index = self.index;
        format!("{index}")
    }
}

impl<T: FCTextFormat, const N: usize> FCTextFormat for [T; N] {
    fn to_fc_text(&self) -> String {
        if N == 0 {
            return "".to_string();
        }
        let mut result = self[0].to_fc_text();
        for item in self.iter().take(N).skip(1) {
            result.push(' ');
            result.push_str(&item.to_fc_text());
        }
        result
    }
}

impl FCTextFormat for WheelDirection {
    fn to_fc_text(&self) -> String {
        format!(
            "{}",
            match self {
                WheelDirection::Neutral => 0,
                WheelDirection::Clockwise => 1,
                WheelDirection::Counterclockwise => 2,
            }
        )
    }
}

impl<T: FCTextFormat> FCTextFormat for Option<T> {
    fn to_fc_text(&self) -> String {
        match self {
            Some(value) => value.to_fc_text(),
            None => "-".to_string(),
        }
    }
}

// would be nice if FrozenDesign was also FCTextFormat and we only println! once
fn print_design(design: FrozenDesign) -> std::io::Result<()> {
    println!("fcd 1");
    println!("level_id {}", design.level_id);
    println!("build_area {}", design.build_area.to_fc_text());
    println!("goal_area {}", design.goal_area.to_fc_text());
    println!("joints {}", design.joints.len());
    for (index, joint) in design.joints.iter().enumerate() {
        println!("joint {} {}", index, joint.position.to_fc_text());
    }
    println!("level_blocks {}", design.level_blocks.len());
    for (index, block) in design.level_blocks.iter().enumerate() {
        match &block.shape {
            LevelShape::Invalid => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "LevelShape was Invalid",
                ));
            }
            LevelShape::Rect { size, angle } => {
                println!(
                    "level_block {} {} {} {} {}",
                    index,
                    block.kind,
                    block.center.to_fc_text(),
                    size.to_fc_text(),
                    angle.to_fc_text()
                );
            }
            LevelShape::Circle { radius } => {
                println!(
                    "level_block {} {} {} {}",
                    index,
                    block.kind,
                    block.center.to_fc_text(),
                    radius.to_fc_text()
                );
            }
        }
    }
    println!("design_blocks {}", design.design_blocks.len());
    for (index, block) in design.design_blocks.iter().enumerate() {
        match &block.shape {
            DesignShape::Invalid => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "DesignShape was Invalid",
                ));
            }
            DesignShape::GoalRect {
                center,
                size,
                angle,
                joints,
            } => {
                println!(
                    "goal_box {} {} {} {} {}",
                    index,
                    center.to_fc_text(),
                    size.to_fc_text(),
                    angle.to_fc_text(),
                    joints.to_fc_text()
                );
            }
            DesignShape::Rod {
                center,
                length,
                angle,
                left_end,
                right_end,
                left_joint,
                right_joint,
            } => {
                let thickness = if block.kind == 1 { 8 } else { 4 };
                println!(
                    "rod {} {} {} {} {} {} {} {} {}",
                    index,
                    thickness,
                    center.to_fc_text(),
                    length.to_fc_text(),
                    angle.to_fc_text(),
                    left_end.to_fc_text(),
                    right_end.to_fc_text(),
                    left_joint.to_fc_text(),
                    right_joint.to_fc_text()
                );
            }
            DesignShape::Wheel {
                radius,
                angle,
                spin,
                is_goal,
                core_joints,
                optional_joints,
            } => {
                println!(
                    "wheel {} {} {} {} {} {} {}",
                    index,
                    radius.to_fc_text(),
                    angle.to_fc_text(),
                    spin.to_fc_text(),
                    (if *is_goal { 1 } else { 0 }),
                    core_joints.to_fc_text(),
                    optional_joints.to_fc_text()
                );
            }
        }
    }
    Ok(())
}
