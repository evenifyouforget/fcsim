use std::io::ErrorKind;

use crate::types::{
    Area, DesignBlock, DesignShape, FrozenDesign, Joint, LevelBlock, LevelShape, Position,
    RectSize, RefJoint, WheelDirection,
};

// serde won't give us the right data layout, so we'll define it ourselves
pub trait FCSerialize {
    // Self is unknown size so we can't return it directly
    // We could use a Box but that makes a heap allocation for every read
    // Instead we read into &mut self as the destination
    // Which requires Self to be initializable prior to reading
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
        buffer.push(*self as u8);
        Ok(())
    }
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

impl FCSerialize for WheelDirection {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
        let mut spin = u8::default();
        spin.read(starting_from_index, buffer)?;
        *self = match spin {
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

impl FCSerialize for FrozenDesign {
    fn read(&mut self, starting_from_index: &mut usize, buffer: &[u8]) -> std::io::Result<()> {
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
