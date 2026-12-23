use thiserror::Error;

#[derive(Debug, PartialEq)]
pub struct Position {
    pub x: f64,
    pub y: f64,
}

#[derive(Debug, PartialEq)]
pub struct RectSize {
    pub width: f64,
    pub height: f64,
}

#[derive(Debug, PartialEq)]
pub struct Area {
    pub center: Position,
    pub size: RectSize,
}

#[derive(Debug, PartialEq)]
pub struct Joint {
    pub position: Position,
}

#[derive(Debug, PartialEq, Clone)]
pub struct RefJoint {
    pub index: u32,
}

// Needs special handling because the enum tag is not located next to the contents
#[derive(Debug, PartialEq)]
pub enum LevelShape {
    Rect { size: RectSize, angle: f64 },
    Circle { radius: f64 },
}

#[derive(Debug, PartialEq)]
pub struct LevelBlock {
    pub kind: u8,
    pub center: Position,
    pub shape: LevelShape,
}

#[derive(Debug, PartialEq, Copy, Clone)]
pub enum WheelDirection {
    Neutral = 0,
    Clockwise = 1,
    Counterclockwise = 2,
}

#[derive(Debug, PartialEq)]
pub enum DesignShape {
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
        center: RefJoint,
        spokes: [RefJoint; 4],
        optional_joints: Option<[RefJoint; 4]>,
    },
}

#[derive(Debug, PartialEq)]
pub struct DesignBlock {
    pub kind: u8,
    pub shape: DesignShape,
}

/// A struct resembling the file format, not optimized for editing.
#[derive(Debug, PartialEq)]
pub struct FrozenDesign {
    pub level_id: i32,
    pub build_area: Area,
    pub goal_area: Area,
    pub joints: Vec<Joint>,
    pub level_blocks: Vec<LevelBlock>,
    pub design_blocks: Vec<DesignBlock>,
}

#[derive(Error, Debug)]
pub enum FcError {
    #[error("IO Error: {0}")]
    Io(#[from] std::io::Error),
    #[error("Not enough bytes")]
    NotEnoughBytes,
    #[error("f64 must be finite")]
    F64NotFinite,
    #[error("{0}")]
    IntCastOutOfRange(#[from] std::num::TryFromIntError),
    #[error("LevelBlock kind must be <= 3")]
    LevelBlockKindTooBig,
    #[error("WheelDirection must be <= 2")]
    WheelDirectionTooBig,
    #[error("Constraint violated: (inner.present == 1) == (radius > 20)")]
    WheelInnerJointConstraintViolated,
    #[error("DesignBlock kind must be <= 3")]
    DesignBlockKindTooBig,
    #[error("Magic bytes do not match FCDS exactly")]
    MagicBytesDoNotMatch,
    #[error("Only version 1 is supported")]
    VersionTooBig,
    #[error("Computed CRC32 does not match CRC32 at end of file")]
    Crc32Mismatch,
    #[error("JointRef index out of range")]
    JointRefIndexOutOfRange,
    #[error("A joint was never referenced by any design block")]
    JointWasNotUsed,
    #[error("A joint is owned multiple times")]
    JointOwnedMultipleTimes,
}

pub type FcResult<T> = Result<T, FcError>;
