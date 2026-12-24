use crate::types::{
    Area, DesignBlock, DesignShape, FcError, FcResult, FrozenDesign, Joint, LevelBlock, LevelShape,
    Position, RectSize, RefJoint, WheelDirection,
};

// serde won't give us the right data layout, so we'll define it ourselves
pub trait FCSerialize: Sized {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self>;
    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()>;
}

macro_rules! read_primitive {
    ( $t:ty, $starting_from_index:expr, $buffer:expr ) => {{
        let t_size = std::mem::size_of::<$t>();
        if *$starting_from_index + t_size > $buffer.len() {
            return Err(FcError::NotEnoughBytes);
        }
        let result = <$t>::from_le_bytes(
            $buffer[*$starting_from_index..*$starting_from_index + t_size]
                .try_into()
                .expect("Unable to convert slice to array"),
        );
        *$starting_from_index += t_size;
        result
    }};
}

macro_rules! impl_fcserialize_simple {
    ( $( $t:ty ),* ) => {
        $(
        impl FCSerialize for $t {
            fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
                Ok(read_primitive!($t, starting_from_index, buffer))
            }

            fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
                buffer.extend_from_slice(&self.to_le_bytes());
                Ok(())
            }
        }
        )*
    }
}

macro_rules! read_multiple {
    ( $starting_from_index:expr, $buffer:expr, $( $x:ident ),* ) => {
        $(
            let $x = FCSerialize::read($starting_from_index, $buffer)?;
        )*
    }
}

macro_rules! write_multiple {
    ( $buffer:expr, $( $x:expr ),* ) => {
        $(
            $x.write($buffer)?;
        )*
    }
}

macro_rules! write_multiple_fields {
    ( $self:ident, $buffer:expr, $( $x:ident ),* ) => {
        write_multiple!($buffer, $(
            $self.$x
        ),*);
    }
}

impl_fcserialize_simple!(i32, u32, u16, u8);

impl FCSerialize for f64 {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        let result = read_primitive!(f64, starting_from_index, buffer);
        // a general serialization library would not assert this, but .fcd requires finite
        if !result.is_finite() {
            return Err(FcError::F64NotFinite);
        }
        Ok(result)
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        if !self.is_finite() {
            return Err(FcError::F64NotFinite);
        }
        buffer.extend_from_slice(&self.to_le_bytes());
        Ok(())
    }
}

impl FCSerialize for bool {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        Ok(bool::try_from(read_primitive!(
            u8,
            starting_from_index,
            buffer
        ))?)
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        buffer.push(*self as u8);
        Ok(())
    }
}

impl FCSerialize for Position {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        read_multiple!(starting_from_index, buffer, x, y);
        Ok(Position { x, y })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        write_multiple_fields!(self, buffer, x, y);
        Ok(())
    }
}

impl FCSerialize for RectSize {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        read_multiple!(starting_from_index, buffer, width, height);
        Ok(RectSize { width, height })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        write_multiple_fields!(self, buffer, width, height);
        Ok(())
    }
}

impl FCSerialize for Area {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        read_multiple!(starting_from_index, buffer, center, size);
        Ok(Area { center, size })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        write_multiple_fields!(self, buffer, center, size);
        Ok(())
    }
}

impl FCSerialize for Joint {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        read_multiple!(starting_from_index, buffer, position);
        Ok(Joint { position })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        write_multiple_fields!(self, buffer, position);
        Ok(())
    }
}

impl FCSerialize for RefJoint {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        read_multiple!(starting_from_index, buffer, index);
        Ok(RefJoint { index })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        write_multiple_fields!(self, buffer, index);
        Ok(())
    }
}

impl FCSerialize for LevelBlock {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        read_multiple!(starting_from_index, buffer, kind, center);
        let shape = match kind {
            0 | 1 => {
                let size = RectSize::read(starting_from_index, buffer)?;
                let angle = f64::read(starting_from_index, buffer)?;
                LevelShape::Rect { size, angle }
            }
            2 | 3 => {
                let radius = f64::read(starting_from_index, buffer)?;
                LevelShape::Circle { radius }
            }
            _ => {
                return Err(FcError::LevelBlockKindTooBig);
            }
        };
        Ok(LevelBlock {
            kind,
            center,
            shape,
        })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        write_multiple_fields!(self, buffer, kind, center);
        match &self.shape {
            LevelShape::Rect { size, angle } => {
                write_multiple!(buffer, size, angle);
            }
            LevelShape::Circle { radius } => {
                write_multiple!(buffer, radius);
            }
        }
        Ok(())
    }
}

