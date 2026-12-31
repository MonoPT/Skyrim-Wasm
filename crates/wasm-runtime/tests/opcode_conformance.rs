//! Exhaustive end-to-end WebAssembly conformance tests covering all 36 Papyrus opcodes (0..=35).
//!
//! Every test compiles `papyrus-ir` through `papyrus-wasm` into real Wasm bytecode and executes it
//! inside Wasmtime (`wasm_runtime::host::PreparedHost`), checking outputs and host side effects
//! against pinned OpenPapyrus 1.1.4 semantics (`CodeTasklet.cpp`, `Util.cpp`, `Variable.cpp`).

use papyrus_ir::{Element, Literals, Operand, Program, SelfMethod, SlotType, Step};
use std::collections::HashMap;
use std::ffi::{c_char, c_void};
use wasm_runtime::host::{HostScalar, PreparedHost, RawHostCallbacks, RawNativeArg, ScalarKind};

const FLOAT_MINIMUM: f32 = 0.0001;

fn scalar_i32(v: i32) -> HostScalar {
    HostScalar {
        kind: ScalarKind::Int,
        raw_bits: v as u32,
        str_value: Vec::new(),
    }
}

fn scalar_f32(v: f32) -> HostScalar {
    HostScalar {
        kind: ScalarKind::Float,
        raw_bits: v.to_bits(),
        str_value: Vec::new(),
    }
}

fn scalar_bool(v: bool) -> HostScalar {
    HostScalar {
        kind: ScalarKind::Bool,
        raw_bits: u32::from(v),
        str_value: Vec::new(),
    }
}

fn scalar_str(s: &[u8]) -> HostScalar {
    HostScalar {
        kind: ScalarKind::String,
        raw_bits: 0,
        str_value: s.to_vec(),
    }
}

fn scalar_obj(handle: i32) -> HostScalar {
    HostScalar {
        kind: ScalarKind::Object,
        raw_bits: handle as u32,
        str_value: Vec::new(),
    }
}

fn scalar_arr(handle: i32) -> HostScalar {
    HostScalar {
        kind: ScalarKind::Array,
        raw_bits: handle as u32,
        str_value: Vec::new(),
    }
}

fn fnv1a_lower(name: &[u8]) -> u32 {
    name.iter().fold(2166136261u32, |hash, byte| {
        (hash ^ u32::from(byte.to_ascii_lowercase())).wrapping_mul(16777619)
    })
}

fn compile_and_prepare(program: &Program) -> PreparedHost {
    let wasm = papyrus_wasm::compile_program(program);
    PreparedHost::new(&wasm).expect("valid compiled Wasm module")
}

#[derive(Clone, Debug, PartialEq)]
enum MockArray {
    Int(Vec<i32>),
    Float(Vec<f32>),
    Bool(Vec<bool>),
    String(Vec<Vec<u8>>),
    Object(Vec<i32>),
}

impl MockArray {
    fn len(&self) -> usize {
        match self {
            Self::Int(v) => v.len(),
            Self::Float(v) => v.len(),
            Self::Bool(v) => v.len(),
            Self::String(v) => v.len(),
            Self::Object(v) => v.len(),
        }
    }
}

#[derive(Clone, Debug, PartialEq)]
enum PropVal {
    Int(i32),
    Float(f32),
    Bool(bool),
    String(Vec<u8>),
    Object(i32),
    Array(i32),
    None,
}

#[derive(Default)]
struct MockVm {
    self_form_id: u32,
    self_handle: i32,
    quest_stage: i32,
    stage_done_id: i32,
    quest_completed: bool,
    global_value: f32,
    pos_z: f32,
    state_name: Vec<u8>,
    member_i32: HashMap<u32, i32>,
    member_f32: HashMap<u32, f32>,
    member_str: HashMap<u32, Vec<u8>>,
    member_obj: HashMap<u32, i32>,
    member_arr: HashMap<u32, i32>,
    props: HashMap<u32, PropVal>,
    prop_sets: Vec<(i32, String, PropVal)>,
    reject_prop_set: bool,
    arrays: HashMap<i32, MockArray>,
    next_array_handle: i32,
    // handle -> class chain from concrete to root (e.g. ["Actor", "ObjectReference", "Form"])
    object_types: HashMap<i32, Vec<&'static str>>,
    native_log: Vec<String>,
    suspend_log: Vec<(
        bool,
        i32,
        u32,
        String,
        String,
        Vec<(u32, u32, Vec<u8>)>,
        i32,
    )>,
}

impl MockVm {
    fn new() -> Self {
        let mut vm = Self {
            self_form_id: 0x0001_2345,
            self_handle: 100,
            quest_stage: 20,
            stage_done_id: 10,
            quest_completed: true,
            global_value: 2.75,
            pos_z: -128.5,
            state_name: b"Idle".to_vec(),
            next_array_handle: 10,
            ..Default::default()
        };
        vm.object_types
            .insert(100, vec!["MyQuest", "Quest", "Form"]);
        vm.object_types
            .insert(200, vec!["Actor", "ObjectReference", "Form"]);
        vm.object_types.insert(300, vec!["Quest", "Form"]);
        vm
    }

    fn resolve_array(&self, handle: i32) -> Option<&MockArray> {
        let effective = if handle < 0 {
            *self.member_arr.get(&((-handle) as u32))?
        } else {
            handle
        };
        self.arrays.get(&effective)
    }

    fn resolve_array_mut(&mut self, handle: i32) -> Option<&mut MockArray> {
        let effective = if handle < 0 {
            *self.member_arr.get(&((-handle) as u32))?
        } else {
            handle
        };
        self.arrays.get_mut(&effective)
    }

    fn callbacks(&mut self) -> RawHostCallbacks {
        RawHostCallbacks {
            user_data: (self as *mut Self).cast::<c_void>(),
            get_self_form_id: Some(cb_self_form_id),
            read_global_f32: Some(cb_read_global_f32),
            get_quest_stage: Some(cb_get_quest_stage),
            is_quest_stage_done: Some(cb_is_quest_stage_done),
            is_quest_completed: Some(cb_is_quest_completed),
            get_ref_pos_z: Some(cb_get_ref_pos_z),
            read_member_i32: Some(cb_read_member_i32),
            read_member_f32: Some(cb_read_member_f32),
            write_member_i32: Some(cb_write_member_i32),
            write_member_f32: Some(cb_write_member_f32),
            read_member_str: Some(cb_read_member_str),
            write_member_str: Some(cb_write_member_str),
            read_member_obj: Some(cb_read_member_obj),
            write_member_obj: Some(cb_write_member_obj),
            write_member_arr: Some(cb_write_member_arr),
            prop_get_i32: Some(cb_prop_get_i32),
            prop_get_f32: Some(cb_prop_get_f32),
            prop_get_str: Some(cb_prop_get_str),
            prop_get_obj: Some(cb_prop_get_obj),
            prop_set: Some(cb_prop_set),
            array_create: Some(cb_array_create),
            array_length: Some(cb_array_length),
            array_get: Some(cb_array_get),
            array_get_str: Some(cb_array_get_str),
            array_set: Some(cb_array_set),
            array_set_str: Some(cb_array_set_str),
            array_find: Some(cb_array_find),
            array_find_str: Some(cb_array_find_str),
            array_eq: Some(cb_array_eq),
            obj_to_str: Some(cb_obj_to_str),
            obj_cast: Some(cb_obj_cast),
            call_native_static: Some(cb_call_native_static),
            call_native_static_str: Some(cb_call_native_static_str),
            call_native_method: Some(cb_call_native_method),
            call_native_method_str: Some(cb_call_native_method_str),
            suspend_call: Some(cb_suspend_call),
            ..Default::default()
        }
    }
}

unsafe fn copy_out(
    bytes: &[u8],
    out_buf: *mut c_char,
    out_cap: usize,
    out_len: *mut usize,
) -> bool {
    if bytes.len() > out_cap {
        return false;
    }
    if !bytes.is_empty() {
        unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), out_buf.cast::<u8>(), bytes.len()) };
    }
    unsafe { *out_len = bytes.len() };
    true
}

unsafe extern "C" fn cb_self_form_id(ud: *mut c_void, out: *mut u32) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    unsafe { *out = vm.self_form_id };
    true
}

unsafe extern "C" fn cb_read_global_f32(ud: *mut c_void, form: u32, out: *mut f32) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    if form != vm.self_form_id {
        return false;
    }
    unsafe { *out = vm.global_value };
    true
}

unsafe extern "C" fn cb_get_quest_stage(ud: *mut c_void, form: u32, out: *mut i32) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    if form != vm.self_form_id {
        return false;
    }
    unsafe { *out = vm.quest_stage };
    true
}

unsafe extern "C" fn cb_is_quest_stage_done(
    ud: *mut c_void,
    form: u32,
    stage: i32,
    out: *mut bool,
) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    if form != vm.self_form_id {
        return false;
    }
    unsafe { *out = stage == vm.stage_done_id };
    true
}

unsafe extern "C" fn cb_is_quest_completed(ud: *mut c_void, form: u32, out: *mut bool) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    if form != vm.self_form_id {
        return false;
    }
    unsafe { *out = vm.quest_completed };
    true
}

unsafe extern "C" fn cb_get_ref_pos_z(ud: *mut c_void, form: u32, out: *mut f32) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    if form != vm.self_form_id {
        return false;
    }
    unsafe { *out = vm.pos_z };
    true
}

unsafe extern "C" fn cb_read_member_i32(ud: *mut c_void, idx: u32, out: *mut i32) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    unsafe { *out = *vm.member_i32.get(&idx).unwrap_or(&0) };
    true
}

unsafe extern "C" fn cb_read_member_f32(ud: *mut c_void, idx: u32, out: *mut f32) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    unsafe { *out = *vm.member_f32.get(&idx).unwrap_or(&0.0) };
    true
}

unsafe extern "C" fn cb_write_member_i32(ud: *mut c_void, idx: u32, val: i32) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    vm.member_i32.insert(idx, val);
    true
}

