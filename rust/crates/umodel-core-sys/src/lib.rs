use std::ffi::{CStr, CString, c_char, c_int, c_void};
use std::sync::atomic::{AtomicBool, AtomicI32, Ordering};

#[repr(C)]
pub struct UModelPackageList {
    pub count: c_int,
    pub names: *const *const c_char,
    pub paths: *const *const c_char,
    pub sizes: *const i64,
    pub num_skeletal: *const u16,
    pub num_static: *const u16,
    pub num_animations: *const u16,
    pub num_textures: *const u16,
    pub scanned: *const u8,
}

#[derive(Clone, Copy, Default, Debug)]
pub struct PackageMeta {
    pub size: i64,
    pub skeletal: u16,
    pub stat: u16,
    pub animations: u16,
    pub textures: u16,
    pub scanned: bool,
}

pub struct PackageList {
    pub names: Vec<String>,
    pub paths: Vec<String>,
    pub meta: Vec<PackageMeta>,
}

/// Shared progress for a background package scan. The C core invokes the
/// callback on the scanning thread; the UI reads these atomics without locks.
#[derive(Default)]
pub struct ScanProgress {
    pub done: AtomicI32,
    pub total: AtomicI32,
    pub cancel: AtomicBool,
    pub finished: AtomicBool,
}

pub type UModelScanProgressFn = unsafe extern "C" fn(
    done: c_int,
    total: c_int,
    current: *const c_char,
    user: *mut c_void,
) -> c_int;

unsafe extern "C" fn scan_progress_callback(
    done: c_int,
    total: c_int,
    _current: *const c_char,
    user: *mut c_void,
) -> c_int {
    if user.is_null() {
        return 1;
    }
    let progress = unsafe { &*(user as *const ScanProgress) };
    progress.done.store(done, Ordering::Relaxed);
    progress.total.store(total, Ordering::Relaxed);
    if progress.cancel.load(Ordering::Relaxed) {
        0
    } else {
        1
    }
}

#[repr(C)]
pub struct UModelMeshSection {
    pub first_index: c_int,
    pub index_count: c_int,
    pub material_index: c_int,
}

#[repr(C)]
pub struct UModelMaterialInfo {
    pub name: *const c_char,
    pub class_name: *const c_char,
    pub diffuse_name: *const c_char,
}

#[repr(C)]
pub struct UModelTextureData {
    pub width: c_int,
    pub height: c_int,
    pub rgba: *const u8,
}

#[derive(Clone, Debug)]
pub struct MeshSection {
    pub first_index: u32,
    pub index_count: u32,
    pub material_index: usize,
}

#[derive(Clone, Debug)]
pub struct MaterialInfo {
    pub name: String,
    pub class_name: String,
    pub diffuse_name: String,
}

#[derive(Clone, Debug)]
pub struct TextureData {
    pub width: u32,
    pub height: u32,
    pub rgba: Vec<u8>,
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
    pub bone_influences: c_int,
    pub bone_indices: *const i16,
    pub bone_weights: *const u8,
    pub bounds_min: [f32; 3],
    pub bounds_max: [f32; 3],
}