impl FCSerialize for WheelDirection {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        let spin = u8::read(starting_from_index, buffer)?;
        let result = match spin {
            0 => WheelDirection::Neutral,
            1 => WheelDirection::Clockwise,
            2 => WheelDirection::Counterclockwise,
            _ => {
                return Err(FcError::WheelDirectionTooBig);
            }
        };
        Ok(result)
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        let spin = *self as u8;
        spin.write(buffer)?;
        Ok(())
    }
}

impl<T: FCSerialize, const N: usize> FCSerialize for [T; N] {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        // std version: https://doc.rust-lang.org/std/array/fn.try_from_fn.html
        // not equivalent - try_array_init exits early. fine either way in this use case
        array_init::try_array_init(|_| T::read(starting_from_index, buffer))
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        for element in self {
            element.write(buffer)?;
        }
        Ok(())
    }
}

impl<T: FCSerialize> FCSerialize for Vec<T> {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        let num_elements = u32::read(starting_from_index, buffer)?;
        (0..num_elements)
            .map(|_| T::read(starting_from_index, buffer))
            .collect()
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        let num_elements = u32::try_from(self.len())?;
        num_elements.write(buffer)?;
        for element in self {
            element.write(buffer)?;
        }
        Ok(())
    }
}

impl<T: FCSerialize> FCSerialize for Option<T> {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        let is_some = bool::read(starting_from_index, buffer)?;
        Ok(if is_some {
            let inner = T::read(starting_from_index, buffer)?;
            Some(inner)
        } else {
            None
        })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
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
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        read_multiple!(starting_from_index, buffer, kind);
        let shape = match kind {
            0 => {
                read_multiple!(starting_from_index, buffer, center, size, angle, joints);
                DesignShape::GoalRect {
                    center,
                    size,
                    angle,
                    joints,
                }
            }
            1 | 2 => {
                read_multiple!(
                    starting_from_index,
                    buffer,
                    center,
                    length,
                    angle,
                    left_end,
                    right_end,
                    left_joint,
                    right_joint
                );
                DesignShape::Rod {
                    center,
                    length,
                    angle,
                    left_end,
                    right_end,
                    left_joint,
                    right_joint,
                }
            }
            3 => {
                read_multiple!(
                    starting_from_index,
                    buffer,
                    radius,
                    angle,
                    spin,
                    is_goal,
                    center,
                    spokes,
                    optional_joints
                );
                // compile error on type inference if you don't do this
                let optional_joints: Option<_> = optional_joints;

                if optional_joints.is_some() != (radius > 20.0) {
                    return Err(FcError::WheelInnerJointConstraintViolated);
                }
                DesignShape::Wheel {
                    radius,
                    angle,
                    spin,
                    is_goal,
                    center,
                    spokes,
                    optional_joints,
                }
            }
            _ => {
                return Err(FcError::DesignBlockKindTooBig);
            }
        };
        Ok(DesignBlock { kind, shape })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        self.kind.write(buffer)?;
        match &self.shape {
            DesignShape::GoalRect {
                center,
                size,
                angle,
                joints,
            } => {
                write_multiple!(buffer, center, size, angle, joints);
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
                write_multiple!(
                    buffer,
                    center,
                    length,
                    angle,
                    left_end,
                    right_end,
                    left_joint,
                    right_joint
                );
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
                write_multiple!(
                    buffer,
                    radius,
                    angle,
                    spin,
                    is_goal,
                    center,
                    spokes,
                    optional_joints
                );
            }
        }
        Ok(())
    }
}