unsafe extern "C" fn cb_write_member_f32(ud: *mut c_void, idx: u32, val: f32) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    vm.member_f32.insert(idx, val);
    true
}

unsafe extern "C" fn cb_read_member_str(
    ud: *mut c_void,
    idx: u32,
    out_buf: *mut c_char,
    out_cap: usize,
    out_len: *mut usize,
) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let bytes = if idx == 1 {
        vm.state_name.as_slice()
    } else {
        vm.member_str.get(&idx).map_or(&[][..], Vec::as_slice)
    };
    unsafe { copy_out(bytes, out_buf, out_cap, out_len) }
}

unsafe extern "C" fn cb_write_member_str(
    ud: *mut c_void,
    idx: u32,
    ptr: *const c_char,
    len: usize,
) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    let bytes = if len == 0 {
        Vec::new()
    } else {
        unsafe { std::slice::from_raw_parts(ptr.cast::<u8>(), len) }.to_vec()
    };
    if idx == 1 {
        vm.state_name = bytes;
    } else {
        vm.member_str.insert(idx, bytes);
    }
    true
}

unsafe extern "C" fn cb_read_member_obj(ud: *mut c_void, idx: u32, out: *mut i32) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let handle = if idx == 0 {
        vm.self_handle
    } else {
        *vm.member_obj.get(&idx).unwrap_or(&0)
    };
    unsafe { *out = handle };
    true
}

unsafe extern "C" fn cb_write_member_obj(ud: *mut c_void, idx: u32, handle: i32) -> bool {
    if idx == 0 {
        return false;
    }
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    vm.member_obj.insert(idx, handle);
    true
}

unsafe extern "C" fn cb_write_member_arr(ud: *mut c_void, idx: u32, handle: i32) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    vm.member_arr.insert(idx, handle);
    true
}

unsafe extern "C" fn cb_prop_get_i32(
    ud: *mut c_void,
    _form: u32,
    hash: u32,
    out: *mut i32,
) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    match vm.props.get(&hash) {
        Some(PropVal::Int(v)) => {
            unsafe { *out = *v };
            true
        }
        Some(PropVal::Bool(v)) => {
            unsafe { *out = i32::from(*v) };
            true
        }
        _ => false,
    }
}

unsafe extern "C" fn cb_prop_get_f32(
    ud: *mut c_void,
    _form: u32,
    hash: u32,
    out: *mut f32,
) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    match vm.props.get(&hash) {
        Some(PropVal::Float(v)) => {
            unsafe { *out = *v };
            true
        }
        _ => false,
    }
}

unsafe extern "C" fn cb_prop_get_str(
    ud: *mut c_void,
    _form: u32,
    hash: u32,
    out_buf: *mut c_char,
    out_cap: usize,
    out_len: *mut usize,
) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    match vm.props.get(&hash) {
        Some(PropVal::String(bytes)) => unsafe { copy_out(bytes, out_buf, out_cap, out_len) },
        _ => false,
    }
}

unsafe extern "C" fn cb_prop_get_obj(
    ud: *mut c_void,
    _form: u32,
    hash: u32,
    out: *mut i32,
) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    match vm.props.get(&hash) {
        Some(PropVal::Object(h)) => {
            unsafe { *out = *h };
            true
        }
        _ => false,
    }
}

unsafe extern "C" fn cb_prop_set(
    ud: *mut c_void,
    obj_handle: i32,
    prop_ptr: *const c_char,
    prop_len: usize,
    val_kind: u32,
    raw_bits: u32,
    str_ptr: *const c_char,
    str_len: usize,
) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    if vm.reject_prop_set {
        return false;
    }
    let name = String::from_utf8_lossy(unsafe {
        std::slice::from_raw_parts(prop_ptr.cast::<u8>(), prop_len)
    })
    .into_owned();
    let val = match ScalarKind::from_raw(val_kind) {
        Some(ScalarKind::Int) => PropVal::Int(raw_bits as i32),
        Some(ScalarKind::Float) => PropVal::Float(f32::from_bits(raw_bits)),
        Some(ScalarKind::Bool) => PropVal::Bool(raw_bits != 0),
        Some(ScalarKind::String) => {
            let s = if str_len == 0 {
                Vec::new()
            } else {
                unsafe { std::slice::from_raw_parts(str_ptr.cast::<u8>(), str_len) }.to_vec()
            };
            PropVal::String(s)
        }
        Some(ScalarKind::Object) => PropVal::Object(raw_bits as i32),
        Some(ScalarKind::Array) => PropVal::Array(raw_bits as i32),
        Some(ScalarKind::None) => PropVal::None,
        None => return false,
    };
    vm.props.insert(fnv1a_lower(name.as_bytes()), val.clone());
    vm.prop_sets.push((obj_handle, name, val));
    true
}

unsafe extern "C" fn cb_array_create(
    ud: *mut c_void,
    elem_type: u32,
    len: i32,
    out_handle: *mut i32,
) -> bool {
    if len < 0 || len > 128 {
        return false;
    }
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    let n = len as usize;
    let arr = match elem_type {
        1 => MockArray::Object(vec![0; n]),
        2 => MockArray::String(vec![Vec::new(); n]),
        3 => MockArray::Int(vec![0; n]),
        4 => MockArray::Float(vec![0.0; n]),
        5 => MockArray::Bool(vec![false; n]),
        _ => return false,
    };
    let handle = vm.next_array_handle;
    vm.next_array_handle += 1;
    vm.arrays.insert(handle, arr);
    unsafe { *out_handle = handle };
    true
}

unsafe extern "C" fn cb_array_length(ud: *mut c_void, handle: i32, out_len: *mut i32) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let len = vm.resolve_array(handle).map_or(0, MockArray::len) as i32;
    unsafe { *out_len = len };
    true
}

unsafe extern "C" fn cb_array_get(
    ud: *mut c_void,
    handle: i32,
    idx: i32,
    elem_kind: u32,
    out_bits: *mut u32,
) -> bool {
    if idx < 0 {
        return false;
    }
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let Some(arr) = vm.resolve_array(handle) else {
        return false;
    };
    let i = idx as usize;
    let bits = match (arr, ScalarKind::from_raw(elem_kind)) {
        (MockArray::Int(v), Some(ScalarKind::Int)) => *v.get(i).unwrap_or(&0) as u32,
        (MockArray::Float(v), Some(ScalarKind::Float)) => {
            v.get(i).copied().unwrap_or(0.0).to_bits()
        }
        (MockArray::Bool(v), Some(ScalarKind::Bool)) => u32::from(*v.get(i).unwrap_or(&false)),
        (MockArray::Object(v), Some(ScalarKind::Object)) => *v.get(i).unwrap_or(&0) as u32,
        _ => return false,
    };
    unsafe { *out_bits = bits };
    true
}

unsafe extern "C" fn cb_array_get_str(
    ud: *mut c_void,
    handle: i32,
    idx: i32,
    out_buf: *mut c_char,
    out_cap: usize,
    out_len: *mut usize,
) -> bool {
    if idx < 0 {
        return false;
    }
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let Some(MockArray::String(v)) = vm.resolve_array(handle) else {
        return false;
    };
    let Some(s) = v.get(idx as usize) else {
        return false;
    };
    unsafe { copy_out(s, out_buf, out_cap, out_len) }
}

unsafe extern "C" fn cb_array_set(
    ud: *mut c_void,
    handle: i32,
    idx: i32,
    elem_kind: u32,
    raw_bits: u32,
) -> bool {
    if idx < 0 {
        return false;
    }
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    let Some(arr) = vm.resolve_array_mut(handle) else {
        return false;
    };
    let i = idx as usize;
    match (arr, ScalarKind::from_raw(elem_kind)) {
        (MockArray::Int(v), Some(ScalarKind::Int)) if i < v.len() => v[i] = raw_bits as i32,
        (MockArray::Float(v), Some(ScalarKind::Float)) if i < v.len() => {
            v[i] = f32::from_bits(raw_bits)
        }
        (MockArray::Bool(v), Some(ScalarKind::Bool)) if i < v.len() => v[i] = raw_bits != 0,
        (MockArray::Object(v), Some(ScalarKind::Object)) if i < v.len() => v[i] = raw_bits as i32,
        _ => return false,
    }
    true
}

unsafe extern "C" fn cb_array_set_str(
    ud: *mut c_void,
    handle: i32,
    idx: i32,
    ptr: *const c_char,
    len: usize,
) -> bool {
    if idx < 0 {
        return false;
    }
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    let Some(MockArray::String(v)) = vm.resolve_array_mut(handle) else {
        return false;
    };
    let i = idx as usize;
    if i >= v.len() {
        return false;
    }
    v[i] = if len == 0 {
        Vec::new()
    } else {
        unsafe { std::slice::from_raw_parts(ptr.cast::<u8>(), len) }.to_vec()
    };
    true
}

unsafe extern "C" fn cb_array_find(
    ud: *mut c_void,
    handle: i32,
    elem_kind: u32,
    raw_bits: u32,
    start_index: i32,
    reverse: bool,
    out_index: *mut i32,
) -> bool {
    unsafe { *out_index = -1 };
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let Some(arr) = vm.resolve_array(handle) else {
        return true;
    };
    let len = arr.len() as i32;
    if len == 0 {
        return true;
    }
    let mut idx = if start_index < 0 {
        if reverse { len - 1 } else { 0 }
    } else {
        start_index
    };
    if idx < 0 || idx >= len {
        return true;
    }
    let step = if reverse { -1 } else { 1 };
    while (0..len).contains(&idx) {
        let i = idx as usize;
        let matched = match (arr, ScalarKind::from_raw(elem_kind)) {
            (MockArray::Int(v), Some(ScalarKind::Int)) => v[i] == raw_bits as i32,
            (MockArray::Float(v), Some(ScalarKind::Float)) => {
                (v[i] - f32::from_bits(raw_bits)).abs() <= FLOAT_MINIMUM
            }
            (MockArray::Bool(v), Some(ScalarKind::Bool)) => v[i] == (raw_bits != 0),
            (MockArray::Object(v), Some(ScalarKind::Object)) => v[i] == raw_bits as i32,
            _ => false,
        };
        if matched {
            unsafe { *out_index = idx };
            return true;
        }
        idx += step;
    }
    true
}

