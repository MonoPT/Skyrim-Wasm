use std::io::{self, Write};

fn main() -> io::Result<()> {
    let mut args = std::env::args_os().skip(1);
    let path = args
        .next()
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "expected a Skyrim PEX path"))?;

    let mut resumable = false;
    let mut function_name: Option<String> = None;
    while let Some(arg) = args.next() {
        match arg.to_str() {
            Some("--resumable") => resumable = true,
            Some("--function") => {
                let name = args
                    .next()
                    .and_then(|value| value.into_string().ok())
                    .ok_or_else(|| {
                        io::Error::new(io::ErrorKind::InvalidInput, "expected function name")
                    })?;
                function_name = Some(name);
            }
            _ => {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidInput,
                    "expected --resumable or --function <name>",
                ));
            }
        }
    }

    let bytes = std::fs::read(path)?;
    let parsed = match (function_name.as_deref(), resumable) {
        (None, false) => papyrus_pex::parse_program(&bytes),
        (None, true) => papyrus_pex::parse_resumable(&bytes),
        (Some(name), false) => papyrus_pex::parse_named_program(&bytes, name),
        (Some(name), true) => papyrus_pex::parse_named_resumable(&bytes, name),
    };
    let body = parsed.map_err(|error| {
        io::Error::new(io::ErrorKind::InvalidData, format!("scalar PEX: {error:?}"))
    })?;

    let module = if resumable {
        papyrus_wasm::compile_resumable(&body)
    } else {
        papyrus_wasm::compile_program(&body)
    };
    io::stdout().write_all(&module)
}
