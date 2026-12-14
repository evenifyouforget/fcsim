use std::io::ErrorKind;

use crate::types::{
    Area, DesignBlock, DesignShape, FrozenDesign, Joint, LevelBlock, LevelShape, Position,
    RectSize, RefJoint, WheelDirection,
};

// serde won't give us the right data layout, so we'll define it ourselves
pub trait FCSerialize: Sized {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self>;
    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()>;
}

impl FCSerialize for f64 {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        if *starting_from_index + 8 > buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        let result = f64::from_le_bytes(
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
        Ok(result)
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for i32 {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        // TODO make this section a macro
        // it is nearly identical for all the primitive types, and we only need all this code
        // because from_le_bytes is not a trait
        if *starting_from_index + 4 > buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        let result = i32::from_le_bytes(
            buffer[*starting_from_index..*starting_from_index + 4]
                .try_into()
                .expect("Unable to convert slice to array"),
        );
        *starting_from_index += 4;
        Ok(result)
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for u32 {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        if *starting_from_index + 4 > buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        let result = u32::from_le_bytes(
            buffer[*starting_from_index..*starting_from_index + 4]
                .try_into()
                .expect("Unable to convert slice to array"),
        );
        *starting_from_index += 4;
        Ok(result)
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for u16 {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        if *starting_from_index + 2 > buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        let result = u16::from_le_bytes(
            buffer[*starting_from_index..*starting_from_index + 2]
                .try_into()
                .expect("Unable to convert slice to array"),
        );
        *starting_from_index += 2;
        Ok(result)
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for u8 {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        if *starting_from_index + 1 > buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        let result = buffer[*starting_from_index];
        *starting_from_index += 1;
        Ok(result)
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for bool {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        if *starting_from_index + 1 > buffer.len() {
            return Err(std::io::Error::new(
                ErrorKind::UnexpectedEof,
                "Not enough bytes",
            ));
        }
        let result = match bool::try_from(buffer[*starting_from_index]) {
            Ok(value) => value,
            Err(error) => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    format!("bool must be 0 or 1 ({error})"),
                ));
            }
        };
        *starting_from_index += 1;
        Ok(result)
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        buffer.push(*self as u8);
        Ok(())
    }
}

impl FCSerialize for Position {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        // TODO can we make this a macro?
        let x = f64::read(starting_from_index, buffer)?;
        let y = f64::read(starting_from_index, buffer)?;
        Ok(Position{x, y})
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        // TODO can we make this a macro?
        self.x.write(buffer)?;
        self.y.write(buffer)?;
        Ok(())
    }
}

impl FCSerialize for RectSize {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        let width = f64::read(starting_from_index, buffer)?;
        let height = f64::read(starting_from_index, buffer)?;
        Ok(RectSize{width, height})
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.width.write(buffer)?;
        self.height.write(buffer)?;
        Ok(())
    }
}

impl FCSerialize for Area {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        let center = Position::read(starting_from_index, buffer)?;
        let size = RectSize::read(starting_from_index, buffer)?;
        Ok(Area{center, size})
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.center.write(buffer)?;
        self.size.write(buffer)?;
        Ok(())
    }
}

impl FCSerialize for Joint {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        let position = Position::read(starting_from_index, buffer)?;
        Ok(Joint{position})
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.position.write(buffer)?;
        Ok(())
    }
}

impl FCSerialize for RefJoint {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        let index = u32::read(starting_from_index, buffer)?;
        Ok(RefJoint{index})
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.index.write(buffer)?;
        Ok(())
    }
}

impl FCSerialize for LevelBlock {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        let kind = u8::read(starting_from_index, buffer)?;
        let center = Position::read(starting_from_index, buffer)?;
        let shape = match kind {
            0 | 1 => {
                let mut size = RectSize::read(starting_from_index, buffer)?;
                let mut angle = f64::read(starting_from_index, buffer)?;
                LevelShape::Rect { size, angle }
            }
            2 | 3 => {
                let mut radius = f64::read(starting_from_index, buffer)?;
                LevelShape::Circle { radius }
            }
            _ => {
                // TODO use thiserror to save 1 line of code
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "LevelBlock kind must be <= 3",
                ));
            }
        }
        Ok(LevelBlock { kind, center, shape })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        self.kind.write(buffer)?;
        self.center.write(buffer)?;
        match &self.shape {
            LevelShape::Invalid => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "LevelBlock kind was Invalid",
                ));
            }
            LevelShape::Rect { size, angle } => {
                size.write(buffer)?;
                angle.write(buffer)?;
            }
            LevelShape::Circle { radius } => {
                radius.write(buffer)?;
            }
        }
        Ok(())
    }
}

