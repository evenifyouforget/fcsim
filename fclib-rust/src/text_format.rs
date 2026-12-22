use crate::types::{Area, Position, RectSize, RefJoint, WheelDirection};
use std::io::Write;

pub trait FCTextFormat {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()>;
}

impl FCTextFormat for f64 {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        let as_bytes = self.to_le_bytes();
        let as_int = u64::from_le_bytes(as_bytes);
        write!(writer, "{as_int:016x}")
    }
}

impl FCTextFormat for Position {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        self.x.to_fc_text(writer)?;
        write!(writer, " ")?;
        self.y.to_fc_text(writer)
    }
}

impl FCTextFormat for RectSize {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        self.width.to_fc_text(writer)?;
        write!(writer, " ")?;
        self.height.to_fc_text(writer)
    }
}

impl FCTextFormat for Area {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        self.center.to_fc_text(writer)?;
        write!(writer, " ")?;
        self.size.to_fc_text(writer)
    }
}

impl FCTextFormat for RefJoint {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        let index = self.index;
        write!(writer, "{index}")
    }
}

impl<T: FCTextFormat, const N: usize> FCTextFormat for [T; N] {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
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
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        write!(
            writer,
            "{}",
            *self as u8
        )
    }
}

impl<T: FCTextFormat> FCTextFormat for Option<T> {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        match self {
            Some(value) => value.to_fc_text(writer),
            None => write!(writer, "-"),
        }
    }
}


impl<T: FCTextFormat> FCTextFormat for FrozenDesign {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
    writeln!(writer, "fcd 1")?;
    writeln!(writer, "level_id {}", design.level_id)?;
    write!(writer, "build_area ")?;
    design.build_area.to_fc_text(writer)?;
    write!(writer, "\ngoal_area ")?;
    design.goal_area.to_fc_text(writer)?;
    writeln!(writer, "\njoints {}", design.joints.len())?;
    for (index, joint) in design.joints.iter().enumerate() {
        write!(writer, "joint {} ", index)?;
        joint.position.to_fc_text(writer)?;
        writeln!(writer)?;
    }
    writeln!(writer, "level_blocks {}", design.level_blocks.len())?;
    for (index, block) in design.level_blocks.iter().enumerate() {
                write!(
                    "level_block {} {} ",
                    index,
                    block.kind
                );
                block.center.to_fc_text(writer)?;
                write!(writer, " ")?;
        match &block.shape {
            LevelShape::Rect { size, angle } => {
                size.to_fc_text(writer)?;
                write!(writer, " ")?;
                angle.to_fc_text(writer)?;
            }
            LevelShape::Circle { radius } => {
                radius.to_fc_text(writer)?;
            }
        }
        writeln!(writer)?;
    }
    writeln!(writer, "design_blocks {}", design.design_blocks.len())?;
    for (index, block) in design.design_blocks.iter().enumerate() {
        match &block.shape {
            DesignShape::GoalRect {
                center,
                size,
                angle,
                joints,
            } => {
                write!(
                    "goal_box {} ",
                    index,
                );
                center.to_fc_text(writer)?;
                write!(writer, " ")?;
                size.to_fc_text(writer)?;
                write!(writer, " ")?;
                angle.to_fc_text(writer)?;
                write!(writer, " ")?;
                joints.to_fc_text(writer)?;
        writeln!(writer)?;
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
                write!(
                    "rod {} {} ",
                    index,
                    thickness
                );
                    center.to_fc_text(writer)?;
                write!(writer, " ")?;
                    length.to_fc_text(writer)?;
                write!(writer, " ")?;
                    angle.to_fc_text(writer)?;
                write!(writer, " ")?;
                    left_end.to_fc_text(writer)?;
                write!(writer, " ")?;
                    right_end.to_fc_text(writer)?;
                write!(writer, " ")?;
                    left_joint.to_fc_text(writer)?;
                write!(writer, " ")?;
                    right_joint.to_fc_text(writer)?;
        writeln!(writer)?;
            }
            DesignShape::Wheel {
                radius,
                angle,
                spin,
                is_goal,
                core_joints,
                optional_joints,
            } => {
                write!(
                    "wheel {} ",
                    index,
                );
                    radius.to_fc_text(writer)?;
                write!(writer, " ")?;
                    angle.to_fc_text(writer)?;
                write!(writer, " ")?;
                    spin.to_fc_text(writer)?;
                write!(" {} ", *is_goal as u8)
                    core_joints.to_fc_text(writer)?;
                write!(writer, " ")?;
                    optional_joints.to_fc_text(writer)?;
        writeln!(writer)?;
            }
        }
    }
    Ok(())
}
    }
