use std::ffi::CString;
use std::os::raw::{c_char, c_int};

unsafe extern "C" {
    fn umodel_session_create() -> *mut std::ffi::c_void;
    fn umodel_session_destroy(session: *mut std::ffi::c_void);
    fn umodel_set_game_override(session: *mut std::ffi::c_void, game: c_int) -> c_int;
    fn umodel_set_root(session: *mut std::ffi::c_void, path: *const c_char) -> c_int;
    fn umodel_debug_files(session: *mut std::ffi::c_void, pattern: *const c_char);
    fn umodel_debug_dump_all(session: *mut std::ffi::c_void, out: *const c_char);
}

fn main() {
    let _ = umodel_core_sys::Session::version();
    let args: Vec<String> = std::env::args().collect();
    let mode = args
        .get(1)
        .cloned()
        .unwrap_or_else(|| "*R2T1LiliMd10011*".to_string());
    let root = args.get(3).cloned().unwrap_or_else(|| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content".to_string()
    });
    unsafe {
        let raw = umodel_session_create();
        umodel_set_game_override(raw, 16777634);
        let root_c = CString::new(root).unwrap();
        umodel_set_root(raw, root_c.as_ptr());
        if mode == "dump" {
            let out = args
                .get(2)
                .cloned()
                .unwrap_or_else(|| "all_files.txt".to_string());
            let c = CString::new(out).unwrap();
            umodel_debug_dump_all(raw, c.as_ptr());
        } else {
            let c = CString::new(mode).unwrap();
            umodel_debug_files(raw, c.as_ptr());
        }
        umodel_session_destroy(raw);
    }
}