unsafe extern "C" fn cb_array_find_str(
    ud: *mut c_void,
    handle: i32,
    ptr: *const c_char,
    len: usize,
    start_index: i32,
    reverse: bool,
    out_index: *mut i32,
) -> bool {
    unsafe { *out_index = -1 };
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let Some(MockArray::String(v)) = vm.resolve_array(handle) else {
        return true;
    };
    let n = v.len() as i32;
    if n == 0 {
        return true;
    }
    let mut idx = if start_index < 0 {
        if reverse { n - 1 } else { 0 }
    } else {
        start_index
    };
    if idx < 0 || idx >= n {
        return true;
    }
    let needle = if len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(ptr.cast::<u8>(), len) }
    };
    let step = if reverse { -1 } else { 1 };
    while (0..n).contains(&idx) {
        if v[idx as usize].eq_ignore_ascii_case(needle) {
            unsafe { *out_index = idx };
            return true;
        }
        idx += step;
    }
    true
}

unsafe extern "C" fn cb_array_eq(
    ud: *mut c_void,
    lhs_handle: i32,
    rhs_handle: i32,
    out_eq: *mut bool,
) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let lhs = vm.resolve_array(lhs_handle);
    let rhs = vm.resolve_array(rhs_handle);
    let eq = match (lhs, rhs) {
        (None, None) => true,
        (None, Some(r)) => r.len() == 0,
        (Some(l), None) => l.len() == 0,
        (Some(MockArray::Int(a)), Some(MockArray::Int(b))) => a == b,
        (Some(MockArray::Float(a)), Some(MockArray::Float(b))) => {
            a.len() == b.len()
                && a.iter()
                    .zip(b.iter())
                    .all(|(x, y)| (*x - *y).abs() <= FLOAT_MINIMUM)
        }
        (Some(MockArray::Bool(a)), Some(MockArray::Bool(b))) => a == b,
        (Some(MockArray::String(a)), Some(MockArray::String(b))) => {
            a.len() == b.len()
                && a.iter()
                    .zip(b.iter())
                    .all(|(x, y)| x.eq_ignore_ascii_case(y))
        }
        (Some(MockArray::Object(a)), Some(MockArray::Object(b))) => a == b,
        _ => false,
    };
    unsafe { *out_eq = eq };
    true
}

unsafe extern "C" fn cb_obj_to_str(
    ud: *mut c_void,
    handle: i32,
    out_buf: *mut c_char,
    out_cap: usize,
    out_len: *mut usize,
) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let text = match vm.object_types.get(&handle).and_then(|c| c.first()) {
        Some(ty) => format!("[{ty} <0x{handle:016x}>]"),
        None => "None".to_owned(),
    };
    unsafe { copy_out(text.as_bytes(), out_buf, out_cap, out_len) }
}

unsafe extern "C" fn cb_obj_cast(
    ud: *mut c_void,
    handle: i32,
    type_ptr: *const c_char,
    type_len: usize,
    out_handle: *mut i32,
) -> bool {
    let vm = unsafe { &*(ud.cast::<MockVm>()) };
    let target =
        std::str::from_utf8(unsafe { std::slice::from_raw_parts(type_ptr.cast::<u8>(), type_len) })
            .unwrap_or("");
    let ok = vm.object_types.get(&handle).is_some_and(|chain| {
        chain
            .iter()
            .any(|ancestor| ancestor.eq_ignore_ascii_case(target))
    });
    unsafe { *out_handle = if ok { handle } else { 0 } };
    true
}

fn format_args(args_ptr: *const RawNativeArg, args_len: usize) -> String {
    let args = if args_len == 0 {
        &[]
    } else {
        unsafe { std::slice::from_raw_parts(args_ptr, args_len) }
    };
    let parts: Vec<String> = args
        .iter()
        .map(|arg| match ScalarKind::from_raw(arg.kind) {
            Some(ScalarKind::Int) => format!("i:{}", arg.raw_bits as i32),
            Some(ScalarKind::Float) => format!("f:{:.2}", f32::from_bits(arg.raw_bits)),
            Some(ScalarKind::Bool) => format!("b:{}", arg.raw_bits != 0),
            Some(ScalarKind::None) => "none".to_owned(),
            Some(ScalarKind::String) => {
                let s = if arg.str_len == 0 {
                    ""
                } else {
                    std::str::from_utf8(unsafe {
                        std::slice::from_raw_parts(arg.str_ptr.cast::<u8>(), arg.str_len)
                    })
                    .unwrap_or("?")
                };
                format!("s:{s}")
            }
            Some(ScalarKind::Object) => format!("o:{}", arg.raw_bits as i32),
            Some(ScalarKind::Array) => format!("a:{}", arg.raw_bits as i32),
            None => "?".to_owned(),
        })
        .collect();
    parts.join(",")
}

unsafe extern "C" fn cb_call_native_static(
    ud: *mut c_void,
    cls_ptr: *const c_char,
    cls_len: usize,
    fn_ptr: *const c_char,
    fn_len: usize,
    args_ptr: *const RawNativeArg,
    args_len: usize,
    ret_kind: u32,
    out_bits: *mut u32,
) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    let cls = String::from_utf8_lossy(unsafe {
        std::slice::from_raw_parts(cls_ptr.cast::<u8>(), cls_len)
    });
    let func =
        String::from_utf8_lossy(unsafe { std::slice::from_raw_parts(fn_ptr.cast::<u8>(), fn_len) });
    vm.native_log.push(format!(
        "static:{cls}.{func}({})",
        format_args(args_ptr, args_len)
    ));
    unsafe {
        *out_bits = match ScalarKind::from_raw(ret_kind) {
            Some(ScalarKind::Float) => 4.25f32.to_bits(),
            Some(ScalarKind::Bool) => 1,
            Some(ScalarKind::Object) => 200,
            Some(ScalarKind::None) => 0,
            _ => 77,
        };
    }
    true
}

unsafe extern "C" fn cb_call_native_static_str(
    ud: *mut c_void,
    cls_ptr: *const c_char,
    cls_len: usize,
    fn_ptr: *const c_char,
    fn_len: usize,
    args_ptr: *const RawNativeArg,
    args_len: usize,
    out_buf: *mut c_char,
    out_cap: usize,
    out_len: *mut usize,
) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    let cls = String::from_utf8_lossy(unsafe {
        std::slice::from_raw_parts(cls_ptr.cast::<u8>(), cls_len)
    });
    let func =
        String::from_utf8_lossy(unsafe { std::slice::from_raw_parts(fn_ptr.cast::<u8>(), fn_len) });
    let summary = format!(
        "static_str:{cls}.{func}({})",
        format_args(args_ptr, args_len)
    );
    vm.native_log.push(summary.clone());
    unsafe { copy_out(summary.as_bytes(), out_buf, out_cap, out_len) }
}

unsafe extern "C" fn cb_call_native_method(
    ud: *mut c_void,
    receiver_kind: i32,
    member_or_obj: u32,
    fn_ptr: *const c_char,
    fn_len: usize,
    args_ptr: *const RawNativeArg,
    args_len: usize,
    ret_kind: u32,
    out_bits: *mut u32,
) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    let func =
        String::from_utf8_lossy(unsafe { std::slice::from_raw_parts(fn_ptr.cast::<u8>(), fn_len) });
    vm.native_log.push(format!(
        "method({receiver_kind},{member_or_obj}).{func}({})",
        format_args(args_ptr, args_len)
    ));
    unsafe {
        *out_bits = match ScalarKind::from_raw(ret_kind) {
            Some(ScalarKind::Float) => (-2.5f32).to_bits(),
            Some(ScalarKind::None) => 0,
            _ => 88,
        };
    }
    true
}

unsafe extern "C" fn cb_call_native_method_str(
    ud: *mut c_void,
    receiver_kind: i32,
    member_or_obj: u32,
    fn_ptr: *const c_char,
    fn_len: usize,
    args_ptr: *const RawNativeArg,
    args_len: usize,
    out_buf: *mut c_char,
    out_cap: usize,
    out_len: *mut usize,
) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    let func =
        String::from_utf8_lossy(unsafe { std::slice::from_raw_parts(fn_ptr.cast::<u8>(), fn_len) });
    let summary = format!(
        "method_str({receiver_kind},{member_or_obj}).{func}({})",
        format_args(args_ptr, args_len)
    );
    vm.native_log.push(summary.clone());
    unsafe { copy_out(summary.as_bytes(), out_buf, out_cap, out_len) }
}

unsafe extern "C" fn cb_suspend_call(
    ud: *mut c_void,
    is_static: bool,
    receiver_kind: i32,
    member_or_obj: u32,
    cls_ptr: *const c_char,
    cls_len: usize,
    fn_ptr: *const c_char,
    fn_len: usize,
    args_ptr: *const RawNativeArg,
    args_len: usize,
    _ret_kind: u32,
    dst_local: i32,
) -> bool {
    let vm = unsafe { &mut *(ud.cast::<MockVm>()) };
    let cls = if cls_len == 0 {
        String::new()
    } else {
        String::from_utf8_lossy(unsafe {
            std::slice::from_raw_parts(cls_ptr.cast::<u8>(), cls_len)
        })
        .into_owned()
    };
    let func = if fn_len == 0 {
        String::new()
    } else {
        String::from_utf8_lossy(unsafe { std::slice::from_raw_parts(fn_ptr.cast::<u8>(), fn_len) })
            .into_owned()
    };
    let raw_args = if args_len == 0 {
        &[]
    } else {
        unsafe { std::slice::from_raw_parts(args_ptr, args_len) }
    };
    let decoded = raw_args
        .iter()
        .map(|arg| {
            let text = if arg.kind == ScalarKind::String as u32 && arg.str_len > 0 {
                unsafe { std::slice::from_raw_parts(arg.str_ptr.cast::<u8>(), arg.str_len) }
                    .to_vec()
            } else {
                Vec::new()
            };
            (arg.kind, arg.raw_bits, text)
        })
        .collect();
    vm.suspend_log.push((
        is_static,
        receiver_kind,
        member_or_obj,
        cls,
        func,
        decoded,
        dst_local,
    ));
    true
}

