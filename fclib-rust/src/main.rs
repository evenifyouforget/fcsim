mod serialize;
mod text_format;
mod types;

use std::io::{ErrorKind, Read};

use crate::{
    serialize::FCSerialize,
    text_format::FCTextFormat,
    types::{DesignShape, FrozenDesign, LevelShape},
};

fn read_stdin_until_eof() -> std::io::Result<Vec<u8>> {
    let mut buf = Vec::new();
    std::io::stdin().lock().read_to_end(&mut buf)?;
    Ok(buf)
}

/*
 * Takes a .fcd file contents in stdin
 * Exits with code DATAERR if input file was invalid
 * Prints the text version to stdout
 * Asserts that re-serializing produces the same bytes
 */
fn main() {
    let fcd_raw_in = match read_stdin_until_eof() {
        Ok(value) => value,
        Err(error) => {
            eprintln!("Unable to read stdin: {error}");
            std::process::exit(exitcode::NOINPUT);
        }
    };

    let mut starting_from_index = 0;
    let design = match FrozenDesign::read(&mut starting_from_index, &fcd_raw_in[..]) {
        Ok(value) => value,
        Err(err) => {
            eprintln!("Invalid file: {err}");
            std::process::exit(exitcode::DATAERR);
        }
    };
    // assert that we reached the end of the file
    if starting_from_index != fcd_raw_in.len() {
        eprintln!("Invalid file: there were excess bytes after the design data");
        std::process::exit(exitcode::DATAERR);
    }
    let mut fcd_raw_out = Vec::<u8>::default();
    if let Err(err) = design.write(&mut fcd_raw_out) {
        eprintln!("Invalid file: {err}");
        std::process::exit(exitcode::SOFTWARE);
    }
    assert_eq!(&fcd_raw_out, &fcd_raw_in);
    // print text format
    if let Err(err) = print_design(design) {
        eprintln!("Failed to print text form of design: {err}");
        std::process::exit(exitcode::SOFTWARE);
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
            LevelShape::Invalid => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "LevelShape was Invalid",
                ));
            }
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
            DesignShape::Invalid => {
                return Err(std::io::Error::new(
                    ErrorKind::InvalidData,
                    "DesignShape was Invalid",
                ));
            }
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