#[repr(C)]
pub struct UModelBone {
    pub name: *const c_char,
    pub parent_index: c_int,
    pub position: [f32; 3],
    pub orientation: [f32; 4],
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct UModelBonePose {
    pub position: [f32; 3],
    pub orientation: [f32; 4],
}

#[derive(Clone, Debug)]
pub struct BonePose {
    pub position: [f32; 3],
    pub orientation: [f32; 4],
}

#[repr(C)]
pub struct UModelMorphDelta {
    pub vertex_index: c_int,
    pub position_delta: [f32; 3],
    pub normal_delta: [f32; 3],
}

#[derive(Clone, Debug)]
pub struct MorphDelta {
    pub vertex_index: usize,
    pub position_delta: [f32; 3],
    pub normal_delta: [f32; 3],
}

#[derive(Clone, Debug)]
pub struct BoneInfo {
    pub name: String,
    pub parent_index: i32,
    pub position: [f32; 3],
    pub orientation: [f32; 4],
}

pub const MESH_INFLUENCES: usize = 8;

#[derive(Clone, Debug)]
pub struct MeshData {
    pub positions: Vec<[f32; 3]>,
    pub normals: Vec<[f32; 3]>,
    pub uvs: Vec<[f32; 2]>,
    pub indices: Vec<u32>,
    pub bone_indices: Vec<[u16; MESH_INFLUENCES]>,
    pub bone_weights: Vec<[f32; MESH_INFLUENCES]>,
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
    pub fn umodel_reload_aes_keys(filename: *const c_char) -> c_int;
    pub fn umodel_set_game_override(session: *mut UModelSession, game: c_int) -> c_int;
    pub fn umodel_set_root(session: *mut UModelSession, path: *const c_char) -> c_int;
    pub fn umodel_load_package(session: *mut UModelSession, path: *const c_char) -> c_int;
    pub fn umodel_find_packages(
        session: *mut UModelSession,
        pattern: *const c_char,
        out: *mut UModelPackageList,
    ) -> c_int;
    pub fn umodel_release_package_list(list: *mut UModelPackageList);
    pub fn umodel_clear_packages(session: *mut UModelSession);
    pub fn umodel_scan_packages(
        session: *mut UModelSession,
        force: c_int,
        progress: Option<UModelScanProgressFn>,
        user: *mut c_void,
    ) -> c_int;
    pub fn umodel_get_mesh_section_count(
        session: *mut UModelSession,
        object_index: c_int,
        lod: c_int,
    ) -> c_int;
    pub fn umodel_get_mesh_sections(
        session: *mut UModelSession,
        object_index: c_int,
        lod: c_int,
    ) -> *const UModelMeshSection;
    pub fn umodel_get_material_count(
        session: *mut UModelSession,
        object_index: c_int,
        lod: c_int,
    ) -> c_int;
    pub fn umodel_get_materials(
        session: *mut UModelSession,
        object_index: c_int,
        lod: c_int,
    ) -> *const UModelMaterialInfo;
    pub fn umodel_get_material_texture(
        session: *mut UModelSession,
        object_index: c_int,
        lod: c_int,
        material_index: c_int,
        slot: c_int,
        out: *mut UModelTextureData,
    ) -> c_int;
    pub fn umodel_release_texture_data(data: *mut UModelTextureData);
    pub fn umodel_get_bone_count(session: *mut UModelSession, object_index: c_int) -> c_int;
    pub fn umodel_get_bones(session: *mut UModelSession, object_index: c_int) -> *const UModelBone;

    pub fn umodel_get_animation_count(session: *mut UModelSession, object_index: c_int) -> c_int;
    pub fn umodel_get_animation_name(
        session: *mut UModelSession,
        object_index: c_int,
        anim_index: c_int,
    ) -> *const c_char;
    pub fn umodel_get_animation_frame_count(
        session: *mut UModelSession,
        object_index: c_int,
        anim_index: c_int,
    ) -> c_int;
    pub fn umodel_get_animation_rate(
        session: *mut UModelSession,
        object_index: c_int,
        anim_index: c_int,
    ) -> f32;
    pub fn umodel_get_animation_additive(
        session: *mut UModelSession,
        object_index: c_int,
        anim_index: c_int,
    ) -> c_int;
    pub fn umodel_get_animation_bone_count(
        session: *mut UModelSession,
        object_index: c_int,
    ) -> c_int;
    pub fn umodel_debug_anim_tracks(
        session: *mut UModelSession,
        object_index: c_int,
        anim_index: c_int,
    );
    pub fn umodel_sample_animation(
        session: *mut UModelSession,
        object_index: c_int,
        anim_index: c_int,
        time_seconds: f32,
        out: *mut UModelBonePose,
        max_bones: c_int,
    ) -> c_int;
    pub fn umodel_load_character_animations(
        session: *mut UModelSession,
        object_index: c_int,
        max_packages: c_int,
    ) -> c_int;

    pub fn umodel_get_morph_count(session: *mut UModelSession, object_index: c_int) -> c_int;
    pub fn umodel_get_morph_name(
        session: *mut UModelSession,
        object_index: c_int,
        morph_index: c_int,
    ) -> *const c_char;
    pub fn umodel_get_morph_delta_count(
        session: *mut UModelSession,
        object_index: c_int,
        morph_index: c_int,
        lod: c_int,
    ) -> c_int;
    pub fn umodel_get_morph_deltas(
        session: *mut UModelSession,
        object_index: c_int,
        morph_index: c_int,
        lod: c_int,
    ) -> *const UModelMorphDelta;
    pub fn umodel_export_mesh(
        session: *mut UModelSession,
        object_index: c_int,
        directory: *const c_char,
    ) -> c_int;
    pub fn umodel_export_mesh_format(
        session: *mut UModelSession,
        object_index: c_int,
        directory: *const c_char,
        format: c_int,
    ) -> c_int;
    pub fn umodel_get_mesh_lod_count(session: *mut UModelSession, object_index: c_int) -> c_int;
    pub fn umodel_get_mesh_data(
        session: *mut UModelSession,
        object_index: c_int,
        lod: c_int,
        out: *mut UModelMeshData,
    ) -> c_int;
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

// The C core keeps process-global loader state protected by GLock. A Session is
// only ever used from one thread at a time: background loading moves it in,
// then hands it back to the UI thread. Marking it Send lets that hand-off use a
// normal channel/task without leaking the raw pointer semantics.
unsafe impl Send for Session {}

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
        unsafe {
            CStr::from_ptr(umodel_version())
                .to_string_lossy()
                .into_owned()
        }
    }

