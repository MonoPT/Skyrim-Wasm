#![no_std]

include!("api.rs");

#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    core::arch::wasm32::unreachable()
}

#[no_mangle]
pub extern "C" fn scalar(count: i32) -> i32 {
    if !(0..=256).contains(&count) {
        return -1;
    }

    let mut total = 0;

    for handle in 1..=count {
        let value = unsafe { read(handle) };

        if value < 0 {
            return value;
        }

        total += value;
    }

    total
}

#[no_mangle]
pub extern "C" fn batch(count: i32) -> i32 {
    unsafe { sum_range(1, count) }
}

#[no_mangle]
pub extern "C" fn begin(handle: i32) -> i32 {
    unsafe { defer(handle) }
}

#[no_mangle]
pub extern "C" fn listen(event: i32) -> i32 {
    unsafe { subscribe(event) }
}

#[no_mangle]
pub extern "C" fn resume(saved: i32, value: i32) -> i32 {
    saved + value
}

#[no_mangle]
pub extern "C" fn fault() {
    core::arch::wasm32::unreachable()
}