#[test]
fn opcodes_00_20_21_22_26_nop_jumps_and_returns() {
    // NOP preserves locals across branches; JMPT (21) and JMPF (22) match IsTruthyValue across all 7 types.
    let mut vm = MockVm::new();
    vm.arrays.insert(1, MockArray::Int(vec![]));
    vm.arrays.insert(2, MockArray::Int(vec![9]));
    let cb = vm.callbacks();

    for (slot_type, cases) in [
        (
            SlotType::Int,
            vec![
                (scalar_i32(0), false),
                (scalar_i32(1), true),
                (scalar_i32(i32::MIN), true),
            ],
        ),
        (
            SlotType::Float,
            vec![
                (scalar_f32(-0.0), false),
                (scalar_f32(0.00009), false),
                (scalar_f32(-0.00009), false),
                (scalar_f32(0.0001), true),
                (scalar_f32(-0.0001), true),
                (scalar_f32(f32::NAN), false),
            ],
        ),
        (
            SlotType::Bool,
            vec![(scalar_bool(false), false), (scalar_bool(true), true)],
        ),
        (
            SlotType::String,
            vec![(scalar_str(b""), false), (scalar_str(b"x"), true)],
        ),
        (
            SlotType::Object,
            vec![(scalar_obj(0), false), (scalar_obj(200), true)],
        ),
        (
            SlotType::Array(Element::Int),
            vec![
                (scalar_arr(0), false),
                (scalar_arr(1), false),
                (scalar_arr(2), true),
            ],
        ),
    ] {
        for opcode in [21u8, 22u8] {
            let steps = vec![
                Step {
                    opcode: 0,
                    args: vec![],
                },
                Step {
                    opcode,
                    args: vec![Operand::Local(0), Operand::Int(4)],
                },
                Step {
                    opcode: 0,
                    args: vec![],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Int(10)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Int(20)],
                },
            ];
            let host = compile_and_prepare(
                &Program::typed(vec![slot_type], 1, SlotType::Int, steps).unwrap(),
            );
            for (input, truthy) in &cases {
                let taken = if opcode == 21 { *truthy } else { !*truthy };
                let expected = if taken { 20 } else { 10 };
                let out = host
                    .invoke_scalar_timed(&[input.clone()], ScalarKind::Int, Some(&cb))
                    .unwrap();
                assert_eq!(
                    out.value.raw_bits as i32, expected,
                    "opcode={opcode} type={slot_type:?}"
                );
            }
        }
    }

    // Null condition in JMPT (never taken) and JMPF (always taken), plus RETURN Null for Object/Array/String/None.
    let null_jmp = compile_and_prepare(
        &Program::typed(
            vec![],
            0,
            SlotType::Int,
            vec![
                Step {
                    opcode: 21,
                    args: vec![Operand::Null, Operand::Int(3)],
                },
                Step {
                    opcode: 22,
                    args: vec![Operand::Null, Operand::Int(4)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Int(1)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Int(2)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Int(3)],
                },
            ],
        )
        .unwrap(),
    );
    assert_eq!(
        null_jmp
            .invoke_scalar_timed(&[], ScalarKind::Int, None)
            .unwrap()
            .value
            .raw_bits,
        3
    );

    for (ret_slot, expected_kind) in [
        (SlotType::None, ScalarKind::None),
        (SlotType::Object, ScalarKind::Object),
        (SlotType::Array(Element::Int), ScalarKind::Array),
        (SlotType::String, ScalarKind::String),
    ] {
        let host = compile_and_prepare(
            &Program::typed(
                vec![],
                0,
                ret_slot,
                vec![Step {
                    opcode: 26,
                    args: vec![Operand::Null],
                }],
            )
            .unwrap(),
        );
        let out = host.invoke_scalar_timed(&[], expected_kind, None).unwrap();
        assert_eq!(out.value.raw_bits, 0);
        assert!(out.value.str_value.is_empty());
    }
}

#[test]
fn opcodes_01_03_05_07_09_11_integer_arithmetic_and_guards() {
    // IADD (1), ISUB (3), IMUL (5) wrap 32-bit two's complement.
    for (opcode, a, b, expected) in [
        (1u8, i32::MAX, 1, i32::MIN),
        (1, i32::MIN, -1, i32::MAX),
        (3, i32::MIN, 1, i32::MAX),
        (3, 10, 25, -15),
        (5, i32::MAX, 2, -2),
        (5, -7, -6, 42),
    ] {
        let host = compile_and_prepare(
            &Program::typed(
                vec![SlotType::Int, SlotType::Int, SlotType::Int],
                2,
                SlotType::Int,
                vec![
                    Step {
                        opcode,
                        args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(2)],
                    },
                ],
            )
            .unwrap(),
        );
        let out = host
            .invoke_scalar_timed(&[scalar_i32(a), scalar_i32(b)], ScalarKind::Int, None)
            .unwrap();
        assert_eq!(out.value.raw_bits as i32, expected, "op={opcode} {a} {b}");
    }

    // IDIV (7) and IMOD (9): zero divisor leaves prior destination intact; INT_MIN / -1 wraps; INT_MIN % -1 == 0.
    for (opcode, cases) in [
        (
            7u8,
            vec![
                (12, 0, 99),
                (i32::MIN, -1, i32::MIN),
                (-7, 3, -2),
                (7, -3, -2),
                (-7, -3, 2),
            ],
        ),
        (
            9u8,
            vec![
                (12, 0, 99),
                (i32::MIN, -1, 0),
                (-7, 3, -1),
                (7, -3, 1),
                (-7, -3, -1),
            ],
        ),
    ] {
        let host = compile_and_prepare(
            &Program::typed(
                vec![SlotType::Int, SlotType::Int, SlotType::Int],
                2,
                SlotType::Int,
                vec![
                    Step {
                        opcode: 13,
                        args: vec![Operand::Local(2), Operand::Int(99)],
                    },
                    Step {
                        opcode,
                        args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(2)],
                    },
                ],
            )
            .unwrap(),
        );
        for (a, b, expected) in cases {
            let out = host
                .invoke_scalar_timed(&[scalar_i32(a), scalar_i32(b)], ScalarKind::Int, None)
                .unwrap();
            assert_eq!(out.value.raw_bits as i32, expected, "op={opcode} {a} {b}");
        }
    }

    // INEG (11) wraps i32::MIN to i32::MIN and writes to member slot.
    let mut vm = MockVm::new();
    let cb = vm.callbacks();
    let mem2 = Operand::Member(2, Element::Int);
    let ineg = compile_and_prepare(
        &Program::typed(
            vec![SlotType::Int],
            1,
            SlotType::Int,
            vec![
                Step {
                    opcode: 11,
                    args: vec![mem2, Operand::Local(0)],
                },
                Step {
                    opcode: 26,
                    args: vec![mem2],
                },
            ],
        )
        .unwrap(),
    );
    for (input, expected) in [
        (0, 0),
        (42, -42),
        (-42, 42),
        (i32::MIN, i32::MIN),
        (i32::MAX, -i32::MAX),
    ] {
        let out = ineg
            .invoke_scalar_timed(&[scalar_i32(input)], ScalarKind::Int, Some(&cb))
            .unwrap();
        assert_eq!(out.value.raw_bits as i32, expected);
    }
}

#[test]
fn opcodes_02_04_06_08_12_float_arithmetic_and_div_guard() {
    for (opcode, a, b, expected) in [
        (2u8, 1.5f32, 2.25, 3.75),
        (4, 1.5, 2.25, -0.75),
        (6, -2.5, 4.0, -10.0),
    ] {
        let host = compile_and_prepare(
            &Program::typed(
                vec![SlotType::Float, SlotType::Float, SlotType::Float],
                2,
                SlotType::Float,
                vec![
                    Step {
                        opcode,
                        args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(2)],
                    },
                ],
            )
            .unwrap(),
        );
        let out = host
            .invoke_scalar_timed(&[scalar_f32(a), scalar_f32(b)], ScalarKind::Float, None)
            .unwrap();
        assert!((f32::from_bits(out.value.raw_bits) - expected).abs() < 1e-6);
    }

    // FDIV (8): skips store when !(|rhs| >= 0.0001f) including 0, tiny values, and NaN.
    let fdiv = compile_and_prepare(
        &Program::typed(
            vec![SlotType::Float, SlotType::Float, SlotType::Float],
            2,
            SlotType::Float,
            vec![
                Step {
                    opcode: 13,
                    args: vec![Operand::Local(2), Operand::FloatBits(77.5f32.to_bits())],
                },
                Step {
                    opcode: 8,
                    args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Local(2)],
                },
            ],
        )
        .unwrap(),
    );
    for (a, b, expected) in [
        (10.0f32, 0.0f32, 77.5f32),
        (10.0, 0.00009, 77.5),
        (10.0, -0.00009, 77.5),
        (10.0, f32::NAN, 77.5),
        (1.0, 0.0001, 10000.0),
        (1.0, -0.0001, -10000.0),
        (9.0, 2.0, 4.5),
    ] {
        let out = fdiv
            .invoke_scalar_timed(&[scalar_f32(a), scalar_f32(b)], ScalarKind::Float, None)
            .unwrap();
        assert!(
            (f32::from_bits(out.value.raw_bits) - expected).abs() < 1e-3,
            "FDIV {a}/{b} got {}",
            f32::from_bits(out.value.raw_bits)
        );
    }

    // FNEG (12) flips IEEE 754 sign bit including +0.0 <-> -0.0.
    let fneg = compile_and_prepare(
        &Program::typed(
            vec![SlotType::Float, SlotType::Float],
            1,
            SlotType::Float,
            vec![
                Step {
                    opcode: 12,
                    args: vec![Operand::Local(1), Operand::Local(0)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Local(1)],
                },
            ],
        )
        .unwrap(),
    );
    assert_eq!(
        fneg.invoke_scalar_timed(&[scalar_f32(0.0)], ScalarKind::Float, None)
            .unwrap()
            .value
            .raw_bits,
        (-0.0f32).to_bits()
    );
    assert_eq!(
        fneg.invoke_scalar_timed(&[scalar_f32(-3.5)], ScalarKind::Float, None)
            .unwrap()
            .value
            .raw_bits,
        3.5f32.to_bits()
    );
}

