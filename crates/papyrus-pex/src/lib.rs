// SPDX-License-Identifier: GPL-3.0-or-later
//! PEX input for the shared compiler.
//!
//! Adapted 2026-12-30 from Mudcrab contributors, crates/converter/src/script.rs
//! f3811df10becf379a9f02a86bf6b30227cc00d7d. Borrow names from the input,
//! keep the scalar script envelope and use local errors instead of color-eyre.
use std::collections::BTreeSet;

use papyrus_ir::{IntBody, Operand, SelfMethod};

#[derive(Debug, PartialEq, Eq)]
pub enum Error {
    Truncated,
    Invalid,
    Unsupported,
}

type Result<T> = std::result::Result<T, Error>;

pub fn parse_scalar(bytes: &[u8]) -> Result<IntBody> {
    let function = read_function(bytes)?;
    let ([param], [local], [operation, ret]) = (
        function.params.as_slice(),
        function.locals.as_slice(),
        function.instructions.as_slice(),
    ) else {
        return Err(Error::Unsupported);
    };

    if param.name.is_empty() || local.name.is_empty() || param.name.eq_ignore_ascii_case(local.name)
    {
        return Err(Error::Invalid);
    }

    if function.flags & !1 != 0
        || ![param.type_name, local.type_name, function.return_type]
            .iter()
            .all(|t| t.eq_ignore_ascii_case(b"int"))
        || ret.opcode != 26
    {
        return Err(Error::Unsupported);
    }

    let [
        Value::Identifier(dst),
        Value::Identifier(lhs),
        Value::Integer(rhs),
    ] = operation.args.as_slice()
    else {
        return Err(Error::Unsupported);
    };

    let [Value::Identifier(result)] = ret.args.as_slice() else {
        return Err(Error::Unsupported);
    };

    if !dst.eq_ignore_ascii_case(local.name)
        || !lhs.eq_ignore_ascii_case(param.name)
        || !result.eq_ignore_ascii_case(local.name)
    {
        return Err(Error::Unsupported);
    }

    IntBody::from_opcode(operation.opcode, *rhs).ok_or(Error::Unsupported)
}

fn slot_type(name: &[u8]) -> Result<papyrus_ir::SlotType> {
    use papyrus_ir::{Element, SlotType};
    match name.to_ascii_lowercase().as_slice() {
        b"none" => Ok(SlotType::None),
        b"object" | b"form" | b"actor" | b"objectreference" | b"quest" | b"globalvariable" => {
            Ok(SlotType::Object)
        }
        b"object[]" | b"form[]" | b"actor[]" | b"objectreference[]" | b"quest[]"
        | b"globalvariable[]" => Ok(SlotType::Array(Element::Object)),
        b"int[]" => Ok(SlotType::Array(Element::Int)),
        b"float[]" => Ok(SlotType::Array(Element::Float)),
        b"bool[]" => Ok(SlotType::Array(Element::Bool)),
        b"string[]" => Ok(SlotType::Array(Element::String)),
        b"string" => Ok(SlotType::String),
        b"int" => Ok(SlotType::Int),
        b"float" => Ok(SlotType::Float),
        b"bool" => Ok(SlotType::Bool),
        _ => Err(Error::Unsupported),
    }
}

fn self_method(parent: &[u8], method: &[u8]) -> Result<SelfMethod> {
    match (
        parent.to_ascii_lowercase().as_slice(),
        method.to_ascii_lowercase().as_slice(),
    ) {
        (b"quest", b"getstage" | b"getcurrentstageid") => Ok(SelfMethod::QuestStage),
        (b"quest", b"isstagedone" | b"getstagedone") => Ok(SelfMethod::StageDone),
        (b"quest", b"iscompleted") => Ok(SelfMethod::QuestCompleted),
        (b"globalvariable", b"getvalue") => Ok(SelfMethod::GlobalValue),
        (b"actor" | b"objectreference", b"getpositionz") => Ok(SelfMethod::PositionZ),
        _ => Err(Error::Unsupported),
    }
}

fn property_hash(name: &[u8]) -> u32 {
    // Match the native host's case-insensitive FNV-1a property lookup.
    name.iter().fold(2166136261, |hash, byte| {
        (hash ^ u32::from(byte.to_ascii_lowercase())).wrapping_mul(16777619)
    })
}

