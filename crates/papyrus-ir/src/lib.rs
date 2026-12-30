//! Validated scalar functions shared by the disk and packed adapters.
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
    Float,
    Bool,
}

/// Read-only calls on the active object. A form ID is obtained at execution.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SelfMethod {
    QuestStage,
    StageDone,
    QuestCompleted,
    GlobalValue,
    PositionZ,
}

impl SelfMethod {
    pub fn result(self) -> SlotType {
        match self {
            Self::QuestStage => SlotType::Int,
            Self::StageDone | Self::QuestCompleted => SlotType::Bool,
            Self::GlobalValue | Self::PositionZ => SlotType::Float,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Operand {
    Method(SelfMethod),
    PropertyHash(u32),
    Local(u32),
    Int(i32),
    FloatBits(u32),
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
    parameter_count: usize,
    result: SlotType,
    slots: Vec<SlotType>,
    steps: Vec<Step>,
}

impl Program {
    /// Slot zero is the Int parameter. All remaining slots start at zero.
    pub fn new(slots: Vec<SlotType>, steps: Vec<Step>) -> Option<Self> {
        if slots.first() != Some(&SlotType::Int) {
            return None;
        }

        Self::typed(slots, 1, SlotType::Int, steps)
    }

    /// Parameters precede zero-initialized locals in the same slot index space.
    pub fn typed(
        slots: Vec<SlotType>,
        parameter_count: usize,
        result: SlotType,
        steps: Vec<Step>,
    ) -> Option<Self> {
        if parameter_count > slots.len()
            || slots.len() > MAX_SLOTS
            || steps.len() > MAX_INSTRUCTIONS
            || steps.last()?.opcode != 26
        {
            return None;
        }

        let program = Self {
            slots,
            steps,
            parameter_count,
            result,
        };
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

    pub fn parameters(&self) -> &[SlotType] {
        &self.slots[..self.parameter_count]
    }

    pub fn locals(&self) -> &[SlotType] {
        &self.slots[self.parameter_count..]
    }

    pub fn result(&self) -> SlotType {
        self.result
    }

    pub fn kind(&self, value: &Operand) -> Option<SlotType> {
        match value {
            Operand::Method(_) | Operand::PropertyHash(_) => None,
            Operand::Local(index) => self.slots.get(*index as usize).copied(),
            Operand::FloatBits(_) => Some(SlotType::Float),
            Operand::Int(_) => Some(SlotType::Int),
            Operand::Bool(_) => Some(SlotType::Bool),
        }
    }

    fn valid(&self, step: &Step) -> bool {
        use Operand::{Int, Local};
        let integer = |v| self.kind(v) == Some(SlotType::Int);
        let float = |v| self.kind(v) == Some(SlotType::Float);
        let target = |index: i32| (index as usize) < self.steps.len();

        match (step.opcode, step.args.as_slice()) {
            (0, []) => true,
            (1 | 3 | 5 | 7 | 9, [dest @ Local(_), a, b]) => {
                integer(dest) && integer(a) && integer(b)
            }
            (2 | 4 | 6 | 8, [dest @ Local(_), a, b]) => float(dest) && float(a) && float(b),
            (10, [dest @ Local(_), a]) => {
                self.kind(dest) == Some(SlotType::Bool) && self.kind(a).is_some()
            }
            (11, [dest @ Local(_), a]) => integer(dest) && integer(a),
            (12, [dest @ Local(_), a]) => float(dest) && float(a),
            (13, [dest @ Local(_), a]) => {
                self.kind(dest).is_some() && self.kind(dest) == self.kind(a)
            }
            (14, [dest @ Local(_), a]) => self.kind(dest).is_some() && self.kind(a).is_some(),
            (15..=19, [dest @ Local(_), a, b]) => {
                self.kind(dest) == Some(SlotType::Bool)
                    && self.kind(a).is_some()
                    && self.kind(a) == self.kind(b)
                    && (step.opcode == 15 || self.kind(a) != Some(SlotType::Bool))
            }
            (20, [Int(index)]) => target(*index),
            (21 | 22, [condition, Int(index)]) => self.kind(condition).is_some() && target(*index),
            (23, [Operand::Method(method), dest @ Local(_), args @ ..]) => {
                self.kind(dest) == Some(method.result())
                    && match method {
                        SelfMethod::StageDone => matches!(args, [stage] if integer(stage)),
                        _ => args.is_empty(),
                    }
            }
            (28, [Operand::PropertyHash(_), dest @ Local(_)]) => self.kind(dest).is_some(),
            (26, [value]) => self.kind(value) == Some(self.result),
            _ => false,
        }
    }
}