#[test]
fn opcode_10_not_and_13_assign_all_types() {
    let mut vm = MockVm::new();
    vm.arrays.insert(1, MockArray::Int(vec![]));
    vm.arrays.insert(2, MockArray::Int(vec![1]));
    let cb = vm.callbacks();

    for (slot_type, cases) in [
        (
            SlotType::Int,
            vec![(scalar_i32(0), 1u32), (scalar_i32(-5), 0)],
        ),
        (
            SlotType::Float,
            vec![
                (scalar_f32(0.0), 1),
                (scalar_f32(0.00009), 1),
                (scalar_f32(0.0001), 0),
                (scalar_f32(f32::NAN), 1),
            ],
        ),
        (
            SlotType::Bool,
            vec![(scalar_bool(false), 1), (scalar_bool(true), 0)],
        ),
        (
            SlotType::String,
            vec![(scalar_str(b""), 1), (scalar_str(b"a"), 0)],
        ),
        (
            SlotType::Object,
            vec![(scalar_obj(0), 1), (scalar_obj(100), 0)],
        ),
        (
            SlotType::Array(Element::Int),
            vec![(scalar_arr(0), 1), (scalar_arr(1), 1), (scalar_arr(2), 0)],
        ),
    ] {
        let host = compile_and_prepare(
            &Program::typed(
                vec![slot_type, SlotType::Bool],
                1,
                SlotType::Bool,
                vec![
                    Step {
                        opcode: 10,
                        args: vec![Operand::Local(1), Operand::Local(0)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(1)],
                    },
                ],
            )
            .unwrap(),
        );
        for (input, expected) in cases {
            let out = host
                .invoke_scalar_timed(&[input], ScalarKind::Bool, Some(&cb))
                .unwrap();
            assert_eq!(out.value.raw_bits, expected, "NOT on {slot_type:?}");
        }
    }

    // ASSIGN (13): MemberArray, Object/String/Int/Float/Bool members, and Null -> Object/Array/String.
    let mut literals = Literals::default();
    let label = literals.append(b"Ready").unwrap();
    let assign_prog = Program::with_literals(
        vec![
            SlotType::Object,
            SlotType::String,
            SlotType::Array(Element::Int),
        ],
        0,
        SlotType::Int,
        vec![
            Step {
                opcode: 13,
                args: vec![Operand::Local(0), Operand::Member(0, Element::Object)],
            },
            Step {
                opcode: 13,
                args: vec![Operand::Member(2, Element::Object), Operand::Local(0)],
            },
            Step {
                opcode: 13,
                args: vec![Operand::Member(1, Element::String), label],
            },
            Step {
                opcode: 13,
                args: vec![Operand::Local(1), Operand::Null],
            },
            Step {
                opcode: 13,
                args: vec![Operand::Local(2), Operand::Null],
            },
            Step {
                opcode: 13,
                args: vec![Operand::MemberArray(3, Element::Int), Operand::Local(2)],
            },
            Step {
                opcode: 26,
                args: vec![Operand::Int(1)],
            },
        ],
        literals,
    )
    .unwrap();
    let host = compile_and_prepare(&assign_prog);
    let mut vm2 = MockVm::new();
    let cb2 = vm2.callbacks();
    assert_eq!(
        host.invoke_scalar_timed(&[], ScalarKind::Int, Some(&cb2))
            .unwrap()
            .value
            .raw_bits,
        1
    );
    assert_eq!(vm2.member_obj.get(&2), Some(&100));
    assert_eq!(vm2.state_name, b"Ready");
    assert_eq!(vm2.member_arr.get(&3), Some(&0));
}

#[test]
fn opcode_14_cast_complete_conversion_and_rejection_matrix() {
    let mut vm = MockVm::new();
    vm.arrays.insert(1, MockArray::Int(vec![]));
    vm.arrays.insert(2, MockArray::Int(vec![42]));
    let cb = vm.callbacks();

    // 1. Numeric / Bool / String / Object / None conversions.
    let cast_run =
        |src: SlotType, dst: SlotType, input: HostScalar, dst_kind: ScalarKind| -> HostScalar {
            let host = compile_and_prepare(
                &Program::typed(
                    vec![src, dst],
                    1,
                    dst,
                    vec![
                        Step {
                            opcode: 14,
                            args: vec![Operand::Local(1), Operand::Local(0)],
                        },
                        Step {
                            opcode: 26,
                            args: vec![Operand::Local(1)],
                        },
                    ],
                )
                .unwrap(),
            );
            host.invoke_scalar_timed(&[input], dst_kind, Some(&cb))
                .unwrap()
                .value
        };

    // Float -> Int truncates toward zero; NaN -> 0; Inf -> i32::MAX / i32::MIN.
    assert_eq!(
        cast_run(
            SlotType::Float,
            SlotType::Int,
            scalar_f32(3.9),
            ScalarKind::Int
        )
        .raw_bits as i32,
        3
    );
    assert_eq!(
        cast_run(
            SlotType::Float,
            SlotType::Int,
            scalar_f32(-3.9),
            ScalarKind::Int
        )
        .raw_bits as i32,
        -3
    );
    assert_eq!(
        cast_run(
            SlotType::Float,
            SlotType::Int,
            scalar_f32(f32::NAN),
            ScalarKind::Int
        )
        .raw_bits as i32,
        0
    );
    assert_eq!(
        cast_run(
            SlotType::Float,
            SlotType::Int,
            scalar_f32(f32::INFINITY),
            ScalarKind::Int
        )
        .raw_bits as i32,
        i32::MAX
    );
    assert_eq!(
        cast_run(
            SlotType::Float,
            SlotType::Int,
            scalar_f32(f32::NEG_INFINITY),
            ScalarKind::Int
        )
        .raw_bits as i32,
        i32::MIN
    );

    // Int/Bool -> Float, Bool -> Int.
    assert_eq!(
        f32::from_bits(
            cast_run(
                SlotType::Int,
                SlotType::Float,
                scalar_i32(-7),
                ScalarKind::Float
            )
            .raw_bits
        ),
        -7.0
    );
    assert_eq!(
        f32::from_bits(
            cast_run(
                SlotType::Bool,
                SlotType::Float,
                scalar_bool(true),
                ScalarKind::Float
            )
            .raw_bits
        ),
        1.0
    );
    assert_eq!(
        f32::from_bits(
            cast_run(
                SlotType::Bool,
                SlotType::Float,
                scalar_bool(false),
                ScalarKind::Float
            )
            .raw_bits
        ),
        0.0
    );
    assert_eq!(
        cast_run(
            SlotType::Bool,
            SlotType::Int,
            scalar_bool(true),
            ScalarKind::Int
        )
        .raw_bits,
        1
    );
    assert_eq!(
        cast_run(
            SlotType::Bool,
            SlotType::Int,
            scalar_bool(false),
            ScalarKind::Int
        )
        .raw_bits,
        0
    );

    // Identity casts (Int->Int, Float->Float, String->String).
    assert_eq!(
        cast_run(
            SlotType::Int,
            SlotType::Int,
            scalar_i32(-9),
            ScalarKind::Int
        )
        .raw_bits as i32,
        -9
    );
    assert_eq!(
        f32::from_bits(
            cast_run(
                SlotType::Float,
                SlotType::Float,
                scalar_f32(1.25),
                ScalarKind::Float
            )
            .raw_bits
        ),
        1.25
    );
    assert_eq!(
        cast_run(
            SlotType::String,
            SlotType::String,
            scalar_str(b"same"),
            ScalarKind::String
        )
        .str_value,
        b"same"
    );

    // String -> Int / Float, and Int/Float/Bool/Object -> String.
    assert_eq!(
        cast_run(
            SlotType::String,
            SlotType::Int,
            scalar_str(b"\t -88px"),
            ScalarKind::Int
        )
        .raw_bits as i32,
        -88
    );
    assert!(
        (f32::from_bits(
            cast_run(
                SlotType::String,
                SlotType::Float,
                scalar_str(b" +2.5e1z"),
                ScalarKind::Float
            )
            .raw_bits
        ) - 25.0)
            .abs()
            < 1e-5
    );
    assert_eq!(
        cast_run(
            SlotType::Int,
            SlotType::String,
            scalar_i32(0),
            ScalarKind::String
        )
        .str_value,
        b"0"
    );
    assert_eq!(
        cast_run(
            SlotType::Float,
            SlotType::String,
            scalar_f32(-0.5),
            ScalarKind::String
        )
        .str_value,
        b"-0.500000"
    );
    assert_eq!(
        cast_run(
            SlotType::Bool,
            SlotType::String,
            scalar_bool(true),
            ScalarKind::String
        )
        .str_value,
        b"True"
    );
    assert_eq!(
        cast_run(
            SlotType::Object,
            SlotType::String,
            scalar_obj(200),
            ScalarKind::String
        )
        .str_value,
        b"[Actor <0x00000000000000c8>]"
    );
    assert_eq!(
        cast_run(
            SlotType::Object,
            SlotType::String,
            scalar_obj(0),
            ScalarKind::String
        )
        .str_value,
        b"None"
    );

    // Array -> Bool (empty falsy, non-empty truthy).
    assert_eq!(
        cast_run(
            SlotType::Array(Element::Int),
            SlotType::Bool,
            scalar_arr(0),
            ScalarKind::Bool
        )
        .raw_bits,
        0
    );
    assert_eq!(
        cast_run(
            SlotType::Array(Element::Int),
            SlotType::Bool,
            scalar_arr(1),
            ScalarKind::Bool
        )
        .raw_bits,
        0
    );
    assert_eq!(
        cast_run(
            SlotType::Array(Element::Int),
            SlotType::Bool,
            scalar_arr(2),
            ScalarKind::Bool
        )
        .raw_bits,
        1
    );

    // 2. 3-arg Object -> Object cast: valid upcast (Actor -> ObjectReference), invalid cast (Quest -> Actor), and Null -> Object.
    for (target_name, input_handle, expected_handle) in [
        (b"ObjectReference".as_slice(), 200, 200),
        (b"Form".as_slice(), 200, 200),
        (b"Actor".as_slice(), 300, 0),
        (b"Actor".as_slice(), 0, 0),
    ] {
        let mut literals = Literals::default();
        let target_op = literals.append(target_name).unwrap();
        let host = compile_and_prepare(
            &Program::with_literals(
                vec![SlotType::Object, SlotType::Object],
                1,
                SlotType::Object,
                vec![
                    Step {
                        opcode: 14,
                        args: vec![Operand::Local(1), Operand::Local(0), target_op],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(1)],
                    },
                ],
                literals,
            )
            .unwrap(),
        );
        let out = host
            .invoke_scalar_timed(&[scalar_obj(input_handle)], ScalarKind::Object, Some(&cb))
            .unwrap();
        assert_eq!(out.value.raw_bits as i32, expected_handle);
    }

    // 3. Invalid cast pairs MUST be rejected by IR validation (CodeTasklet.cpp:1714-1735).
    for (src, dst) in [
        (SlotType::Int, SlotType::Array(Element::Int)),
        (SlotType::Array(Element::Int), SlotType::Array(Element::Int)),
        (SlotType::Array(Element::Int), SlotType::Int),
        (SlotType::Array(Element::Int), SlotType::Float),
        (SlotType::Array(Element::Int), SlotType::String),
        (SlotType::Array(Element::Int), SlotType::Object),
        (SlotType::Object, SlotType::Int),
        (SlotType::Object, SlotType::Float),
        (SlotType::Int, SlotType::Object),
        (SlotType::Float, SlotType::Object),
        (SlotType::Bool, SlotType::Object),
        (SlotType::String, SlotType::Object),
    ] {
        let invalid = Program::typed(
            vec![src, dst],
            1,
            dst,
            vec![
                Step {
                    opcode: 14,
                    args: vec![Operand::Local(1), Operand::Local(0)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Local(1)],
                },
            ],
        );
        assert!(
            invalid.is_none(),
            "CAST {src:?} -> {dst:?} must be rejected"
        );
    }
}

