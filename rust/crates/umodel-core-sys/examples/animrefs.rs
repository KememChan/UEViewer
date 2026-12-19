use std::ffi::CString;
use std::os::raw::{c_char, c_int};

unsafe extern "C" {
    fn umodel_session_create() -> *mut std::ffi::c_void;
    fn umodel_session_destroy(session: *mut std::ffi::c_void);
    fn umodel_set_game_override(session: *mut std::ffi::c_void, game: c_int) -> c_int;
    fn umodel_set_root(session: *mut std::ffi::c_void, path: *const c_char) -> c_int;
    fn umodel_load_package(session: *mut std::ffi::c_void, path: *const c_char) -> c_int;
    fn umodel_load_character_animations(
        session: *mut std::ffi::c_void,
        obj: c_int,
        max: c_int,
    ) -> c_int;
    fn umodel_debug_anim_bones(session: *mut std::ffi::c_void, obj: c_int);
    fn umodel_get_object_count(session: *mut std::ffi::c_void) -> c_int;
    fn umodel_get_object_class(session: *mut std::ffi::c_void, i: c_int) -> *const c_char;
}

fn main() {
    let _ = umodel_core_sys::Session::version();
    unsafe {
        let raw = umodel_session_create();
        umodel_set_game_override(raw, 16777634);
        let root =
            CString::new(r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content")
                .unwrap();
        umodel_set_root(raw, root.as_ptr());
        let pkg = CString::new("R2T1LiliMd10011").unwrap();
        umodel_load_package(raw, pkg.as_ptr());
        let n = umodel_get_object_count(raw);
        let mut mesh = -1;
        for i in 0..n {
            let c = umodel_get_object_class(raw, i);
            if !c.is_null() && std::ffi::CStr::from_ptr(c).to_string_lossy() == "SkeletalMesh4" {
                mesh = i;
                break;
            }
        }
        println!("mesh index {mesh}");
        umodel_load_character_animations(raw, mesh, 0);
        umodel_debug_anim_bones(raw, mesh);
        umodel_session_destroy(raw);
    }
}
