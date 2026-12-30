mod imports;
use imports::Imports;
use papyrus_ir::IntBody;
use wasm_encoder::{
    CodeSection, ExportKind, ExportSection, Function, FunctionSection, Instruction, Module,
    TypeSection, ValType,
};

/// Emit a standalone core module with a single run(i32) -> i32 export.
pub fn compile(body: IntBody) -> Vec<u8> {
    let mut function = Function::new([]);
    let (constant, operation) = match body {
        IntBody::AddConstant(value) => (value, Instruction::I32Add),
        IntBody::SubtractConstant(value) => (value, Instruction::I32Sub),
        IntBody::MultiplyConstant(value) => (value, Instruction::I32Mul),
    };

    function.instruction(&Instruction::LocalGet(0));
    function.instruction(&Instruction::I32Const(constant));
    function.instruction(&operation);
    finish(
        function,
        &[ValType::I32],
        Some(ValType::I32),
        Imports::default(),
        None,
    )
}

fn finish(
    mut function: Function,
    params: &[ValType],
    result: Option<ValType>,
    imports: Imports,
    guest_data: Option<(u32, &[u8])>,
) -> Vec<u8> {
    let mut types = TypeSection::new();
    types
        .ty()
        .function(params.iter().copied(), result.into_iter());

    let imports = imports.encode(&mut types);
    let mut functions = FunctionSection::new();
    functions.function(0);

    let mut exports = ExportSection::new();
    exports.export("run", ExportKind::Func, imports.len());

    function.instruction(&Instruction::End);
    let mut code = CodeSection::new();
    code.function(&function);

    let mut module = Module::new();
    module.section(&types);
    if !imports.is_empty() {
        module.section(&imports);
    }

    module.section(&functions);
    if guest_data.is_some() {
        let mut memory = wasm_encoder::MemorySection::new();
        memory.memory(wasm_encoder::MemoryType {
            minimum: 1,
            maximum: Some(1),
            memory64: false,
            shared: false,
            page_size_log2: None,
        });
        module.section(&memory);
        exports.export("memory", ExportKind::Memory, 0);
    }
    module.section(&exports);
    module.section(&code);

    if let Some((offset, bytes)) = guest_data.filter(|(_, bytes)| !bytes.is_empty()) {
        let mut data = wasm_encoder::DataSection::new();
        let base = wasm_encoder::ConstExpr::i32_const(offset as i32);
        data.active(0, &base, bytes.iter().copied());
        module.section(&data);
    }

    module.finish()
}

#[test]
fn signed_constants_validate() {
    for value in [i32::MIN, -7, 0, i32::MAX] {
        for body in [
            IntBody::AddConstant(value),
            IntBody::SubtractConstant(value),
            IntBody::MultiplyConstant(value),
        ] {
            let bytes = compile(body);
            wasmparser::validate(&bytes).unwrap();
        }
    }
}

mod program;
pub use program::{CallTarget, compile_program, compile_resumable, compile_resumable_with};
