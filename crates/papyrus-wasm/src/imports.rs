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
    MemberReadInt,
    MemberReadFloat,
    MemberReadString,
    MemberWriteInt,
    MemberWriteFloat,
    MemberWriteString,
    MemberWriteObject,
    MemberWriteArray,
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
    ArrayEqual,
    StringEqual,
    IntToString,
    FloatToString,
    BoolToString,
    NoneToString,
    ObjectToString,
    ObjectCast,
    StringToInt,
    StringToFloat,
}

impl Host {
    fn signature(self) -> (&'static str, &'static [ValType], Option<ValType>) {
        use SelfMethod::*;
        use ValType::{F32, I32};

        match self {
            Self::ArrayCreate => ("host_array_create", &[I32, I32], Some(I32)),
            Self::ArrayLength => ("host_array_length", &[I32], Some(I32)),
            Self::ArrayGet => ("host_array_get_i32", &[I32, I32, I32], Some(I32)),
            Self::ArrayGetString => ("host_array_get_str", &[I32, I32], Some(I32)),
            Self::ArraySet => ("host_array_set_i32", &[I32, I32, I32, I32], Some(I32)),
            Self::ArraySetString => ("host_array_set_str", &[I32, I32, I32, I32], Some(I32)),
            Self::ArrayFind => ("host_array_find", &[I32, I32, I32, I32, I32], Some(I32)),
            Self::ArrayFindString => ("host_array_find_str", &[I32, I32, I32, I32, I32], Some(I32)),
            Self::ArrayEqual => ("host_array_eq", &[I32, I32], Some(I32)),
            Self::PropertyString => ("host_prop_get_str", &[I32, I32], Some(I32)),
            Self::PropertySet => ("host_prop_set", &[I32, I32, I32, I32, I32, I32], None),
            Self::Concat => ("host_strcat", &[I32, I32], Some(I32)),
            Self::StringEqual => ("host_str_eq", &[I32, I32], Some(I32)),
            Self::IntToString => ("host_i32_to_str", &[I32], Some(I32)),
            Self::FloatToString => ("host_f32_to_str", &[F32], Some(I32)),
            Self::BoolToString => ("host_bool_to_str", &[I32], Some(I32)),
            Self::NoneToString => ("host_none_to_str", &[], Some(I32)),
            Self::ObjectToString => ("host_obj_to_str", &[I32], Some(I32)),
            Self::ObjectCast => ("host_obj_cast", &[I32, I32, I32], Some(I32)),
            Self::StringToInt => ("host_str_to_i32", &[I32], Some(I32)),
            Self::StringToFloat => ("host_str_to_f32", &[I32], Some(F32)),
            Self::NativeStatic => (
                "host_call_native_static",
                &[I32, I32, I32, I32, I32, I32, I32],
                Some(I32),
            ),
            Self::Suspend => (
                "host_suspend_call",
                &[I32, I32, I32, I32, I32, I32, I32, I32, I32, I32, I32],
                None,
            ),
            Self::NativeMethod => (
                "host_call_native_method",
                &[I32, I32, I32, I32, I32, I32, I32],
                Some(I32),
            ),
            Self::SelfForm => ("host_self_form_id", &[], Some(I32)),
            Self::Method(QuestStage) => ("host_get_quest_stage", &[I32], Some(I32)),
            Self::Method(StageDone) => ("host_is_quest_stage_done", &[I32, I32], Some(I32)),
            Self::Method(QuestCompleted) => ("host_is_quest_completed", &[I32], Some(I32)),
            Self::Method(GlobalValue) => ("host_read_global_f32", &[I32], Some(F32)),
            Self::Method(PositionZ) => ("host_get_ref_pos_z", &[I32], Some(F32)),
            Self::PropertyObject => ("host_prop_get_obj", &[I32, I32], Some(I32)),
            Self::MemberObject => ("host_read_member_obj", &[I32], Some(I32)),
            Self::MemberReadInt => ("host_read_member_i32", &[I32], Some(I32)),
            Self::MemberReadFloat => ("host_read_member_f32", &[I32], Some(F32)),
            Self::MemberReadString => ("host_read_member_str", &[I32], Some(I32)),
            // guest_call.cpp takes (value, member_index) for i32/f32 and (member_index, value)
            // for string/object/array writes.
            Self::MemberWriteInt => ("host_write_member_i32", &[I32, I32], None),
            Self::MemberWriteFloat => ("host_write_member_f32", &[F32, I32], None),
            Self::MemberWriteString => ("host_write_member_str", &[I32, I32], None),
            Self::MemberWriteObject => ("host_write_member_obj", &[I32, I32], None),
            Self::MemberWriteArray => ("host_write_member_arr", &[I32, I32], None),
            Self::PropertyInt => ("host_prop_get_i32", &[I32, I32], Some(I32)),
            Self::PropertyFloat => ("host_prop_get_f32", &[I32, I32], Some(F32)),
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
            let (name, params, result) = host.signature();
            let index = types.len();
            types.ty().function(params.iter().copied(), result);
            imports.import("env", name, EntityType::Function(index));
        }

        imports
    }
}
