use crate::types::{
    Area, DesignShape, FrozenDesign, LevelShape, Position, RectSize, RefJoint, WheelDirection,
};
use std::io::Write;

pub trait FCTextFormat {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()>;
}

macro_rules! write_fc_fields {
    ( $writer:expr, $first:expr $(, $rest:expr )* ) => {{
        $first.to_fc_text($writer)?;
        $(
            write!($writer, " ")?;
            $rest.to_fc_text($writer)?;
        )*
        Ok::<(), std::io::Error>(())
    }};
}

impl FCTextFormat for f64 {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        let as_bytes = self.to_le_bytes();
        let as_int = u64::from_le_bytes(as_bytes);
        write!(writer, "{as_int:016x}")
    }
}

impl FCTextFormat for bool {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        write!(writer, "{}", *self as u8)
    }
}

impl FCTextFormat for Position {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        write_fc_fields!(writer, self.x, self.y)
    }
}

impl FCTextFormat for RectSize {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        write_fc_fields!(writer, self.width, self.height)
    }
}

impl FCTextFormat for Area {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        write_fc_fields!(writer, self.center, self.size)
    }
}

impl FCTextFormat for RefJoint {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        let index = self.index;
        write!(writer, "{index}")
    }
}

impl<T: FCTextFormat, const N: usize> FCTextFormat for [T; N] {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        if N == 0 {
            return Ok(());
        }
        self[0].to_fc_text(writer)?;
        for item in self.iter().skip(1) {
            write!(writer, " ")?;
            item.to_fc_text(writer)?;
        }
        Ok(())
    }
}

impl FCTextFormat for WheelDirection {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        write!(writer, "{}", *self as u8)
    }
}

impl<T: FCTextFormat> FCTextFormat for Option<T> {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        match self {
            Some(value) => value.to_fc_text(writer),
            None => write!(writer, "-"),
        }
    }
}

impl FCTextFormat for FrozenDesign {
    fn to_fc_text<W: Write>(&self, writer: &mut W) -> std::io::Result<()> {
        writeln!(writer, "fcd 1")?;
        writeln!(writer, "level_id {}", self.level_id)?;
        write!(writer, "build_area ")?;
        self.build_area.to_fc_text(writer)?;
        write!(writer, "\ngoal_area ")?;
        self.goal_area.to_fc_text(writer)?;
        writeln!(writer, "\njoints {}", self.joints.len())?;
        for (index, joint) in self.joints.iter().enumerate() {
            write!(writer, "joint {} ", index)?;
            joint.position.to_fc_text(writer)?;
            writeln!(writer)?;
        }
        writeln!(writer, "level_blocks {}", self.level_blocks.len())?;
        for (index, block) in self.level_blocks.iter().enumerate() {
            write!(writer, "level_block {} {} ", index, block.kind)?;
            block.center.to_fc_text(writer)?;
            write!(writer, " ")?;
            match &block.shape {
                LevelShape::Rect { size, angle } => {
                    write_fc_fields!(writer, size, angle)?;
                }
                LevelShape::Circle { radius } => {
                    radius.to_fc_text(writer)?;
                }
            }
            writeln!(writer)?;
        }
        writeln!(writer, "design_blocks {}", self.design_blocks.len())?;
        for (index, block) in self.design_blocks.iter().enumerate() {
            match &block.shape {
                DesignShape::GoalRect {
                    center,
                    size,
                    angle,
                    joints,
                } => {
                    write!(writer, "goal_box {} ", index)?;
                    write_fc_fields!(writer, center, size, angle, joints)?;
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
                    write!(writer, "rod {} {} ", index, thickness)?;
                    write_fc_fields!(
                        writer,
                        center,
                        length,
                        angle,
                        left_end,
                        right_end,
                        left_joint,
                        right_joint
                    )?;
                }
                DesignShape::Wheel {
                    radius,
                    angle,
                    spin,
                    is_goal,
                    center,
                    spokes,
                    optional_joints,
                } => {
                    write!(writer, "wheel {} ", index)?;
                    write_fc_fields!(
                        writer,
                        radius,
                        angle,
                        spin,
                        is_goal,
                        center,
                        spokes,
                        optional_joints
                    )?;
                }
            }
            writeln!(writer)?;
        }
        Ok(())
    }
}