fn scalar(
    literals: &mut papyrus_ir::Literals,
    value: &Value<'_>,
    names: &std::collections::HashMap<Vec<u8>, u32>,
) -> Result<Operand> {
    match value {
        Value::None => Ok(Operand::Null),
        Value::Identifier(name) => {
            if name.eq_ignore_ascii_case(b"self") {
                return Ok(Operand::Member(0, papyrus_ir::Element::Object));
            }
            if name.eq_ignore_ascii_case(b"::state") {
                return Ok(Operand::Member(1, papyrus_ir::Element::String));
            }
            let slot = names
                .get(&name.to_ascii_lowercase())
                .ok_or(Error::Invalid)?;
            Ok(Operand::Local(*slot))
        }
        Value::String(text) => literals.append(text).ok_or(Error::Unsupported),
        Value::Float(value) => Ok(Operand::FloatBits(value.to_bits())),
        Value::Integer(value) => Ok(Operand::Int(*value)),
        Value::Bool(value) => Ok(Operand::Bool(*value)),
    }
}

/// Read one scalar function and resolve local names before emission.
pub fn parse_program(bytes: &[u8]) -> Result<papyrus_ir::Program> {
    parse(bytes, None, false)
}

/// Resolve additional method and property requests for a host that can suspend.
pub fn parse_resumable(bytes: &[u8]) -> Result<papyrus_ir::Program> {
    parse(bytes, None, true)
}

/// Select a named function (case-insensitive) from a multi-function Skyrim 3.2 PEX.
pub fn parse_named_program(bytes: &[u8], function_name: &str) -> Result<papyrus_ir::Program> {
    parse(bytes, Some(function_name), false)
}

/// Select a named function from a multi-function Skyrim 3.2 PEX in resumable mode.
pub fn parse_named_resumable(bytes: &[u8], function_name: &str) -> Result<papyrus_ir::Program> {
    parse(bytes, Some(function_name), true)
}

fn parse(bytes: &[u8], target_name: Option<&str>, resumable: bool) -> Result<papyrus_ir::Program> {
    use papyrus_ir::{MAX_INSTRUCTIONS, MAX_SLOTS, Operand, Program, Step};
    use std::collections::HashMap;

    let function = match target_name {
        None => read_function(bytes)?,
        Some(name) => read_named_function(bytes, name)?,
    };
    let result = slot_type(function.return_type)?;
    let parameter_count = function.params.len();
    if function.flags & !1 != 0
        || parameter_count + function.locals.len() > MAX_SLOTS
        || function.instructions.len() > MAX_INSTRUCTIONS
    {
        return Err(Error::Unsupported);
    }

    let mut names = HashMap::new();
    let mut slots = Vec::new();
    let mut slot_type_names: Vec<&[u8]> = Vec::new();
    for variable in function.params.iter().chain(&function.locals) {
        let kind = slot_type(variable.type_name)?;
        let key = variable.name.to_ascii_lowercase();
        if key.is_empty() || names.insert(key, slots.len() as u32).is_some() {
            return Err(Error::Invalid);
        }

        slots.push(kind);
        slot_type_names.push(variable.type_name);
    }

    let mut literals = papyrus_ir::Literals::default();
    let mut steps = Vec::new();
    for (ip, instruction) in function.instructions.iter().enumerate() {
        let opcode = instruction.opcode;
        let mut args = Vec::new();
        let operands = if matches!(opcode, 24 | 25) {
            if opcode == 24 && (function.flags & 1 != 0 || function.parent.is_empty()) {
                return Err(Error::Unsupported);
            }
            let (destination, names_in_call) =
                instruction.args.split_last().ok_or(Error::Invalid)?;
            for name in names_in_call {
                let Value::Identifier(text) = name else {
                    return Err(Error::Unsupported);
                };
                args.push(literals.append(text).ok_or(Error::Unsupported)?);
            }
            args.push(match destination {
                Value::None => Operand::Discard,
                _ => scalar(&mut literals, destination, &names)?,
            });
            &instruction.varargs
        } else if matches!(opcode, 23 | 28 | 29) {
            let [
                Value::Identifier(name),
                Value::Identifier(receiver),
                destination,
            ] = instruction.args.as_slice()
            else {
                return Err(Error::Unsupported);
            };

            let is_self = receiver.eq_ignore_ascii_case(b"self");
            if (is_self && function.flags & 1 != 0) || name.is_empty() || name.contains(&0) {
                return Err(Error::Unsupported);
            }
            let value = match destination {
                Value::None if opcode == 23 => Operand::Discard,
                _ => scalar(&mut literals, destination, &names)?,
            };
            let value_type = match value {
                Operand::Local(index) => Some(slots[index as usize]),
                _ => None,
            };
            let array = matches!(value_type, Some(papyrus_ir::SlotType::Array(_)));
            let fast_method = self_method(function.parent, name).ok().filter(|_| is_self);
            if resumable && (!is_self || array || (opcode == 23 && fast_method.is_none())) {
                args.push(literals.append(name).ok_or(Error::Unsupported)?);
                args.push(if is_self {
                    Operand::Receiver(0)
                } else {
                    scalar(&mut literals, &instruction.args[1], &names)?
                });
            } else {
                if !is_self || array {
                    return Err(Error::Unsupported);
                }
                args.push(match opcode {
                    23 => Operand::Method(fast_method.ok_or(Error::Unsupported)?),
                    29 => literals.append(name).ok_or(Error::Unsupported)?,
                    _ => Operand::PropertyHash(property_hash(name)),
                });
            }
            args.push(value);
            &instruction.varargs
        } else {
            &instruction.args
        };

        for (index, value) in operands.iter().enumerate() {
            if matches!(opcode, 20..=22) && index + 1 == operands.len() {
                let target = jump_target(ip, value)?;
                args.push(Operand::Int(target as i32));
            } else if opcode == 26
                && matches!(value, Value::None)
                && result == papyrus_ir::SlotType::None
            {
                args.push(Operand::Discard);
            } else {
                args.push(scalar(&mut literals, value, &names)?);
            }
        }

        if opcode == 14
            && let [Operand::Local(dst_idx), src] = args.as_slice()
            && slots.get(*dst_idx as usize) == Some(&papyrus_ir::SlotType::Object)
            && !matches!(src, Operand::Null)
            && let Some(&type_name) = slot_type_names.get(*dst_idx as usize)
            && !type_name.is_empty()
        {
            args.push(literals.append(type_name).ok_or(Error::Unsupported)?);
        }

        steps.push(Step { opcode, args });
    }

    Program::with_literals(slots, parameter_count, result, steps, literals)
        .ok_or(Error::Unsupported)
}

