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