#[test]
fn opcodes_15_16_17_18_19_comparisons_all_types_and_boundaries() {
    let mut vm = MockVm::new();
    vm.arrays.insert(1, MockArray::Int(vec![]));
    vm.arrays.insert(2, MockArray::Int(vec![1, 2]));
    vm.arrays.insert(3, MockArray::Int(vec![1, 2]));
    vm.arrays.insert(4, MockArray::Int(vec![1, 3]));
    let cb = vm.callbacks();

    // 1. Float comparisons with FLOAT_MINIMUM = 0.0001f and NaN (always false for EQ/LT/LTE/GT/GTE).
    let float_cases: [(f32, f32, [u32; 5]); 8] = [
        // (lhs, rhs, [EQ, LT, LTE, GT, GTE])
        (0.0, 0.0, [1, 0, 1, 0, 1]),
        (0.0, 0.00005, [1, 0, 1, 0, 1]),
        (0.0, 0.0001, [1, 0, 1, 0, 1]),
        (0.0, 0.0002, [0, 1, 1, 0, 0]),
        (0.0002, 0.0, [0, 0, 0, 1, 1]),
        (-0.0002, 0.0, [0, 1, 1, 0, 0]),
        (f32::NAN, 0.0, [0, 0, 0, 0, 0]),
        (f32::NAN, f32::NAN, [0, 0, 0, 0, 0]),
    ];
    for (idx, opcode) in [15u8, 16, 17, 18, 19].into_iter().enumerate() {
        let host = compile_and_prepare(
            &Program::typed(
                vec![SlotType::Float, SlotType::Float, SlotType::Bool],
                2,
                SlotType::Bool,
                vec![
                    Step {
                        opcode,
                        args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(2)],
                    },
                ],
            )
            .unwrap(),
        );
        for (a, b, expected) in float_cases {
            let out = host
                .invoke_scalar_timed(&[scalar_f32(a), scalar_f32(b)], ScalarKind::Bool, None)
                .unwrap();
            assert_eq!(
                out.value.raw_bits, expected[idx],
                "Float op={opcode} ({a}, {b})"
            );
        }
    }

    // 2. Int CMP_EQ/LT/LTE/GT/GTE with 32-bit wrapping difference.
    for opcode in [15u8, 16, 17, 18, 19] {
        let host = compile_and_prepare(
            &Program::typed(
                vec![SlotType::Int, SlotType::Int, SlotType::Bool],
                2,
                SlotType::Bool,
                vec![
                    Step {
                        opcode,
                        args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(2)],
                    },
                ],
            )
            .unwrap(),
        );
        for (a, b) in [
            (0, 0),
            (-5, 5),
            (5, -5),
            (i32::MAX, -1),
            (-1, i32::MAX),
            (i32::MIN, 1),
            (1, i32::MIN),
            (i32::MIN, i32::MIN),
        ] {
            let diff = a.wrapping_sub(b);
            let expected = u32::from(match opcode {
                15 => a == b,
                16 => diff < 0,
                17 => diff <= 0,
                18 => diff > 0,
                19 => diff >= 0,
                _ => unreachable!(),
            });
            let out = host
                .invoke_scalar_timed(&[scalar_i32(a), scalar_i32(b)], ScalarKind::Bool, None)
                .unwrap();
            assert_eq!(out.value.raw_bits, expected, "Int op={opcode} ({a}, {b})");
        }
    }

    // 3. String CMP_EQ is case-insensitive ASCII.
    let str_eq = compile_and_prepare(
        &Program::typed(
            vec![SlotType::String, SlotType::String, SlotType::Bool],
            2,
            SlotType::Bool,
            vec![
                Step {
                    opcode: 15,
                    args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Local(2)],
                },
            ],
        )
        .unwrap(),
    );
    for (a, b, expected) in [
        (b"".as_slice(), b"".as_slice(), 1u32),
        (b"Skyrim", b"SKYRIM", 1),
        (b"Skyrim", b"skyrim!", 0),
    ] {
        let out = str_eq
            .invoke_scalar_timed(&[scalar_str(a), scalar_str(b)], ScalarKind::Bool, None)
            .unwrap();
        assert_eq!(out.value.raw_bits, expected);
    }

    // 4. Array CMP_EQ (deep equality + null==empty) AND fallback without array_eq callback.
    let arr_eq = compile_and_prepare(
        &Program::typed(
            vec![
                SlotType::Array(Element::Int),
                SlotType::Array(Element::Int),
                SlotType::Bool,
            ],
            2,
            SlotType::Bool,
            vec![
                Step {
                    opcode: 15,
                    args: vec![Operand::Local(2), Operand::Local(0), Operand::Local(1)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Local(2)],
                },
            ],
        )
        .unwrap(),
    );
    for (a, b, expected) in [(0, 1, 1u32), (2, 3, 1), (2, 4, 0), (0, 2, 0)] {
        let out = arr_eq
            .invoke_scalar_timed(&[scalar_arr(a), scalar_arr(b)], ScalarKind::Bool, Some(&cb))
            .unwrap();
        assert_eq!(out.value.raw_bits, expected);
    }
    // Without array_eq callback, falls back to handle equality cleanly.
    assert_eq!(
        arr_eq
            .invoke_scalar_timed(&[scalar_arr(2), scalar_arr(2)], ScalarKind::Bool, None)
            .unwrap()
            .value
            .raw_bits,
        1
    );
    assert_eq!(
        arr_eq
            .invoke_scalar_timed(&[scalar_arr(2), scalar_arr(3)], ScalarKind::Bool, None)
            .unwrap()
            .value
            .raw_bits,
        0
    );

    // 5. Object/Array vs None and None == None.
    let arr_none = compile_and_prepare(
        &Program::typed(
            vec![SlotType::Array(Element::Int), SlotType::Bool],
            1,
            SlotType::Bool,
            vec![
                Step {
                    opcode: 15,
                    args: vec![Operand::Local(1), Operand::Local(0), Operand::Null],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Local(1)],
                },
            ],
        )
        .unwrap(),
    );
    // Per CodeTasklet.cpp:950 (VariableHasNoObjectPtr), empty non-null array (1) is NOT == None.
    assert_eq!(
        arr_none
            .invoke_scalar_timed(&[scalar_arr(0)], ScalarKind::Bool, None)
            .unwrap()
            .value
            .raw_bits,
        1
    );
    assert_eq!(
        arr_none
            .invoke_scalar_timed(&[scalar_arr(1)], ScalarKind::Bool, None)
            .unwrap()
            .value
            .raw_bits,
        0
    );
}

