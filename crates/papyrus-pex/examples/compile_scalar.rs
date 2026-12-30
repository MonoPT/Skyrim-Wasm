use std::io::{self, Write};

fn main() -> io::Result<()> {
    let path = std::env::args_os()
        .nth(1)
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "expected a Skyrim PEX path"))?;

    let bytes = std::fs::read(path)?;
    let body = papyrus_pex::parse_program(&bytes).map_err(|error| {
        io::Error::new(io::ErrorKind::InvalidData, format!("scalar PEX: {error:?}"))
    })?;

    io::stdout().write_all(&papyrus_wasm::compile_program(&body))
}
