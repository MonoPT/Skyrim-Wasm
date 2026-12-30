//! One Int parameter, one operation with a literal RHS, then RETURN.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum IntBody {
    AddConstant(i32),
    SubtractConstant(i32),
    MultiplyConstant(i32),
}

impl IntBody {
    /// Both PEX and OpenPapyrus use Skyrim's numeric opcode IDs.
    pub fn from_opcode(opcode: u8, constant: i32) -> Option<Self> {
        match opcode {
            1 => Some(Self::AddConstant(constant)),
            3 => Some(Self::SubtractConstant(constant)),
            5 => Some(Self::MultiplyConstant(constant)),
            _ => None,
        }
    }
}