const OPCODE_ARGS: [usize; 36] = [
    0, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 1, 2, 2, 3, 2, 3, 1, 3, 3, 3, 2, 2,
    3, 3, 4, 4,
];

#[derive(Debug, Clone, PartialEq)]
enum Value<'a> {
    None,
    Identifier(&'a [u8]),
    String(&'a [u8]),
    Integer(i32),
    Float(f32),
    Bool(bool),
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct TypedName<'a> {
    name: &'a [u8],
    type_name: &'a [u8],
}

#[derive(Debug, Clone, PartialEq)]
struct Instruction<'a> {
    opcode: u8,
    args: Vec<Value<'a>>,
    varargs: Vec<Value<'a>>,
}

#[derive(Debug, Clone, PartialEq)]
struct Function<'a> {
    parent: &'a [u8],
    name: &'a [u8],
    return_type: &'a [u8],
    flags: u8,
    params: Vec<TypedName<'a>>,
    locals: Vec<TypedName<'a>>,
    instructions: Vec<Instruction<'a>>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct BasicBlock {
    start: usize,
    end: usize,
    successors: Vec<usize>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct ControlFlowGraph {
    blocks: Vec<BasicBlock>,
}

fn build_cfg(function: &Function<'_>) -> Result<ControlFlowGraph> {
    if function.flags & 2 != 0 && !function.instructions.is_empty() {
        return Err(Error::Invalid);
    }

    if function.instructions.is_empty() {
        return Ok(ControlFlowGraph { blocks: vec![] });
    }
    let len = function.instructions.len();
    let mut leaders = BTreeSet::from([0usize]);
    for (ip, instruction) in function.instructions.iter().enumerate() {
        if matches!(instruction.opcode, 20..=22) {
            let offset_arg = if instruction.opcode == 20 { 0 } else { 1 };
            let target = jump_target(ip, &instruction.args[offset_arg])?;
            if target > len {
                return Err(Error::Invalid);
            }

            if target < len {
                leaders.insert(target);
            }
            if ip + 1 < len {
                leaders.insert(ip + 1);
            }
        } else if instruction.opcode == 26 && ip + 1 < len {
            leaders.insert(ip + 1);
        }
    }
    let leaders: Vec<_> = leaders.into_iter().collect();
    let mut blocks = Vec::with_capacity(leaders.len());
    for (index, start) in leaders.iter().copied().enumerate() {
        let end = leaders.get(index + 1).copied().unwrap_or(len);
        let last_ip = end - 1;
        let last = &function.instructions[last_ip];
        let mut successors = Vec::new();
        match last.opcode {
            20 => successors.push(jump_target(last_ip, &last.args[0])?),
            21 | 22 => {
                successors.push(jump_target(last_ip, &last.args[1])?);
                if end < len {
                    successors.push(end);
                }
            }
            26 => {}
            _ if end < len => successors.push(end),
            _ => {}
        }
        successors.sort_unstable();
        successors.dedup();
        blocks.push(BasicBlock {
            start,
            end,
            successors,
        });
    }
    Ok(ControlFlowGraph { blocks })
}

