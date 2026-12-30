use super::{HostState, alloc_guest_string_in_slice, unpack_packed_string};
use std::collections::HashSet;
use std::ffi::{c_char, c_void};
use wasmtime::{Caller, Linker, Memory};

/// C ABI scalar kind tags shared between `PreparedGuest::ScalarKind` and Rust.
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ScalarKind {
    Int = 0,
    Float = 1,
    Bool = 2,
    None = 3,
    String = 4,
    Object = 5,
    Array = 6,
}

impl ScalarKind {
    pub fn from_raw(raw: u32) -> Option<Self> {
        match raw {
            0 => Some(Self::Int),
            1 => Some(Self::Float),
            2 => Some(Self::Bool),
            3 => Some(Self::None),
            4 => Some(Self::String),
            5 => Some(Self::Object),
            6 => Some(Self::Array),
            _ => None,
        }
    }
}

/// C ABI native call argument record matching `PreparedGuest::NativeArg`.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct RawNativeArg {
    pub kind: u32,
    pub raw_bits: u32,
    pub str_ptr: *const c_char,
    pub str_len: usize,
}

const _: () = assert!(size_of::<RawNativeArg>() == 24);

/// C ABI callback table layout-identical to `PreparedGuest::HostCallbacks`.
///
/// The C++ caller owns `user_data` and guarantees it remains valid for the
/// duration of the synchronous call into Wasmtime.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct RawHostCallbacks {
    pub user_data: *mut c_void,
    pub native_read: Option<unsafe extern "C" fn(*mut c_void, *mut i32) -> bool>,
    pub wait_ms: Option<unsafe extern "C" fn(*mut c_void, i32) -> bool>,
    pub log_msg: Option<unsafe extern "C" fn(*mut c_void, *const c_char, usize)>,
    pub read_global_i32: Option<unsafe extern "C" fn(*mut c_void, u32, *mut i32) -> bool>,
    pub get_actor_value: Option<unsafe extern "C" fn(*mut c_void, u32, u32, *mut f32) -> bool>,
    pub get_ref_pos_z: Option<unsafe extern "C" fn(*mut c_void, u32, *mut f32) -> bool>,
    pub notify: Option<unsafe extern "C" fn(*mut c_void, *const c_char, usize)>,
    pub get_self_form_id: Option<unsafe extern "C" fn(*mut c_void, *mut u32) -> bool>,
    pub read_global_f32: Option<unsafe extern "C" fn(*mut c_void, u32, *mut f32) -> bool>,
    pub get_quest_stage: Option<unsafe extern "C" fn(*mut c_void, u32, *mut i32) -> bool>,
    pub is_quest_stage_done: Option<unsafe extern "C" fn(*mut c_void, u32, i32, *mut bool) -> bool>,
    pub get_member_form_id: Option<unsafe extern "C" fn(*mut c_void, u32, *mut u32) -> bool>,
    pub is_quest_completed: Option<unsafe extern "C" fn(*mut c_void, u32, *mut bool) -> bool>,
    pub is_actor_on_mount: Option<unsafe extern "C" fn(*mut c_void, u32, *mut bool) -> bool>,
    pub read_member_i32: Option<unsafe extern "C" fn(*mut c_void, u32, *mut i32) -> bool>,
    pub read_member_f32: Option<unsafe extern "C" fn(*mut c_void, u32, *mut f32) -> bool>,
    pub write_member_i32: Option<unsafe extern "C" fn(*mut c_void, u32, i32) -> bool>,
    pub write_member_f32: Option<unsafe extern "C" fn(*mut c_void, u32, f32) -> bool>,
    pub prop_get_i32: Option<unsafe extern "C" fn(*mut c_void, u32, u32, *mut i32) -> bool>,
    pub prop_get_f32: Option<unsafe extern "C" fn(*mut c_void, u32, u32, *mut f32) -> bool>,
    pub prop_get_str:
        Option<unsafe extern "C" fn(*mut c_void, u32, u32, *mut c_char, usize, *mut usize) -> bool>,
    pub read_member_str:
        Option<unsafe extern "C" fn(*mut c_void, u32, *mut c_char, usize, *mut usize) -> bool>,
    pub start_quest: Option<unsafe extern "C" fn(*mut c_void, u32, *mut bool) -> bool>,
    pub call_native_static: Option<
        unsafe extern "C" fn(
            *mut c_void,
            *const c_char,
            usize,
            *const c_char,
            usize,
            *const RawNativeArg,
            usize,
            u32,
            *mut u32,
        ) -> bool,
    >,
    pub call_native_method: Option<
        unsafe extern "C" fn(
            *mut c_void,
            i32,
            u32,
            *const c_char,
            usize,
            *const RawNativeArg,
            usize,
            u32,
            *mut u32,
        ) -> bool,
    >,
    pub array_create: Option<unsafe extern "C" fn(*mut c_void, u32, i32, *mut i32) -> bool>,
    pub array_length: Option<unsafe extern "C" fn(*mut c_void, i32, *mut i32) -> bool>,
    pub array_get: Option<unsafe extern "C" fn(*mut c_void, i32, i32, u32, *mut u32) -> bool>,
    pub array_get_str:
        Option<unsafe extern "C" fn(*mut c_void, i32, i32, *mut c_char, usize, *mut usize) -> bool>,
    pub array_set: Option<unsafe extern "C" fn(*mut c_void, i32, i32, u32, u32) -> bool>,
    pub array_set_str:
        Option<unsafe extern "C" fn(*mut c_void, i32, i32, *const c_char, usize) -> bool>,
    pub array_find:
        Option<unsafe extern "C" fn(*mut c_void, i32, u32, u32, i32, bool, *mut i32) -> bool>,
    pub array_find_str: Option<
        unsafe extern "C" fn(*mut c_void, i32, *const c_char, usize, i32, bool, *mut i32) -> bool,
    >,
    pub obj_to_str:
        Option<unsafe extern "C" fn(*mut c_void, i32, *mut c_char, usize, *mut usize) -> bool>,
    pub obj_cast:
        Option<unsafe extern "C" fn(*mut c_void, i32, *const c_char, usize, *mut i32) -> bool>,
    pub read_member_obj: Option<unsafe extern "C" fn(*mut c_void, u32, *mut i32) -> bool>,
    pub write_member_obj: Option<unsafe extern "C" fn(*mut c_void, u32, i32) -> bool>,
    pub write_member_arr: Option<unsafe extern "C" fn(*mut c_void, u32, i32) -> bool>,
    pub write_member_str:
        Option<unsafe extern "C" fn(*mut c_void, u32, *const c_char, usize) -> bool>,
    pub prop_get_obj: Option<unsafe extern "C" fn(*mut c_void, u32, u32, *mut i32) -> bool>,
    pub prop_set: Option<
        unsafe extern "C" fn(
            *mut c_void,
            i32,
            *const c_char,
            usize,
            u32,
            u32,
            *const c_char,
            usize,
        ) -> bool,
    >,
    pub call_native_static_str: Option<
        unsafe extern "C" fn(
            *mut c_void,
            *const c_char,
            usize,
            *const c_char,
            usize,
            *const RawNativeArg,
            usize,
            *mut c_char,
            usize,
            *mut usize,
        ) -> bool,
    >,
    pub call_native_method_str: Option<
        unsafe extern "C" fn(
            *mut c_void,
            i32,
            u32,
            *const c_char,
            usize,
            *const RawNativeArg,
            usize,
            *mut c_char,
            usize,
            *mut usize,
        ) -> bool,
    >,
    pub suspend_call: Option<
        unsafe extern "C" fn(
            *mut c_void,
            bool,
            i32,
            u32,
            *const c_char,
            usize,
            *const c_char,
            usize,
            *const RawNativeArg,
            usize,
            u32,
            i32,
        ) -> bool,
    >,
    pub array_eq: Option<unsafe extern "C" fn(*mut c_void, i32, i32, *mut bool) -> bool>,
}

