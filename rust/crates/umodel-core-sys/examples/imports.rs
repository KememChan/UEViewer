use std::ffi::CString;
use std::os::raw::{c_char, c_int};

unsafe extern "C" {
    fn umodel_session_create() -> *mut std::ffi::c_void;
    fn umodel_session_destroy(session: *mut std::ffi::c_void);
    fn umodel_set_game_override(session: *mut std::ffi::c_void, game: c_int) -> c_int;
    fn umodel_set_root(session: *mut std::ffi::c_void, path: *const c_char) -> c_int;
    fn umodel_debug_imports(session: *mut std::ffi::c_void, path: *const c_char);
}

fn main() {
    let _ = umodel_core_sys::Session::version();
    let root = r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content\Paks";
    let path = std::env::args().nth(1).unwrap_or_else(|| {
        "/Game/Aki/Character/Role/FemaleMS/Lili/R2T1LiliMd10011/Model/MI_R2T1LiliMd10011Bangs.uasset".to_string()
    });
    unsafe {
        let raw = umodel_session_create();
        umodel_set_game_override(raw, 16777634);
        let root_c = CString::new(root).unwrap();
        umodel_set_root(raw, root_c.as_ptr());
        let c = CString::new(path).unwrap();
        umodel_debug_imports(raw, c.as_ptr());
        umodel_session_destroy(raw);
    }
}