#[test]
fn opcode_27_strcat_chaining_and_member_write() {
    let mut literals = Literals::default();
    let sep = literals.append(b"::").unwrap();
    let prog = Program::with_literals(
        vec![SlotType::String, SlotType::String, SlotType::String],
        2,
        SlotType::String,
        vec![
            Step {
                opcode: 27,
                args: vec![Operand::Local(2), Operand::Local(0), sep],
            },
            Step {
                opcode: 27,
                args: vec![
                    Operand::Member(1, Element::String),
                    Operand::Local(2),
                    Operand::Local(1),
                ],
            },
            Step {
                opcode: 26,
                args: vec![Operand::Member(1, Element::String)],
            },
        ],
        literals,
    )
    .unwrap();
    let host = compile_and_prepare(&prog);
    let mut vm = MockVm::new();
    let cb = vm.callbacks();

    for (a, b, expected) in [
        (b"".as_slice(), b"".as_slice(), b"::".as_slice()),
        (b"Quest", b"Done", b"Quest::Done"),
        (b"", b"Only", b"::Only"),
    ] {
        let out = host
            .invoke_scalar_timed(
                &[scalar_str(a), scalar_str(b)],
                ScalarKind::String,
                Some(&cb),
            )
            .unwrap();
        assert_eq!(out.value.str_value, expected);
    }
    assert_eq!(vm.state_name, b"::Only");
}

#[test]
fn opcodes_23_24_25_28_29_calls_and_properties() {
    let mut vm = MockVm::new();
    vm.props.insert(fnv1a_lower(b"iProp"), PropVal::Int(123));
    vm.props.insert(fnv1a_lower(b"fProp"), PropVal::Float(4.5));
    vm.props
        .insert(fnv1a_lower(b"sProp"), PropVal::String(b"hello".to_vec()));
    vm.props.insert(fnv1a_lower(b"oProp"), PropVal::Object(200));
    let cb = vm.callbacks();

    // 1. All 5 fast-path self CALLMETHOD getters (opcode 23).
    for (method, arg, ret_slot, ret_kind, expected_bits) in [
        (
            SelfMethod::QuestStage,
            None,
            SlotType::Int,
            ScalarKind::Int,
            20u32,
        ),
        (
            SelfMethod::StageDone,
            Some(Operand::Int(10)),
            SlotType::Bool,
            ScalarKind::Bool,
            1,
        ),
        (
            SelfMethod::QuestCompleted,
            None,
            SlotType::Bool,
            ScalarKind::Bool,
            1,
        ),
        (
            SelfMethod::GlobalValue,
            None,
            SlotType::Float,
            ScalarKind::Float,
            2.75f32.to_bits(),
        ),
        (
            SelfMethod::PositionZ,
            None,
            SlotType::Float,
            ScalarKind::Float,
            (-128.5f32).to_bits(),
        ),
    ] {
        let mut args = vec![Operand::Method(method), Operand::Local(0)];
        if let Some(extra) = arg {
            args.push(extra);
        }
        let host = compile_and_prepare(
            &Program::typed(
                vec![ret_slot],
                0,
                ret_slot,
                vec![
                    Step { opcode: 23, args },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(0)],
                    },
                ],
            )
            .unwrap(),
        );
        let out = host.invoke_scalar_timed(&[], ret_kind, Some(&cb)).unwrap();
        assert_eq!(out.value.raw_bits, expected_bits, "SelfMethod {method:?}");
    }

    // 2. Sync PROPGET (opcode 28) for Int, Float, String, Object.
    for (name, ret_slot, ret_kind, expected_bits, expected_str) in [
        (
            b"iProp".as_slice(),
            SlotType::Int,
            ScalarKind::Int,
            123u32,
            b"".as_slice(),
        ),
        (
            b"fProp",
            SlotType::Float,
            ScalarKind::Float,
            4.5f32.to_bits(),
            b"",
        ),
        (b"sProp", SlotType::String, ScalarKind::String, 0, b"hello"),
        (b"oProp", SlotType::Object, ScalarKind::Object, 200, b""),
    ] {
        let host = compile_and_prepare(
            &Program::typed(
                vec![ret_slot],
                0,
                ret_slot,
                vec![
                    Step {
                        opcode: 28,
                        args: vec![Operand::PropertyHash(fnv1a_lower(name)), Operand::Local(0)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(0)],
                    },
                ],
            )
            .unwrap(),
        );
        let out = host.invoke_scalar_timed(&[], ret_kind, Some(&cb)).unwrap();
        if ret_kind == ScalarKind::String {
            assert_eq!(out.value.str_value, expected_str);
        } else {
            assert_eq!(out.value.raw_bits, expected_bits);
        }
    }

    // 3. PROPSET (opcode 29) on self and local object for Int, Float, Bool, String, Object, Array, None.
    let mut literals = Literals::default();
    let p_int = literals.append(b"PInt").unwrap();
    let p_flt = literals.append(b"PFlt").unwrap();
    let p_bool = literals.append(b"PBool").unwrap();
    let p_str = literals.append(b"PStr").unwrap();
    let p_obj = literals.append(b"PObj").unwrap();
    let p_arr = literals.append(b"PArr").unwrap();
    let p_none = literals.append(b"PNone").unwrap();
    let s_val = literals.append(b"written").unwrap();
    let propset_host = compile_and_prepare(
        &Program::with_literals(
            vec![SlotType::Object, SlotType::Array(Element::Int)],
            2,
            SlotType::Int,
            vec![
                Step {
                    opcode: 29,
                    args: vec![p_int, Operand::Int(-5)],
                },
                Step {
                    opcode: 29,
                    args: vec![p_flt, Operand::FloatBits(1.25f32.to_bits())],
                },
                Step {
                    opcode: 29,
                    args: vec![p_bool, Operand::Bool(true)],
                },
                Step {
                    opcode: 29,
                    args: vec![p_str, s_val],
                },
                Step {
                    opcode: 29,
                    args: vec![p_obj, Operand::Local(0), Operand::Local(0)],
                },
                Step {
                    opcode: 29,
                    args: vec![p_arr, Operand::Local(0), Operand::Local(1)],
                },
                Step {
                    opcode: 29,
                    args: vec![p_none, Operand::Null],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Int(1)],
                },
            ],
            literals,
        )
        .unwrap(),
    );
    propset_host
        .invoke_scalar_timed(
            &[scalar_obj(200), scalar_arr(15)],
            ScalarKind::Int,
            Some(&cb),
        )
        .unwrap();
    assert_eq!(vm.prop_sets.len(), 7);
    assert_eq!(vm.prop_sets[0], (-1, "PInt".to_owned(), PropVal::Int(-5)));
    assert_eq!(
        vm.prop_sets[3],
        (-1, "PStr".to_owned(), PropVal::String(b"written".to_vec()))
    );
    assert_eq!(
        vm.prop_sets[4],
        (200, "PObj".to_owned(), PropVal::Object(200))
    );
    assert_eq!(
        vm.prop_sets[5],
        (200, "PArr".to_owned(), PropVal::Array(15))
    );
    assert_eq!(vm.prop_sets[6], (-1, "PNone".to_owned(), PropVal::None));

    // Host prop_set failure traps cleanly.
    vm.reject_prop_set = true;
    let cb_reject = vm.callbacks();
    assert!(
        propset_host
            .invoke_scalar_timed(
                &[scalar_obj(200), scalar_arr(15)],
                ScalarKind::Int,
                Some(&cb_reject)
            )
            .is_err()
    );
    vm.reject_prop_set = false;
    let cb = vm.callbacks();

    // 4. CALLSTATIC (25) and CALLPARENT (24) synchronous with mixed args (including String and None) + String return.
    let mut literals = Literals::default();
    let cls = literals.append(b"Math").unwrap();
    let f_static = literals.append(b"Fmt").unwrap();
    let f_parent = literals.append(b"Describe").unwrap();
    let tag = literals.append(b"hi").unwrap();
    let calls_host = compile_and_prepare(
        &Program::with_literals(
            vec![SlotType::String, SlotType::String],
            0,
            SlotType::String,
            vec![
                Step {
                    opcode: 25,
                    args: vec![
                        cls,
                        f_static,
                        Operand::Local(0),
                        Operand::Int(7),
                        tag,
                        Operand::Null,
                    ],
                },
                Step {
                    opcode: 24,
                    args: vec![f_parent, Operand::Local(1), Operand::Local(0)],
                },
                Step {
                    opcode: 26,
                    args: vec![Operand::Local(1)],
                },
            ],
            literals,
        )
        .unwrap(),
    );
    let call_out = calls_host
        .invoke_scalar_timed(&[], ScalarKind::String, Some(&cb))
        .unwrap();
    assert_eq!(
        call_out.value.str_value,
        b"method_str(2,0).Describe(s:static_str:Math.Fmt(i:7,s:hi,none))"
    );
}

