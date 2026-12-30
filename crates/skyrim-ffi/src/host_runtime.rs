//! C FFI exports for Rust-owned Wasmtime host execution (`GuestCall` and `PreparedGuest`).
//!
//! Ownership rules:
//! - `HostGuest` and `PreparedHost` handles are allocated by Rust and must be released
//!   once via `skyrim_host_guest_free_v1` / `skyrim_host_prepared_free_v1`.
//! - `PreparedHost` is `Send + Sync`; concurrent calls are safe because each call
//!   creates an isolated Wasmtime `Store`.
//! - `HostBuffer` allocations returned via out-parameters must be released once via
//!   `skyrim_host_buffer_free_v1`.
//! - All panics are caught at the FFI boundary and mapped to error status codes.

use std::panic::{AssertUnwindSafe, catch_unwind};
use wasm_runtime::host::{HostGuest, HostScalar, PreparedHost, RawHostCallbacks, ScalarKind};

/// Rust-owned byte buffer passed back to C++ across the FFI boundary.
#[repr(C)]
pub struct HostBuffer {
    pub ptr: *mut u8,
    pub len: usize,
    pub cap: usize,
}

impl HostBuffer {
    fn from_vec(bytes: Vec<u8>) -> Self {
        let mut boxed = bytes;
        let ptr = boxed.as_mut_ptr();
        let len = boxed.len();
        let cap = boxed.capacity();
        std::mem::forget(boxed);
        Self { ptr, len, cap }
    }

    fn from_string(text: String) -> Self {
        Self::from_vec(text.into_bytes())
    }
}

/// Scalar input value borrowed from C++ for the duration of a call.
#[repr(C)]
pub struct RawScalarArg {
    pub kind: u32,
    pub raw_bits: u32,
    pub str_ptr: *const u8,
    pub str_len: usize,
}

const _: () = assert!(size_of::<RawScalarArg>() == 24);

/// Scalar output value written by Rust for C++ to consume.
#[repr(C)]
pub struct RawScalarResult {
    pub kind: u32,
    pub raw_bits: u32,
    pub str_buf: HostBuffer,
    pub store_ns: u64,
    pub exec_ns: u64,
}

fn write_error(out_err: *mut HostBuffer, message: String) {
    if !out_err.is_null() {
        // SAFETY: caller provides a valid writable HostBuffer slot.
        unsafe {
            *out_err = HostBuffer::from_string(message);
        }
    }
}

unsafe fn decode_scalar_arg(arg: &RawScalarArg) -> Result<HostScalar, String> {
    let kind = ScalarKind::from_raw(arg.kind)
        .ok_or_else(|| format!("Invalid scalar kind {}", arg.kind))?;
    let str_value = if kind == ScalarKind::String && arg.str_len > 0 {
        if arg.str_ptr.is_null() {
            return Err("Null string pointer with non-zero length".to_owned());
        }
        // SAFETY: caller guarantees `str_ptr` is readable for `str_len` bytes during this call.
        unsafe { std::slice::from_raw_parts(arg.str_ptr, arg.str_len) }.to_vec()
    } else {
        Vec::new()
    };

    Ok(HostScalar {
        kind,
        raw_bits: arg.raw_bits,
        str_value,
    })
}

/// # Safety
/// `buffer` must be zero-initialized or returned by a `skyrim_host_*` function and freed at most once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_host_buffer_free_v1(buffer: HostBuffer) {
    if !buffer.ptr.is_null() && buffer.cap > 0 {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: pointer, len and cap originated from `HostBuffer::from_vec`.
            let _ = unsafe { Vec::from_raw_parts(buffer.ptr, buffer.len, buffer.cap) };
        }));
    }
}

/// # Safety
/// `wasm_ptr` must be readable for `wasm_len` bytes. `out_err` may be null or point to an empty `HostBuffer`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_host_guest_new_v1(
    wasm_ptr: *const u8,
    wasm_len: usize,
    out_err: *mut HostBuffer,
) -> *mut HostGuest {
    let result = catch_unwind(AssertUnwindSafe(|| {
        if wasm_ptr.is_null() && wasm_len > 0 {
            return Err("Null module pointer".to_owned());
        }
        // SAFETY: caller lends readable Wasm bytes for the duration of this call.
        let bytes = if wasm_len == 0 {
            &[]
        } else {
            unsafe { std::slice::from_raw_parts(wasm_ptr, wasm_len) }
        };
        HostGuest::new(bytes)
    }));

    match result {
        Ok(Ok(guest)) => Box::into_raw(Box::new(guest)),
        Ok(Err(err)) => {
            write_error(out_err, err);
            std::ptr::null_mut()
        }
        Err(_) => {
            write_error(out_err, "Rust panic in skyrim_host_guest_new_v1".to_owned());
            std::ptr::null_mut()
        }
    }
}