const _: () = assert!(size_of::<RawHostCallbacks>() == 46 * size_of::<usize>());

impl Default for RawHostCallbacks {
    fn default() -> Self {
        Self {
            user_data: std::ptr::null_mut(),
            native_read: None,
            wait_ms: None,
            log_msg: None,
            read_global_i32: None,
            get_actor_value: None,
            get_ref_pos_z: None,
            notify: None,
            get_self_form_id: None,
            read_global_f32: None,
            get_quest_stage: None,
            is_quest_stage_done: None,
            get_member_form_id: None,
            is_quest_completed: None,
            is_actor_on_mount: None,
            read_member_i32: None,
            read_member_f32: None,
            write_member_i32: None,
            write_member_f32: None,
            prop_get_i32: None,
            prop_get_f32: None,
            prop_get_str: None,
            read_member_str: None,
            start_quest: None,
            call_native_static: None,
            call_native_method: None,
            array_create: None,
            array_length: None,
            array_get: None,
            array_get_str: None,
            array_set: None,
            array_set_str: None,
            array_find: None,
            array_find_str: None,
            obj_to_str: None,
            obj_cast: None,
            read_member_obj: None,
            write_member_obj: None,
            write_member_arr: None,
            write_member_str: None,
            prop_get_obj: None,
            prop_set: None,
            call_native_static_str: None,
            call_native_method_str: None,
            suspend_call: None,
            array_eq: None,
        }
    }
}

/// Base-10 integer parser matching MSVC `strtol(s, nullptr, 10)` (`CodeTasklet.cpp:1678`).
fn parse_papyrus_int(bytes: &[u8]) -> i32 {
    let mut i = 0;
    while i < bytes.len() && matches!(bytes[i], b' ' | b'\t' | b'\n' | b'\r' | 0x0b | 0x0c) {
        i += 1;
    }
    let mut negative = false;
    if i < bytes.len() {
        if bytes[i] == b'-' {
            negative = true;
            i += 1;
        } else if bytes[i] == b'+' {
            i += 1;
        }
    }
    let mut saw_digit = false;
    let mut acc: u64 = 0;
    let limit = if negative {
        (i32::MAX as u64) + 1
    } else {
        i32::MAX as u64
    };
    while i < bytes.len() && bytes[i].is_ascii_digit() {
        saw_digit = true;
        let digit = u64::from(bytes[i] - b'0');
        acc = acc.saturating_mul(10).saturating_add(digit);
        if acc >= limit {
            return if negative { i32::MIN } else { i32::MAX };
        }
        i += 1;
    }
    if !saw_digit {
        return 0;
    }
    if negative {
        (acc as i64).wrapping_neg() as i32
    } else {
        acc as i32
    }
}

/// Floating-point prefix parser matching `static_cast<float>(std::strtod(s, nullptr))` (`CodeTasklet.cpp:1696`).
fn parse_papyrus_float(bytes: &[u8]) -> f32 {
    let mut i = 0;
    while i < bytes.len() && matches!(bytes[i], b' ' | b'\t' | b'\n' | b'\r' | 0x0b | 0x0c) {
        i += 1;
    }
    let start = i;
    if i < bytes.len() && matches!(bytes[i], b'+' | b'-') {
        i += 1;
    }
    let mut saw_digit = false;
    while i < bytes.len() && bytes[i].is_ascii_digit() {
        saw_digit = true;
        i += 1;
    }
    if i < bytes.len() && bytes[i] == b'.' {
        i += 1;
        while i < bytes.len() && bytes[i].is_ascii_digit() {
            saw_digit = true;
            i += 1;
        }
    }
    if !saw_digit {
        return 0.0;
    }
    let mut end = i;
    if i < bytes.len() && matches!(bytes[i], b'e' | b'E') {
        let mut exp_i = i + 1;
        if exp_i < bytes.len() && matches!(bytes[exp_i], b'+' | b'-') {
            exp_i += 1;
        }
        let exp_digits = exp_i;
        while exp_i < bytes.len() && bytes[exp_i].is_ascii_digit() {
            exp_i += 1;
        }
        if exp_i > exp_digits {
            end = exp_i;
        }
    }
    let Ok(slice) = std::str::from_utf8(&bytes[start..end]) else {
        return 0.0;
    };
    slice.parse::<f64>().map_or(0.0, |v| v as f32)
}

fn guest_memory(caller: &mut Caller<'_, HostState>, context: &str) -> wasmtime::Result<Memory> {
    caller
        .get_export("memory")
        .and_then(|item| item.into_memory())
        .ok_or_else(|| wasmtime::format_err!("missing guest memory for {context}"))
}

fn alloc_guest_string(caller: &mut Caller<'_, HostState>, text: &[u8]) -> wasmtime::Result<i32> {
    if text.is_empty() {
        return Ok(0);
    }
    let memory = guest_memory(caller, "string allocation")?;
    alloc_guest_string_in_slice(memory.data_mut(caller), text)
        .map_err(|msg| wasmtime::format_err!("{msg}"))
}

fn decode_guest_span(mem: &[u8], ptr: u32, len: u32) -> Option<(*const c_char, usize)> {
    if len > 4096 {
        return None;
    }
    let start = ptr as usize;
    let size = len as usize;
    let end = start.checked_add(size)?;
    let slice = mem.get(start..end)?;
    Some((slice.as_ptr().cast::<c_char>(), size))
}

fn decode_native_args(mem: &[u8], args_ptr: u32, arg_count: u32) -> Option<Vec<RawNativeArg>> {
    if arg_count > 32 {
        return None;
    }
    let count = arg_count as usize;
    let byte_size = count.checked_mul(16)?;
    let start = args_ptr as usize;
    let end = start.checked_add(byte_size)?;
    if end > mem.len() {
        return None;
    }

    let mut out = Vec::with_capacity(count);
    for i in 0..count {
        let base = start + i * 16;
        let kind = u32::from_le_bytes(mem[base..base + 4].try_into().ok()?);
        let w1 = u32::from_le_bytes(mem[base + 4..base + 8].try_into().ok()?);
        let w2 = u32::from_le_bytes(mem[base + 8..base + 12].try_into().ok()?);
        let scalar_kind = ScalarKind::from_raw(kind)?;
        let (str_ptr, str_len) = if scalar_kind == ScalarKind::String {
            decode_guest_span(mem, w1, w2)?
        } else {
            (std::ptr::null(), 0)
        };
        out.push(RawNativeArg {
            kind,
            raw_bits: w1,
            str_ptr,
            str_len,
        });
    }

    Some(out)
}

