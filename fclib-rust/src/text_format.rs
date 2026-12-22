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


// would be nice if FrozenDesign was also FCTextFormat and we only println! once
// TODO move to text_format.rs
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