impl FCSerialize for WheelDirection {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        let mut spin = u8::read(starting_from_index, buffer)?;
        let result = match spin {
            0 => WheelDirection::Neutral,
            1 => WheelDirection::Clockwise,
            2 => WheelDirection::Counterclockwise,
            _ => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "WheelDirection must be <= 2",
                ));
            }
        };
        Ok(result)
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

impl<T: FCSerialize, const N: usize> FCSerialize for [T; N] {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        // std version: https://doc.rust-lang.org/std/array/fn.try_from_fn.html
        // not equivalent - try_array_init exits early. fine either way in this use case
        array_init::try_array_init(|_| T::read(starting_from_index, buffer))
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        for element in self {
            element.write(buffer)?;
        }
        Ok(())
    }
}

impl<T: FCSerialize + Default> FCSerialize for Vec<T> {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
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
        if let Ok(num_elements) = u32::try_from(self.len()) {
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
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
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
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        let kind = f64::read(starting_from_index, buffer)?;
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
        match &self.shape {
            DesignShape::Invalid => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "DesignBlock kind was Invalid",
                ));
            }
            DesignShape::GoalRect {
                center,
                size,
                angle,
                joints,
            } => {
                center.write(buffer)?;
                size.write(buffer)?;
                angle.write(buffer)?;
                joints.write(buffer)?;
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
                center.write(buffer)?;
                length.write(buffer)?;
                angle.write(buffer)?;
                left_end.write(buffer)?;
                right_end.write(buffer)?;
                left_joint.write(buffer)?;
                right_joint.write(buffer)?;
            }
            DesignShape::Wheel {
                radius,
                angle,
                spin,
                is_goal,
                core_joints,
                optional_joints,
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

impl FCSerialize for FrozenDesign {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<Self> {
        let start_of_file = *starting_from_index;
        let mut magic = <[u8; 4]>::default();
        magic.read(starting_from_index, buffer)?;
        if magic != MAGIC {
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
        let level_id = f64::read(starting_from_index, buffer)?;
        let build_area = f64::read(starting_from_index, buffer)?;
        let goal_area = f64::read(starting_from_index, buffer)?;
        let joints = f64::read(starting_from_index, buffer)?;
        let level_blocks = f64::read(starting_from_index, buffer)?;
        let design_blocks = f64::read(starting_from_index, buffer)?;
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

        let joints_len = self.joints.len();
        let joint_to_index = move |joint: &RefJoint| {
            if let Ok(index) = usize::try_from(joint.index) {
                if index >= joints_len {
                    return Err(std::io::Error::new(
                        ErrorKind::InvalidData,
                        "JointRef index out of range",
                    ));
                }
                Ok(index)
            } else {
                Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "Failed to cast u32 to usize",
                ))
            }
        };

        for block in &self.design_blocks {
            match &block.shape {
                DesignShape::Invalid => {
                    return Err(std::io::Error::new(
                        ErrorKind::InvalidData,
                        "DesignShape was Invalid",
                    ));
                }
                DesignShape::GoalRect { joints, .. } => {
                    for joint in joints {
                        let index = joint_to_index(joint)?;
                        joint_used[index] = true;
                        joint_owned[index] += 1;
                    }
                }
                DesignShape::Rod {
                    left_joint,
                    right_joint,
                    ..
                } => {
                    for joint in [left_joint, right_joint] {
                        let index = joint_to_index(joint)?;
                        joint_used[index] = true;
                    }
                }
                DesignShape::Wheel {
                    core_joints,
                    optional_joints,
                    ..
                } => {
                    for joint in core_joints
                        .iter()
                        .chain(optional_joints.iter().flat_map(|arr| arr.iter()))
                    {
                        let index = joint_to_index(joint)?;
                        joint_used[index] = true;
                        joint_owned[index] += 1;
                    }
                }
            }
        }
        // TODO check joints constraint
        // and yet pytest already passes without this. :(
        Ok(())
    }

    fn write(&self, buffer: &mut Vec<u8>) -> std::io::Result<()> {
        MAGIC.write(buffer)?;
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

const MAGIC: [u8; 4] = *b"FCDS";