fn dispatch_log_span(
    caller: &mut Caller<'_, HostState>,
    ptr: i32,
    len: i32,
    sink: Option<unsafe extern "C" fn(*mut c_void, *const c_char, usize)>,
) {
    let Some(sink) = sink else {
        return;
    };
    let start = ptr as u32 as usize;
    let size = len as u32 as usize;
    if size == 0 || size > 512 {
        return;
    }
    let Some(memory) = caller
        .get_export("memory")
        .and_then(|item| item.into_memory())
    else {
        return;
    };
    let user_data = caller.data().callbacks().user_data;
    let mem = memory.data(caller);
    if let Some(slice) = start.checked_add(size).and_then(|end| mem.get(start..end)) {
        // SAFETY: slice points into live guest memory and sink only reads `size` bytes.
        unsafe { sink(user_data, slice.as_ptr().cast::<c_char>(), size) };
    }
}

pub(super) fn define_host_callbacks(
    linker: &mut Linker<HostState>,
    callbacks: &RawHostCallbacks,
    needed_imports: Option<&HashSet<String>>,
) -> Result<(), String> {
    let is_needed = |name: &str| match needed_imports {
        None => true,
        Some(set) => set.contains(name),
    };

    if callbacks.native_read.is_some() && is_needed("host_native_read") {
        linker
            .func_wrap(
                "env",
                "host_native_read",
                |caller: Caller<'_, HostState>| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .native_read
                        .ok_or_else(|| wasmtime::format_err!("invalid native_read callback"))?;
                    let mut val = 0i32;
                    // SAFETY: host callback pointer and user_data are valid for this call.
                    let ok = unsafe { func(cb.user_data, &mut val) };
                    if !ok {
                        wasmtime::bail!("native_read cancelled or failed");
                    }
                    Ok(val)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.wait_ms.is_some() && is_needed("host_wait_ms") {
        linker
            .func_wrap(
                "env",
                "host_wait_ms",
                |caller: Caller<'_, HostState>, ms: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .wait_ms
                        .ok_or_else(|| wasmtime::format_err!("invalid wait_ms callback"))?;
                    // SAFETY: host callback pointer and user_data are valid for this call.
                    let ok = unsafe { func(cb.user_data, ms) };
                    if !ok {
                        wasmtime::bail!("wait_ms cancelled");
                    }
                    Ok(0)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.log_msg.is_some() && is_needed("host_log") {
        linker
            .func_wrap(
                "env",
                "host_log",
                |mut caller: Caller<'_, HostState>, ptr: i32, len: i32| {
                    let sink = caller.data().callbacks().log_msg;
                    dispatch_log_span(&mut caller, ptr, len, sink);
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.read_global_i32.is_some() && is_needed("host_read_global_i32") {
        linker
            .func_wrap(
                "env",
                "host_read_global_i32",
                |caller: Caller<'_, HostState>, form_id: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .read_global_i32
                        .ok_or_else(|| wasmtime::format_err!("invalid read_global_i32 callback"))?;
                    let mut val = 0i32;
                    let ok = unsafe { func(cb.user_data, form_id as u32, &mut val) };
                    if !ok {
                        wasmtime::bail!("read_global_i32 failed");
                    }
                    Ok(val)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.notify.is_some() && is_needed("host_notify") {
        linker
            .func_wrap(
                "env",
                "host_notify",
                |mut caller: Caller<'_, HostState>, ptr: i32, len: i32| {
                    let sink = caller.data().callbacks().notify;
                    dispatch_log_span(&mut caller, ptr, len, sink);
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.get_actor_value.is_some() && is_needed("host_get_actor_value") {
        linker
            .func_wrap(
                "env",
                "host_get_actor_value",
                |caller: Caller<'_, HostState>,
                 form_id: i32,
                 av_index: i32|
                 -> wasmtime::Result<f32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .get_actor_value
                        .ok_or_else(|| wasmtime::format_err!("invalid get_actor_value callback"))?;
                    let mut val = 0.0f32;
                    let ok =
                        unsafe { func(cb.user_data, form_id as u32, av_index as u32, &mut val) };
                    if !ok {
                        wasmtime::bail!("get_actor_value failed");
                    }
                    Ok(val)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.get_ref_pos_z.is_some() && is_needed("host_get_ref_pos_z") {
        linker
            .func_wrap(
                "env",
                "host_get_ref_pos_z",
                |caller: Caller<'_, HostState>, form_id: i32| -> wasmtime::Result<f32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .get_ref_pos_z
                        .ok_or_else(|| wasmtime::format_err!("invalid get_ref_pos_z callback"))?;
                    let mut val = 0.0f32;
                    let ok = unsafe { func(cb.user_data, form_id as u32, &mut val) };
                    if !ok {
                        wasmtime::bail!("get_ref_pos_z failed");
                    }
                    Ok(val)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.get_self_form_id.is_some() && is_needed("host_self_form_id") {
        linker
            .func_wrap(
                "env",
                "host_self_form_id",
                |caller: Caller<'_, HostState>| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb.get_self_form_id.ok_or_else(|| {
                        wasmtime::format_err!("invalid get_self_form_id callback")
                    })?;
                    let mut form_id = 0u32;
                    let ok = unsafe { func(cb.user_data, &mut form_id) };
                    if !ok {
                        wasmtime::bail!("get_self_form_id failed");
                    }
                    Ok(form_id as i32)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.read_global_f32.is_some() && is_needed("host_read_global_f32") {
        linker
            .func_wrap(
                "env",
                "host_read_global_f32",
                |caller: Caller<'_, HostState>, form_id: i32| -> wasmtime::Result<f32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .read_global_f32
                        .ok_or_else(|| wasmtime::format_err!("invalid read_global_f32 callback"))?;
                    let mut val = 0.0f32;
                    let ok = unsafe { func(cb.user_data, form_id as u32, &mut val) };
                    if !ok {
                        wasmtime::bail!("read_global_f32 failed");
                    }
                    Ok(val)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.get_quest_stage.is_some() && is_needed("host_get_quest_stage") {
        linker
            .func_wrap(
                "env",
                "host_get_quest_stage",
                |caller: Caller<'_, HostState>, form_id: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .get_quest_stage
                        .ok_or_else(|| wasmtime::format_err!("invalid get_quest_stage callback"))?;
                    let mut stage = 0i32;
                    let ok = unsafe { func(cb.user_data, form_id as u32, &mut stage) };
                    if !ok {
                        wasmtime::bail!("get_quest_stage failed");
                    }
                    Ok(stage)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.is_quest_stage_done.is_some() && is_needed("host_is_quest_stage_done") {
        linker
            .func_wrap(
                "env",
                "host_is_quest_stage_done",
                |caller: Caller<'_, HostState>,
                 form_id: i32,
                 stage: i32|
                 -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb.is_quest_stage_done.ok_or_else(|| {
                        wasmtime::format_err!("invalid is_quest_stage_done callback")
                    })?;
                    let mut done = false;
                    let ok = unsafe { func(cb.user_data, form_id as u32, stage, &mut done) };
                    if !ok {
                        wasmtime::bail!("is_quest_stage_done failed");
                    }
                    Ok(i32::from(done))
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.get_member_form_id.is_some() && is_needed("host_member_form_id") {
        linker
            .func_wrap(
                "env",
                "host_member_form_id",
                |caller: Caller<'_, HostState>, member_index: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb.get_member_form_id.ok_or_else(|| {
                        wasmtime::format_err!("invalid get_member_form_id callback")
                    })?;
                    let mut form_id = 0u32;
                    let ok = unsafe { func(cb.user_data, member_index as u32, &mut form_id) };
                    if !ok {
                        wasmtime::bail!("get_member_form_id failed");
                    }
                    Ok(form_id as i32)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.is_quest_completed.is_some() && is_needed("host_is_quest_completed") {
        linker
            .func_wrap(
                "env",
                "host_is_quest_completed",
                |caller: Caller<'_, HostState>, form_id: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb.is_quest_completed.ok_or_else(|| {
                        wasmtime::format_err!("invalid is_quest_completed callback")
                    })?;
                    let mut completed = false;
                    let ok = unsafe { func(cb.user_data, form_id as u32, &mut completed) };
                    if !ok {
                        wasmtime::bail!("is_quest_completed failed");
                    }
                    Ok(i32::from(completed))
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.is_actor_on_mount.is_some() && is_needed("host_is_actor_on_mount") {
        linker
            .func_wrap(
                "env",
                "host_is_actor_on_mount",
                |caller: Caller<'_, HostState>, form_id: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb.is_actor_on_mount.ok_or_else(|| {
                        wasmtime::format_err!("invalid is_actor_on_mount callback")
                    })?;
                    let mut on_mount = false;
                    let ok = unsafe { func(cb.user_data, form_id as u32, &mut on_mount) };
                    if !ok {
                        wasmtime::bail!("is_actor_on_mount failed");
                    }
                    Ok(i32::from(on_mount))
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.read_member_i32.is_some() && is_needed("host_read_member_i32") {
        linker
            .func_wrap(
                "env",
                "host_read_member_i32",
                |caller: Caller<'_, HostState>, member_index: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .read_member_i32
                        .ok_or_else(|| wasmtime::format_err!("invalid read_member_i32 callback"))?;
                    let mut val = 0i32;
                    let ok = unsafe { func(cb.user_data, member_index as u32, &mut val) };
                    if !ok {
                        wasmtime::bail!("read_member_i32 failed");
                    }
                    Ok(val)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.read_member_f32.is_some() && is_needed("host_read_member_f32") {
        linker
            .func_wrap(
                "env",
                "host_read_member_f32",
                |caller: Caller<'_, HostState>, member_index: i32| -> wasmtime::Result<f32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .read_member_f32
                        .ok_or_else(|| wasmtime::format_err!("invalid read_member_f32 callback"))?;
                    let mut val = 0.0f32;
                    let ok = unsafe { func(cb.user_data, member_index as u32, &mut val) };
                    if !ok {
                        wasmtime::bail!("read_member_f32 failed");
                    }
                    Ok(val)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    // Wasm imports for scalar member writes pass `(value, member_index)`.
    if callbacks.write_member_i32.is_some() && is_needed("host_write_member_i32") {
        linker
            .func_wrap(
                "env",
                "host_write_member_i32",
                |caller: Caller<'_, HostState>,
                 value: i32,
                 member_index: i32|
                 -> wasmtime::Result<()> {
                    let cb = caller.data().callbacks();
                    let func = cb.write_member_i32.ok_or_else(|| {
                        wasmtime::format_err!("invalid write_member_i32 callback")
                    })?;
                    let ok = unsafe { func(cb.user_data, member_index as u32, value) };
                    if !ok {
                        wasmtime::bail!("write_member_i32 failed");
                    }
                    Ok(())
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.write_member_f32.is_some() && is_needed("host_write_member_f32") {
        linker
            .func_wrap(
                "env",
                "host_write_member_f32",
                |caller: Caller<'_, HostState>,
                 value: f32,
                 member_index: i32|
                 -> wasmtime::Result<()> {
                    let cb = caller.data().callbacks();
                    let func = cb.write_member_f32.ok_or_else(|| {
                        wasmtime::format_err!("invalid write_member_f32 callback")
                    })?;
                    let ok = unsafe { func(cb.user_data, member_index as u32, value) };
                    if !ok {
                        wasmtime::bail!("write_member_f32 failed");
                    }
                    Ok(())
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.prop_get_i32.is_some() && is_needed("host_prop_get_i32") {
        linker
            .func_wrap(
                "env",
                "host_prop_get_i32",
                |caller: Caller<'_, HostState>,
                 obj_form_id: i32,
                 prop_hash: i32|
                 -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .prop_get_i32
                        .ok_or_else(|| wasmtime::format_err!("invalid prop_get_i32 callback"))?;
                    let mut val = 0i32;
                    let ok = unsafe {
                        func(cb.user_data, obj_form_id as u32, prop_hash as u32, &mut val)
                    };
                    if !ok {
                        wasmtime::bail!("prop_get_i32 failed");
                    }
                    Ok(val)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.prop_get_f32.is_some() && is_needed("host_prop_get_f32") {
        linker
            .func_wrap(
                "env",
                "host_prop_get_f32",
                |caller: Caller<'_, HostState>,
                 obj_form_id: i32,
                 prop_hash: i32|
                 -> wasmtime::Result<f32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .prop_get_f32
                        .ok_or_else(|| wasmtime::format_err!("invalid prop_get_f32 callback"))?;
                    let mut val = 0.0f32;
                    let ok = unsafe {
                        func(cb.user_data, obj_form_id as u32, prop_hash as u32, &mut val)
                    };
                    if !ok {
                        wasmtime::bail!("prop_get_f32 failed");
                    }
                    Ok(val)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.start_quest.is_some() && is_needed("host_start_quest") {
        linker
            .func_wrap(
                "env",
                "host_start_quest",
                |caller: Caller<'_, HostState>, form_id: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .start_quest
                        .ok_or_else(|| wasmtime::format_err!("invalid start_quest callback"))?;
                    let mut started = false;
                    let ok = unsafe { func(cb.user_data, form_id as u32, &mut started) };
                    if !ok {
                        wasmtime::bail!("start_quest failed");
                    }
                    Ok(i32::from(started))
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if (callbacks.call_native_static.is_some() || callbacks.call_native_static_str.is_some())
        && is_needed("host_call_native_static")
    {
        linker
            .func_wrap(
                "env",
                "host_call_native_static",
                |mut caller: Caller<'_, HostState>,
                 cls_ptr: i32,
                 cls_len: i32,
                 fn_ptr: i32,
                 fn_len: i32,
                 args_ptr: i32,
                 arg_count: i32,
                 ret_kind_raw: i32|
                 -> wasmtime::Result<i32> {
                    let memory = guest_memory(&mut caller, "call_native_static")?;
                    let cb = *caller.data().callbacks();
                    let ret_kind = ScalarKind::from_raw(ret_kind_raw as u32)
                        .ok_or_else(|| wasmtime::format_err!("invalid call_native_static kind"))?;

                    if ret_kind == ScalarKind::String {
                        let func = cb.call_native_static_str.ok_or_else(|| {
                            wasmtime::format_err!("missing call_native_static_str callback")
                        })?;
                        let mut buf = [0u8; 4096];
                        let mut out_len = 0usize;
                        let ok = {
                            let mem = memory.data(&caller);
                            let Some((c_ptr, c_len)) =
                                decode_guest_span(mem, cls_ptr as u32, cls_len as u32)
                            else {
                                wasmtime::bail!("invalid call_native_static memory bounds");
                            };
                            let Some((f_ptr, f_len)) =
                                decode_guest_span(mem, fn_ptr as u32, fn_len as u32)
                            else {
                                wasmtime::bail!("invalid call_native_static memory bounds");
                            };
                            let Some(native_args) =
                                decode_native_args(mem, args_ptr as u32, arg_count as u32)
                            else {
                                wasmtime::bail!("invalid call_native_static memory bounds");
                            };
                            unsafe {
                                func(
                                    cb.user_data,
                                    c_ptr,
                                    c_len,
                                    f_ptr,
                                    f_len,
                                    native_args.as_ptr(),
                                    native_args.len(),
                                    buf.as_mut_ptr().cast::<c_char>(),
                                    buf.len(),
                                    &mut out_len,
                                )
                            }
                        };
                        if !ok || out_len > buf.len() {
                            wasmtime::bail!("call_native_static_str failed");
                        }
                        return alloc_guest_string(&mut caller, &buf[..out_len]);
                    }

                    let func = cb.call_native_static.ok_or_else(|| {
                        wasmtime::format_err!("missing call_native_static callback")
                    })?;
                    let mut out_bits = 0u32;
                    let ok = {
                        let mem = memory.data(&caller);
                        let Some((c_ptr, c_len)) =
                            decode_guest_span(mem, cls_ptr as u32, cls_len as u32)
                        else {
                            wasmtime::bail!("invalid call_native_static memory bounds");
                        };
                        let Some((f_ptr, f_len)) =
                            decode_guest_span(mem, fn_ptr as u32, fn_len as u32)
                        else {
                            wasmtime::bail!("invalid call_native_static memory bounds");
                        };
                        let Some(native_args) =
                            decode_native_args(mem, args_ptr as u32, arg_count as u32)
                        else {
                            wasmtime::bail!("invalid call_native_static memory bounds");
                        };
                        unsafe {
                            func(
                                cb.user_data,
                                c_ptr,
                                c_len,
                                f_ptr,
                                f_len,
                                native_args.as_ptr(),
                                native_args.len(),
                                ret_kind as u32,
                                &mut out_bits,
                            )
                        }
                    };
                    if !ok {
                        wasmtime::bail!("call_native_static failed");
                    }
                    Ok(out_bits as i32)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if (callbacks.call_native_method.is_some() || callbacks.call_native_method_str.is_some())
        && is_needed("host_call_native_method")
    {
        linker
            .func_wrap(
                "env",
                "host_call_native_method",
                |mut caller: Caller<'_, HostState>,
                 receiver_kind: i32,
                 member_index: i32,
                 fn_ptr: i32,
                 fn_len: i32,
                 args_ptr: i32,
                 arg_count: i32,
                 ret_kind_raw: i32|
                 -> wasmtime::Result<i32> {
                    let memory = guest_memory(&mut caller, "call_native_method")?;
                    let cb = *caller.data().callbacks();
                    let ret_kind = ScalarKind::from_raw(ret_kind_raw as u32)
                        .ok_or_else(|| wasmtime::format_err!("invalid call_native_method kind"))?;

                    if ret_kind == ScalarKind::String {
                        let func = cb.call_native_method_str.ok_or_else(|| {
                            wasmtime::format_err!("missing call_native_method_str callback")
                        })?;
                        let mut buf = [0u8; 4096];
                        let mut out_len = 0usize;
                        let ok = {
                            let mem = memory.data(&caller);
                            let Some((f_ptr, f_len)) =
                                decode_guest_span(mem, fn_ptr as u32, fn_len as u32)
                            else {
                                wasmtime::bail!("invalid call_native_method memory bounds");
                            };
                            let Some(native_args) =
                                decode_native_args(mem, args_ptr as u32, arg_count as u32)
                            else {
                                wasmtime::bail!("invalid call_native_method memory bounds");
                            };
                            unsafe {
                                func(
                                    cb.user_data,
                                    receiver_kind,
                                    member_index as u32,
                                    f_ptr,
                                    f_len,
                                    native_args.as_ptr(),
                                    native_args.len(),
                                    buf.as_mut_ptr().cast::<c_char>(),
                                    buf.len(),
                                    &mut out_len,
                                )
                            }
                        };
                        if !ok || out_len > buf.len() {
                            wasmtime::bail!("call_native_method_str failed");
                        }
                        return alloc_guest_string(&mut caller, &buf[..out_len]);
                    }

                    let func = cb.call_native_method.ok_or_else(|| {
                        wasmtime::format_err!("missing call_native_method callback")
                    })?;
                    let mut out_bits = 0u32;
                    let ok = {
                        let mem = memory.data(&caller);
                        let Some((f_ptr, f_len)) =
                            decode_guest_span(mem, fn_ptr as u32, fn_len as u32)
                        else {
                            wasmtime::bail!("invalid call_native_method memory bounds");
                        };
                        let Some(native_args) =
                            decode_native_args(mem, args_ptr as u32, arg_count as u32)
                        else {
                            wasmtime::bail!("invalid call_native_method memory bounds");
                        };
                        unsafe {
                            func(
                                cb.user_data,
                                receiver_kind,
                                member_index as u32,
                                f_ptr,
                                f_len,
                                native_args.as_ptr(),
                                native_args.len(),
                                ret_kind as u32,
                                &mut out_bits,
                            )
                        }
                    };
                    if !ok {
                        wasmtime::bail!("call_native_method failed");
                    }
                    Ok(out_bits as i32)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if is_needed("host_str_eq") {
        linker
            .func_wrap(
                "env",
                "host_str_eq",
                |mut caller: Caller<'_, HostState>, h0: i32, h1: i32| -> wasmtime::Result<i32> {
                    let memory = guest_memory(&mut caller, "host_str_eq")?;
                    let mem = memory.data(&caller);
                    let s0 = unpack_packed_string(mem, h0).map_err(|_| {
                        wasmtime::format_err!("invalid string handle in host_str_eq")
                    })?;
                    let s1 = unpack_packed_string(mem, h1).map_err(|_| {
                        wasmtime::format_err!("invalid string handle in host_str_eq")
                    })?;
                    Ok(i32::from(s0.eq_ignore_ascii_case(s1)))
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if is_needed("host_strcat") {
        linker
            .func_wrap(
                "env",
                "host_strcat",
                |mut caller: Caller<'_, HostState>, h0: i32, h1: i32| -> wasmtime::Result<i32> {
                    let memory = guest_memory(&mut caller, "host_strcat")?;
                    let combined = {
                        let mem = memory.data(&caller);
                        let s0 = unpack_packed_string(mem, h0).map_err(|_| {
                            wasmtime::format_err!("invalid string handle in host_strcat")
                        })?;
                        let s1 = unpack_packed_string(mem, h1).map_err(|_| {
                            wasmtime::format_err!("invalid string handle in host_strcat")
                        })?;
                        let mut out = Vec::with_capacity(s0.len() + s1.len());
                        out.extend_from_slice(s0);
                        out.extend_from_slice(s1);
                        out
                    };
                    alloc_guest_string(&mut caller, &combined)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if is_needed("host_i32_to_str") {
        linker
            .func_wrap(
                "env",
                "host_i32_to_str",
                |mut caller: Caller<'_, HostState>, value: i32| -> wasmtime::Result<i32> {
                    let text = value.to_string();
                    alloc_guest_string(&mut caller, text.as_bytes())
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if is_needed("host_f32_to_str") {
        linker
            .func_wrap(
                "env",
                "host_f32_to_str",
                |mut caller: Caller<'_, HostState>, value: f32| -> wasmtime::Result<i32> {
                    let text = format!("{:.6}", f64::from(value));
                    alloc_guest_string(&mut caller, text.as_bytes())
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if is_needed("host_bool_to_str") {
        linker
            .func_wrap(
                "env",
                "host_bool_to_str",
                |mut caller: Caller<'_, HostState>, value: i32| -> wasmtime::Result<i32> {
                    let text: &[u8] = if value != 0 { b"True" } else { b"False" };
                    alloc_guest_string(&mut caller, text)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if is_needed("host_none_to_str") {
        linker
            .func_wrap(
                "env",
                "host_none_to_str",
                |mut caller: Caller<'_, HostState>| -> wasmtime::Result<i32> {
                    alloc_guest_string(&mut caller, b"None")
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if is_needed("host_str_to_i32") {
        linker
            .func_wrap(
                "env",
                "host_str_to_i32",
                |mut caller: Caller<'_, HostState>, handle: i32| -> wasmtime::Result<i32> {
                    let memory = guest_memory(&mut caller, "host_str_to_i32")?;
                    let mem = memory.data(&caller);
                    let bytes = unpack_packed_string(mem, handle).map_err(|_| {
                        wasmtime::format_err!("invalid string handle in host_str_to_i32")
                    })?;
                    Ok(parse_papyrus_int(bytes))
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if is_needed("host_str_to_f32") {
        linker
            .func_wrap(
                "env",
                "host_str_to_f32",
                |mut caller: Caller<'_, HostState>, handle: i32| -> wasmtime::Result<f32> {
                    let memory = guest_memory(&mut caller, "host_str_to_f32")?;
                    let mem = memory.data(&caller);
                    let bytes = unpack_packed_string(mem, handle).map_err(|_| {
                        wasmtime::format_err!("invalid string handle in host_str_to_f32")
                    })?;
                    Ok(parse_papyrus_float(bytes))
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if is_needed("host_array_eq") {
        linker
            .func_wrap(
                "env",
                "host_array_eq",
                |caller: Caller<'_, HostState>, h0: i32, h1: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    if let Some(func) = cb.array_eq {
                        let mut equal = false;
                        let ok = unsafe { func(cb.user_data, h0, h1, &mut equal) };
                        if !ok {
                            wasmtime::bail!("array_eq failed");
                        }
                        Ok(i32::from(equal))
                    } else {
                        Ok(i32::from(h0 == h1))
                    }
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.prop_get_str.is_some() && is_needed("host_prop_get_str") {
        linker
            .func_wrap(
                "env",
                "host_prop_get_str",
                |mut caller: Caller<'_, HostState>,
                 obj_form_id: i32,
                 prop_hash: i32|
                 -> wasmtime::Result<i32> {
                    let cb = *caller.data().callbacks();
                    let func = cb
                        .prop_get_str
                        .ok_or_else(|| wasmtime::format_err!("invalid prop_get_str callback"))?;
                    let mut buf = [0u8; 4096];
                    let mut len = 0usize;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            obj_form_id as u32,
                            prop_hash as u32,
                            buf.as_mut_ptr().cast::<c_char>(),
                            buf.len(),
                            &mut len,
                        )
                    };
                    if !ok || len > buf.len() {
                        wasmtime::bail!("prop_get_str failed");
                    }
                    alloc_guest_string(&mut caller, &buf[..len])
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.read_member_str.is_some() && is_needed("host_read_member_str") {
        linker
            .func_wrap(
                "env",
                "host_read_member_str",
                |mut caller: Caller<'_, HostState>, member_index: i32| -> wasmtime::Result<i32> {
                    let cb = *caller.data().callbacks();
                    let func = cb
                        .read_member_str
                        .ok_or_else(|| wasmtime::format_err!("invalid read_member_str callback"))?;
                    let mut buf = [0u8; 4096];
                    let mut len = 0usize;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            member_index as u32,
                            buf.as_mut_ptr().cast::<c_char>(),
                            buf.len(),
                            &mut len,
                        )
                    };
                    if !ok || len > buf.len() {
                        wasmtime::bail!("read_member_str failed");
                    }
                    alloc_guest_string(&mut caller, &buf[..len])
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.array_create.is_some() && is_needed("host_array_create") {
        linker
            .func_wrap(
                "env",
                "host_array_create",
                |caller: Caller<'_, HostState>,
                 elem_raw_type: i32,
                 length: i32|
                 -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .array_create
                        .ok_or_else(|| wasmtime::format_err!("invalid array_create callback"))?;
                    let mut handle = 0i32;
                    let ok =
                        unsafe { func(cb.user_data, elem_raw_type as u32, length, &mut handle) };
                    if !ok {
                        wasmtime::bail!("array_create failed");
                    }
                    Ok(handle)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.array_length.is_some() && is_needed("host_array_length") {
        linker
            .func_wrap(
                "env",
                "host_array_length",
                |caller: Caller<'_, HostState>, array_handle: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .array_length
                        .ok_or_else(|| wasmtime::format_err!("invalid array_length callback"))?;
                    let mut len = 0i32;
                    let ok = unsafe { func(cb.user_data, array_handle, &mut len) };
                    if !ok {
                        wasmtime::bail!("array_length failed");
                    }
                    Ok(len)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.array_get.is_some() && is_needed("host_array_get_i32") {
        linker
            .func_wrap(
                "env",
                "host_array_get_i32",
                |caller: Caller<'_, HostState>,
                 array_handle: i32,
                 index: i32,
                 elem_kind_raw: i32|
                 -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .array_get
                        .ok_or_else(|| wasmtime::format_err!("invalid array_get callback"))?;
                    let elem_kind = ScalarKind::from_raw(elem_kind_raw as u32)
                        .ok_or_else(|| wasmtime::format_err!("invalid array_get callback"))?;
                    let mut bits = 0u32;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            array_handle,
                            index,
                            elem_kind as u32,
                            &mut bits,
                        )
                    };
                    if !ok {
                        wasmtime::bail!("array_get failed");
                    }
                    Ok(bits as i32)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.array_get_str.is_some() && is_needed("host_array_get_str") {
        linker
            .func_wrap(
                "env",
                "host_array_get_str",
                |mut caller: Caller<'_, HostState>,
                 array_handle: i32,
                 index: i32|
                 -> wasmtime::Result<i32> {
                    let cb = *caller.data().callbacks();
                    let func = cb
                        .array_get_str
                        .ok_or_else(|| wasmtime::format_err!("invalid array_get_str callback"))?;
                    let mut buf = [0u8; 4096];
                    let mut len = 0usize;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            array_handle,
                            index,
                            buf.as_mut_ptr().cast::<c_char>(),
                            buf.len(),
                            &mut len,
                        )
                    };
                    if !ok || len > buf.len() {
                        wasmtime::bail!("array_get_str failed");
                    }
                    alloc_guest_string(&mut caller, &buf[..len])
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.array_set.is_some() && is_needed("host_array_set_i32") {
        linker
            .func_wrap(
                "env",
                "host_array_set_i32",
                |caller: Caller<'_, HostState>,
                 array_handle: i32,
                 index: i32,
                 elem_kind_raw: i32,
                 raw_bits: i32|
                 -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .array_set
                        .ok_or_else(|| wasmtime::format_err!("invalid array_set callback"))?;
                    let elem_kind = ScalarKind::from_raw(elem_kind_raw as u32)
                        .ok_or_else(|| wasmtime::format_err!("invalid array_set callback"))?;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            array_handle,
                            index,
                            elem_kind as u32,
                            raw_bits as u32,
                        )
                    };
                    if !ok {
                        wasmtime::bail!("array_set failed");
                    }
                    Ok(1)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.array_set_str.is_some() && is_needed("host_array_set_str") {
        linker
            .func_wrap(
                "env",
                "host_array_set_str",
                |mut caller: Caller<'_, HostState>,
                 array_handle: i32,
                 index: i32,
                 str_ptr: i32,
                 str_len: i32|
                 -> wasmtime::Result<i32> {
                    let memory = guest_memory(&mut caller, "array_set_str")?;
                    let cb = *caller.data().callbacks();
                    let func = cb
                        .array_set_str
                        .ok_or_else(|| wasmtime::format_err!("invalid array_set_str callback"))?;
                    let mem = memory.data(&caller);
                    let Some((ptr, len)) = decode_guest_span(mem, str_ptr as u32, str_len as u32)
                    else {
                        wasmtime::bail!("array_set_str failed");
                    };
                    let ok = unsafe { func(cb.user_data, array_handle, index, ptr, len) };
                    if !ok {
                        wasmtime::bail!("array_set_str failed");
                    }
                    Ok(1)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.array_find.is_some() && is_needed("host_array_find") {
        linker
            .func_wrap(
                "env",
                "host_array_find",
                |caller: Caller<'_, HostState>,
                 array_handle: i32,
                 elem_kind_raw: i32,
                 raw_bits: i32,
                 start_index: i32,
                 reverse: i32|
                 -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .array_find
                        .ok_or_else(|| wasmtime::format_err!("invalid array_find callback"))?;
                    let elem_kind = ScalarKind::from_raw(elem_kind_raw as u32)
                        .ok_or_else(|| wasmtime::format_err!("invalid array_find callback"))?;
                    let mut found = -1i32;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            array_handle,
                            elem_kind as u32,
                            raw_bits as u32,
                            start_index,
                            reverse != 0,
                            &mut found,
                        )
                    };
                    if !ok {
                        wasmtime::bail!("array_find failed");
                    }
                    Ok(found)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.array_find_str.is_some() && is_needed("host_array_find_str") {
        linker
            .func_wrap(
                "env",
                "host_array_find_str",
                |mut caller: Caller<'_, HostState>,
                 array_handle: i32,
                 str_ptr: i32,
                 str_len: i32,
                 start_index: i32,
                 reverse: i32|
                 -> wasmtime::Result<i32> {
                    let memory = guest_memory(&mut caller, "array_find_str")?;
                    let cb = *caller.data().callbacks();
                    let func = cb
                        .array_find_str
                        .ok_or_else(|| wasmtime::format_err!("invalid array_find_str callback"))?;
                    let mem = memory.data(&caller);
                    let Some((ptr, len)) = decode_guest_span(mem, str_ptr as u32, str_len as u32)
                    else {
                        wasmtime::bail!("array_find_str failed");
                    };
                    let mut found = -1i32;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            array_handle,
                            ptr,
                            len,
                            start_index,
                            reverse != 0,
                            &mut found,
                        )
                    };
                    if !ok {
                        wasmtime::bail!("array_find_str failed");
                    }
                    Ok(found)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.obj_to_str.is_some() && is_needed("host_obj_to_str") {
        linker
            .func_wrap(
                "env",
                "host_obj_to_str",
                |mut caller: Caller<'_, HostState>, obj_handle: i32| -> wasmtime::Result<i32> {
                    let cb = *caller.data().callbacks();
                    let func = cb
                        .obj_to_str
                        .ok_or_else(|| wasmtime::format_err!("invalid obj_to_str callback"))?;
                    let mut buf = [0u8; 1024];
                    let mut len = 0usize;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            obj_handle,
                            buf.as_mut_ptr().cast::<c_char>(),
                            buf.len(),
                            &mut len,
                        )
                    };
                    if !ok || len > buf.len() {
                        wasmtime::bail!("obj_to_str failed");
                    }
                    alloc_guest_string(&mut caller, &buf[..len])
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.obj_cast.is_some() && is_needed("host_obj_cast") {
        linker
            .func_wrap(
                "env",
                "host_obj_cast",
                |mut caller: Caller<'_, HostState>,
                 obj_handle: i32,
                 type_ptr: i32,
                 type_len: i32|
                 -> wasmtime::Result<i32> {
                    let memory = guest_memory(&mut caller, "obj_cast")?;
                    let cb = *caller.data().callbacks();
                    let func = cb
                        .obj_cast
                        .ok_or_else(|| wasmtime::format_err!("invalid obj_cast callback"))?;
                    let mem = memory.data(&caller);
                    let Some((ptr, len)) = decode_guest_span(mem, type_ptr as u32, type_len as u32)
                    else {
                        wasmtime::bail!("obj_cast failed");
                    };
                    let mut out_handle = 0i32;
                    let ok = unsafe { func(cb.user_data, obj_handle, ptr, len, &mut out_handle) };
                    if !ok {
                        wasmtime::bail!("obj_cast failed");
                    }
                    Ok(out_handle)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.read_member_obj.is_some() && is_needed("host_read_member_obj") {
        linker
            .func_wrap(
                "env",
                "host_read_member_obj",
                |caller: Caller<'_, HostState>, member_index: i32| -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .read_member_obj
                        .ok_or_else(|| wasmtime::format_err!("invalid read_member_obj callback"))?;
                    let mut handle = 0i32;
                    let ok = unsafe { func(cb.user_data, member_index as u32, &mut handle) };
                    if !ok {
                        wasmtime::bail!("read_member_obj failed");
                    }
                    Ok(handle)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.write_member_obj.is_some() && is_needed("host_write_member_obj") {
        linker
            .func_wrap(
                "env",
                "host_write_member_obj",
                |caller: Caller<'_, HostState>,
                 member_index: i32,
                 obj_handle: i32|
                 -> wasmtime::Result<()> {
                    let cb = caller.data().callbacks();
                    let func = cb.write_member_obj.ok_or_else(|| {
                        wasmtime::format_err!("invalid write_member_obj callback")
                    })?;
                    let ok = unsafe { func(cb.user_data, member_index as u32, obj_handle) };
                    if !ok {
                        wasmtime::bail!("write_member_obj failed");
                    }
                    Ok(())
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.write_member_arr.is_some() && is_needed("host_write_member_arr") {
        linker
            .func_wrap(
                "env",
                "host_write_member_arr",
                |caller: Caller<'_, HostState>,
                 member_index: i32,
                 arr_handle: i32|
                 -> wasmtime::Result<()> {
                    let cb = caller.data().callbacks();
                    let func = cb.write_member_arr.ok_or_else(|| {
                        wasmtime::format_err!("invalid write_member_arr callback")
                    })?;
                    let ok = unsafe { func(cb.user_data, member_index as u32, arr_handle) };
                    if !ok {
                        wasmtime::bail!("write_member_arr failed");
                    }
                    Ok(())
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.write_member_str.is_some() && is_needed("host_write_member_str") {
        linker
            .func_wrap(
                "env",
                "host_write_member_str",
                |mut caller: Caller<'_, HostState>,
                 member_index: i32,
                 packed_handle: i32|
                 -> wasmtime::Result<()> {
                    let memory = guest_memory(&mut caller, "write_member_str")?;
                    let cb = *caller.data().callbacks();
                    let func = cb.write_member_str.ok_or_else(|| {
                        wasmtime::format_err!("invalid write_member_str callback")
                    })?;
                    let mem = memory.data(&caller);
                    let slice = unpack_packed_string(mem, packed_handle)
                        .map_err(|_| wasmtime::format_err!("write_member_str failed"))?;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            member_index as u32,
                            slice.as_ptr().cast::<c_char>(),
                            slice.len(),
                        )
                    };
                    if !ok {
                        wasmtime::bail!("write_member_str failed");
                    }
                    Ok(())
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.prop_get_obj.is_some() && is_needed("host_prop_get_obj") {
        linker
            .func_wrap(
                "env",
                "host_prop_get_obj",
                |caller: Caller<'_, HostState>,
                 obj_handle: i32,
                 prop_hash: i32|
                 -> wasmtime::Result<i32> {
                    let cb = caller.data().callbacks();
                    let func = cb
                        .prop_get_obj
                        .ok_or_else(|| wasmtime::format_err!("invalid prop_get_obj callback"))?;
                    let mut out_handle = 0i32;
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            obj_handle as u32,
                            prop_hash as u32,
                            &mut out_handle,
                        )
                    };
                    if !ok {
                        wasmtime::bail!("prop_get_obj failed");
                    }
                    Ok(out_handle)
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.prop_set.is_some() && is_needed("host_prop_set") {
        linker
            .func_wrap(
                "env",
                "host_prop_set",
                |mut caller: Caller<'_, HostState>,
                 obj_handle: i32,
                 prop_ptr: i32,
                 prop_len: i32,
                 val_kind_raw: i32,
                 raw_or_str_ptr: i32,
                 str_len: i32|
                 -> wasmtime::Result<()> {
                    let memory = guest_memory(&mut caller, "prop_set")?;
                    let cb = *caller.data().callbacks();
                    let func = cb
                        .prop_set
                        .ok_or_else(|| wasmtime::format_err!("invalid prop_set callback"))?;
                    let val_kind = ScalarKind::from_raw(val_kind_raw as u32)
                        .ok_or_else(|| wasmtime::format_err!("invalid prop_set callback"))?;
                    let mem = memory.data(&caller);
                    let Some((p_ptr, p_len)) =
                        decode_guest_span(mem, prop_ptr as u32, prop_len as u32)
                    else {
                        wasmtime::bail!("prop_set failed");
                    };
                    let (s_ptr, s_len) = if val_kind == ScalarKind::String {
                        let Some(span) =
                            decode_guest_span(mem, raw_or_str_ptr as u32, str_len as u32)
                        else {
                            wasmtime::bail!("prop_set failed");
                        };
                        span
                    } else {
                        (std::ptr::null(), 0)
                    };
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            obj_handle,
                            p_ptr,
                            p_len,
                            val_kind as u32,
                            raw_or_str_ptr as u32,
                            s_ptr,
                            s_len,
                        )
                    };
                    if !ok {
                        wasmtime::bail!("prop_set failed");
                    }
                    Ok(())
                },
            )
            .map_err(|err| err.to_string())?;
    }

    if callbacks.suspend_call.is_some() && is_needed("host_suspend_call") {
        linker
            .func_wrap(
                "env",
                "host_suspend_call",
                |mut caller: Caller<'_, HostState>,
                 is_static: i32,
                 receiver_kind: i32,
                 member_or_obj: i32,
                 cls_ptr: i32,
                 cls_len: i32,
                 fn_ptr: i32,
                 fn_len: i32,
                 args_ptr: i32,
                 arg_count: i32,
                 ret_kind_raw: i32,
                 dst_local: i32|
                 -> wasmtime::Result<()> {
                    let memory = guest_memory(&mut caller, "suspend_call")?;
                    let cb = *caller.data().callbacks();
                    let func = cb
                        .suspend_call
                        .ok_or_else(|| wasmtime::format_err!("invalid suspend_call callback"))?;
                    let ret_kind = ScalarKind::from_raw(ret_kind_raw as u32)
                        .ok_or_else(|| wasmtime::format_err!("suspend_call failed"))?;
                    let mem = memory.data(&caller);
                    let Some((c_ptr, c_len)) =
                        decode_guest_span(mem, cls_ptr as u32, cls_len as u32)
                    else {
                        wasmtime::bail!("suspend_call failed");
                    };
                    let Some((f_ptr, f_len)) = decode_guest_span(mem, fn_ptr as u32, fn_len as u32)
                    else {
                        wasmtime::bail!("suspend_call failed");
                    };
                    let Some(native_args) =
                        decode_native_args(mem, args_ptr as u32, arg_count as u32)
                    else {
                        wasmtime::bail!("suspend_call failed");
                    };
                    let ok = unsafe {
                        func(
                            cb.user_data,
                            is_static != 0,
                            receiver_kind,
                            member_or_obj as u32,
                            c_ptr,
                            c_len,
                            f_ptr,
                            f_len,
                            native_args.as_ptr(),
                            native_args.len(),
                            ret_kind as u32,
                            dst_local,
                        )
                    };
                    if !ok {
                        wasmtime::bail!("suspend_call failed");
                    }
                    Ok(())
                },
            )
            .map_err(|err| err.to_string())?;
    }

    Ok(())
}
