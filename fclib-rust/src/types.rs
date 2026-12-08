#[derive(Default, Debug, PartialEq)]
pub struct Position {
    pub x: f64,
    pub y: f64,
}

#[derive(Default, Debug, PartialEq)]
pub struct RectSize {
    pub width: f64,
    pub height: f64,
}

#[derive(Default, Debug, PartialEq)]
pub struct Area {
    pub center: Position,
    pub size: RectSize,
}

#[derive(Default, Debug, PartialEq)]
pub struct Joint {
    pub position: Position,
}

#[derive(Default, Debug, PartialEq, Clone)]
pub struct RefJoint {
    pub index: u32,
}

// Needs special handling because the enum tag is not located next to the contents
// TODO get rid of Default and Invalid (saves a lot of code for handling Invalid)
#[derive(Default, Debug, PartialEq)]
pub enum LevelShape {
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
pub struct LevelBlock {
    pub kind: u8,
    pub center: Position,
    pub shape: LevelShape,
}

#[derive(Default, Debug, PartialEq)]
pub enum WheelDirection {
    #[default]
    Neutral,
    Clockwise,
    Counterclockwise,
}

#[derive(Default, Debug, PartialEq)]
pub enum DesignShape {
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
pub struct DesignBlock {
    pub kind: u8,
    pub shape: DesignShape,
}

/// A struct resembling the file format, not optimized for editing.
#[derive(Default, Debug, PartialEq)]
pub struct FrozenDesign {
    pub level_id: i32,
    pub build_area: Area,
    pub goal_area: Area,
    pub joints: Vec<Joint>,
    pub level_blocks: Vec<LevelBlock>,
    pub design_blocks: Vec<DesignBlock>,
}
