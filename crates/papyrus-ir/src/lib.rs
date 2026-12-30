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

/// Shared limits also bound the Wasm branch table and native bridge inputs.
pub const MAX_INSTRUCTIONS: usize = 256;
pub const MAX_SLOTS: usize = 256;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SlotType {
    Int,
    Bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Operand {
    Local(u32),
    Int(i32),
    Bool(bool),
}

#[derive(Debug, PartialEq, Eq)]
pub struct Step {
    pub opcode: u8,
    /// For branches the last operand is an absolute instruction index.
    pub args: Vec<Operand>,
}

#[derive(Debug, PartialEq, Eq)]
pub struct Program {
    slots: Vec<SlotType>,
    steps: Vec<Step>,
}

impl Program {
    /// Slot zero is the Int parameter. All remaining slots start at zero.
    pub fn new(slots: Vec<SlotType>, steps: Vec<Step>) -> Option<Self> {
        if slots.first() != Some(&SlotType::Int)
            || slots.len() > MAX_SLOTS
            || steps.len() > MAX_INSTRUCTIONS
            || steps.last()?.opcode != 26
        {
            return None;
        }

        let program = Self { slots, steps };
        if !program.steps.iter().all(|step| program.valid(step)) {
            return None;
        }

        Some(program)
    }

    pub fn steps(&self) -> &[Step] {
        &self.steps
    }

    pub fn slot_count(&self) -> u32 {
        self.slots.len() as u32
    }

    fn kind(&self, value: &Operand) -> Option<SlotType> {
        match value {
            Operand::Local(index) => self.slots.get(*index as usize).copied(),
            Operand::Int(_) => Some(SlotType::Int),
            Operand::Bool(_) => Some(SlotType::Bool),
        }
    }

    fn valid(&self, step: &Step) -> bool {
        use Operand::{Int, Local};
        let integer = |v| self.kind(v) == Some(SlotType::Int);
        let target = |index: i32| (index as usize) < self.steps.len();

        match (step.opcode, step.args.as_slice()) {
            (0, []) => true,
            (1 | 3 | 5 | 7 | 9, [dest @ Local(_), a, b]) => {
                integer(dest) && integer(a) && integer(b)
            }
            (11, [dest @ Local(_), a]) => integer(dest) && integer(a),
            (13, [dest @ Local(_), a]) => {
                self.kind(dest).is_some() && self.kind(dest) == self.kind(a)
            }
            (15..=19, [dest @ Local(_), a, b]) => {
                self.kind(dest) == Some(SlotType::Bool) && integer(a) && integer(b)
            }
            (20, [Int(index)]) => target(*index),
            (21 | 22, [condition, Int(index)]) => self.kind(condition).is_some() && target(*index),
            (26, [value]) => integer(value),
            _ => false,
        }
    }
}
