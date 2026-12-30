use papyrus_ir::SelfMethod;
use wasm_encoder::{EntityType, ImportSection, TypeSection, ValType};

#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum Host {
    NativeStatic,
    NativeMethod,
    Suspend,
    SelfForm,
    Method(SelfMethod),
    PropertyObject,
    MemberObject,
    PropertyInt,
    PropertyFloat,
    PropertyString,
    PropertySet,
    Concat,
    ArrayCreate,
    ArrayLength,
    ArrayGet,
    ArrayGetString,
    ArraySet,
    ArraySetString,
    ArrayFind,
    ArrayFindString,
    StringEqual,
}

impl Host {
    fn signature(self) -> (&'static str, usize, Option<ValType>) {
        use SelfMethod::*;
        use ValType::{F32, I32};

        match self {
            Self::ArrayCreate => ("host_array_create", 2, Some(I32)),
            Self::ArrayLength => ("host_array_length", 1, Some(I32)),
            Self::ArrayGet => ("host_array_get_i32", 3, Some(I32)),
            Self::ArrayGetString => ("host_array_get_str", 2, Some(I32)),
            Self::ArraySet => ("host_array_set_i32", 4, Some(I32)),
            Self::ArraySetString => ("host_array_set_str", 4, Some(I32)),
            Self::ArrayFind => ("host_array_find", 5, Some(I32)),
            Self::ArrayFindString => ("host_array_find_str", 5, Some(I32)),
            Self::PropertyString => ("host_prop_get_str", 2, Some(I32)),
            Self::PropertySet => ("host_prop_set", 6, None),
            Self::Concat => ("host_strcat", 2, Some(I32)),
            Self::StringEqual => ("host_str_eq", 2, Some(I32)),
            Self::NativeStatic => ("host_call_native_static", 7, Some(I32)),
            Self::Suspend => ("host_suspend_call", 11, None),
            Self::NativeMethod => ("host_call_native_method", 7, Some(I32)),
            Self::SelfForm => ("host_self_form_id", 0, Some(I32)),
            Self::Method(QuestStage) => ("host_get_quest_stage", 1, Some(I32)),
            Self::Method(StageDone) => ("host_is_quest_stage_done", 2, Some(I32)),
            Self::Method(QuestCompleted) => ("host_is_quest_completed", 1, Some(I32)),
            Self::Method(GlobalValue) => ("host_read_global_f32", 1, Some(F32)),
            Self::Method(PositionZ) => ("host_get_ref_pos_z", 1, Some(F32)),
            Self::PropertyObject => ("host_prop_get_obj", 2, Some(I32)),
            Self::MemberObject => ("host_read_member_obj", 1, Some(I32)),
            Self::PropertyInt => ("host_prop_get_i32", 2, Some(I32)),
            Self::PropertyFloat => ("host_prop_get_f32", 2, Some(F32)),
        }
    }
}

#[derive(Default)]
pub(crate) struct Imports(Vec<Host>);

impl Imports {
    pub fn require(&mut self, host: Host) -> u32 {
        if let Some(index) = self.0.iter().position(|&entry| entry == host) {
            return index as u32;
        }

        let index = self.0.len() as u32;
        self.0.push(host);

        index
    }

    pub fn encode(&self, types: &mut TypeSection) -> ImportSection {
        let mut imports = ImportSection::new();
        for host in &self.0 {
            let (name, count, result) = host.signature();
            let index = types.len();
            types
                .ty()
                .function(std::iter::repeat_n(ValType::I32, count), result);
            imports.import("env", name, EntityType::Function(index));
        }

        imports
    }
}
