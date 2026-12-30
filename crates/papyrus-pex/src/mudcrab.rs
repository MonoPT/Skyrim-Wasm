// SPDX-License-Identifier: GPL-3.0-or-later
//! Adapted 2026-12-30 from Mudcrab contributors, crates/converter/src/script.rs
//! f3811df10becf379a9f02a86bf6b30227cc00d7d. Borrow names from the input,
//! keep the scalar script envelope and use local errors instead of color-eyre.
use super::{Error, Result};
use std::collections::BTreeSet;

const OPCODE_ARGS: [usize; 36] = [
    0, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 1, 2, 2, 3, 2, 3, 1, 3, 3, 3, 2, 2,
    3, 3, 4, 4,
];

#[derive(Debug, Clone, PartialEq)]
pub enum Value<'a> {
    None,
    Identifier(&'a [u8]),
    String(&'a [u8]),
    Integer(i32),
    Float(f32),
    Bool(bool),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct TypedName<'a> {
    pub name: &'a [u8],
    pub type_name: &'a [u8],
}

#[derive(Debug, Clone, PartialEq)]
pub struct Instruction<'a> {
    pub opcode: u8,
    pub args: Vec<Value<'a>>,
    pub varargs: Vec<Value<'a>>,
}

#[derive(Debug, Clone, PartialEq)]
pub struct Function<'a> {
    pub name: &'a [u8],
    pub return_type: &'a [u8],
    pub flags: u8,
    pub params: Vec<TypedName<'a>>,
    pub locals: Vec<TypedName<'a>>,
    pub instructions: Vec<Instruction<'a>>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct BasicBlock {
    pub start: usize,
    pub end: usize,
    pub successors: Vec<usize>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ControlFlowGraph {
    pub blocks: Vec<BasicBlock>,
}

pub(super) fn build_cfg(function: &Function<'_>) -> Result<ControlFlowGraph> {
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

pub(super) fn jump_target(ip: usize, value: &Value<'_>) -> Result<usize> {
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

fn parse_function<'a>(reader: &mut Reader<'a>, name: &'a [u8]) -> Result<Function<'a>> {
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
pub(super) fn read_function(bytes: &[u8]) -> Result<Function<'_>> {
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
    reader.name()?; // parent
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

    let function = parse_function(&mut reader, name)?;
    if !reader.bytes.is_empty() {
        return Err(Error::Invalid);
    }

    build_cfg(&function)?;
    Ok(function)
}