/// # Safety
/// `guest` must be a live exclusive pointer from `skyrim_host_guest_new_v1`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_host_guest_invoke_v1(
    guest: *mut HostGuest,
    input: i32,
    out_value: *mut i32,
    out_err: *mut HostBuffer,
) -> bool {
    let result = catch_unwind(AssertUnwindSafe(|| {
        if guest.is_null() || out_value.is_null() {
            return Err("Invalid null argument".to_owned());
        }
        // SAFETY: caller holds exclusive access to `guest`.
        let guest_ref = unsafe { &mut *guest };
        let value = guest_ref.invoke(input)?;
        // SAFETY: caller owns writable `out_value`.
        unsafe { *out_value = value };
        Ok(())
    }));

    match result {
        Ok(Ok(())) => true,
        Ok(Err(err)) => {
            write_error(out_err, err);
            false
        }
        Err(_) => {
            write_error(
                out_err,
                "Rust panic in skyrim_host_guest_invoke_v1".to_owned(),
            );
            false
        }
    }
}

/// # Safety
/// `guest` must be null or a live handle from `skyrim_host_guest_new_v1`, freed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_host_guest_free_v1(guest: *mut HostGuest) {
    if !guest.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership returns to Rust once.
            drop(unsafe { Box::from_raw(guest) });
        }));
    }
}

/// # Safety
/// `wasm_ptr` must be readable for `wasm_len` bytes. `out_err` may be null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_host_prepared_new_v1(
    wasm_ptr: *const u8,
    wasm_len: usize,
    out_err: *mut HostBuffer,
) -> *mut PreparedHost {
    let result = catch_unwind(AssertUnwindSafe(|| {
        if wasm_ptr.is_null() && wasm_len > 0 {
            return Err("Null module pointer".to_owned());
        }
        let bytes = if wasm_len == 0 {
            &[]
        } else {
            unsafe { std::slice::from_raw_parts(wasm_ptr, wasm_len) }
        };
        PreparedHost::new(bytes)
    }));

    match result {
        Ok(Ok(host)) => Box::into_raw(Box::new(host)),
        Ok(Err(err)) => {
            write_error(out_err, err);
            std::ptr::null_mut()
        }
        Err(_) => {
            write_error(
                out_err,
                "Rust panic in skyrim_host_prepared_new_v1".to_owned(),
            );
            std::ptr::null_mut()
        }
    }
}

/// # Safety
/// `host` must be null or a live handle from `skyrim_host_prepared_new_v1`, freed once after all calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_host_prepared_free_v1(host: *mut PreparedHost) {
    if !host.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            drop(unsafe { Box::from_raw(host) });
        }));
    }
}

/// # Safety
/// `host` must be live (concurrent shared access is safe). `args_ptr` must be valid for `args_len` elements.
/// `callbacks` may be null or point to a valid `RawHostCallbacks` for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_host_prepared_invoke_scalar_v1(
    host: *const PreparedHost,
    args_ptr: *const RawScalarArg,
    args_len: usize,
    expected_return: u32,
    callbacks: *const RawHostCallbacks,
    out_result: *mut RawScalarResult,
    out_err: *mut HostBuffer,
) -> bool {
    let result = catch_unwind(AssertUnwindSafe(|| {
        if host.is_null() || out_result.is_null() || (args_ptr.is_null() && args_len > 0) {
            return Err("Invalid null argument".to_owned());
        }
        let expected = ScalarKind::from_raw(expected_return)
            .ok_or_else(|| format!("Invalid return kind {expected_return}"))?;
        let raw_args = if args_len == 0 {
            &[]
        } else {
            // SAFETY: caller provides `args_len` initialized `RawScalarArg` records.
            unsafe { std::slice::from_raw_parts(args_ptr, args_len) }
        };
        let mut decoded = Vec::with_capacity(raw_args.len());
        for arg in raw_args {
            decoded.push(unsafe { decode_scalar_arg(arg) }?);
        }
        // SAFETY: `host` is live and `PreparedHost` is `Sync`.
        let host_ref = unsafe { &*host };
        // SAFETY: if non-null, `callbacks` is valid for the duration of this call.
        let cb_ref = unsafe { callbacks.as_ref() };
        let timed = host_ref.invoke_scalar_timed(&decoded, expected, cb_ref)?;
        // SAFETY: caller owns writable `out_result`.
        unsafe {
            *out_result = RawScalarResult {
                kind: timed.value.kind as u32,
                raw_bits: timed.value.raw_bits,
                str_buf: HostBuffer::from_vec(timed.value.str_value),
                store_ns: timed.store_ns,
                exec_ns: timed.exec_ns,
            };
        }
        Ok(())
    }));

    match result {
        Ok(Ok(())) => true,
        Ok(Err(err)) => {
            write_error(out_err, err);
            false
        }
        Err(_) => {
            write_error(
                out_err,
                "Rust panic in skyrim_host_prepared_invoke_scalar_v1".to_owned(),
            );
            false
        }
    }
}

