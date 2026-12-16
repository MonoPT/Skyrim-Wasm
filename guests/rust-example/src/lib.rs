#![no_std]

use core::panic::PanicInfo;

#[link(wasm_import_module = "env")]
extern "C" {
    fn host_log(ptr: *const u8, len: usize);
    fn host_notify(ptr: *const u8, len: usize);
    fn host_read_global_i32(form_id: u32) -> i32;
    fn host_get_actor_value(form_id: u32, av_index: u32) -> f32;
    fn host_get_ref_pos_z(form_id: u32) -> f32;
    fn host_wait_ms(duration_ms: i32) -> i32;
}

const SKYRIM_TIMESCALE_FORM_ID: u32 = 0x0000_003A;
const PLAYER_FORM_ID: u32 = 0x0000_0014;
const ACTOR_VALUE_HEALTH: u32 = 24;

/// Reads TimeScale, Player Health, and Player Z position, logs/notifies, waits 50 ms, and returns x + TimeScale.
#[no_mangle]
pub extern "C" fn run(x: i32) -> i32 {
    let msg = b"rust-example: reading TimeScale (0x3A), Player Health, and PosZ";
    unsafe { host_log(msg.as_ptr(), msg.len()) };

    let timescale = unsafe { host_read_global_i32(SKYRIM_TIMESCALE_FORM_ID) };
    let _health = unsafe { host_get_actor_value(PLAYER_FORM_ID, ACTOR_VALUE_HEALTH) };
    let _pos_z = unsafe { host_get_ref_pos_z(PLAYER_FORM_ID) };

    let hud = b"Skyrim-Wasm: Rust guest verified";
    unsafe { host_notify(hud.as_ptr(), hud.len()) };
    let _wait_status = unsafe { host_wait_ms(50) };

    x.wrapping_add(timescale)
}

#[panic_handler]
fn panic(_info: &PanicInfo) -> ! {
    loop {}
}
