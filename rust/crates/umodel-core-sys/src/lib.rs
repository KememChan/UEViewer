use std::ffi::{c_char, c_int, CStr, CString};

#[repr(C)]
pub struct UModelPackageList {
    pub count: c_int,
    pub names: *const *const c_char,
    pub paths: *const *const c_char,
}

pub struct PackageList {
    pub names: Vec<String>,
    pub paths: Vec<String>,
}

#[repr(C)]
pub struct UModelMeshData {
    pub vertex_count: c_int,
    pub index_count: c_int,
    pub lod: c_int,
    pub positions: *const f32,
    pub normals: *const f32,
    pub uvs: *const f32,
    pub indices: *const u32,
    pub bounds_min: [f32; 3],
    pub bounds_max: [f32; 3],
}

pub struct MeshData {
    pub positions: Vec<[f32; 3]>,
    pub normals: Vec<[f32; 3]>,
    pub uvs: Vec<[f32; 2]>,
    pub indices: Vec<u32>,
    pub bounds_min: [f32; 3],
    pub bounds_max: [f32; 3],
}

#[repr(C)]
pub struct UModelSession {
    _private: [u8; 0],
}

unsafe extern "C" {
    pub fn umodel_session_create() -> *mut UModelSession;
    pub fn umodel_session_destroy(session: *mut UModelSession);
    pub fn umodel_version() -> *const c_char;
    pub fn umodel_get_last_error(session: *mut UModelSession) -> *const c_char;
    pub fn umodel_set_game_override(session: *mut UModelSession, game: c_int) -> c_int;
    pub fn umodel_set_root(session: *mut UModelSession, path: *const c_char) -> c_int;
    pub fn umodel_load_package(session: *mut UModelSession, path: *const c_char) -> c_int;
    pub fn umodel_find_packages(session: *mut UModelSession, pattern: *const c_char, out: *mut UModelPackageList) -> c_int;
    pub fn umodel_release_package_list(list: *mut UModelPackageList);
    pub fn umodel_get_mesh_data(session: *mut UModelSession, object_index: c_int, lod: c_int, out: *mut UModelMeshData) -> c_int;
    pub fn umodel_release_mesh_data(data: *mut UModelMeshData);
    pub fn umodel_get_object_count(session: *mut UModelSession) -> c_int;
    pub fn umodel_get_object_name(session: *mut UModelSession, index: c_int) -> *const c_char;
    pub fn umodel_get_object_class(session: *mut UModelSession, index: c_int) -> *const c_char;
    pub fn umodel_get_object_package(session: *mut UModelSession, index: c_int) -> *const c_char;
    pub fn umodel_clear_objects(session: *mut UModelSession) -> c_int;
}

pub struct Session {
    raw: *mut UModelSession,
}

impl Session {
    pub fn new() -> Option<Self> {
        let raw = unsafe { umodel_session_create() };
        if raw.is_null() {
            None
        } else {
            Some(Self { raw })
        }
    }

    pub fn version() -> String {
        unsafe { CStr::from_ptr(umodel_version()).to_string_lossy().into_owned() }
    }

    pub fn last_error(&self) -> String {
        unsafe { CStr::from_ptr(umodel_get_last_error(self.raw)).to_string_lossy().into_owned() }
    }

    pub fn set_game_override(&self, game: i32) -> bool {
        unsafe { umodel_set_game_override(self.raw, game) != 0 }
    }

    pub fn set_root(&self, path: &str) -> bool {
        let path = CString::new(path).ok();
        match path {
            Some(path) => unsafe { umodel_set_root(self.raw, path.as_ptr()) != 0 },
            None => false,
        }
    }

    pub fn load_package(&self, path: &str) -> bool {
        let path = CString::new(path).ok();
        match path {
            Some(path) => unsafe { umodel_load_package(self.raw, path.as_ptr()) != 0 },
            None => false,
        }
    }

    pub fn find_packages(&self, pattern: &str) -> PackageList {
        let pattern = CString::new(pattern).unwrap_or_default();
        let mut raw = UModelPackageList {
            count: 0,
            names: std::ptr::null(),
            paths: std::ptr::null(),
        };
        let count = unsafe { umodel_find_packages(self.raw, pattern.as_ptr(), &mut raw) }.max(0) as usize;
        let mut names = Vec::with_capacity(count);
        let mut paths = Vec::with_capacity(count);
        for i in 0..count {
            unsafe {
                let name = *raw.names.add(i);
                let path = *raw.paths.add(i);
                names.push(CStr::from_ptr(name).to_string_lossy().into_owned());
                paths.push(CStr::from_ptr(path).to_string_lossy().into_owned());
            }
        }
        unsafe { umodel_release_package_list(&mut raw) };
        PackageList { names, paths }
    }

    pub fn mesh_data(&self, object_index: i32, lod: i32) -> Option<MeshData> {
        let mut raw = UModelMeshData {
            vertex_count: 0,
            index_count: 0,
            lod: 0,
            positions: std::ptr::null(),
            normals: std::ptr::null(),
            uvs: std::ptr::null(),
            indices: std::ptr::null(),
            bounds_min: [0.0; 3],
            bounds_max: [0.0; 3],
        };
        let ok = unsafe { umodel_get_mesh_data(self.raw, object_index, lod, &mut raw) };
        if ok == 0 || raw.vertex_count <= 0 || raw.index_count <= 0 {
            return None;
        }
        let n = raw.vertex_count as usize;
        let positions = unsafe { std::slice::from_raw_parts(raw.positions, n * 3) }
            .chunks_exact(3)
            .map(|c| [c[0], c[1], c[2]])
            .collect();
        let normals = unsafe { std::slice::from_raw_parts(raw.normals, n * 3) }
            .chunks_exact(3)
            .map(|c| [c[0], c[1], c[2]])
            .collect();
        let uvs = unsafe { std::slice::from_raw_parts(raw.uvs, n * 2) }
            .chunks_exact(2)
            .map(|c| [c[0], c[1]])
            .collect();
        let indices = unsafe { std::slice::from_raw_parts(raw.indices, raw.index_count as usize) }.to_vec();
        let bounds_min = raw.bounds_min;
        let bounds_max = raw.bounds_max;
        unsafe { umodel_release_mesh_data(&mut raw) };
        Some(MeshData {
            positions,
            normals,
            uvs,
            indices,
            bounds_min,
            bounds_max,
        })
    }

    pub fn object_count(&self) -> i32 {
        unsafe { umodel_get_object_count(self.raw) }
    }

    pub fn object_name(&self, index: i32) -> String {
        unsafe { CStr::from_ptr(umodel_get_object_name(self.raw, index)).to_string_lossy().into_owned() }
    }

    pub fn object_class(&self, index: i32) -> String {
        unsafe { CStr::from_ptr(umodel_get_object_class(self.raw, index)).to_string_lossy().into_owned() }
    }

    pub fn object_package(&self, index: i32) -> String {
        unsafe { CStr::from_ptr(umodel_get_object_package(self.raw, index)).to_string_lossy().into_owned() }
    }

    pub fn clear_objects(&self) {
        unsafe {
            umodel_clear_objects(self.raw);
        }
    }
}

impl Drop for Session {
    fn drop(&mut self) {
        unsafe { umodel_session_destroy(self.raw) }
    }
}
