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

#[no_mangle]
pub unsafe extern "C" fn inspect(
    request: *const Request,
    memory: *const u8,
    capacity: usize,
    output: *mut u64,
) -> i32 {
    if request.is_null() || memory.is_null() || output.is_null() {
        return 1;
    }
    let status = catch_unwind(|| {
        let input = unsafe { &*request };
        if input.version != 1 || input.size != 24 {
            return 2;
        }
        let offset = input.offset as usize;
        let length = input.length as usize;
        if capacity > isize::MAX as usize || offset > capacity || length > capacity - offset {
            return 3;
        }
        let bytes = unsafe { std::slice::from_raw_parts(memory.add(offset), length) };
        let sum: u64 = bytes.iter().map(|value| u64::from(*value)).sum();
        unsafe { *output = sum ^ input.ticket };
        0
    });
    status.unwrap_or(4)
}

#[no_mangle]
pub extern "C" fn panic_probe() -> i32 {
    match catch_unwind(|| panic!("expected isolated test panic")) {
        Err(_) => 4,
        Ok(_) => 0,
    }
}