impl FCSerialize for FrozenDesign {
    fn read(starting_from_index: &mut usize, buffer: &[u8]) -> FcResult<Self> {
        let start_of_file = *starting_from_index;
        let magic = <[u8; 4]>::read(starting_from_index, buffer)?;
        if magic != MAGIC {
            return Err(FcError::MagicBytesDoNotMatch);
        }
        let version = u16::read(starting_from_index, buffer)?;
        if version != 1 {
            return Err(FcError::VersionTooBig);
        }

        read_multiple!(
            starting_from_index,
            buffer,
            level_id,
            build_area,
            goal_area,
            joints,
            level_blocks,
            design_blocks
        );
        // compile error on type inference if you don't do this
        let joints: Vec<Joint> = joints;
        let level_blocks: Vec<LevelBlock> = level_blocks;
        let design_blocks: Vec<DesignBlock> = design_blocks;

        let start_of_checksum = *starting_from_index;
        let checksum_in_file = u32::read(starting_from_index, buffer)?;
        let checksum_computed = crc32fast::hash(&buffer[start_of_file..start_of_checksum]);
        if checksum_in_file != checksum_computed {
            return Err(FcError::Crc32Mismatch);
        }
        // joint checks
        let joints_len = joints.len();
        let mut joint_used = vec![false; joints_len];
        let mut joint_owned = vec![false; joints_len];

        let mut mark_used = |joint: &RefJoint| -> FcResult<usize> {
            let index = usize::try_from(joint.index)?;
            if index >= joints_len {
                return Err(FcError::JointRefIndexOutOfRange);
            }
            joint_used[index] = true;
            Ok(index)
        };

        for block in &design_blocks {
            let (owned, extra_owned): (&[RefJoint], &[RefJoint]) = match &block.shape {
                DesignShape::GoalRect { joints, .. } => (joints, &[]),
                DesignShape::Rod {
                    left_joint,
                    right_joint,
                    ..
                } => {
                    mark_used(left_joint)?;
                    mark_used(right_joint)?;
                    (&[], &[])
                }
                DesignShape::Wheel {
                    center,
                    spokes,
                    optional_joints,
                    ..
                } => {
                    mark_used(center)?;
                    let inner: &[RefJoint] = match optional_joints.as_ref() {
                        Some(arr) => arr,
                        None => &[],
                    };
                    (spokes, inner)
                }
            };
            for joint in owned.iter().chain(extra_owned) {
                let index = mark_used(joint)?;
                if joint_owned[index] {
                    return Err(FcError::JointOwnedMultipleTimes);
                }
                joint_owned[index] = true;
            }
        }
        // joint constraint check: every joint is used
        if !joint_used.into_iter().all(|used| used) {
            return Err(FcError::JointWasNotUsed);
        }
        Ok(FrozenDesign {
            level_id,
            build_area,
            goal_area,
            joints,
            level_blocks,
            design_blocks,
        })
    }

    fn write(&self, buffer: &mut Vec<u8>) -> FcResult<()> {
        let start_of_file = buffer.len();
        MAGIC.write(buffer)?;
        let version: u16 = 1;
        version.write(buffer)?;
        write_multiple_fields!(
            self,
            buffer,
            level_id,
            build_area,
            goal_area,
            joints,
            level_blocks,
            design_blocks
        );
        let checksum = crc32fast::hash(&buffer[start_of_file..]);
        checksum.write(buffer)?;
        Ok(())
    }
}

const MAGIC: [u8; 4] = *b"FCDS";

#[cfg(test)]
mod tests {
    use super::*;
    use crate::text_format::FCTextFormat;

    fn sample_area(base: f64) -> Area {
        Area {
            center: Position {
                x: base,
                y: base + 1.0,
            },
            size: RectSize {
                width: base + 2.0,
                height: base + 3.0,
            },
        }
    }

    fn make_joints(n: usize) -> Vec<Joint> {
        (0..n)
            .map(|i| Joint {
                position: Position {
                    x: i as f64,
                    y: -(i as f64),
                },
            })
            .collect()
    }

    fn make_wheel(
        radius: f64,
        center: u32,
        spokes: [u32; 4],
        inner: Option<[u32; 4]>,
    ) -> DesignBlock {
        DesignBlock {
            kind: 3,
            shape: DesignShape::Wheel {
                radius,
                angle: 0.0,
                spin: WheelDirection::Neutral,
                is_goal: false,
                center: RefJoint { index: center },
                spokes: spokes.map(|index| RefJoint { index }),
                optional_joints: inner.map(|arr| arr.map(|index| RefJoint { index })),
            },
        }
    }