    pub fn last_error(&self) -> String {
        unsafe {
            CStr::from_ptr(umodel_get_last_error(self.raw))
                .to_string_lossy()
                .into_owned()
        }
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
            sizes: std::ptr::null(),
            num_skeletal: std::ptr::null(),
            num_static: std::ptr::null(),
            num_animations: std::ptr::null(),
            num_textures: std::ptr::null(),
            scanned: std::ptr::null(),
        };
        let count =
            unsafe { umodel_find_packages(self.raw, pattern.as_ptr(), &mut raw) }.max(0) as usize;
        let mut names = Vec::with_capacity(count);
        let mut paths = Vec::with_capacity(count);
        let mut meta = Vec::with_capacity(count);
        for i in 0..count {
            unsafe {
                let name = *raw.names.add(i);
                let path = *raw.paths.add(i);
                names.push(CStr::from_ptr(name).to_string_lossy().into_owned());
                paths.push(CStr::from_ptr(path).to_string_lossy().into_owned());
                meta.push(PackageMeta {
                    size: *raw.sizes.add(i),
                    skeletal: *raw.num_skeletal.add(i),
                    stat: *raw.num_static.add(i),
                    animations: *raw.num_animations.add(i),
                    textures: *raw.num_textures.add(i),
                    scanned: *raw.scanned.add(i) != 0,
                });
            }
        }
        unsafe {
            umodel_release_package_list(&mut raw);
            // The Rust vectors own their copies; release the session's
            // duplicate of hundreds of thousands of name/path strings.
            umodel_clear_packages(self.raw);
        }
        PackageList { names, paths, meta }
    }

    /// Scan package export tables. Returns false if cancelled or if no
    /// packages are mounted. Progress is reported through shared atomics so
    /// the UI can poll it while this call blocks on the scanning thread.
    pub fn scan_packages(&self, force: bool, progress: Option<&ScanProgress>) -> bool {
        unsafe {
            umodel_scan_packages(
                self.raw,
                force as c_int,
                progress.map(|_| scan_progress_callback as UModelScanProgressFn),
                progress
                    .map(|p| p as *const ScanProgress as *mut c_void)
                    .unwrap_or(std::ptr::null_mut()),
            ) != 0
        }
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
            bone_influences: 0,
            bone_indices: std::ptr::null(),
            bone_weights: std::ptr::null(),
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
        let indices =
            unsafe { std::slice::from_raw_parts(raw.indices, raw.index_count as usize) }.to_vec();
        let influences = raw.bone_influences.max(0) as usize;
        let bone_indices = if !raw.bone_indices.is_null() && influences > 0 {
            unsafe { std::slice::from_raw_parts(raw.bone_indices, n * influences) }
                .chunks_exact(influences)
                .map(|c| {
                    let mut out = [0u16; MESH_INFLUENCES];
                    for (slot, value) in out.iter_mut().zip(c.iter()) {
                        *slot = (*value).max(0) as u16;
                    }
                    out
                })
                .collect()
        } else {
            Vec::new()
        };
        let bone_weights = if !raw.bone_weights.is_null() && influences > 0 {
            unsafe { std::slice::from_raw_parts(raw.bone_weights, n * influences) }
                .chunks_exact(influences)
                .map(|c| {
                    let mut out = [0.0f32; MESH_INFLUENCES];
                    for (slot, value) in out.iter_mut().zip(c.iter()) {
                        *slot = *value as f32 / 255.0;
                    }
                    out
                })
                .collect()
        } else {
            Vec::new()
        };
        let bounds_min = raw.bounds_min;
        let bounds_max = raw.bounds_max;
        unsafe { umodel_release_mesh_data(&mut raw) };
        Some(MeshData {
            positions,
            normals,
            uvs,
            indices,
            bone_indices,
            bone_weights,
            bounds_min,
            bounds_max,
        })
    }

    pub fn mesh_lod_count(&self, object_index: i32) -> i32 {
        unsafe { umodel_get_mesh_lod_count(self.raw, object_index) }.max(0)
    }

    pub fn mesh_sections(&self, object_index: i32, lod: i32) -> Vec<MeshSection> {
        let count =
            unsafe { umodel_get_mesh_section_count(self.raw, object_index, lod) }.max(0) as usize;
        if count == 0 {
            return Vec::new();
        }
        let ptr = unsafe { umodel_get_mesh_sections(self.raw, object_index, lod) };
        if ptr.is_null() {
            return Vec::new();
        }
        let raw = unsafe { std::slice::from_raw_parts(ptr, count) };
        raw.iter()
            .map(|section| MeshSection {
                first_index: section.first_index.max(0) as u32,
                index_count: section.index_count.max(0) as u32,
                material_index: section.material_index.max(0) as usize,
            })
            .collect()
    }

    pub fn materials(&self, object_index: i32, lod: i32) -> Vec<MaterialInfo> {
        let count =
            unsafe { umodel_get_material_count(self.raw, object_index, lod) }.max(0) as usize;
        if count == 0 {
            return Vec::new();
        }
        let ptr = unsafe { umodel_get_materials(self.raw, object_index, lod) };
        if ptr.is_null() {
            return Vec::new();
        }
        let raw = unsafe { std::slice::from_raw_parts(ptr, count) };
        raw.iter()
            .map(|material| MaterialInfo {
                name: unsafe { CStr::from_ptr(material.name) }
                    .to_string_lossy()
                    .into_owned(),
                class_name: unsafe { CStr::from_ptr(material.class_name) }
                    .to_string_lossy()
                    .into_owned(),
                diffuse_name: unsafe { CStr::from_ptr(material.diffuse_name) }
                    .to_string_lossy()
                    .into_owned(),
            })
            .collect()
    }

    pub fn material_texture(
        &self,
        object_index: i32,
        lod: i32,
        material_index: usize,
        slot: i32,
    ) -> Option<TextureData> {
        let mut raw = UModelTextureData {
            width: 0,
            height: 0,
            rgba: std::ptr::null(),
        };
        let ok = unsafe {
            umodel_get_material_texture(
                self.raw,
                object_index,
                lod,
                material_index as i32,
                slot,
                &mut raw,
            )
        };
        if ok == 0 || raw.width <= 0 || raw.height <= 0 || raw.rgba.is_null() {
            return None;
        }
        let width = raw.width as u32;
        let height = raw.height as u32;
        let len = width as usize * height as usize * 4;
        let rgba = unsafe { std::slice::from_raw_parts(raw.rgba, len) }.to_vec();
        unsafe { umodel_release_texture_data(&mut raw) };
        Some(TextureData {
            width,
            height,
            rgba,
        })
    }

    pub fn export_mesh(&self, object_index: i32, directory: &str) -> bool {
        self.export_mesh_format(object_index, directory, 0)
    }

    pub fn export_mesh_format(&self, object_index: i32, directory: &str, format: i32) -> bool {
        let path = match CString::new(directory) {
            Ok(path) => path,
            Err(_) => return false,
        };
        unsafe { umodel_export_mesh_format(self.raw, object_index, path.as_ptr(), format) != 0 }
    }

    pub fn bones(&self, object_index: i32) -> Vec<BoneInfo> {
        let count = unsafe { umodel_get_bone_count(self.raw, object_index) }.max(0) as usize;
        if count == 0 {
            return Vec::new();
        }
        let ptr = unsafe { umodel_get_bones(self.raw, object_index) };
        if ptr.is_null() {
            return Vec::new();
        }
        let raw = unsafe { std::slice::from_raw_parts(ptr, count) };
        raw.iter()
            .map(|bone| BoneInfo {
                name: unsafe { CStr::from_ptr(bone.name) }
                    .to_string_lossy()
                    .into_owned(),
                parent_index: bone.parent_index,
                position: bone.position,
                orientation: bone.orientation,
            })
            .collect()
    }

    pub fn animation_count(&self, object_index: i32) -> i32 {
        unsafe { umodel_get_animation_count(self.raw, object_index) }.max(0)
    }

    pub fn animation_name(&self, object_index: i32, anim_index: i32) -> String {
        let ptr = unsafe { umodel_get_animation_name(self.raw, object_index, anim_index) };
        if ptr.is_null() {
            return String::new();
        }
        unsafe { CStr::from_ptr(ptr) }
            .to_string_lossy()
            .into_owned()
    }

    pub fn animation_frame_count(&self, object_index: i32, anim_index: i32) -> i32 {
        unsafe { umodel_get_animation_frame_count(self.raw, object_index, anim_index) }.max(0)
    }

    pub fn animation_rate(&self, object_index: i32, anim_index: i32) -> f32 {
        unsafe { umodel_get_animation_rate(self.raw, object_index, anim_index) }
    }

    pub fn animation_additive(&self, object_index: i32, anim_index: i32) -> i32 {
        unsafe { umodel_get_animation_additive(self.raw, object_index, anim_index) }.max(0)
    }

    pub fn debug_animation_tracks(&self, object_index: i32, anim_index: i32) {
        unsafe { umodel_debug_anim_tracks(self.raw, object_index, anim_index) }
    }

    pub fn animation_bone_count(&self, object_index: i32) -> i32 {
        unsafe { umodel_get_animation_bone_count(self.raw, object_index) }.max(0)
    }

    /// Sample a sequence at 'time_seconds', returning local bone transforms.
    pub fn sample_animation(
        &self,
        object_index: i32,
        anim_index: i32,
        time_seconds: f32,
    ) -> Vec<BonePose> {
        let count = self.animation_bone_count(object_index);
        if count <= 0 {
            return Vec::new();
        }
        let mut raw = vec![
            UModelBonePose {
                position: [0.0; 3],
                orientation: [0.0, 0.0, 0.0, 1.0],
            };
            count as usize
        ];
        let written = unsafe {
            umodel_sample_animation(
                self.raw,
                object_index,
                anim_index,
                time_seconds,
                raw.as_mut_ptr(),
                count,
            )
        };
        if written <= 0 {
            return Vec::new();
        }
        raw.truncate(written as usize);
        raw.into_iter()
            .map(|pose| BonePose {
                position: pose.position,
                orientation: pose.orientation,
            })
            .collect()
    }

    /// Load AnimSequence packages that belong to the mesh's character.
    pub fn load_character_animations(&self, object_index: i32, max_packages: i32) -> i32 {
        unsafe { umodel_load_character_animations(self.raw, object_index, max_packages) }.max(0)
    }

    pub fn morph_names(&self, object_index: i32) -> Vec<String> {
        let count = unsafe { umodel_get_morph_count(self.raw, object_index) }.max(0);
        let mut names = Vec::with_capacity(count as usize);
        for index in 0..count {
            let name = unsafe { umodel_get_morph_name(self.raw, object_index, index) };
            names.push(
                unsafe { CStr::from_ptr(name) }
                    .to_string_lossy()
                    .into_owned(),
            );
        }
        names
    }

    pub fn morph_deltas(&self, object_index: i32, morph_index: usize, lod: i32) -> Vec<MorphDelta> {
        let count = unsafe {
            umodel_get_morph_delta_count(self.raw, object_index, morph_index as i32, lod)
        }
        .max(0) as usize;
        if count == 0 {
            return Vec::new();
        }
        let ptr =
            unsafe { umodel_get_morph_deltas(self.raw, object_index, morph_index as i32, lod) };
        if ptr.is_null() {
            return Vec::new();
        }
        let raw = unsafe { std::slice::from_raw_parts(ptr, count) };
        raw.iter()
            .map(|delta| MorphDelta {
                vertex_index: delta.vertex_index.max(0) as usize,
                position_delta: delta.position_delta,
                normal_delta: delta.normal_delta,
            })
            .collect()
    }

    pub fn object_count(&self) -> i32 {
        unsafe { umodel_get_object_count(self.raw) }
    }

    pub fn object_name(&self, index: i32) -> String {
        unsafe {
            CStr::from_ptr(umodel_get_object_name(self.raw, index))
                .to_string_lossy()
                .into_owned()
        }
    }

    pub fn object_class(&self, index: i32) -> String {
        unsafe {
            CStr::from_ptr(umodel_get_object_class(self.raw, index))
                .to_string_lossy()
                .into_owned()
        }
    }

    pub fn object_package(&self, index: i32) -> String {
        unsafe {
            CStr::from_ptr(umodel_get_object_package(self.raw, index))
                .to_string_lossy()
                .into_owned()
        }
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

/// Replace the process-wide AES key list from a `keys.json` file.
/// Returns the number of keys loaded.
pub fn reload_aes_keys(path: &str) -> i32 {
    match CString::new(path) {
        Ok(path) => unsafe { umodel_reload_aes_keys(path.as_ptr()) },
        Err(_) => 0,
    }
}
