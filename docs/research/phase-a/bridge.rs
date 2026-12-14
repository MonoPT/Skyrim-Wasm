// Research-only ABI. The caller owns the buffer for the duration of this call.
use std::panic::catch_unwind;

#[repr(C)]
pub struct Request {
    version: u32,
    size: u32,
    ticket: u64,
    offset: u32,
    length: u32,
}

const _: () = assert!(std::mem::size_of::<Request>() == 24);
const _: () = assert!(std::mem::offset_of!(Request, ticket) == 8);

const SUCCESS: i32 = 0;
const NULL_POINTER: i32 = 1;
const INVALID_REQUEST: i32 = 2;
const INVALID_RANGE: i32 = 3;
const PANIC: i32 = 4;

/// Inspect the requested bytes and combine their sum with the ticket.
///
/// # Safety
/// Non-null pointers must be aligned and valid for this call. The caller must
/// provide a complete request and a readable allocation of `capacity` bytes.
/// Keep both stable and provide separate writable storage for the result.
#[no_mangle]
pub unsafe extern "C" fn inspect(
    request: *const Request,
    memory: *const u8,
    capacity: usize,
    output: *mut u64,
) -> i32 {
    if request.is_null() || memory.is_null() || output.is_null() {
        return NULL_POINTER;
    }

    let status = catch_unwind(|| {
        // SAFETY: The caller guarantees a complete, aligned request.
        let input = unsafe { &*request };

        if input.version != 1 || input.size != 24 {
            return INVALID_REQUEST;
        }

        let offset = input.offset as usize;
        let length = input.length as usize;

        if capacity > isize::MAX as usize || offset > capacity {
            return INVALID_RANGE;
        }

        // Check the offset first so this subtraction cannot underflow.
        let remaining = capacity - offset;

        if length > remaining {
            return INVALID_RANGE;
        }

        let bytes = unsafe {
            // SAFETY: The checked range lies inside the caller's allocation.
            std::slice::from_raw_parts(memory.add(offset), length)
        };

        let mut sum = 0_u64;

        for byte in bytes {
            sum += u64::from(*byte);
        }

        let result = sum ^ input.ticket;

        unsafe {
            // SAFETY: The caller provides a separate writable result slot.
            *output = result;
        }

        SUCCESS
    });

    status.unwrap_or(PANIC)
}

#[no_mangle]
pub extern "C" fn panic_probe() -> i32 {
    let outcome = catch_unwind(|| {
        panic!("expected isolated test panic");
    });

    match outcome {
        Err(_) => PANIC,
        Ok(_) => SUCCESS,
    }
}