/// # Safety
/// `host` must be live, `callbacks` non-null and valid for this call, `out_value` writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_host_prepared_invoke_with_host_v1(
    host: *const PreparedHost,
    input: i32,
    callbacks: *const RawHostCallbacks,
    out_value: *mut i32,
    out_err: *mut HostBuffer,
) -> bool {
    let result = catch_unwind(AssertUnwindSafe(|| {
        if host.is_null() || callbacks.is_null() || out_value.is_null() {
            return Err("Invalid null argument".to_owned());
        }
        let host_ref = unsafe { &*host };
        let cb_ref = unsafe { &*callbacks };
        let value = host_ref.invoke_with_host(input, cb_ref)?;
        unsafe { *out_value = value };
        Ok(())
    }));

    match result {
        Ok(Ok(())) => true,
        Ok(Err(err)) => {
            write_error(out_err, err);
            false
        }
        Err(_) => {
            write_error(
                out_err,
                "Rust panic in skyrim_host_prepared_invoke_with_host_v1".to_owned(),
            );
            false
        }
    }
}

/// # Safety
/// `host` must be live. `snapshot_ptr` is readable for `snapshot_len` bytes.
/// `initial_args_ptr` is readable for `initial_args_len` elements.
/// `resume_value` and `callbacks` may be null or valid for this call.
/// `out_status`, `out_snapshot`, and `out_return` must be valid writable pointers.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_host_prepared_resumable_step_v1(
    host: *const PreparedHost,
    snapshot_ptr: *const u8,
    snapshot_len: usize,
    state_ptr: u32,
    initial_args_ptr: *const RawScalarArg,
    initial_args_len: usize,
    resume_dst_local: i32,
    resume_value: *const RawScalarArg,
    expected_return: u32,
    callbacks: *const RawHostCallbacks,
    out_status: *mut i32,
    out_snapshot: *mut HostBuffer,
    out_return: *mut RawScalarResult,
    out_err: *mut HostBuffer,
) -> bool {
    let result = catch_unwind(AssertUnwindSafe(|| {
        if host.is_null()
            || out_status.is_null()
            || out_snapshot.is_null()
            || out_return.is_null()
            || (snapshot_ptr.is_null() && snapshot_len > 0)
            || (initial_args_ptr.is_null() && initial_args_len > 0)
        {
            return Err("Invalid null argument".to_owned());
        }

        let expected = ScalarKind::from_raw(expected_return)
            .ok_or_else(|| format!("Invalid return kind {expected_return}"))?;
        let mut snapshot = if snapshot_len == 0 {
            Vec::new()
        } else {
            unsafe { std::slice::from_raw_parts(snapshot_ptr, snapshot_len) }.to_vec()
        };

        let raw_initial = if initial_args_len == 0 {
            &[]
        } else {
            unsafe { std::slice::from_raw_parts(initial_args_ptr, initial_args_len) }
        };
        let mut initial_args = Vec::with_capacity(raw_initial.len());
        for arg in raw_initial {
            initial_args.push(unsafe { decode_scalar_arg(arg) }?);
        }

        let decoded_resume = if resume_value.is_null() {
            None
        } else {
            Some(unsafe { decode_scalar_arg(&*resume_value) }?)
        };

        let host_ref = unsafe { &*host };
        let cb_ref = unsafe { callbacks.as_ref() };
        let (status, ret_val) = host_ref.invoke_resumable_step(
            &mut snapshot,
            state_ptr,
            &initial_args,
            resume_dst_local,
            decoded_resume.as_ref(),
            expected,
            cb_ref,
        )?;

        unsafe {
            *out_status = status;
            *out_snapshot = HostBuffer::from_vec(snapshot);
            *out_return = RawScalarResult {
                kind: ret_val.kind as u32,
                raw_bits: ret_val.raw_bits,
                str_buf: HostBuffer::from_vec(ret_val.str_value),
                store_ns: 0,
                exec_ns: 0,
            };
        }
        Ok(())
    }));

    match result {
        Ok(Ok(())) => true,
        Ok(Err(err)) => {
            write_error(out_err, err);
            false
        }
        Err(_) => {
            write_error(
                out_err,
                "Rust panic in skyrim_host_prepared_resumable_step_v1".to_owned(),
            );
            false
        }
    }
}