fn jump_target(ip: usize, value: &Value<'_>) -> Result<usize> {
    let Value::Integer(offset) = value else {
        return Err(Error::Invalid);
    };

    ip.checked_add_signed(*offset as isize)
        .ok_or(Error::Invalid)
}

struct Reader<'a> {
    bytes: &'a [u8],
    strings: Vec<&'a [u8]>,
}

impl<'a> Reader<'a> {
    fn take(&mut self, length: usize) -> Result<&'a [u8]> {
        let (prefix, rest) = self
            .bytes
            .split_at_checked(length)
            .ok_or(Error::Truncated)?;
        self.bytes = rest;

        Ok(prefix)
    }

    fn word(&mut self) -> Result<u16> {
        let bytes = self.take(2)?;
        Ok(u16::from_be_bytes([bytes[0], bytes[1]]))
    }

    fn string(&mut self) -> Result<&'a [u8]> {
        let length = self.word()?;
        self.take(usize::from(length))
    }

    fn name(&mut self) -> Result<&'a [u8]> {
        let index = usize::from(self.word()?);
        self.strings.get(index).copied().ok_or(Error::Invalid)
    }

    fn expect(&mut self, expected: &[u8]) -> Result<()> {
        if self.take(expected.len())? != expected {
            return Err(Error::Unsupported);
        }

        Ok(())
    }

    fn value(&mut self) -> Result<Value<'a>> {
        Ok(match self.take(1)?[0] {
            0 => Value::None,
            1 => Value::Identifier(self.name()?),
            2 => Value::String(self.name()?),
            3 => Value::Integer(i32::from_be_bytes(
                self.take(4)?.try_into().map_err(|_| Error::Truncated)?,
            )),
            4 => Value::Float(f32::from_be_bytes(
                self.take(4)?.try_into().map_err(|_| Error::Truncated)?,
            )),
            5 => Value::Bool(self.take(1)?[0] != 0),
            _ => return Err(Error::Invalid),
        })
    }
}

fn parse_function<'a>(
    reader: &mut Reader<'a>,
    name: &'a [u8],
    parent: &'a [u8],
) -> Result<Function<'a>> {
    let return_type = reader.name()?;
    reader.name()?;
    reader.take(4)?;
    let flags = reader.take(1)?[0];
    let params = parse_typed_names(reader)?;
    let locals = parse_typed_names(reader)?;
    let count = reader.word()? as usize;
    if count > papyrus_ir::MAX_INSTRUCTIONS {
        return Err(Error::Unsupported);
    }

    let mut instructions = Vec::with_capacity(count);
    for _ in 0..count {
        let opcode = reader.take(1)?[0];
        let Some(arg_count) = OPCODE_ARGS.get(opcode as usize).copied() else {
            return Err(Error::Unsupported);
        };
        let mut args = Vec::with_capacity(arg_count);
        for _ in 0..arg_count {
            args.push(reader.value()?);
        }
        let mut varargs = Vec::new();
        if matches!(opcode, 23..=25) {
            let Value::Integer(count) = reader.value()? else {
                return Err(Error::Invalid);
            };
            if !(0..=u16::MAX as i32).contains(&count) {
                return Err(Error::Invalid);
            }

            for _ in 0..count {
                varargs.push(reader.value()?);
            }
        }
        instructions.push(Instruction {
            opcode,
            args,
            varargs,
        });
    }
    Ok(Function {
        parent,
        name,
        return_type,
        flags,
        params,
        locals,
        instructions,
    })
}

