//! Narrow Skyrim 3.2 PEX reader for a standalone Int function.
//! Format reference: Mudcrab f3811df, crates/converter/src/script.rs,
//! ScriptConverter::parse, parse_object, parse_function and Reader::value.
use papyrus_ir::IntBody;

#[derive(Debug, PartialEq, Eq)]
pub enum Error {
    Truncated,
    Invalid,
    Unsupported,
}

type Result<T> = std::result::Result<T, Error>;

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

    fn int_type(&mut self) -> Result<()> {
        if !self.name()?.eq_ignore_ascii_case(b"int") {
            return Err(Error::Unsupported);
        }

        Ok(())
    }

    fn single_int(&mut self) -> Result<&'a [u8]> {
        self.expect(&[0, 1])?;
        let name = self.name()?;
        self.int_type()?;

        if name.is_empty() {
            return Err(Error::Invalid);
        }

        Ok(name)
    }

    fn identifier(&mut self, expected: &[u8]) -> Result<()> {
        self.expect(&[1])?;
        if !self.name()?.eq_ignore_ascii_case(expected) {
            return Err(Error::Unsupported);
        }

        Ok(())
    }
}

/// Accept one object, one unnamed state and one function. No implicit selection
/// from a larger script, debug section, fields or properties.
pub fn parse_scalar(bytes: &[u8]) -> Result<IntBody> {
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
    if reader.name()?.is_empty() {
        return Err(Error::Invalid);
    }

    reader.int_type()?;
    reader.name()?;
    reader.take(4)?;
    // Only the global flag is allowed.
    if reader.take(1)?[0] & !1 != 0 {
        return Err(Error::Unsupported);
    }

    let parameter = reader.single_int()?;
    let temporary = reader.single_int()?;
    if parameter.eq_ignore_ascii_case(temporary) {
        return Err(Error::Invalid);
    }

    reader.expect(&[0, 2])?;
    let opcode = reader.take(1)?[0];
    reader.identifier(temporary)?;
    reader.identifier(parameter)?;
    reader.expect(&[3])?;
    let constant = i32::from_be_bytes(reader.take(4)?.try_into().map_err(|_| Error::Truncated)?);

    reader.expect(&[26])?;
    reader.identifier(temporary)?;
    if !reader.bytes.is_empty() {
        return Err(Error::Invalid);
    }

    IntBody::from_opcode(opcode, constant).ok_or(Error::Unsupported)
}

#[cfg(test)]
mod tests;
