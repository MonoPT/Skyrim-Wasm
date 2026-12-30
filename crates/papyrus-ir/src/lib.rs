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
    None,
    Object,
    Int,
    Float,
    Bool,
    String,
    Array(Element),
}

/// Primitive element IDs passed to the Skyrim array allocator.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Element {
    Object = 1,
    String = 2,
    Int = 3,
    Float = 4,
    Bool = 5,
}

impl Element {
    pub fn scalar(self) -> SlotType {
        match self {
            Self::Object => SlotType::Object,
            Self::String => SlotType::String,
            Self::Int => SlotType::Int,
            Self::Float => SlotType::Float,
            Self::Bool => SlotType::Bool,
        }
    }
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
    Discard,
    /// Zero selects self, indices from two select object members.
    Receiver(u32),
    Member(u32, Element),
    MemberArray(u32, Element),
    Method(SelfMethod),
    PropertyHash(u32),
    Local(u32),
    Int(i32),
    FloatBits(u32),
    Bool(bool),
    Text(u32),
}

#[derive(Debug, PartialEq, Eq)]
pub struct Step {
    pub opcode: u8,
    /// For branches the last operand is an absolute instruction index.
    pub args: Vec<Operand>,
}

pub const TEXT_LIMIT: usize = 16384;
pub const TEXT_BASE: u32 = 1028;

/// Static guest data below the host heap. Handles pack offset and byte count.
#[derive(Default, Debug, PartialEq, Eq)]
pub struct Literals {
    bytes: Vec<u8>,
    handles: Vec<u32>,
}

impl Literals {
    pub fn append(&mut self, text: &[u8]) -> Option<Operand> {
        if text.len() > 4096 || text.contains(&0) || self.bytes.len() + text.len() + 1 > TEXT_LIMIT
        {
            return None;
        }
        let offset = TEXT_BASE + self.bytes.len() as u32;
        let handle = (offset << 16) | text.len() as u32;
        self.bytes.extend_from_slice(text);
        self.bytes.push(0);
        self.handles.push(handle);

        Some(Operand::Text(handle))
    }
}

