use std::io::Read;
use std::error::Error;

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
    if let Ok(fcd_raw_in) = read_stdin_until_eof() {} else {
        eprintln!("Unable to read stdin");
        std::process::exit(exitcode::NOINPUT);
    }
}
