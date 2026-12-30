use papyrus_ir::IntBody;

/// V1 returns a small module by value. No borrowed pointers or release calls.
/// A zero length means failure. Status 1 means ABI mismatch, 2 internal failure.
#[repr(C)]
pub struct ModuleV1 {
    status: u32,
    length: u32,
    bytes: [u8; 64],
}

const _: () = assert!(size_of::<ModuleV1>() == 72);

#[unsafe(no_mangle)]
pub extern "C" fn skyrim_compile_add_v1(version: u32, constant: i32) -> ModuleV1 {
    let mut result = ModuleV1 {
        status: 1,
        length: 0,
        bytes: [0; 64],
    };

    if version != 1 {
        return result;
    }

    result.status = 2;
    let Ok(module) =
        std::panic::catch_unwind(|| papyrus_wasm::compile(IntBody::AddConstant(constant)))
    else {
        return result;
    };

    let Some(output) = result.bytes.get_mut(..module.len()) else {
        return result;
    };

    output.copy_from_slice(&module);
    result.length = module.len() as u32;
    result.status = 0;

    result
}

#[test]
fn bridge_matches_direct_compilation() {
    for constant in [i32::MIN, -7, 0, i32::MAX] {
        let result = skyrim_compile_add_v1(1, constant);
        assert_eq!(result.status, 0);
        assert_eq!(
            &result.bytes[..result.length as usize],
            papyrus_wasm::compile(IntBody::AddConstant(constant))
        );
    }

    let mismatch = skyrim_compile_add_v1(2, 0);
    assert_eq!(mismatch.status, 1);
    assert_eq!(mismatch.length, 0);
}
