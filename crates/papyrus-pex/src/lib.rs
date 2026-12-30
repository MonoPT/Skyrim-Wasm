//! PEX input for the shared compiler.
mod mudcrab;
use mudcrab::Value;
use papyrus_ir::IntBody;

#[derive(Debug, PartialEq, Eq)]
pub enum Error {
    Truncated,
    Invalid,
    Unsupported,
}

type Result<T> = std::result::Result<T, Error>;

pub fn parse_scalar(bytes: &[u8]) -> Result<IntBody> {
    let function = mudcrab::read_function(bytes)?;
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

#[cfg(test)]
mod tests;

/// Read a single Int -> Int function and resolve local names before emission.
pub fn parse_program(bytes: &[u8]) -> Result<papyrus_ir::Program> {
    use papyrus_ir::{MAX_INSTRUCTIONS, MAX_SLOTS, Operand, Program, SlotType, Step};
    use std::collections::HashMap;

    let function = mudcrab::read_function(bytes)?;
    if function.flags & !1 != 0
        || !function.return_type.eq_ignore_ascii_case(b"int")
        || function.params.len() != 1
        || function.locals.len() >= MAX_SLOTS
        || function.instructions.len() > MAX_INSTRUCTIONS
    {
        return Err(Error::Unsupported);
    }

    let mut names = HashMap::new();
    let mut slots = Vec::new();
    for variable in function.params.iter().chain(&function.locals) {
        let kind = match variable.type_name.to_ascii_lowercase().as_slice() {
            b"int" => SlotType::Int,
            b"bool" => SlotType::Bool,
            _ => return Err(Error::Unsupported),
        };

        let key = variable.name.to_ascii_lowercase();
        if key.is_empty() || names.insert(key, slots.len() as u32).is_some() {
            return Err(Error::Invalid);
        }

        slots.push(kind);
    }

    let mut steps = Vec::new();
    for (ip, instruction) in function.instructions.iter().enumerate() {
        let opcode = instruction.opcode;
        let mut args = Vec::new();
        for (index, value) in instruction.args.iter().enumerate() {
            if matches!(opcode, 20..=22) && index + 1 == instruction.args.len() {
                let target = mudcrab::jump_target(ip, value)?;
                args.push(Operand::Int(target as i32));
                continue;
            }

            args.push(match value {
                Value::Identifier(name) => {
                    let slot = names
                        .get(&name.to_ascii_lowercase())
                        .ok_or(Error::Invalid)?;
                    Operand::Local(*slot)
                }
                Value::Integer(value) => Operand::Int(*value),
                Value::Bool(value) => Operand::Bool(*value),
                _ => return Err(Error::Unsupported),
            });
        }

        steps.push(Step { opcode, args });
    }

    Program::new(slots, steps).ok_or(Error::Unsupported)
}