    fn make_goal_box(joints: [u32; 5]) -> DesignBlock {
        DesignBlock {
            kind: 0,
            shape: DesignShape::GoalRect {
                center: Position { x: 1.0, y: 2.0 },
                size: RectSize {
                    width: 10.0,
                    height: 20.0,
                },
                angle: 0.0,
                joints: joints.map(|index| RefJoint { index }),
            },
        }
    }

    fn make_rod(kind: u8, from: u32, to: u32) -> DesignBlock {
        DesignBlock {
            kind,
            shape: DesignShape::Rod {
                center: Position { x: 0.0, y: 0.0 },
                length: 10.0,
                angle: 0.0,
                left_end: Position { x: -5.0, y: 0.0 },
                right_end: Position { x: 5.0, y: 0.0 },
                left_joint: RefJoint { index: from },
                right_joint: RefJoint { index: to },
            },
        }
    }

    fn make_design(njoints: usize, design_blocks: Vec<DesignBlock>) -> FrozenDesign {
        FrozenDesign {
            level_id: -1,
            build_area: sample_area(0.0),
            goal_area: sample_area(10.0),
            joints: make_joints(njoints),
            level_blocks: vec![],
            design_blocks,
        }
    }

    fn encode_design(design: &FrozenDesign) -> Vec<u8> {
        let mut buf = Vec::new();
        design.write(&mut buf).expect("sample design should encode");
        buf
    }

    fn decode_bytes(bytes: &[u8]) -> FcResult<FrozenDesign> {
        let mut pos = 0;
        let d = FrozenDesign::read(&mut pos, bytes)?;
        if pos != bytes.len() {
            return Err(FcError::NotEnoughBytes);
        }
        Ok(d)
    }

    #[test]
    fn primitive_roundtrip_and_errors() {
        for &val in &[-0.0_f64, 0.0, f64::from_bits(1), f64::MAX, f64::MIN] {
            let mut buf = Vec::new();
            val.write(&mut buf).unwrap();
            let mut pos = 0;
            let decoded = f64::read(&mut pos, &buf).unwrap();
            assert_eq!(decoded.to_bits(), val.to_bits());
        }
        for &bad in &[
            f64::INFINITY,
            f64::NEG_INFINITY,
            f64::NAN,
            f64::from_bits(0x7FF0_0000_0000_0001),
        ] {
            let mut buf = Vec::new();
            assert!(matches!(bad.write(&mut buf), Err(FcError::F64NotFinite)));
            let raw = bad.to_le_bytes();
            let mut pos = 0;
            assert!(matches!(
                f64::read(&mut pos, &raw),
                Err(FcError::F64NotFinite)
            ));
        }

        let mut pos = 0;
        assert!(matches!(
            bool::read(&mut pos, &[2]),
            Err(FcError::IntCastOutOfRange(_))
        ));
        let mut pos = 0;
        assert!(matches!(
            WheelDirection::read(&mut pos, &[3]),
            Err(FcError::WheelDirectionTooBig)
        ));

        let mut pos = 0;
        let mut level_bad = vec![4_u8];
        level_bad.extend_from_slice(&0.0_f64.to_le_bytes());
        level_bad.extend_from_slice(&0.0_f64.to_le_bytes());
        assert!(matches!(
            LevelBlock::read(&mut pos, &level_bad),
            Err(FcError::LevelBlockKindTooBig)
        ));

        let huge_count = u32::MAX.to_le_bytes();
        let mut pos = 0;
        assert!(matches!(
            Vec::<Joint>::read(&mut pos, &huge_count),
            Err(FcError::NotEnoughBytes)
        ));
    }

    #[test]
    fn wheel_center_is_attached_not_owned() {
        // Two wheels sharing a free center joint (joint 0) must be accepted.
        let shared = make_design(
            9,
            vec![
                make_wheel(10.0, 0, [1, 2, 3, 4], None),
                make_wheel(10.0, 0, [5, 6, 7, 8], None),
            ],
        );
        let bytes = encode_design(&shared);
        assert_eq!(decode_bytes(&bytes).unwrap(), shared);

        // A wheel centered on a joint owned by a goal_box must also be accepted.
        let owned_center = make_design(
            9,
            vec![
                make_goal_box([0, 1, 2, 3, 4]),
                make_wheel(10.0, 1, [5, 6, 7, 8], None),
            ],
        );
        let bytes = encode_design(&owned_center);
        assert_eq!(decode_bytes(&bytes).unwrap(), owned_center);
    }

