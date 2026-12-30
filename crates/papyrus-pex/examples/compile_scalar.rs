use std::io::{self, Write};

fn main() -> io::Result<()> {
    let path = std::env::args_os()
        .nth(1)
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "expected a Skyrim PEX path"))?;

    let bytes = std::fs::read(path)?;
    let mode = std::env::args_os().nth(2);
    let parsed = if mode.is_some() {
        papyrus_pex::parse_resumable(&bytes)
    } else {
        papyrus_pex::parse_program(&bytes)
    };
    let body = parsed.map_err(|error| {
        io::Error::new(io::ErrorKind::InvalidData, format!("scalar PEX: {error:?}"))
    })?;

    let module = match mode {
        None => papyrus_wasm::compile_program(&body),
        Some(mode) if mode == "--resumable" => papyrus_wasm::compile_resumable(&body),
        _ => {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "expected --resumable",
            ));
        }
    };
    io::stdout().write_all(&module)
}
