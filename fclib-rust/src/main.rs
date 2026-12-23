mod serialize;
mod text_format;
mod types;

use std::io::{BufWriter, Read, Write};

use crate::{serialize::FCSerialize, text_format::FCTextFormat, types::FrozenDesign};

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
    let mut stdout = BufWriter::new(std::io::stdout().lock());
    if let Err(err) = design.to_fc_text(&mut stdout).and_then(|()| stdout.flush()) {
        eprintln!("Failed to print text form of design: {err}");
        std::process::exit(exitcode::SOFTWARE);
    }
}