    #[test]
    fn joint_ownership_and_usage_rules() {
        type ErrorCase = (FrozenDesign, fn(&FcError) -> bool);
        let cases: Vec<ErrorCase> = vec![
            // unused joint (joint 2 not referenced)
            (make_design(3, vec![make_rod(1, 0, 1)]), |e| {
                matches!(e, FcError::JointWasNotUsed)
            }),
            // duplicate own within a single goal_box
            (make_design(4, vec![make_goal_box([0, 0, 1, 2, 3])]), |e| {
                matches!(e, FcError::JointOwnedMultipleTimes)
            }),
            // duplicate own within a single wheel (spokes)
            (
                make_design(4, vec![make_wheel(10.0, 0, [1, 1, 2, 3], None)]),
                |e| matches!(e, FcError::JointOwnedMultipleTimes),
            ),
            // duplicate own within a single wheel (spoke == inner)
            (
                make_design(
                    8,
                    vec![make_wheel(25.0, 0, [1, 2, 3, 4], Some([4, 5, 6, 7]))],
                ),
                |e| matches!(e, FcError::JointOwnedMultipleTimes),
            ),
            // duplicate own across two blocks
            (
                make_design(
                    9,
                    vec![
                        make_goal_box([0, 1, 2, 3, 4]),
                        make_wheel(10.0, 5, [4, 6, 7, 8], None),
                    ],
                ),
                |e| matches!(e, FcError::JointOwnedMultipleTimes),
            ),
            // out-of-range joint ref
            (make_design(1, vec![make_rod(1, 0, 1)]), |e| {
                matches!(e, FcError::JointRefIndexOutOfRange)
            }),
        ];

        for (design, check_err) in cases {
            let bytes = encode_design(&design);
            let err = decode_bytes(&bytes).expect_err("expected error");
            assert!(check_err(&err), "unexpected error {err:?} for {design:?}");
        }
    }

    #[test]
    fn wheel_radius_and_framing_checks() {
        // radius > 20 without inner
        let missing_inner = encode_design(&make_design(
            5,
            vec![make_wheel(25.0, 0, [1, 2, 3, 4], None)],
        ));
        assert!(matches!(
            decode_bytes(&missing_inner),
            Err(FcError::WheelInnerJointConstraintViolated)
        ));

        // radius == 20 with inner
        let unexpected_inner = encode_design(&make_design(
            9,
            vec![make_wheel(20.0, 0, [1, 2, 3, 4], Some([5, 6, 7, 8]))],
        ));
        assert!(matches!(
            decode_bytes(&unexpected_inner),
            Err(FcError::WheelInnerJointConstraintViolated)
        ));

        // bad magic, bad version, bad CRC
        let good = encode_design(&make_design(0, vec![]));
        let mut bad_magic = good.clone();
        bad_magic[0] = b'X';
        assert!(matches!(
            decode_bytes(&bad_magic),
            Err(FcError::MagicBytesDoNotMatch)
        ));

        let mut bad_version = good[..good.len() - 4].to_vec();
        bad_version[4] = 2;
        let crc = crc32fast::hash(&bad_version);
        bad_version.extend_from_slice(&crc.to_le_bytes());
        assert!(matches!(
            decode_bytes(&bad_version),
            Err(FcError::VersionTooBig)
        ));

        let mut bad_crc = good.clone();
        *bad_crc.last_mut().unwrap() ^= 1;
        assert!(matches!(
            decode_bytes(&bad_crc),
            Err(FcError::Crc32Mismatch)
        ));

        let mut trailing = good.clone();
        trailing.push(0);
        assert!(matches!(
            decode_bytes(&trailing),
            Err(FcError::NotEnoughBytes)
        ));
    }

    #[test]
    fn write_with_non_empty_buffer_prefix_computes_local_crc() {
        let design = make_design(2, vec![make_rod(2, 0, 1)]);
        let mut buf = vec![0xAA, 0xBB, 0xCC];
        design.write(&mut buf).unwrap();
        let mut pos = 3;
        let decoded = FrozenDesign::read(&mut pos, &buf).unwrap();
        assert_eq!(pos, buf.len());
        assert_eq!(decoded, design);
    }