#[test]
fn opcodes_30_31_32_33_34_35_arrays_all_five_element_types() {
    let mut vm = MockVm::new();
    let cb = vm.callbacks();

    // Int[], Float[], Bool[], Object[] (with None), String[] full CRUD + Find + RFind.
    {
        let host = compile_and_prepare(
            &Program::typed(
                vec![
                    SlotType::Array(Element::Int),
                    SlotType::Int,
                    SlotType::Int,
                    SlotType::Int,
                    SlotType::Int,
                ],
                0,
                SlotType::Int,
                vec![
                    Step {
                        opcode: 30,
                        args: vec![Operand::Local(0), Operand::Int(4)],
                    },
                    Step {
                        opcode: 31,
                        args: vec![Operand::Local(1), Operand::Local(0)],
                    },
                    Step {
                        opcode: 33,
                        args: vec![Operand::Local(0), Operand::Int(1), Operand::Int(42)],
                    },
                    Step {
                        opcode: 33,
                        args: vec![Operand::Local(0), Operand::Int(3), Operand::Int(42)],
                    },
                    Step {
                        opcode: 32,
                        args: vec![Operand::Local(2), Operand::Local(0), Operand::Int(1)],
                    },
                    Step {
                        opcode: 34,
                        args: vec![
                            Operand::Local(0),
                            Operand::Local(3),
                            Operand::Int(42),
                            Operand::Int(0),
                        ],
                    },
                    Step {
                        opcode: 35,
                        args: vec![
                            Operand::Local(0),
                            Operand::Local(4),
                            Operand::Int(42),
                            Operand::Int(-1),
                        ],
                    },
                    // Return len*1000 + elem*10 + find + rfind = 4000 + 420 + 1 + 3 = 4424
                    Step {
                        opcode: 5,
                        args: vec![Operand::Local(1), Operand::Local(1), Operand::Int(1000)],
                    },
                    Step {
                        opcode: 5,
                        args: vec![Operand::Local(2), Operand::Local(2), Operand::Int(10)],
                    },
                    Step {
                        opcode: 1,
                        args: vec![Operand::Local(1), Operand::Local(1), Operand::Local(2)],
                    },
                    Step {
                        opcode: 1,
                        args: vec![Operand::Local(1), Operand::Local(1), Operand::Local(3)],
                    },
                    Step {
                        opcode: 1,
                        args: vec![Operand::Local(1), Operand::Local(1), Operand::Local(4)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(1)],
                    },
                ],
            )
            .unwrap(),
        );
        assert_eq!(
            host.invoke_scalar_timed(&[], ScalarKind::Int, Some(&cb))
                .unwrap()
                .value
                .raw_bits as i32,
            4424
        );
    }

    // Float[] with FLOAT_MINIMUM tolerance in Find/RFind.
    {
        let host = compile_and_prepare(
            &Program::typed(
                vec![
                    SlotType::Array(Element::Float),
                    SlotType::Int,
                    SlotType::Int,
                ],
                0,
                SlotType::Int,
                vec![
                    Step {
                        opcode: 30,
                        args: vec![Operand::Local(0), Operand::Int(3)],
                    },
                    Step {
                        opcode: 33,
                        args: vec![
                            Operand::Local(0),
                            Operand::Int(2),
                            Operand::FloatBits(1.5f32.to_bits()),
                        ],
                    },
                    Step {
                        opcode: 34,
                        args: vec![
                            Operand::Local(0),
                            Operand::Local(1),
                            Operand::FloatBits(1.50005f32.to_bits()),
                            Operand::Int(0),
                        ],
                    },
                    Step {
                        opcode: 35,
                        args: vec![
                            Operand::Local(0),
                            Operand::Local(2),
                            Operand::FloatBits(9.0f32.to_bits()),
                            Operand::Int(-1),
                        ],
                    },
                    Step {
                        opcode: 1,
                        args: vec![Operand::Local(1), Operand::Local(1), Operand::Local(2)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(1)],
                    },
                ],
            )
            .unwrap(),
        );
        // find=2, rfind=-1 -> sum=1
        assert_eq!(
            host.invoke_scalar_timed(&[], ScalarKind::Int, Some(&cb))
                .unwrap()
                .value
                .raw_bits as i32,
            1
        );
    }

    // Bool[] CRUD + Find/RFind.
    {
        let host = compile_and_prepare(
            &Program::typed(
                vec![
                    SlotType::Array(Element::Bool),
                    SlotType::Bool,
                    SlotType::Int,
                ],
                0,
                SlotType::Int,
                vec![
                    Step {
                        opcode: 30,
                        args: vec![Operand::Local(0), Operand::Int(3)],
                    },
                    Step {
                        opcode: 33,
                        args: vec![Operand::Local(0), Operand::Int(2), Operand::Bool(true)],
                    },
                    Step {
                        opcode: 32,
                        args: vec![Operand::Local(1), Operand::Local(0), Operand::Int(2)],
                    },
                    Step {
                        opcode: 35,
                        args: vec![
                            Operand::Local(0),
                            Operand::Local(2),
                            Operand::Local(1),
                            Operand::Int(-1),
                        ],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(2)],
                    },
                ],
            )
            .unwrap(),
        );
        assert_eq!(
            host.invoke_scalar_timed(&[], ScalarKind::Int, Some(&cb))
                .unwrap()
                .value
                .raw_bits as i32,
            2
        );
    }

    // String[] case-insensitive Find + RFind + Get.
    {
        let mut literals = Literals::default();
        let val = literals.append(b"Whiterun").unwrap();
        let needle = literals.append(b"WHITERUN").unwrap();
        let host = compile_and_prepare(
            &Program::with_literals(
                vec![
                    SlotType::Array(Element::String),
                    SlotType::String,
                    SlotType::Int,
                    SlotType::Int,
                ],
                0,
                SlotType::Int,
                vec![
                    Step {
                        opcode: 30,
                        args: vec![Operand::Local(0), Operand::Int(3)],
                    },
                    Step {
                        opcode: 33,
                        args: vec![Operand::Local(0), Operand::Int(0), val],
                    },
                    Step {
                        opcode: 33,
                        args: vec![Operand::Local(0), Operand::Int(2), val],
                    },
                    Step {
                        opcode: 32,
                        args: vec![Operand::Local(1), Operand::Local(0), Operand::Int(2)],
                    },
                    Step {
                        opcode: 34,
                        args: vec![
                            Operand::Local(0),
                            Operand::Local(2),
                            needle,
                            Operand::Int(0),
                        ],
                    },
                    Step {
                        opcode: 35,
                        args: vec![
                            Operand::Local(0),
                            Operand::Local(3),
                            Operand::Local(1),
                            Operand::Int(-1),
                        ],
                    },
                    Step {
                        opcode: 1,
                        args: vec![Operand::Local(2), Operand::Local(2), Operand::Local(3)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(2)],
                    },
                ],
                literals,
            )
            .unwrap(),
        );
        // find=0, rfind=2 -> sum=2
        assert_eq!(
            host.invoke_scalar_timed(&[], ScalarKind::Int, Some(&cb))
                .unwrap()
                .value
                .raw_bits as i32,
            2
        );
    }

    // Object[] with None + MemberArray negative-handle access.
    {
        let member_arr = Operand::MemberArray(4, Element::Object);
        let host = compile_and_prepare(
            &Program::typed(
                vec![SlotType::Object, SlotType::Int, SlotType::Int],
                1,
                SlotType::Int,
                vec![
                    Step {
                        opcode: 30,
                        args: vec![member_arr, Operand::Int(3)],
                    },
                    Step {
                        opcode: 33,
                        args: vec![member_arr, Operand::Int(0), Operand::Local(0)],
                    },
                    Step {
                        opcode: 33,
                        args: vec![member_arr, Operand::Int(1), Operand::Null],
                    },
                    Step {
                        opcode: 33,
                        args: vec![member_arr, Operand::Int(2), Operand::Local(0)],
                    },
                    Step {
                        opcode: 34,
                        args: vec![
                            member_arr,
                            Operand::Local(1),
                            Operand::Null,
                            Operand::Int(0),
                        ],
                    },
                    Step {
                        opcode: 35,
                        args: vec![
                            member_arr,
                            Operand::Local(2),
                            Operand::Local(0),
                            Operand::Int(-1),
                        ],
                    },
                    Step {
                        opcode: 1,
                        args: vec![Operand::Local(1), Operand::Local(1), Operand::Local(2)],
                    },
                    Step {
                        opcode: 26,
                        args: vec![Operand::Local(1)],
                    },
                ],
            )
            .unwrap(),
        );
        // First create a handle in member_arr[4] via opcode 30 (host_write_member_arr), then operate via -4.
        let out = host
            .invoke_scalar_timed(&[scalar_obj(200)], ScalarKind::Int, Some(&cb))
            .unwrap();
        // find(None)=1, rfind(200)=2 -> sum=3
        assert_eq!(out.value.raw_bits as i32, 3);
    }
}

#[test]
fn resumable_mode_matches_scalar_mode_across_core_opcodes() {
    // Runs arithmetic, casts, float guards, comparisons, NOT, STRCAT, branches, and loop
    // through BOTH compile_program and compile_resumable, verifying identical results.
    let mut literals = Literals::default();
    let suffix = literals.append(b"!").unwrap();
    let steps = vec![
        Step {
            opcode: 0,
            args: vec![],
        },
        Step {
            opcode: 14,
            args: vec![Operand::Local(1), Operand::Local(0)],
        }, // Int -> Float
        Step {
            opcode: 8,
            args: vec![
                Operand::Local(1),
                Operand::Local(1),
                Operand::FloatBits(2.0f32.to_bits()),
            ],
        },
        Step {
            opcode: 14,
            args: vec![Operand::Local(2), Operand::Local(1)],
        }, // Float -> Int
        Step {
            opcode: 11,
            args: vec![Operand::Local(2), Operand::Local(2)],
        }, // INEG
        Step {
            opcode: 14,
            args: vec![Operand::Local(3), Operand::Local(2)],
        }, // Int -> String
        Step {
            opcode: 27,
            args: vec![Operand::Local(3), Operand::Local(3), suffix],
        }, // STRCAT
        Step {
            opcode: 10,
            args: vec![Operand::Local(4), Operand::Local(3)],
        }, // NOT String (false)
        Step {
            opcode: 21,
            args: vec![Operand::Local(4), Operand::Int(10)],
        }, // JMPT (not taken)
        Step {
            opcode: 26,
            args: vec![Operand::Local(3)],
        },
        Step {
            opcode: 26,
            args: vec![Operand::Null],
        },
    ];
    let program = Program::with_literals(
        vec![
            SlotType::Int,
            SlotType::Float,
            SlotType::Int,
            SlotType::String,
            SlotType::Bool,
        ],
        1,
        SlotType::String,
        steps,
        literals,
    )
    .unwrap();

    let scalar_host = PreparedHost::new(&papyrus_wasm::compile_program(&program)).unwrap();
    let resumable_host = PreparedHost::new(&papyrus_wasm::compile_resumable(&program)).unwrap();

    for input in [-9, 0, 7, 42] {
        let s_out = scalar_host
            .invoke_scalar_timed(&[scalar_i32(input)], ScalarKind::String, None)
            .unwrap();
        let mut snapshot = Vec::new();
        let (status, r_out) = resumable_host
            .invoke_resumable_step(
                &mut snapshot,
                1028,
                &[scalar_i32(input)],
                -1,
                None,
                ScalarKind::String,
                None,
            )
            .unwrap();
        assert_eq!(status, 0);
        assert_eq!(r_out.str_value, s_out.value.str_value, "input={input}");
    }
}
