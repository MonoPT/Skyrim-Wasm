use papyrus_ir::SelfMethod;
use wasm_encoder::{EntityType, ImportSection, TypeSection, ValType};

#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum Host {
    SelfForm,
    Method(SelfMethod),
    PropertyInt,
    PropertyFloat,
}

impl Host {
    fn signature(self) -> (&'static str, usize, ValType) {
        use SelfMethod::*;
        use ValType::{F32, I32};

        match self {
            Self::SelfForm => ("host_self_form_id", 0, I32),
            Self::Method(QuestStage) => ("host_get_quest_stage", 1, I32),
            Self::Method(StageDone) => ("host_is_quest_stage_done", 2, I32),
            Self::Method(QuestCompleted) => ("host_is_quest_completed", 1, I32),
            Self::Method(GlobalValue) => ("host_read_global_f32", 1, F32),
            Self::Method(PositionZ) => ("host_get_ref_pos_z", 1, F32),
            Self::PropertyInt => ("host_prop_get_i32", 2, I32),
            Self::PropertyFloat => ("host_prop_get_f32", 2, F32),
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
                .function(std::iter::repeat_n(ValType::I32, count), [result]);
            imports.import("env", name, EntityType::Function(index));
        }

        imports
    }
}