    #[test]
    fn text_format_renders_expected_lines() {
        let design = make_design(0, vec![]);
        let mut out = Vec::new();
        design.to_fc_text(&mut out).unwrap();
        let s = String::from_utf8(out).unwrap();
        assert!(s.starts_with("fcd 1\nlevel_id -1\nbuild_area "));
        assert!(s.ends_with("joints 0\nlevel_blocks 0\ndesign_blocks 0\n"));

        let empty_arr: [RefJoint; 0] = [];
        let mut empty_out = Vec::new();
        empty_arr.to_fc_text(&mut empty_out).unwrap();
        assert!(empty_out.is_empty());
    }

    fn make_full_design() -> FrozenDesign {
        FrozenDesign {
            level_id: 7,
            build_area: sample_area(0.0),
            goal_area: sample_area(10.0),
            joints: make_joints(21),
            level_blocks: vec![
                LevelBlock {
                    kind: 0,
                    center: Position { x: 1.0, y: 2.0 },
                    shape: LevelShape::Rect {
                        size: RectSize {
                            width: 3.0,
                            height: 4.0,
                        },
                        angle: 0.25,
                    },
                },
                LevelBlock {
                    kind: 2,
                    center: Position { x: 5.0, y: 6.0 },
                    shape: LevelShape::Circle { radius: 7.0 },
                },
            ],
            design_blocks: vec![
                make_goal_box([0, 1, 2, 3, 4]),
                make_rod(1, 5, 6),
                make_rod(2, 6, 7),
                DesignBlock {
                    kind: 3,
                    shape: DesignShape::Wheel {
                        radius: 25.0,
                        angle: 0.5,
                        spin: WheelDirection::Clockwise,
                        is_goal: true,
                        center: RefJoint { index: 0 },
                        spokes: [8, 9, 10, 11].map(|index| RefJoint { index }),
                        optional_joints: Some([12, 13, 14, 15].map(|index| RefJoint { index })),
                    },
                },
                DesignBlock {
                    kind: 3,
                    shape: DesignShape::Wheel {
                        radius: 15.0,
                        angle: -0.5,
                        spin: WheelDirection::Counterclockwise,
                        is_goal: false,
                        center: RefJoint { index: 16 },
                        spokes: [17, 18, 19, 20].map(|index| RefJoint { index }),
                        optional_joints: None,
                    },
                },
            ],
        }
    }

    #[test]
    fn full_design_roundtrip_and_text_format() {
        let design = make_full_design();
        let bytes = encode_design(&design);
        let decoded = decode_bytes(&bytes).unwrap();
        assert_eq!(decoded, design);

        let mut text = Vec::new();
        decoded.to_fc_text(&mut text).unwrap();
        let dump = String::from_utf8(text).unwrap();
        assert!(dump.contains("level_blocks 2\n"));
        assert!(dump.contains("design_blocks 5\n"));
        assert!(dump.contains("goal_box 0 "));
        assert!(dump.contains("rod 1 8 "));
        assert!(dump.contains("rod 2 4 "));
        assert!(dump.contains("wheel 3 "));
        assert!(dump.contains("wheel 4 "));

        let cloned_ref = RefJoint { index: 3 }.clone();
        assert_eq!(cloned_ref.index, 3);
    }

