use crate::types::{Area, Position, RectSize, RefJoint, WheelDirection};

pub trait FCTextFormat {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()>;
}

impl FCTextFormat for f64 {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        let as_bytes = self.to_le_bytes();
        let as_int = u64::from_le_bytes(as_bytes);
        format!("{as_int:016x}")
    }
}

impl FCTextFormat for Position {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        let x = self.x.to_fc_text();
        let y = self.y.to_fc_text();
        format!("{x} {y}")
    }
}

impl FCTextFormat for RectSize {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        let width = self.width.to_fc_text();
        let height = self.height.to_fc_text();
        format!("{width} {height}")
    }
}

impl FCTextFormat for Area {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        let center = self.center.to_fc_text();
        let size = self.size.to_fc_text();
        format!("{center} {size}")
    }
}

impl FCTextFormat for RefJoint {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        let index = self.index;
        format!("{index}")
    }
}

impl<T: FCTextFormat, const N: usize> FCTextFormat for [T; N] {
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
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
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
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
    fn to_fc_text <W: Write> (&self, writer: &mut W) -> std::io::Result<()> {
        match self {
            Some(value) => value.to_fc_text(),
            None => "-".to_string(),
        }
    }
}
