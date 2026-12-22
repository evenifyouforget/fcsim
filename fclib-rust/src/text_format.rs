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
            match self {
                WheelDirection::Neutral => 0,
                WheelDirection::Clockwise => 1,
                WheelDirection::Counterclockwise => 2,
            }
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