fn parse_typed_names<'a>(reader: &mut Reader<'a>) -> Result<Vec<TypedName<'a>>> {
    let count = reader.word()? as usize;
    if count > papyrus_ir::MAX_SLOTS {
        return Err(Error::Unsupported);
    }

    let mut names = Vec::with_capacity(count);
    for _ in 0..count {
        names.push(TypedName {
            name: reader.name()?,
            type_name: reader.name()?,
        });
    }
    Ok(names)
}
/// Accept one object, one unnamed state and one function. No implicit selection
/// from a larger script, debug section, fields or properties.
fn read_function(bytes: &[u8]) -> Result<Function<'_>> {
    let mut reader = Reader {
        bytes,
        strings: Vec::new(),
    };
    reader.expect(&[0xfa, 0x57, 0xc0, 0xde, 3, 2, 0, 1])?;
    reader.take(8)?;

    for _ in 0..3 {
        reader.string()?;
    }

    for _ in 0..reader.word()? {
        let string = reader.string()?;
        reader.strings.push(string);
    }

    // No debug data or user flags, one object.
    reader.expect(&[0, 0, 0, 0, 1])?;
    let object = reader.name()?;
    if object.is_empty() {
        return Err(Error::Invalid);
    }

    // Follow Mudcrab's structural reads rather than trusting serialized size.
    reader.take(4)?;
    let parent = reader.name()?;
    reader.name()?; // documentation
    reader.take(4)?;

    if !reader.name()?.is_empty() {
        return Err(Error::Unsupported);
    }

    reader.expect(&[0, 0, 0, 0, 0, 1])?;
    if !reader.name()?.is_empty() {
        return Err(Error::Unsupported);
    }

    reader.expect(&[0, 1])?;
    let name = reader.name()?;
    if name.is_empty() {
        return Err(Error::Invalid);
    }

    let function = parse_function(&mut reader, name, parent)?;
    if !reader.bytes.is_empty() {
        return Err(Error::Invalid);
    }

    build_cfg(&function)?;
    Ok(function)
}

/// Read a Skyrim 3.2 PEX with optional debug info, user flags, variables/properties,
/// and multiple functions in the unnamed state, returning the named function.
fn read_named_function<'a>(bytes: &'a [u8], target_name: &str) -> Result<Function<'a>> {
    let mut reader = Reader {
        bytes,
        strings: Vec::new(),
    };
    reader.expect(&[0xfa, 0x57, 0xc0, 0xde, 3, 2, 0, 1])?;
    reader.take(8)?;

    for _ in 0..3 {
        reader.string()?;
    }

    for _ in 0..reader.word()? {
        let string = reader.string()?;
        reader.strings.push(string);
    }

    // Optional debug info section.
    match reader.take(1)?[0] {
        0 => {}
        1 => {
            reader.take(8)?;
            for _ in 0..reader.word()? {
                reader.word()?; // object
                reader.word()?; // state
                reader.word()?; // function
                reader.take(1)?; // function type
                let line_count = reader.word()?;
                reader.take(usize::from(line_count) * 2)?;
            }
        }
        _ => return Err(Error::Invalid),
    }

    // User flag definitions.
    for _ in 0..reader.word()? {
        reader.word()?; // flag name
        reader.take(1)?; // flag index
    }

    // Expect one object.
    if reader.word()? != 1 {
        return Err(Error::Unsupported);
    }
    let object = reader.name()?;
    if object.is_empty() {
        return Err(Error::Invalid);
    }

    reader.take(4)?; // serialized object size
    let parent = reader.name()?;
    reader.name()?; // documentation
    reader.take(4)?; // user flags
    reader.name()?; // auto state name

    // Skip object variables (name, type, user_flags, default value).
    for _ in 0..reader.word()? {
        reader.word()?;
        reader.word()?;
        reader.take(4)?;
        let _ = reader.value()?;
    }

    // Skip object properties.
    for _ in 0..reader.word()? {
        reader.word()?; // name
        reader.word()?; // type
        reader.word()?; // doc
        reader.take(4)?; // user flags
        let flags = reader.take(1)?[0];
        if flags & 4 != 0 {
            reader.word()?; // auto var name
        } else {
            if flags & 1 != 0 {
                let _ = parse_function(&mut reader, b"", parent)?;
            }
            if flags & 2 != 0 {
                let _ = parse_function(&mut reader, b"", parent)?;
            }
        }
    }

    let mut matched: Option<Function<'a>> = None;
    for _ in 0..reader.word()? {
        let state_name = reader.name()?;
        let fn_count = reader.word()?;
        for _ in 0..fn_count {
            let name = reader.name()?;
            if name.is_empty() {
                return Err(Error::Invalid);
            }
            let func = parse_function(&mut reader, name, parent)?;
            if state_name.is_empty() && name.eq_ignore_ascii_case(target_name.as_bytes()) {
                if matched.is_some() {
                    return Err(Error::Invalid);
                }
                matched = Some(func);
            }
        }
    }

    if !reader.bytes.is_empty() {
        return Err(Error::Invalid);
    }

    let function = matched.ok_or(Error::Unsupported)?;
    build_cfg(&function)?;
    Ok(function)
}

#[cfg(test)]
mod tests;
