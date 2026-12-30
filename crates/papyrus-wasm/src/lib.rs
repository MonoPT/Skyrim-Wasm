use papyrus_ir::IntBody;
use wasm_encoder::{
    CodeSection, ExportKind, ExportSection, Function, FunctionSection, Instruction, Module,
    TypeSection, ValType,
};

/// Emit a standalone core module with a single run(i32) -> i32 export.
pub fn compile(body: IntBody) -> Vec<u8> {
    let mut types = TypeSection::new();
    types.ty().function([ValType::I32], [ValType::I32]);

    let mut functions = FunctionSection::new();
    functions.function(0);

    let mut exports = ExportSection::new();
    exports.export("run", ExportKind::Func, 0);

    let mut function = Function::new([]);
    match body {
        IntBody::AddConstant(value) => {
            function.instruction(&Instruction::LocalGet(0));
            function.instruction(&Instruction::I32Const(value));
            function.instruction(&Instruction::I32Add);
        }
    }

    function.instruction(&Instruction::End);
    let mut code = CodeSection::new();
    code.function(&function);

    let mut module = Module::new();
    module.section(&types);
    module.section(&functions);
    module.section(&exports);
    module.section(&code);

    module.finish()
}

#[test]
fn signed_constants_validate() {
    for value in [i32::MIN, -7, 0, i32::MAX] {
        let bytes = compile(IntBody::AddConstant(value));
        wasmparser::validate(&bytes).unwrap();
    }
}
