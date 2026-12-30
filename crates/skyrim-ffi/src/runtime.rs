//! Dedicated host test ABI. The compiler-only build has no runtime dependency.
use std::panic::{AssertUnwindSafe, catch_unwind};
use wasm_runtime::{Failure, Outcome, SAVE_SIZE, Session};

#[repr(C)]
pub struct Reply {
    ticket: u64,
    status: i32,
    bits: u32,
}

impl Reply {
    fn status(status: i32) -> Self {
        Self {
            ticket: 0,
            status,
            bits: 0,
        }
    }

    fn failure(error: Failure) -> Self {
        Self::status(match error {
            Failure::InvalidModule => -1,
            Failure::InvalidRequest => -2,
            Failure::Budget => -3,
            Failure::Trap => -4,
            Failure::Stale => -5,
            Failure::BadSave => -6,
            Failure::Internal => -7,
        })
    }

    fn outcome(result: Result<Outcome, Failure>) -> Self {
        match result {
            Ok(Outcome::Done(value)) => Self {
                status: 0,
                ticket: 0,
                bits: value as u32,
            },
            Ok(Outcome::Wait { ticket, seconds }) => Self {
                status: 1,
                ticket,
                bits: seconds.to_bits(),
            },
            Err(error) => Self::failure(error),
        }
    }
}

const _: () = assert!(size_of::<Reply>() == 16);
const _: () = assert!(SAVE_SIZE == 65560);

/// # Safety
/// The caller lends a readable module of length bytes until return. A non-null
/// result is exclusively owned by that caller until exactly one release.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_runtime_new_v1(
    version: u32,
    module: *const u8,
    length: u32,
    fuel: u64,
) -> *mut Session {
    if version != 1 || module.is_null() || !(1..=32768).contains(&length) {
        return std::ptr::null_mut();
    }
    // SAFETY: the caller supplies the bounded readable range described above.
    let bytes = unsafe { std::slice::from_raw_parts(module, length as usize) };
    catch_unwind(|| Session::new(bytes, fuel))
        .ok()
        .and_then(Result::ok)
        .map_or(std::ptr::null_mut(), |session| {
            Box::into_raw(Box::new(session))
        })
}

/// # Safety
/// Session must be live, exclusively borrowed on its owner thread. For save
/// and reload, image must be a disjoint, initialized SAVE_SIZE byte buffer.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_runtime_step_v1(
    session: *mut Session,
    action: u32,
    input: i32,
    ticket: u64,
    image: *mut [u8; SAVE_SIZE],
) -> Reply {
    if session.is_null() {
        return Reply::status(-2);
    }
    // SAFETY: the host grants exclusive access for the call.
    let session = unsafe { &mut *session };
    catch_unwind(AssertUnwindSafe(|| match action {
        0 => Reply::outcome(session.start(input)),
        1 => Reply::outcome(session.resume(ticket)),
        2 => session
            .cancel(ticket)
            .map_or_else(Reply::failure, |_| Reply::status(0)),
        3 if !image.is_null() => match session.save(ticket) {
            Ok(bytes) => {
                // SAFETY: the caller owns the disjoint output buffer.
                unsafe { &mut *image }.copy_from_slice(&bytes);
                Reply::status(0)
            }
            Err(error) => Reply::failure(error),
        },
        4 if !image.is_null() => {
            // SAFETY: the caller owns this initialized input buffer.
            Reply::outcome(session.reload(unsafe { &*image }))
        }
        _ => Reply::status(-2),
    }))
    .unwrap_or_else(|_| Reply::status(-7))
}

/// # Safety
/// The pointer must be null or the original live handle from new_v1. No
/// further calls may use this handle after release.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn skyrim_runtime_free_v1(session: *mut Session) {
    if !session.is_null() {
        // SAFETY: ownership of the original allocation returns to Rust once.
        let _ = catch_unwind(AssertUnwindSafe(|| drop(unsafe { Box::from_raw(session) })));
    }
}