#[derive(Debug, PartialEq, Eq)]
pub struct Program {
    literals: Literals,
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
        Self::with_literals(slots, parameter_count, result, steps, Literals::default())
    }

    pub fn guest_data(&self) -> Option<&[u8]> {
        let has_member_string = self.steps.iter().any(|step| {
            step.args
                .iter()
                .any(|arg| matches!(arg, Operand::Member(_, Element::String)))
        });

        if self.literals.bytes.is_empty()
            && !self.slots.contains(&SlotType::String)
            && self.result != SlotType::String
            && !has_member_string
        {
            return None;
        }
        Some(&self.literals.bytes)
    }

    pub fn with_literals(
        slots: Vec<SlotType>,
        parameter_count: usize,
        result: SlotType,
        steps: Vec<Step>,
        literals: Literals,
    ) -> Option<Self> {
        if parameter_count > slots.len()
            || slots[..parameter_count].contains(&SlotType::None)
            || slots.len() > MAX_SLOTS
            || steps.len() > MAX_INSTRUCTIONS
            || steps.last()?.opcode != 26
        {
            return None;
        }

        let program = Self {
            literals,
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
            Operand::Receiver(_) => None,
            Operand::Member(2..=2147483647, element) => Some(element.scalar()),
            Operand::Member(..) => None,
            Operand::MemberArray(2..=2147483647, element) => Some(SlotType::Array(*element)),
            Operand::MemberArray(..) => None,
            Operand::Discard | Operand::Method(_) | Operand::PropertyHash(_) => None,
            Operand::Local(index) => self.slots.get(*index as usize).copied(),
            Operand::FloatBits(_) => Some(SlotType::Float),
            Operand::Text(handle) => self
                .literals
                .handles
                .binary_search(handle)
                .ok()
                .map(|_| SlotType::String),
            Operand::Int(_) => Some(SlotType::Int),
            Operand::Bool(_) => Some(SlotType::Bool),
        }
    }

    fn valid(&self, step: &Step) -> bool {
        use Operand::{Int, Local};
        let integer = |v| self.kind(v) == Some(SlotType::Int);
        let float = |v| self.kind(v) == Some(SlotType::Float);
        let string = |v: &Operand| self.kind(v) == Some(SlotType::String);
        let numeric = |v| integer(v) || float(v) || self.kind(v) == Some(SlotType::Bool);
        let scalar = |v| numeric(v) || string(v);
        let array_of = |array, value| matches!(self.kind(array), Some(SlotType::Array(element)) if self.kind(value) == Some(element.scalar()));
        let array = |v| matches!(self.kind(v), Some(SlotType::Array(_)));
        let receiver = |v: &Operand| {
            matches!(v, Operand::Receiver(0 | 2..=2147483647))
                || self.kind(v) == Some(SlotType::Object)
        };
        let name =
            |v: &Operand| matches!(v, Operand::Text(handle) if handle & 0xffff != 0 && string(v));
        let typed_value = |v: &Operand| matches!(self.kind(v), Some(k) if k != SlotType::None);
        let assignable = |v: &Operand| matches!(v, Local(_) | Operand::Member(..));
        let target = |index: i32| (index as usize) < self.steps.len();

        match (step.opcode, step.args.as_slice()) {
            (0, []) => true,
            (1 | 3 | 5 | 7 | 9, [dest, a, b]) => {
                assignable(dest) && integer(dest) && integer(a) && integer(b)
            }
            (2 | 4 | 6 | 8, [dest, a, b]) => {
                assignable(dest) && float(dest) && float(a) && float(b)
            }
            (10, [dest, a]) => {
                assignable(dest) && self.kind(dest) == Some(SlotType::Bool) && numeric(a)
            }
            (11, [dest, a]) => assignable(dest) && integer(dest) && integer(a),
            (12, [dest, a]) => assignable(dest) && float(dest) && float(a),
            (13, [dest, a]) => {
                matches!(
                    dest,
                    Local(_) | Operand::Member(..) | Operand::MemberArray(..)
                ) && typed_value(dest)
                    && self.kind(dest) == self.kind(a)
            }
            (14, [dest, a]) => assignable(dest) && numeric(dest) && numeric(a),
            (15..=19, [dest, a, b]) => {
                assignable(dest)
                    && self.kind(dest) == Some(SlotType::Bool)
                    && (scalar(a) || self.kind(a) == Some(SlotType::Object))
                    && self.kind(a) == self.kind(b)
                    && (step.opcode == 15 || integer(a) || float(a))
            }
            (20, [Int(index)]) => target(*index),
            (21 | 22, [condition, Int(index)]) => numeric(condition) && target(*index),
            (23, [Operand::Method(method), dest, args @ ..]) => {
                assignable(dest)
                    && self.kind(dest) == Some(method.result())
                    && match method {
                        SelfMethod::StageDone => matches!(args, [stage] if integer(stage)),
                        _ => args.is_empty(),
                    }
            }
            (23, [method, object, dst, args @ ..]) => {
                name(method)
                    && receiver(object)
                    && (*dst == Operand::Discard
                        || matches!(dst, Local(_)) && self.kind(dst).is_some())
                    && args.len() <= 32
                    && args.iter().all(typed_value)
            }
            (28, [property, object, dst @ Local(_)]) => {
                name(property) && receiver(object) && typed_value(dst)
            }
            (24 | 25, operands) => {
                let name_count = if step.opcode == 25 { 2 } else { 1 };
                let Some((names, [dest, args @ ..])) = operands.split_at_checked(name_count) else {
                    return false;
                };
                names.iter().all(
                    |v| matches!(v, Operand::Text(handle) if handle & 0xffff != 0 && string(v)),
                ) && (*dest == Operand::Discard
                    || matches!(dest, Local(_)) && self.kind(dest).is_some())
                    && args.len() <= 32
                    && args.iter().all(typed_value)
            }
            (27, [dest, a, b]) => assignable(dest) && string(dest) && string(a) && string(b),
            (29, [property, value]) => name(property) && typed_value(value),
            (29, [property, object, value]) => {
                name(property) && receiver(object) && typed_value(value)
            }
            (28, [Operand::PropertyHash(_), dest]) => {
                assignable(dest) && (scalar(dest) || self.kind(dest) == Some(SlotType::Object))
            }
            (30, [dest, length]) => {
                matches!(dest, Local(_) | Operand::MemberArray(..))
                    && array(dest)
                    && integer(length)
            }
            (31, [dest, source]) => assignable(dest) && integer(dest) && array(source),
            (32, [dest, source, index]) => {
                assignable(dest) && array_of(source, dest) && integer(index)
            }
            (33, [target, index, value]) => array_of(target, value) && integer(index),
            (34 | 35, [source, dest, value, start]) => {
                assignable(dest) && array_of(source, value) && integer(dest) && integer(start)
            }
            (26, [Operand::Discard]) => self.result == SlotType::None,
            (26, [value]) => self.kind(value) == Some(self.result),
            _ => false,
        }
    }
}

#[test]
fn literal_pool_bounds_and_handles() {
    let mut literals = Literals::default();
    assert!(literals.append(&[1; 4097]).is_none());
    assert!(literals.append(b"a\0b").is_none());
    for _ in 0..4 {
        assert!(literals.append(&[1; 4095]).is_some());
    }
    assert!(literals.append(b"").is_none());

    let forged = Step {
        opcode: 26,
        args: vec![Operand::Text((TEXT_BASE << 16) | 4094)],
    };
    assert!(Program::with_literals(vec![], 0, SlotType::String, vec![forged], literals).is_none());
}