    #[test]
    fn write_rejects_non_finite_f64_in_all_sections() {
        let mut designs = Vec::new();

        let mut d = make_full_design();
        d.build_area.center.x = f64::NAN;
        designs.push(d);

        let mut d = make_full_design();
        d.goal_area.size.width = f64::INFINITY;
        designs.push(d);

        let mut d = make_full_design();
        d.joints[1].position.y = f64::NEG_INFINITY;
        designs.push(d);

        let mut d = make_design(0, vec![]);
        d.level_blocks = vec![LevelBlock {
            kind: 0,
            center: Position { x: 0.0, y: 0.0 },
            shape: LevelShape::Rect {
                size: RectSize {
                    width: 1.0,
                    height: 1.0,
                },
                angle: f64::NAN,
            },
        }];
        designs.push(d);

        let mut d = make_design(0, vec![]);
        d.level_blocks = vec![LevelBlock {
            kind: 2,
            center: Position { x: 0.0, y: 0.0 },
            shape: LevelShape::Circle {
                radius: f64::INFINITY,
            },
        }];
        designs.push(d);

        designs.push(make_design(
            5,
            vec![DesignBlock {
                kind: 0,
                shape: DesignShape::GoalRect {
                    center: Position { x: 0.0, y: 0.0 },
                    size: RectSize {
                        width: 10.0,
                        height: 20.0,
                    },
                    angle: f64::NAN,
                    joints: [0, 1, 2, 3, 4].map(|index| RefJoint { index }),
                },
            }],
        ));

        designs.push(make_design(
            2,
            vec![DesignBlock {
                kind: 1,
                shape: DesignShape::Rod {
                    center: Position { x: 0.0, y: 0.0 },
                    length: f64::INFINITY,
                    angle: 0.0,
                    left_end: Position { x: -5.0, y: 0.0 },
                    right_end: Position { x: 5.0, y: 0.0 },
                    left_joint: RefJoint { index: 0 },
                    right_joint: RefJoint { index: 1 },
                },
            }],
        ));

        designs.push(make_design(
            5,
            vec![make_wheel(f64::NEG_INFINITY, 0, [1, 2, 3, 4], None)],
        ));

        for d in designs {
            let mut buf = Vec::new();
            assert!(matches!(d.write(&mut buf), Err(FcError::F64NotFinite)));
        }
    }

    #[test]
    fn read_rejects_truncated_and_invalid_structures() {
        let design = make_full_design();
        let good = encode_design(&design);

        // Every strict prefix of a full valid design must fail cleanly.
        for cut in 0..good.len() {
            let mut pos = 0;
            assert!(
                FrozenDesign::read(&mut pos, &good[..cut]).is_err(),
                "expected error for truncation at {cut}"
            );
        }

        // Targeted small truncations for WheelDirection::read, Option<[RefJoint; 4]>::read,
        // DesignBlockKindTooBig, and every OOB JointRef error branch.
        let mut pos = 0;
        assert!(matches!(
            WheelDirection::read(&mut pos, &[]),
            Err(FcError::NotEnoughBytes)
        ));

        let mut pos = 0;
        assert!(matches!(
            Option::<[RefJoint; 4]>::read(&mut pos, &[1, 0, 0, 0]),
            Err(FcError::NotEnoughBytes)
        ));

        let mut bad_design_kind = vec![4_u8];
        bad_design_kind.extend_from_slice(&[0; 16]);
        let mut pos = 0;
        assert!(matches!(
            DesignBlock::read(&mut pos, &bad_design_kind),
            Err(FcError::DesignBlockKindTooBig)
        ));

        let oob_cases = [
            make_design(4, vec![make_goal_box([0, 1, 2, 3, 4])]),
            make_design(1, vec![make_rod(1, 1, 0)]),
            make_design(1, vec![make_rod(1, 0, 1)]),
            make_design(4, vec![make_wheel(10.0, 4, [0, 1, 2, 3], None)]),
            make_design(4, vec![make_wheel(10.0, 0, [1, 2, 3, 4], None)]),
            make_design(
                8,
                vec![make_wheel(25.0, 0, [1, 2, 3, 4], Some([5, 6, 7, 8]))],
            ),
        ];
        for bad in oob_cases {
            let bytes = encode_design(&bad);
            assert!(matches!(
                decode_bytes(&bytes),
                Err(FcError::JointRefIndexOutOfRange)
            ));
        }

        // Ensure Display formatting works on all constructed error variants.
        let errs: [FcError; 10] = [
            FcError::NotEnoughBytes,
            FcError::F64NotFinite,
            FcError::LevelBlockKindTooBig,
            FcError::WheelDirectionTooBig,
            FcError::WheelInnerJointConstraintViolated,
            FcError::DesignBlockKindTooBig,
            FcError::MagicBytesDoNotMatch,
            FcError::VersionTooBig,
            FcError::Crc32Mismatch,
            FcError::JointRefIndexOutOfRange,
        ];
        for e in errs {
            assert!(!format!("{e}").is_empty());
        }
    }
}
