use super::*;

fn fixture(opcode: u8) -> Vec<u8> {
    let mut bytes = vec![0xfa, 0x57, 0xc0, 0xde, 3, 2, 0, 1];
    bytes.extend([0; 14]); // timestamp and three empty strings
    bytes.extend([0, 6]);

    for name in ["Probe", "", "Run", "Int", "input", "tmp"] {
        bytes.extend((name.len() as u16).to_be_bytes());
        bytes.extend(name.as_bytes());
    }

    bytes.extend([0, 0, 0, 0, 1, 0, 0]);
    bytes.extend(0u32.to_be_bytes());
    bytes.extend([0, 1, 0, 1, 0, 0, 0, 0, 0, 1]);
    bytes.extend([0, 0, 0, 0, 0, 1, 0, 1, 0, 1]);
    bytes.extend([0, 2, 0, 3, 0, 1, 0, 0, 0, 0, 0]);
    bytes.extend([0, 1, 0, 4, 0, 3, 0, 1, 0, 5, 0, 3]);

    bytes.extend([0, 2, opcode, 1, 0, 5, 1, 0, 4, 3]);
    bytes.extend((-7_i32).to_be_bytes());
    bytes.extend([26, 1, 0, 5]);

    bytes
}

#[test]
fn emits_the_same_module_as_the_bridge_input() {
    let body = parse_scalar(&fixture(1)).unwrap();
    assert_eq!(body, IntBody::AddConstant(-7));
    assert_eq!(
        papyrus_wasm::compile(body),
        papyrus_wasm::compile(IntBody::AddConstant(-7))
    );
}

#[test]
fn rejects_partial_or_ambiguous_scripts() {
    let mut bytes = fixture(1);
    for end in 0..bytes.len() {
        assert_eq!(parse_scalar(&bytes[..end]), Err(Error::Truncated));
    }

    bytes.push(0);
    assert_eq!(parse_scalar(&bytes), Err(Error::Invalid));
    bytes.pop();

    *bytes.last_mut().unwrap() = 4;
    assert_eq!(parse_scalar(&bytes), Err(Error::Unsupported));

    *bytes.last_mut().unwrap() = 99;
    assert_eq!(parse_scalar(&bytes), Err(Error::Invalid));
}

#[test]
fn distinguishes_integer_arithmetic_from_float_opcodes() {
    assert_eq!(parse_scalar(&fixture(3)), Ok(IntBody::SubtractConstant(-7)));
    assert_eq!(parse_scalar(&fixture(5)), Ok(IntBody::MultiplyConstant(-7)));
    assert_eq!(parse_scalar(&fixture(2)), Err(Error::Unsupported));
}

// Same branch shape as Mudcrab's builds_branching_cfg, encoded as PEX.
fn with_body(count: u16, body: &[u8]) -> Vec<u8> {
    let mut bytes = fixture(1);
    bytes.truncate(bytes.len() - 18);
    bytes.extend(count.to_be_bytes());
    bytes.extend(body);
    bytes
}

#[test]
fn checks_relative_targets_before_lowering() {
    let bytes = with_body(3, &[22, 5, 0, 3, 0, 0, 0, 2, 26, 0, 26, 0]);
    let function = read_function(&bytes).unwrap();
    let cfg = build_cfg(&function).unwrap();
    assert_eq!(cfg.blocks[0].successors, [1, 2]);

    for offset in [-1_i32, 2, i32::MAX] {
        let mut jump = vec![20, 3];
        jump.extend(offset.to_be_bytes());
        assert_eq!(parse_scalar(&with_body(1, &jump)), Err(Error::Invalid));
    }

    assert_eq!(
        parse_scalar(&with_body(1, &[20, 5, 0])),
        Err(Error::Invalid)
    );
    let exit = with_body(1, &[20, 3, 0, 0, 0, 1]);
    assert!(read_function(&exit).is_ok());
}

#[test]
fn rejects_bad_types_and_unknown_slots() {
    let mut bytes = fixture(1);
    let len = bytes.len();
    bytes[len - 10] = 2; // Run is a function name, not a local.
    assert_eq!(parse_program(&bytes), Err(Error::Invalid));

    let boolean_return = with_body(1, &[26, 5, 1]);
    assert_eq!(parse_program(&boolean_return), Err(Error::Unsupported));

    let missing_return = with_body(1, &[0]);
    assert_eq!(parse_program(&missing_return), Err(Error::Unsupported));
}

#[test]
fn float_opcodes_require_float_slots() {
    assert_eq!(parse_program(&fixture(2)), Err(Error::Unsupported));

    let mut bytes = fixture(1);
    let literal_tag = bytes.len() - 9;
    bytes[literal_tag] = 4;
    assert_eq!(parse_program(&bytes), Err(Error::Unsupported));
}
