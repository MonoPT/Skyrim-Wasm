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

/// Shared limits bound compiler memory usage and Wasm dispatch tables.
pub const MAX_INSTRUCTIONS: usize = 16384;
pub const MAX_SLOTS: usize = 2048;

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
    /// Papyrus `None` literal value (distinct from `Discard`).
    Null,
    /// Zero selects self, indices from two select object members.
    Receiver(u32),
    /// Index 0 is read-only `self` (`Object`), 1 is `::State` (`String`), >= 2 are script fields.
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

pub const TEXT_LIMIT: usize = 28672;
pub const TEXT_BASE: u32 = 1028;
pub const RESUMABLE_MIN_DATA_BASE: u32 = 2560;
/// Dynamic guest string heap starts at 32 KiB; static frame + literals must fit below it.
pub const STATIC_DATA_LIMIT: usize = 32768;

/// Start offset of static literals in resumable linear memory (4-byte aligned).
pub const fn resumable_data_base(slot_count: usize) -> u32 {
    let frame_end = TEXT_BASE + 12 + (slot_count as u32) * 4;
    if frame_end > RESUMABLE_MIN_DATA_BASE {
        frame_end
    } else {
        RESUMABLE_MIN_DATA_BASE
    }
}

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
            || (resumable_data_base(slots.len()) as usize) + literals.bytes.len()
                > STATIC_DATA_LIMIT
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
            Operand::Null => Some(SlotType::None),
            Operand::Member(0, Element::Object) => Some(SlotType::Object),
            Operand::Member(1, Element::String) => Some(SlotType::String),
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
        use Operand::{Int, Local, Null};
        let integer = |v| self.kind(v) == Some(SlotType::Int);
        let float = |v| self.kind(v) == Some(SlotType::Float);
        let string = |v: &Operand| self.kind(v) == Some(SlotType::String);
        let numeric = |v| integer(v) || float(v) || self.kind(v) == Some(SlotType::Bool);
        let scalar = |v| numeric(v) || string(v);
        let array_of = |array, value| matches!(self.kind(array), Some(SlotType::Array(element)) if self.kind(value) == Some(element.scalar()));
        let array = |v| matches!(self.kind(v), Some(SlotType::Array(_)));
        let nullable = |kind: SlotType| {
            matches!(
                kind,
                SlotType::Object | SlotType::Array(_) | SlotType::String
            )
        };
        let receiver = |v: &Operand| {
            matches!(v, Operand::Receiver(0 | 2..=2147483647))
                || self.kind(v) == Some(SlotType::Object)
        };
        let name =
            |v: &Operand| matches!(v, Operand::Text(handle) if handle & 0xffff != 0 && string(v));
        let typed_value = |v: &Operand| matches!(self.kind(v), Some(k) if k != SlotType::None);
        let value_or_null = |v: &Operand| typed_value(v) || matches!(v, Null);
        // Member 0 (`self`) is read-only per OpenPapyrus CodeTasklet::StoreVariable.
        let assignable = |v: &Operand| {
            matches!(v, Local(_))
                || matches!(v, Operand::Member(1, Element::String))
                || matches!(v, Operand::Member(2..=2147483647, _))
        };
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
                assignable(dest) && self.kind(dest) == Some(SlotType::Bool) && value_or_null(a)
            }
            (11, [dest, a]) => assignable(dest) && integer(dest) && integer(a),
            (12, [dest, a]) => assignable(dest) && float(dest) && float(a),
            (13, [dest, a]) => {
                let valid_dest = assignable(dest) || matches!(dest, Operand::MemberArray(..));
                let dest_kind = self.kind(dest);
                valid_dest
                    && typed_value(dest)
                    && (dest_kind == self.kind(a)
                        || (matches!(a, Null) && matches!(dest_kind, Some(k) if nullable(k))))
            }
            (14, [dest, a]) => {
                if !assignable(dest) {
                    return false;
                }
                match self.kind(dest) {
                    Some(SlotType::Bool) => value_or_null(a),
                    Some(SlotType::Int | SlotType::Float) => numeric(a) || string(a),
                    Some(SlotType::String) => {
                        scalar(a) || self.kind(a) == Some(SlotType::Object) || matches!(a, Null)
                    }
                    Some(SlotType::Object) => matches!(a, Null),
                    _ => false,
                }
            }
            (14, [dest, a, type_name]) => {
                assignable(dest)
                    && self.kind(dest) == Some(SlotType::Object)
                    && (self.kind(a) == Some(SlotType::Object) || matches!(a, Null))
                    && name(type_name)
            }
            (15, [dest, a, b]) => {
                if !assignable(dest) || self.kind(dest) != Some(SlotType::Bool) {
                    return false;
                }
                let ref_type = |v: &Operand| {
                    matches!(self.kind(v), Some(SlotType::Object | SlotType::Array(_)))
                };
                (typed_value(a) && self.kind(a) == self.kind(b))
                    || (matches!(a, Null) && (ref_type(b) || matches!(b, Null)))
                    || (matches!(b, Null) && ref_type(a))
            }
            (16..=19, [dest, a, b]) => {
                assignable(dest)
                    && self.kind(dest) == Some(SlotType::Bool)
                    && (integer(a) || float(a))
                    && self.kind(a) == self.kind(b)
            }
            (20, [Int(index)]) => target(*index),
            (21 | 22, [condition, Int(index)]) => value_or_null(condition) && target(*index),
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
                    && args.iter().all(value_or_null)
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
                    && args.iter().all(value_or_null)
            }
            (27, [dest, a, b]) => assignable(dest) && string(dest) && string(a) && string(b),
            (29, [property, value]) => name(property) && value_or_null(value),
            (29, [property, object, value]) => {
                name(property) && receiver(object) && value_or_null(value)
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
            (33, [target, index, value]) => {
                integer(index)
                    && (array_of(target, value)
                        || (self.kind(target) == Some(SlotType::Array(Element::Object))
                            && matches!(value, Null)))
            }
            (34 | 35, [source, dest, value, start]) => {
                assignable(dest)
                    && integer(dest)
                    && integer(start)
                    && (array_of(source, value)
                        || (self.kind(source) == Some(SlotType::Array(Element::Object))
                            && matches!(value, Null)))
            }
            (26, [Operand::Discard]) => self.result == SlotType::None,
            (26, [Null]) => self.result == SlotType::None || nullable(self.result),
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
    for _ in 0..7 {
        assert!(literals.append(&[1; 4095]).is_some());
    }
    assert!(literals.append(b"").is_none());

    let forged = Step {
        opcode: 26,
        args: vec![Operand::Text((TEXT_BASE << 16) | 4094)],
    };
    assert!(Program::with_literals(vec![], 0, SlotType::String, vec![forged], literals).is_none());

    // Combined resumable frame + static literals cannot collide with the 32 KiB string heap.
    let mut overflow = Literals::default();
    for _ in 0..6 {
        assert!(overflow.append(&[b'a'; 4095]).is_some());
    }
    let ret = Step {
        opcode: 26,
        args: vec![Operand::Int(0)],
    };
    assert!(
        Program::with_literals(
            vec![SlotType::Int; MAX_SLOTS],
            0,
            SlotType::Int,
            vec![ret],
            overflow,
        )
        .is_none()
    );
}
