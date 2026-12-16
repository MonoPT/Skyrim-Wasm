#![no_std]

use core::panic::PanicInfo;

#[link(wasm_import_module = "env")]
extern "C" {
    fn host_native_read() -> i32;
    fn host_wait_ms(duration_ms: i32) -> i32;
}

/// Executes the minimal guest entry point for host smoke testing.
#[no_mangle]
pub extern "C" fn run(x: i32) -> i32 {
    let native_val = unsafe { host_native_read() };

    let _wait_status = unsafe { host_wait_ms(50) };

    x.wrapping_add(native_val)
}

#[panic_handler]
fn panic(_info: &PanicInfo) -> ! {
    loop {}
}
