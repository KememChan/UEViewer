use glam::{Mat3, Mat4, Quat, Vec3};
mod overlay;
mod theme;

use gpui_kit::assets::IconName;
use gpui_kit::component::scroll::ScrollableElement;
use gpui_kit::component::{
    Icon, ResizableState, h_resizable,
    input::{Input, InputEvent, InputState},
    label::Label,
    resizable_panel,
    spinner::Spinner,
};
use gpui_kit::*;
use smallvec::SmallVec;
use std::cell::RefCell;
use std::rc::Rc;
use std::sync::Arc;
use std::sync::OnceLock;
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::{Duration, Instant};
use umodel_core_sys::{BoneInfo, BonePose, MaterialInfo, MeshData, Session};
use umodel_viewport::{OrbitCamera, ViewportRenderer, ViewportSection, ViewportTexture};

const VIEWPORT_WIDTH: u32 = 1100;
const VIEWPORT_HEIGHT: u32 = 700;

// The native GPU overlay sits above the GPUI window, so reserve thin strips
// of the viewport card for GPUI-drawn badges, toggles and the control hint.
const OVERLAY_TOP_INSET: f32 = 44.0;
const OVERLAY_BOTTOM_INSET: f32 = 40.0;
const OVERLAY_SIDE_INSET: f32 = 1.0;

fn overlay_view_rect(rect: (f32, f32, f32, f32)) -> Option<(f32, f32, f32, f32)> {
    let width = rect.2 - OVERLAY_SIDE_INSET * 2.0;
    let height = rect.3 - OVERLAY_TOP_INSET - OVERLAY_BOTTOM_INSET;
    if width < 8.0 || height < 8.0 {
        return None;
    }
    Some((
        rect.0 + OVERLAY_SIDE_INSET,
        rect.1 + OVERLAY_TOP_INSET,
        width,
        height,
    ))
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum DragMode {
    Orbit,
    Pan,
}

struct LoadedState {
    session: Session,
    packages: Vec<(String, String)>,
    selected_package: Option<String>,
    objects: Vec<(String, String)>,
    mesh_index: Option<usize>,
    status: String,
}

#[derive(Clone, Debug)]
struct AnimationInfo {
    name: String,
    frames: i32,
    rate: f32,
    additive: i32,
}

impl AnimationInfo {
    fn duration(&self) -> f32 {
        let rate = if self.rate > 0.0 { self.rate } else { 30.0 };
        self.frames as f32 / rate
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum ObjectFilter {
    All,
    Meshes,
}

#[derive(Clone)]
enum LibraryRow {
    Header(&'static str, usize),
    Object(usize),
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum PackageCategory {
    All,
    Characters,
    Weapons,
    Environment,
    Effects,
    Ui,
    Audio,
}

impl PackageCategory {
    fn matches(self, path: &str) -> bool {
        match self {
            PackageCategory::All => true,
            PackageCategory::Characters => contains_ignore_ascii_case(path, "/character/"),
            PackageCategory::Weapons => contains_ignore_ascii_case(path, "/weapon/"),
            PackageCategory::Environment => {
                contains_ignore_ascii_case(path, "/environment/")
                    || contains_ignore_ascii_case(path, "/scene/")
                    || contains_ignore_ascii_case(path, "/level/")
                    || contains_ignore_ascii_case(path, "/map/")
            }
            PackageCategory::Effects => {
                contains_ignore_ascii_case(path, "/effect/")
                    || contains_ignore_ascii_case(path, "/fx/")
            }
            PackageCategory::Ui => contains_ignore_ascii_case(path, "/ui/"),
            PackageCategory::Audio => {
                contains_ignore_ascii_case(path, "/audio/")
                    || contains_ignore_ascii_case(path, "wwise")
                    || contains_ignore_ascii_case(path, "/sound/")
            }
        }
    }
}

fn is_mesh_class(class: &str) -> bool {
    (class.contains("SkeletalMesh") || class.contains("StaticMesh"))
        && !class.contains("Socket")
        && !class.contains("Component")
}

fn contains_ignore_ascii_case(haystack: &str, needle: &str) -> bool {
    let needle = needle.as_bytes();
    if needle.is_empty() {
        return true;
    }
    let haystack = haystack.as_bytes();
    if needle.len() > haystack.len() {
        return false;
    }
    haystack
        .windows(needle.len())
        .any(|window| window.eq_ignore_ascii_case(needle))
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum InspectorTab {
    Objects,
    Skeleton,
    Animation,
    Materials,
}

const GAME_WUTHERING_WAVES: i32 = 16777634;

#[derive(Clone)]
struct AesKeyEntry {
    guid: String,
    key: String,
}

#[derive(Clone, Default)]
struct Config {
    game_id: i32,
    game_name: String,
    root: String,
    package: String,
    search: String,
    format: String,
    library_width: f32,
    inspector_width: f32,
    library_collapsed: bool,
    inspector_collapsed: bool,
    timeline_open: bool,
    window_x: f32,
    window_y: f32,
    window_w: f32,
    window_h: f32,
    window_maximized: bool,
}

struct UModelApp {
    renderer: ViewportRenderer,
    overlay: Option<overlay::OverlayWindow>,
    overlay_active: bool,
    image: Arc<RenderImage>,
    camera: OrbitCamera,
    drag_mode: Option<DragMode>,
    last_mouse: Option<(f32, f32)>,
    status: String,
    session: Option<Session>,
    query: Entity<InputState>,
    packages: Rc<Vec<(String, String)>>, // (short name, path)
    recent_packages: Vec<(String, String)>,
    package_category: PackageCategory,
    package_filter_cache: RefCell<(PackageCategory, String, Option<Rc<Vec<usize>>>)>,
    _subscriptions: Vec<Subscription>,
    selected_package: Option<String>,
    objects: Vec<(String, String)>, // (name, class)
    bones: Vec<BoneInfo>,
    bone_ref_world: Vec<Mat4>,
    bone_pose: Vec<Quat>, // extra local rotation applied on top of the ref pose
    bone_local: Vec<BonePose>, // sampled animation locals (empty = rest pose)
    animations: Vec<AnimationInfo>,
    animation_loading: bool,
    selected_animation: Option<usize>,
    animation_time: f32,
    animation_playing: bool,
    animation_speed: f32,
    animation_loop: bool,
    animation_loop_running: bool,
    last_animation_tick: Option<Instant>,
    last_ui_sync: Option<Instant>,
    viewport_dirty: bool,
    perf_ticks: u64,
    wireframe: bool,
    show_grid: bool,
    viewport_rect: Rc<RefCell<Option<(f32, f32, f32, f32)>>>,
    drag_start: Option<(f32, f32)>,
    selected_bone: Option<usize>,
    base_mesh: Option<MeshData>,
    mesh_sections: Vec<ViewportSection>,
    morph_names: Vec<String>,
    active_morphs: Vec<usize>,
    materials: Vec<MaterialInfo>,
    colorize_materials: bool,
    lod: i32,
    lod_count: i32,
    show_skeleton: bool,
    game_id: i32,
    game_name: String,
    root_path: String,
    package_name: String,
    search_pattern: String,
    inspector_tab: InspectorTab,
    object_filter: ObjectFilter,
    selected_object: Option<usize>,
    asset_query: Entity<InputState>,
    keys: Vec<AesKeyEntry>,
    main_key: String,
    keys_path: std::path::PathBuf,
    key_name_input: Entity<InputState>,
    key_value_input: Entity<InputState>,
    revealed_key: Option<usize>,
    reveal_main_key: bool,
    keys_dirty: bool,
    export_dir_input: Entity<InputState>,
    export_message: Option<(String, bool)>,
    exporting: bool,
    workspace_state: Entity<ResizableState>,
    library_width: f32,
    inspector_width: f32,
    library_collapsed: bool,
    inspector_collapsed: bool,
    timeline_open: bool,
    show_package_picker: bool,
    show_keys: bool,
    show_export: bool,
    show_settings: bool,
    timeline_rect: Rc<RefCell<Option<(f32, f32, f32, f32)>>>,
    window_bounds: Option<WindowBounds>,
    settings_root: Entity<InputState>,
    settings_package: Entity<InputState>,
    settings_search: Entity<InputState>,
    settings_export_format: Entity<InputState>,
    export_format: String,
    current_mesh: Option<usize>,
    export_dir: String,
    loading: bool,
}

impl UModelApp {
    fn new(window: &mut Window, cx: &mut Context<Self>) -> anyhow::Result<Self> {
        let mut renderer = ViewportRenderer::new(VIEWPORT_WIDTH, VIEWPORT_HEIGHT)?;
        renderer.clear();
        let wireframe = std::env::var("UMODEL_WIREFRAME").is_ok();
        let show_grid = std::env::var("UMODEL_NO_GRID").is_err();
        renderer.set_wireframe(wireframe);
        renderer.set_grid_visible(show_grid);
        let camera = renderer.default_camera();
        let image = render_image(&mut renderer, camera)?;
        let mut overlay_window = None;
        let mut overlay_active = false;
        match overlay::OverlayWindow::create(&*window) {
            Ok(candidate) => match renderer.attach_overlay(candidate.raw_window_handle()) {
                Ok(()) => {
                    overlay_active = renderer.overlay_attached();
                    overlay_window = Some(candidate);
                }
                Err(error) => eprintln!("zero-copy overlay unavailable: {error:#}"),
            },
            Err(error) => eprintln!("overlay window creation failed: {error:#}"),
        }
        let config = load_config();
        let root_text = std::env::var("UMODEL_GAME_PATH")
            .ok()
            .or_else(|| (!config.root.is_empty()).then(|| config.root.clone()))
            .unwrap_or_else(|| DEFAULT_ROOT.to_string());
        let package_text = std::env::var("UMODEL_PACKAGE")
            .ok()
            .or_else(|| (!config.package.is_empty()).then(|| config.package.clone()))
            .unwrap_or_else(|| "R2T1LiliMd10011".to_string());
        let mut query_text = std::env::var("UMODEL_SEARCH")
            .ok()
            .or_else(|| (!config.search.is_empty()).then(|| config.search.clone()))
            .unwrap_or_default();
        // The old Lili-only default used to drive package discovery; with the
        // full asset browser it would hide every other package.
        if query_text == "R2T1Lili" {
            query_text.clear();
        }
        let export_format_text = std::env::var("UMODEL_EXPORT_FORMAT")
            .ok()
            .or_else(|| (!config.format.is_empty()).then(|| config.format.clone()))
            .unwrap_or_else(|| "uemodel".to_string());
        let game_id = if config.game_id > 0 {
            config.game_id
        } else {
            GAME_WUTHERING_WAVES
        };
        let game_name = if config.game_id > 0 && !config.game_name.is_empty() {
            config.game_name.clone()
        } else {
            "Wuthering Waves".to_string()
        };
        let keys_path = keys_file_path();
        let (main_key, keys) = read_keys_file(&keys_path);
        let export_dir =
            std::env::var("UMODEL_EXPORT_DIR").unwrap_or_else(|_| "exported".to_string());
        let start_sheet = std::env::var("UMODEL_START_SHEET").ok();
        let show_package_picker_on_start = start_sheet.as_deref() == Some("packages");
        let show_keys_on_start = start_sheet.as_deref() == Some("keys");
        let show_export_on_start = start_sheet.as_deref() == Some("export");
        let show_settings_on_start = std::env::var("UMODEL_START_SETTINGS").is_ok()
            || start_sheet.as_deref() == Some("settings");
        let library_width = if config.library_width > 0.0 {
            config.library_width
        } else {
            320.0
        };
        let inspector_width = if config.inspector_width > 0.0 {
            config.inspector_width
        } else {
            360.0
        };
        let library_collapsed = config.library_collapsed;
        let inspector_collapsed = config.inspector_collapsed;
        let timeline_open = config.timeline_open;
        let inspector_tab = match std::env::var("UMODEL_START_TAB").as_deref() {
            Ok("skeleton") => InspectorTab::Skeleton,
            Ok("animation") => InspectorTab::Animation,
            Ok("materials") => InspectorTab::Materials,
            _ => InspectorTab::Objects,
        };
        let query = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("Search all packages…")
                .default_value(query_text.clone())
        });
        let settings_root =
            cx.new(|cx| InputState::new(window, cx).default_value(root_text.clone()));
        let settings_package =
            cx.new(|cx| InputState::new(window, cx).default_value(package_text.clone()));
        let settings_search =
            cx.new(|cx| InputState::new(window, cx).default_value(query_text.clone()));
        let settings_export_format =
            cx.new(|cx| InputState::new(window, cx).default_value(export_format_text.clone()));
        let asset_query = cx.new(|cx| InputState::new(window, cx).placeholder("Filter objects…"));
        let key_name_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("GUID or label (optional)"));
        let key_value_input =
            cx.new(|cx| InputState::new(window, cx).placeholder("0x… 64 hex characters"));
        let export_dir_input = cx.new(|cx| {
            InputState::new(window, cx)
                .placeholder("Export folder")
                .default_value(export_dir.clone())
        });
        let workspace_state = cx.new(|_| ResizableState::default());
        let subscriptions = vec![
            cx.subscribe(&query, |_, _, event: &InputEvent, cx| {
                if matches!(event, InputEvent::Change) {
                    cx.notify();
                }
            }),
            cx.subscribe(&asset_query, |_, _, event: &InputEvent, cx| {
                if matches!(event, InputEvent::Change) {
                    cx.notify();
                }
            }),
            cx.observe_window_bounds(window, |this, window, _cx| {
                this.window_bounds = Some(window.window_bounds());
            }),
        ];
        Ok(Self {
            renderer,
            overlay: overlay_window,
            overlay_active,
            image,
            camera,
            drag_mode: None,
            last_mouse: None,
            status: "Scanning game files…".to_string(),
            session: None,
            query,
            packages: Rc::new(Vec::new()),
            recent_packages: Vec::new(),
            package_category: PackageCategory::All,
            package_filter_cache: RefCell::new((PackageCategory::All, String::new(), None)),
            _subscriptions: subscriptions,
            selected_package: None,
            objects: Vec::new(),
            bones: Vec::new(),
            bone_ref_world: Vec::new(),
            bone_pose: Vec::new(),
            bone_local: Vec::new(),
            animations: Vec::new(),
            animation_loading: false,
            selected_animation: None,
            animation_time: 0.0,
            animation_playing: false,
            animation_speed: 1.0,
            animation_loop: true,
            animation_loop_running: false,
            last_animation_tick: None,
            last_ui_sync: None,
            viewport_dirty: false,
            perf_ticks: 0,
            wireframe,
            show_grid,
            viewport_rect: Rc::new(RefCell::new(None)),
            drag_start: None,
            selected_bone: None,
            base_mesh: None,
            mesh_sections: Vec::new(),
            morph_names: Vec::new(),
            active_morphs: Vec::new(),
            materials: Vec::new(),
            colorize_materials: false,
            lod: 0,
            lod_count: 1,
            show_skeleton: std::env::var("UMODEL_SHOW_SKELETON").is_ok(),
            game_id,
            game_name,
            root_path: root_text,
            package_name: package_text,
            search_pattern: query_text,
            inspector_tab,
            object_filter: ObjectFilter::Meshes,
            selected_object: None,
            asset_query,
            keys,
            main_key,
            keys_path,
            key_name_input,
            key_value_input,
            revealed_key: None,
            reveal_main_key: false,
            keys_dirty: false,
            export_dir_input,
            export_message: None,
            exporting: false,
            workspace_state,
            library_width,
            inspector_width,
            library_collapsed,
            inspector_collapsed,
            timeline_open,
            show_package_picker: show_package_picker_on_start,
            show_keys: show_keys_on_start,
            show_export: show_export_on_start,
            show_settings: show_settings_on_start,
            timeline_rect: Rc::new(RefCell::new(None)),
            window_bounds: Some(window.window_bounds()),
            settings_root,
            settings_package,
            settings_search,
            settings_export_format,
            export_format: export_format_text,
            current_mesh: None,
            export_dir,
            loading: true,
        })
    }

    /// Scan the game and load the default package on a background thread so the
    /// window appears immediately instead of after a 30–60 second freeze.
    fn start_loading(&mut self, cx: &mut Context<Self>) {
        cx.spawn(async move |this, cx| {
            let loaded = cx
                .background_executor()
                .spawn(async move { load_default() })
                .await;
            this.update(cx, |this, cx| this.apply_loaded(loaded, cx))
                .ok();
        })
        .detach();
    }

    fn apply_loaded(&mut self, loaded: LoadedState, cx: &mut Context<Self>) {
        let LoadedState {
            session,
            packages,
            selected_package,
            objects,
            mesh_index,
            status,
        } = loaded;
        self.session = Some(session);
        self.packages = Rc::new(packages);
        {
            let mut cache = self.package_filter_cache.borrow_mut();
            cache.1.clear();
            cache.2 = None;
        }
        self.selected_package = selected_package;
        if let Some(path) = self.selected_package.clone() {
            self.remember_package(&path);
        }
        self.objects = objects;
        self.loading = false;
        match mesh_index {
            Some(index) => {
                self.selected_object = Some(index);
                self.load_mesh(index, cx);
            }
            None => {
                self.status = status;
                cx.notify();
            }
        }
    }

    fn remember_package(&mut self, path: &str) {
        let name = self
            .packages
            .iter()
            .find(|(_, candidate)| candidate == path)
            .map(|(name, _)| name.clone())
            .unwrap_or_else(|| path.rsplit('/').next().unwrap_or(path).to_string());
        self.package_name = name.clone();
        self.recent_packages
            .retain(|(_, candidate)| candidate != path);
        self.recent_packages.insert(0, (name, path.to_string()));
        self.recent_packages.truncate(8);
    }

    fn visible_packages(&self, query: &str) -> Option<Rc<Vec<usize>>> {
        let query = query.trim();
        if query.is_empty() && self.package_category == PackageCategory::All {
            return None;
        }
        {
            let cache = self.package_filter_cache.borrow();
            if cache.0 == self.package_category && cache.1.as_str() == query {
                return cache.2.clone();
            }
        }
        let category = self.package_category;
        let matching: Vec<usize> = self
            .packages
            .iter()
            .enumerate()
            .filter(|(_, (_, path))| {
                category.matches(path)
                    && (query.is_empty() || contains_ignore_ascii_case(path, query))
            })
            .map(|(index, _)| index)
            .collect();
        let result = Rc::new(matching);
        *self.package_filter_cache.borrow_mut() =
            (category, query.to_string(), Some(result.clone()));
        Some(result)
    }

    fn load_package(&mut self, path: String, cx: &mut Context<Self>) {
        if self.loading {
            return;
        }
        self.remember_package(&path);
        self.persist_config();
        let Some(session) = self.session.take() else {
            return;
        };
        self.selected_package = Some(path.clone());
        self.loading = true;
        self.status = format!("Loading {path}…");
        cx.notify();

        cx.spawn(async move |this, cx| {
            let (session, objects, error) = cx
                .background_executor()
                .spawn(async move {
                    if !session.load_package(&path) {
                        let error = session.last_error();
                        return (session, Vec::new(), Some(error));
                    }
                    let mut objects = Vec::with_capacity(session.object_count().max(0) as usize);
                    for i in 0..session.object_count() {
                        objects.push((session.object_name(i), session.object_class(i)));
                    }
                    (session, objects, None)
                })
                .await;

            let _ = this.update(cx, |this, cx| {
                this.session = Some(session);
                this.loading = false;
                match error {
                    Some(error) => {
                        this.status = format!("Load failed: {error}");
                        cx.notify();
                    }
                    None => {
                        this.objects = objects;
                        this.current_mesh = None;
                        this.animations.clear();
                        this.selected_animation = None;
                        this.animation_playing = false;
                        this.animation_loop_running = false;
                        this.bone_local.clear();
                        this.status = format!("{} objects", this.objects.len());
                        let first_mesh = this
                            .objects
                            .iter()
                            .position(|(_, class)| is_mesh_class(class));
                        if let Some(index) = first_mesh {
                            this.load_mesh(index, cx);
                        } else {
                            cx.notify();
                        }
                    }
                }
            });
        })
        .detach();
    }

    fn load_mesh(&mut self, object_index: usize, cx: &mut Context<Self>) {
        self.lod = 0;
        self.load_mesh_lod(object_index, cx);
    }

    fn load_mesh_lod(&mut self, object_index: usize, cx: &mut Context<Self>) {
        let fetched = {
            let Some(session) = self.session.as_ref() else {
                return;
            };
            let lod_count = session.mesh_lod_count(object_index as i32).max(1);
            let lod = self.lod.clamp(0, lod_count - 1);
            let mesh = match session.mesh_data(object_index as i32, lod) {
                Some(mesh) => mesh,
                None => {
                    let error = session.last_error();
                    self.status = format!("Mesh failed: {error}");
                    cx.notify();
                    return;
                }
            };
            let raw_sections = session.mesh_sections(object_index as i32, lod);
            let materials = session.materials(object_index as i32, lod);
            let bones = session.bones(object_index as i32);
            let morph_names = session.morph_names(object_index as i32);
            let mut sections = Vec::with_capacity(raw_sections.len());
            let mut textured = 0;
            for section in &raw_sections {
                let texture = session
                    .material_texture(object_index as i32, lod, section.material_index, 0)
                    .and_then(|texture| {
                        let expected = texture.width as usize * texture.height as usize * 4;
                        if texture.width == 0
                            || texture.height == 0
                            || texture.rgba.len() < expected
                        {
                            eprintln!(
                                "section {}: invalid texture {}x{} ({} bytes, need {})",
                                section.material_index,
                                texture.width,
                                texture.height,
                                texture.rgba.len(),
                                expected
                            );
                            None
                        } else {
                            Some(ViewportTexture {
                                width: texture.width,
                                height: texture.height,
                                rgba: texture.rgba,
                            })
                        }
                    });
                if texture.is_some() {
                    textured += 1;
                }
                sections.push(ViewportSection {
                    first_index: section.first_index,
                    index_count: section.index_count,
                    texture,
                });
            }
            if sections.is_empty() {
                sections.push(ViewportSection {
                    first_index: 0,
                    index_count: mesh.indices.len() as u32,
                    texture: None,
                });
            }
            Ok::<_, String>((
                mesh,
                sections,
                materials,
                textured,
                bones,
                morph_names,
                lod,
                lod_count,
            ))
        };
        let (mesh, sections, materials, textured, bones, morph_names, lod, lod_count) =
            match fetched {
                Ok(value) => value,
                Err(error) => {
                    self.status = format!("Mesh failed: {error}");
                    cx.notify();
                    return;
                }
            };

        self.current_mesh = Some(object_index);
        self.lod = lod;
        self.lod_count = lod_count;
        self.base_mesh = Some(mesh.clone());
        self.mesh_sections = sections.clone();
        self.morph_names = morph_names;
        self.active_morphs.clear();
        self.materials = materials.clone();
        let view_sections = self.view_sections();
        self.bones = bones;
        self.bone_pose = vec![Quat::IDENTITY; self.bones.len()];
        self.bone_local.clear();
        self.bone_ref_world = compute_bone_worlds(&self.bones, &[], &[]);
        self.selected_bone = None;

        let mesh_result = if mesh.bone_indices.len() == mesh.positions.len()
            && mesh.bone_weights.len() == mesh.positions.len()
        {
            self.renderer.set_mesh_sections_skinned(
                &mesh.positions,
                &mesh.normals,
                &mesh.uvs,
                &mesh.indices,
                &mesh.bone_indices,
                &mesh.bone_weights,
                &view_sections,
            )
        } else {
            self.renderer.set_mesh_sections(
                &mesh.positions,
                &mesh.normals,
                &mesh.uvs,
                &mesh.indices,
                &view_sections,
            )
        };
        if let Err(error) = mesh_result {
            self.status = format!("Viewport failed: {error:#}");
            cx.notify();
            return;
        }
        self.renderer.set_pose(&[]);
        if self.show_skeleton {
            let lines = self.skeleton_lines();
            self.renderer.set_skeleton_lines(&lines);
        } else {
            self.renderer.set_skeleton_lines(&[]);
        }
        self.camera = self.renderer.default_camera();
        self.present_viewport(cx);
        if let Some((name, class)) = self.objects.get(object_index) {
            self.status = format!(
                "{name} ({class})  {} verts / {} tris  |  LOD {}/{}  |  {} bones  |  {} mats, {} tex",
                mesh.positions.len(),
                mesh.indices.len() / 3,
                lod + 1,
                lod_count,
                self.bones.len(),
                materials.len(),
                textured
            );
        }
        if self.animations.is_empty()
            && self.selected_animation.is_none()
            && !self.animation_loading
            && !self.bones.is_empty()
        {
            self.load_animations(cx);
        }
        cx.notify();
    }

    fn rerender(&mut self, cx: &mut Context<Self>) {
        self.camera.yaw += 0.25;
        self.redraw(cx);
    }

    /// Render the viewport without rebuilding the GPUI element tree.
    fn render_viewport(&mut self) {
        if self.overlay_active {
            let Some((width, height)) = self.sync_overlay_geometry() else {
                return;
            };
            if let Err(error) = self.renderer.render_overlay(self.camera, width, height) {
                eprintln!("overlay render failed: {error:#}");
            }
        } else {
            match render_image(&mut self.renderer, self.camera) {
                Ok(image) => self.image = image,
                Err(error) => eprintln!("viewport render failed: {error:#}"),
            }
        }
    }

    /// Keep the native overlay positioned over the inset viewport rect.
    fn sync_overlay_geometry(&mut self) -> Option<(u32, u32)> {
        let hidden = self.overlay_hidden();
        let overlay = self.overlay.as_mut()?;
        if hidden {
            overlay.hide();
            return None;
        }
        let rect = (*self.viewport_rect.borrow())?;
        let view = overlay_view_rect(rect)?;
        let size = overlay.place(view);
        if std::env::var("UMODEL_OVERLAY_DEBUG").is_ok() {
            eprintln!("overlay sync: rect={rect:?} view={view:?} size={size:?}");
        }
        Some(size)
    }

    fn present_viewport(&mut self, cx: &mut Context<Self>) {
        self.render_viewport();
        cx.notify();
    }

    fn redraw(&mut self, cx: &mut Context<Self>) {
        self.present_viewport(cx);
    }

    fn select_bone(&mut self, index: usize, cx: &mut Context<Self>) {
        self.selected_bone = Some(index);
        if let Some(bone) = self.bones.get(index) {
            self.status = format!("Bone: {} (parent {})", bone.name, bone.parent_index);
        }
        cx.notify();
    }

    fn rotate_selected_bone(&mut self, cx: &mut Context<Self>) {
        let Some(index) = self.selected_bone else {
            self.status = "Select a bone in the Skeleton list first".to_string();
            cx.notify();
            return;
        };
        if index >= self.bone_pose.len() {
            return;
        }
        let delta = Quat::from_rotation_z(20.0_f32.to_radians());
        self.bone_pose[index] = delta * self.bone_pose[index];
        if let Some(bone) = self.bones.get(index) {
            self.status = format!("Rotated {} by 20 degrees", bone.name);
        }
        self.apply_pose(cx);
        cx.notify();
    }

    fn upload_vertices(
        &mut self,
        positions: &[[f32; 3]],
        normals: &[[f32; 3]],
        cx: &mut Context<Self>,
    ) {
        let Some(base) = self.base_mesh.clone() else {
            return;
        };
        let sections = self.view_sections();
        if let Err(error) = self.renderer.set_mesh_sections_skinned(
            positions,
            normals,
            &base.uvs,
            &base.indices,
            &base.bone_indices,
            &base.bone_weights,
            &sections,
        ) {
            self.status = format!("Viewport failed: {error:#}");
            cx.notify();
            return;
        }
        if self.bones.is_empty() {
            self.present_viewport(cx);
        } else {
            self.apply_pose(cx);
            cx.notify();
        }
    }

    fn apply_morph(&mut self, name: String, cx: &mut Context<Self>) {
        let Some(object_index) = self.current_mesh else {
            return;
        };
        let Some(base) = self.base_mesh.clone() else {
            return;
        };
        let Some(morph_index) = self
            .morph_names
            .iter()
            .position(|candidate| candidate == &name)
        else {
            self.status = format!("Morph {name} has no vertex deltas");
            cx.notify();
            return;
        };
        if let Some(index) = self
            .active_morphs
            .iter()
            .position(|&active| active == morph_index)
        {
            self.active_morphs.remove(index);
        } else {
            self.active_morphs.push(morph_index);
        }
        self.rebuild_morphs(&base, object_index, cx);
    }

    fn rebuild_morphs(&mut self, base: &MeshData, object_index: usize, cx: &mut Context<Self>) {
        let mut positions = base.positions.clone();
        let mut normals = base.normals.clone();
        let mut total_deltas = 0;
        {
            let Some(session) = self.session.as_ref() else {
                return;
            };
            for &morph_index in &self.active_morphs {
                let mut deltas = session.morph_deltas(object_index as i32, morph_index, 0);
                if deltas.is_empty() {
                    deltas = session.morph_deltas(object_index as i32, morph_index, 1);
                }
                total_deltas += deltas.len();
                for delta in &deltas {
                    if let Some(position) = positions.get_mut(delta.vertex_index) {
                        position[0] += delta.position_delta[0];
                        position[1] += delta.position_delta[1];
                        position[2] += delta.position_delta[2];
                    }
                    if let Some(normal) = normals.get_mut(delta.vertex_index) {
                        normal[0] += delta.normal_delta[0];
                        normal[1] += delta.normal_delta[1];
                        normal[2] += delta.normal_delta[2];
                    }
                }
            }
        }
        let summary = if self.active_morphs.is_empty() {
            "Morphs cleared".to_string()
        } else {
            let names = self
                .active_morphs
                .iter()
                .filter_map(|&index| self.morph_names.get(index).map(String::as_str))
                .collect::<Vec<_>>()
                .join(", ");
            format!("Morphs: {names} ({total_deltas} deltas)")
        };
        self.status = summary;
        self.upload_vertices(&positions, &normals, cx);
    }

    fn clear_morph(&mut self, cx: &mut Context<Self>) {
        let Some(base) = self.base_mesh.clone() else {
            return;
        };
        self.active_morphs.clear();
        self.status = "Morphs cleared".to_string();
        self.upload_vertices(&base.positions, &base.normals, cx);
    }

    fn apply_settings(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let root = self.settings_root.read(cx).value().trim().to_string();
        let package = self.settings_package.read(cx).value().trim().to_string();
        let search = self.settings_search.read(cx).value().trim().to_string();
        let export_format = self
            .settings_export_format
            .read(cx)
            .value()
            .trim()
            .to_lowercase();
        self.export_format = if export_format.is_empty() {
            "uemodel".to_string()
        } else {
            export_format
        };
        if root.is_empty() {
            self.status = "Game root cannot be empty".to_string();
            cx.notify();
            return;
        }
        let package = if package.is_empty() {
            self.package_name.clone()
        } else {
            package
        };
        self.show_settings = false;
        self.viewport_dirty = true;
        self.query
            .update(cx, |state, cx| state.set_value(search.clone(), window, cx));
        self.restart_scan(root, package, search, cx);
    }

    fn welcome_visible(&self) -> bool {
        self.packages.is_empty()
    }

    fn overlay_hidden(&self) -> bool {
        self.show_package_picker
            || self.show_keys
            || self.show_export
            || self.show_settings
            || self.welcome_visible()
    }

    fn install_window_hooks(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let entity = cx.entity();
        window.on_window_should_close(cx, move |window, cx| {
            let entity = entity.clone();
            entity.update(cx, |this, cx| {
                this.window_bounds = Some(window.window_bounds());
                this.persist_config();
                cx.notify();
            });
            true
        });
    }

    fn browse_game_root(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let mut dialog = rfd::FileDialog::new().set_title("Choose a game Content folder");
        if std::path::Path::new(&self.root_path).exists() {
            dialog = dialog.set_directory(std::path::Path::new(&self.root_path));
        }
        let Some(path) = dialog.pick_folder() else {
            return;
        };
        let root = path.to_string_lossy().into_owned();
        self.settings_root
            .update(cx, |state, cx| state.set_value(root, window, cx));
        cx.notify();
    }

    fn persist_config(&self) {
        let bounds = self
            .window_bounds
            .as_ref()
            .map(|bounds| bounds.get_bounds())
            .unwrap_or_default();
        let maximized = matches!(
            self.window_bounds.as_ref(),
            Some(WindowBounds::Maximized(_)) | Some(WindowBounds::Fullscreen(_))
        );
        save_config(&Config {
            game_id: self.game_id,
            game_name: self.game_name.clone(),
            root: self.root_path.clone(),
            package: self
                .package_name
                .strip_suffix(".uasset")
                .unwrap_or(&self.package_name)
                .to_string(),
            search: self.search_pattern.clone(),
            format: self.export_format.clone(),
            library_width: self.library_width,
            inspector_width: self.inspector_width,
            library_collapsed: self.library_collapsed,
            inspector_collapsed: self.inspector_collapsed,
            timeline_open: self.timeline_open,
            window_x: f32::from(bounds.origin.x),
            window_y: f32::from(bounds.origin.y),
            window_w: f32::from(bounds.size.width),
            window_h: f32::from(bounds.size.height),
            window_maximized: maximized,
        });
    }

    fn restart_scan(
        &mut self,
        root: String,
        package: String,
        search: String,
        cx: &mut Context<Self>,
    ) {
        self.root_path = root.clone();
        self.package_name = package.clone();
        self.search_pattern = search.clone();
        self.selected_object = None;
        self.export_message = None;
        self.persist_config();
        self.loading = true;
        self.status = format!("Scanning {root}…");
        cx.notify();

        let previous = self.session.take();
        let game_id = self.game_id;
        cx.spawn(async move |this, cx| {
            let loaded = cx
                .background_executor()
                .spawn(async move {
                    if let Some(previous) = previous {
                        previous.clear_objects();
                        drop(previous);
                    }
                    load_workspace(&root, &package, &search, game_id)
                })
                .await;
            this.update(cx, |this, cx| this.apply_loaded(loaded, cx))
                .ok();
        })
        .detach();
    }

    fn open_game_folder(&mut self, cx: &mut Context<Self>) {
        let mut dialog = rfd::FileDialog::new().set_title("Choose a game Content folder");
        if std::path::Path::new(&self.root_path).exists() {
            dialog = dialog.set_directory(std::path::Path::new(&self.root_path));
        }
        let Some(path) = dialog.pick_folder() else {
            return;
        };
        let root = path.to_string_lossy().into_owned();
        self.game_name = "Wuthering Waves".to_string();
        let package = self.package_name.clone();
        let search = self.search_pattern.clone();
        self.restart_scan(root, package, search, cx);
    }

    fn select_object(&mut self, index: usize, cx: &mut Context<Self>) {
        let Some((name, class)) = self.objects.get(index).cloned() else {
            return;
        };
        self.selected_object = Some(index);
        if class.contains("MorphTarget") {
            self.apply_morph(name, cx);
        } else if is_mesh_class(&class) {
            self.load_mesh(index, cx);
        }
        cx.notify();
    }

    fn copy_text(&mut self, text: String, cx: &mut Context<Self>) {
        cx.write_to_clipboard(ClipboardItem::new_string(text));
        self.status = "Copied to clipboard".to_string();
        cx.notify();
    }

    fn add_key(&mut self, cx: &mut Context<Self>) {
        let name = self.key_name_input.read(cx).value().trim().to_string();
        let raw = self.key_value_input.read(cx).value().trim().to_string();
        if !valid_aes_key(&raw) {
            self.status = "AES key must be 0x followed by 64 hex characters".to_string();
            cx.notify();
            return;
        }
        let key = format!("0x{}", raw[2..].to_ascii_uppercase());
        if self
            .keys
            .iter()
            .any(|entry| entry.key.eq_ignore_ascii_case(&key))
        {
            self.status = "That AES key is already in the list".to_string();
            cx.notify();
            return;
        }
        let name = if name.is_empty() {
            format!("Dynamic key {}", self.keys.len() + 1)
        } else {
            name
        };
        self.keys.push(AesKeyEntry { guid: name, key });
        self.keys_dirty = true;
        self.status = format!("Added key · {} total (save to apply)", self.keys.len());
        cx.notify();
    }

    fn remove_key(&mut self, index: usize, cx: &mut Context<Self>) {
        if index >= self.keys.len() {
            return;
        }
        self.keys.remove(index);
        if let Some(revealed) = self.revealed_key {
            if revealed == index {
                self.revealed_key = None;
            } else if revealed > index {
                self.revealed_key = Some(revealed - 1);
            }
        }
        self.keys_dirty = true;
        self.status = format!("Removed key · {} remaining", self.keys.len());
        cx.notify();
    }

    fn persist_keys(&mut self, rescan: bool, cx: &mut Context<Self>) {
        match write_keys_file(&self.keys_path, &self.main_key, &self.keys) {
            Ok(()) => {
                let loaded =
                    umodel_core_sys::reload_aes_keys(self.keys_path.to_string_lossy().as_ref());
                self.keys_dirty = false;
                self.status = format!("Saved {} AES keys · core loaded {loaded}", self.keys.len());
                cx.notify();
                if rescan {
                    let root = self.root_path.clone();
                    let package = self.package_name.clone();
                    let search = self.search_pattern.clone();
                    self.restart_scan(root, package, search, cx);
                }
            }
            Err(error) => {
                self.status = format!("Failed to save keys: {error}");
                cx.notify();
            }
        }
    }

    fn import_keys(&mut self, cx: &mut Context<Self>) {
        let mut dialog = rfd::FileDialog::new().set_title("Import AES keys");
        if let Some(parent) = self.keys_path.parent() {
            dialog = dialog.set_directory(parent);
        }
        let Some(path) = dialog.pick_file() else {
            return;
        };
        let (main_key, imported) = read_keys_file(&path);
        if !main_key.is_empty() {
            self.main_key = main_key;
        }
        let mut added = 0;
        for entry in imported {
            if !self
                .keys
                .iter()
                .any(|existing| existing.key.eq_ignore_ascii_case(&entry.key))
            {
                self.keys.push(entry);
                added += 1;
            }
        }
        self.keys_dirty = true;
        self.status = format!("Imported {added} keys · {} total", self.keys.len());
        cx.notify();
    }

    fn browse_export_dir(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let mut dialog = rfd::FileDialog::new().set_title("Choose export folder");
        let start = std::path::Path::new(&self.export_dir);
        if start.exists() {
            dialog = dialog.set_directory(start);
        }
        let Some(path) = dialog.pick_folder() else {
            return;
        };
        let directory = path.to_string_lossy().into_owned();
        self.export_dir = directory.clone();
        self.export_dir_input
            .update(cx, |state, cx| state.set_value(directory, window, cx));
        cx.notify();
    }

    fn open_export_folder(&mut self) {
        let _ = std::fs::create_dir_all(&self.export_dir);
        let _ = std::process::Command::new("explorer")
            .arg(&self.export_dir)
            .spawn();
    }

    fn export_now(&mut self, cx: &mut Context<Self>) {
        let directory = self.export_dir_input.read(cx).value().trim().to_string();
        let directory = if directory.is_empty() {
            self.export_dir.clone()
        } else {
            directory
        };
        self.run_export(directory, cx);
    }

    fn run_export(&mut self, directory: String, cx: &mut Context<Self>) {
        if self.exporting {
            return;
        }
        let Some(index) = self.current_mesh else {
            let message = "Load a mesh before exporting".to_string();
            self.export_message = Some((message.clone(), false));
            self.status = message;
            cx.notify();
            return;
        };
        self.export_dir = directory.clone();
        if let Err(error) = std::fs::create_dir_all(&directory) {
            let message = format!("Export directory failed: {error}");
            self.export_message = Some((message.clone(), false));
            self.status = message;
            cx.notify();
            return;
        }
        let format = match self.export_format.to_lowercase().as_str() {
            "gltf" | "glb" => 1,
            "psk" => 2,
            "md5" => 3,
            _ => 0,
        };
        let format_name: &'static str = match format {
            1 => "glTF",
            2 => "PSK",
            3 => "MD5",
            _ => "uemodel",
        };
        let Some(session) = self.session.take() else {
            let message = "No session is available for export".to_string();
            self.export_message = Some((message.clone(), false));
            self.status = message;
            cx.notify();
            return;
        };
        self.exporting = true;
        self.export_message = Some((format!("Exporting {format_name}…"), true));
        self.status = format!("Exporting {format_name} to {directory}…");
        cx.notify();

        let task_directory = directory.clone();
        cx.spawn(async move |this, cx| {
            let (session, exported, error) = cx
                .background_executor()
                .spawn(async move {
                    let exported =
                        session.export_mesh_format(index as i32, &task_directory, format);
                    let error = if exported {
                        String::new()
                    } else {
                        session.last_error()
                    };
                    (session, exported, error)
                })
                .await;
            let _ = this.update(cx, |this, cx| {
                // If a rescan started while the export was running, keep the
                // newly loaded session instead of restoring the exported one.
                if this.session.is_none() {
                    this.session = Some(session);
                }
                this.exporting = false;
                if exported {
                    let message = format!("Exported {format_name} to {directory}");
                    if std::env::var("UMODEL_EXPORT_DEBUG").is_ok() {
                        eprintln!("export ok: {message}");
                    }
                    this.export_message = Some((message.clone(), true));
                    this.status = message;
                    this.persist_config();
                } else {
                    let message = format!("Export failed: {error}");
                    this.export_message = Some((message.clone(), false));
                    this.status = message;
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn render_settings(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let field = |id: &'static str, title: &'static str, input: &Entity<InputState>| {
            div()
                .flex()
                .flex_col()
                .gap(px(4.))
                .child(
                    Label::new(title)
                        .id(id)
                        .text_xs()
                        .text_color(theme::text_secondary()),
                )
                .child(Input::new(input).w_full())
        };

        div()
            .absolute()
            .inset_0()
            .flex()
            .items_center()
            .justify_center()
            .bg(rgba(0x050608B8))
            .child(
                div()
                    .flex()
                    .flex_col()
                    .gap(px(10.))
                    .w(px(580.))
                    .p(px(20.))
                    .rounded(px(14.))
                    .bg(theme::surface())
                    .border_1()
                    .border_color(theme::border())
                    .shadow(vec![
                        BoxShadow::new(px(0.), px(24.), hsla(0.0, 0.0, 0.0, 0.55))
                            .blur_radius(px(48.)),
                    ])
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_between()
                            .gap(px(8.))
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .child(
                                        Label::new("Workspace")
                                            .text_lg()
                                            .font_weight(FontWeight::BOLD),
                                    )
                                    .child(
                                        Label::new("Game files, package and export defaults")
                                            .text_xs()
                                            .text_color(theme::text_tertiary()),
                                    ),
                            )
                            .child(
                                ui_icon_button("settings-close", IconName::X, false).on_click(
                                    cx.listener(|this, _, _, cx| {
                                        this.show_settings = false;
                                        this.viewport_dirty = true;
                                        cx.notify();
                                    }),
                                ),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_col()
                            .gap(px(4.))
                            .child(
                                Label::new("Game root")
                                    .id("settings-root-label")
                                    .text_xs()
                                    .text_color(theme::text_secondary()),
                            )
                            .child(
                                div()
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .gap(px(4.))
                                    .child(
                                        div()
                                            .flex_1()
                                            .min_w_0()
                                            .child(Input::new(&self.settings_root).w_full()),
                                    )
                                    .child(
                                        ui_button(
                                            "settings-browse",
                                            "Browse",
                                            false,
                                            Some(IconName::FolderOpen),
                                        )
                                        .on_click(
                                            cx.listener(|this, _, window, cx| {
                                                this.browse_game_root(window, cx)
                                            }),
                                        ),
                                    ),
                            ),
                    )
                    .child(field("settings-package", "Package", &self.settings_package))
                    .child(field(
                        "settings-search",
                        "Package filter (optional)",
                        &self.settings_search,
                    ))
                    .child(field(
                        "settings-format",
                        "Export format (uemodel / gltf / psk / md5)",
                        &self.settings_export_format,
                    ))
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_end()
                            .gap(px(6.))
                            .child(
                                ui_small_button("settings-reset-layout", "Reset layout", false)
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.library_collapsed = false;
                                        this.inspector_collapsed = false;
                                        this.library_width = 320.0;
                                        this.inspector_width = 360.0;
                                        this.timeline_open = true;
                                        this.workspace_state.update(cx, |state, cx| {
                                            state.resize_panel(0, px(320.), window, cx);
                                            state.resize_panel(2, px(360.), window, cx);
                                        });
                                        this.viewport_dirty = true;
                                        cx.notify();
                                    })),
                            )
                            .child(div().flex_1())
                            .child(
                                ui_button("settings-cancel", "Cancel", false, Some(IconName::X))
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.show_settings = false;
                                        this.viewport_dirty = true;
                                        cx.notify();
                                    })),
                            )
                            .child(
                                ui_button("settings-apply", "Apply", true, Some(IconName::Check))
                                    .on_click(cx.listener(|this, _, window, cx| {
                                        this.apply_settings(window, cx)
                                    })),
                            ),
                    )
                    .with_animation(
                        "settings-sheet",
                        Animation::new(Duration::from_millis(160))
                            .with_easing(|t| 1.0 - (1.0 - t).powi(3)),
                        |this, delta| this.opacity(delta),
                    ),
            )
    }

    fn skeleton_lines(&self) -> Vec<[f32; 3]> {
        if self.bones.is_empty() {
            return Vec::new();
        }
        let worlds = compute_bone_worlds(&self.bones, &self.bone_local, &self.bone_pose);
        let bounds = self.base_mesh.as_ref().map(|mesh| {
            let min = Vec3::from_array(mesh.bounds_min);
            let max = Vec3::from_array(mesh.bounds_max);
            ((min + max) * 0.5, (max - min).length() * 0.5)
        });
        let limit = bounds.map(|(_, radius)| radius * 1.8);
        let center = bounds.map(|(center, _)| center);
        let has_biped_prefix = self
            .bones
            .iter()
            .any(|bone| bone.name.starts_with("Bip001"));
        let mut points = Vec::with_capacity(self.bones.len() * 2);
        for (index, bone) in self.bones.iter().enumerate() {
            let parent = bone.parent_index;
            if parent < 0 || parent as usize >= worlds.len() {
                continue;
            }
            if has_biped_prefix
                && (!bone.name.starts_with("Bip001")
                    || !self.bones[parent as usize].name.starts_with("Bip001"))
            {
                continue;
            }
            if has_biped_prefix
                && (!bone.name.starts_with("Bip001")
                    || !self.bones[parent as usize].name.starts_with("Bip001"))
            {
                continue;
            }
            let start = worlds[parent as usize].transform_point3(Vec3::ZERO);
            let end = worlds[index].transform_point3(Vec3::ZERO);
            if let (Some(center), Some(limit)) = (center, limit) {
                if (start - center).length() > limit || (end - center).length() > limit {
                    continue;
                }
            }
            points.push(start.to_array());
            points.push(end.to_array());
        }
        points
    }

    fn view_sections(&self) -> Vec<ViewportSection> {
        self.mesh_sections
            .iter()
            .enumerate()
            .map(|(index, section)| {
                if section.texture.is_some() || !self.colorize_materials {
                    section.clone()
                } else {
                    let name = self
                        .materials
                        .get(index)
                        .map(|material| material.name.as_str())
                        .unwrap_or("");
                    ViewportSection {
                        first_index: section.first_index,
                        index_count: section.index_count,
                        texture: Some(ViewportTexture {
                            width: 1,
                            height: 1,
                            rgba: material_color(name).to_vec(),
                        }),
                    }
                }
            })
            .collect()
    }

    fn toggle_material_colors(&mut self, cx: &mut Context<Self>) {
        self.colorize_materials = !self.colorize_materials;
        let Some(base) = self.base_mesh.clone() else {
            return;
        };
        self.status = if self.colorize_materials {
            "Material colors on".to_string()
        } else {
            "Material colors off".to_string()
        };
        self.upload_vertices(&base.positions, &base.normals, cx);
    }

    fn toggle_skeleton(&mut self, cx: &mut Context<Self>) {
        self.show_skeleton = !self.show_skeleton;
        if self.show_skeleton {
            let lines = self.skeleton_lines();
            self.renderer.set_skeleton_lines(&lines);
            self.status = "Skeleton overlay on".to_string();
        } else {
            self.renderer.set_skeleton_lines(&[]);
            self.status = "Skeleton overlay off".to_string();
        }
        self.redraw(cx);
    }

    fn toggle_wireframe(&mut self, cx: &mut Context<Self>) {
        self.wireframe = !self.wireframe;
        self.renderer.set_wireframe(self.wireframe);
        self.status = if self.wireframe {
            "Wireframe on".to_string()
        } else {
            "Wireframe off".to_string()
        };
        self.redraw(cx);
    }

    fn toggle_grid(&mut self, cx: &mut Context<Self>) {
        self.show_grid = !self.show_grid;
        self.renderer.set_grid_visible(self.show_grid);
        self.status = if self.show_grid {
            "Grid on".to_string()
        } else {
            "Grid off".to_string()
        };
        self.redraw(cx);
    }

    fn pick_bone(&mut self, position: Point<Pixels>, cx: &mut Context<Self>) {
        if std::env::var("UMODEL_PICK_DEBUG").is_ok() {
            eprintln!(
                "PICK click at ({}, {}) rect={:?}",
                f32::from(position.x),
                f32::from(position.y),
                *self.viewport_rect.borrow()
            );
        }
        if let Some(start) = self.drag_start {
            let dx = f32::from(position.x) - start.0;
            let dy = f32::from(position.y) - start.1;
            if dx * dx + dy * dy > 64.0 {
                return;
            }
        }
        let Some((rx, ry, rw, rh)) = *self.viewport_rect.borrow() else {
            return;
        };
        if rw <= 0.0 || rh <= 0.0 || self.bones.is_empty() {
            return;
        }
        let (u, v, view_proj) = if self.overlay_active {
            let Some(view) = overlay_view_rect((rx, ry, rw, rh)) else {
                return;
            };
            let local_x = f32::from(position.x) - view.0;
            let local_y = f32::from(position.y) - view.1;
            if local_x < 0.0 || local_y < 0.0 || local_x > view.2 || local_y > view.3 {
                return;
            }
            (
                local_x / view.2,
                local_y / view.3,
                self.renderer
                    .view_projection_for(self.camera, view.2 / view.3),
            )
        } else {
            let (image_w, image_h) = self.renderer.size();
            let image_w = image_w as f32;
            let image_h = image_h as f32;
            let scale = (rw / image_w).min(rh / image_h);
            let content_w = image_w * scale;
            let content_h = image_h * scale;
            let offset_x = (rw - content_w) * 0.5;
            let offset_y = (rh - content_h) * 0.5;
            let local_x = f32::from(position.x) - rx - offset_x;
            let local_y = f32::from(position.y) - ry - offset_y;
            if local_x < 0.0 || local_y < 0.0 || local_x > content_w || local_y > content_h {
                return;
            }
            (
                local_x / content_w,
                local_y / content_h,
                self.renderer.view_projection(self.camera),
            )
        };
        let worlds = compute_bone_worlds(&self.bones, &self.bone_local, &self.bone_pose);
        let mut best: Option<(usize, f32)> = None;
        for (index, world) in worlds.iter().enumerate() {
            let clip = view_proj * world.transform_point3(Vec3::ZERO).extend(1.0);
            if clip.w <= 1e-4 {
                continue;
            }
            let ndc = clip.truncate() / clip.w;
            if !(-1.0..=1.0).contains(&ndc.z) {
                continue;
            }
            let bone_u = ndc.x * 0.5 + 0.5;
            let bone_v = 0.5 - ndc.y * 0.5;
            let d2 = (bone_u - u) * (bone_u - u) + (bone_v - v) * (bone_v - v);
            if d2 < 0.0018 && best.is_none_or(|(_, best_d)| d2 < best_d) {
                best = Some((index, d2));
            }
        }
        if let Some((index, _)) = best {
            if std::env::var("UMODEL_PICK_DEBUG").is_ok() {
                if let Some(bone) = self.bones.get(index) {
                    eprintln!("PICK selected {} ({})", index, bone.name);
                }
            }
            self.select_bone(index, cx);
        } else {
            if std::env::var("UMODEL_PICK_DEBUG").is_ok() {
                eprintln!("PICK none at u={u:.3} v={v:.3}");
            }
            self.status = "Click near a joint to select a bone".to_string();
            cx.notify();
        }
    }

    fn next_lod(&mut self, cx: &mut Context<Self>) {
        let Some(object_index) = self.current_mesh else {
            self.status = "Load a mesh first".to_string();
            cx.notify();
            return;
        };
        if self.lod_count <= 1 {
            self.status = "Mesh has only one LOD".to_string();
            cx.notify();
            return;
        }
        self.lod = (self.lod + 1) % self.lod_count;
        self.load_mesh_lod(object_index, cx);
    }

    fn reset_camera(&mut self, cx: &mut Context<Self>) {
        self.frame_current_pose();
        self.status = "Camera framed".to_string();
        self.redraw(cx);
    }

    fn reset_pose(&mut self, cx: &mut Context<Self>) {
        for rotation in &mut self.bone_pose {
            *rotation = Quat::IDENTITY;
        }
        self.status = "Pose reset".to_string();
        self.apply_pose(cx);
        cx.notify();
    }

    fn posed_bounds(&self) -> Option<(Vec3, Vec3)> {
        let mesh = self.base_mesh.as_ref()?;
        if self.bones.is_empty() {
            return None;
        }
        let posed = compute_bone_worlds(&self.bones, &self.bone_local, &self.bone_pose);
        let mut skin = Vec::with_capacity(posed.len());
        for (world, reference) in posed.iter().zip(self.bone_ref_world.iter()) {
            skin.push(*world * reference.inverse());
        }
        let mut min = Vec3::splat(f32::INFINITY);
        let mut max = Vec3::splat(f32::NEG_INFINITY);
        for (i, p) in mesh.positions.iter().enumerate() {
            let pi = Vec3::from_array(*p);
            let idx = mesh.bone_indices[i];
            let w = mesh.bone_weights[i];
            let mut acc = Vec3::ZERO;
            let mut wsum = 0.0f32;
            for k in 0..8 {
                if w[k] > 0.0 && (idx[k] as usize) < skin.len() {
                    acc += skin[idx[k] as usize].transform_point3(pi) * w[k];
                    wsum += w[k];
                }
            }
            if wsum > 0.0 {
                acc /= wsum;
                if acc.is_finite() {
                    min = min.min(acc);
                    max = max.max(acc);
                }
            }
        }
        if min.is_finite() && max.is_finite() {
            Some((min, max))
        } else {
            None
        }
    }

    fn frame_current_pose(&mut self) {
        if let Some((min, max)) = self.posed_bounds() {
            self.camera.target = (min + max) * 0.5;
            self.camera.distance = ((max - min).length() * 0.5).max(24.0) * 2.4;
        } else {
            self.camera = self.renderer.default_camera();
        }
    }
    fn apply_pose(&mut self, _cx: &mut Context<Self>) {
        if self.bones.is_empty() {
            return;
        }
        let posed = compute_bone_worlds(&self.bones, &self.bone_local, &self.bone_pose);
        let mut skin = Vec::with_capacity(posed.len());
        for (world, reference) in posed.iter().zip(self.bone_ref_world.iter()) {
            skin.push(*world * reference.inverse());
        }
        let debug_anim = std::env::var("UMODEL_ANIM_DEBUG").is_ok()
            || std::env::var("UMODEL_ANIM_REFIT").is_ok();
        if debug_anim {
            if let Some(mesh) = &self.base_mesh {
                let mut min = Vec3::splat(f32::INFINITY);
                let mut max = Vec3::splat(f32::NEG_INFINITY);
                let mut bad = 0usize;
                for (i, p) in mesh.positions.iter().enumerate() {
                    let pi = Vec3::from_array(*p);
                    let idx = mesh.bone_indices[i];
                    let w = mesh.bone_weights[i];
                    let mut acc = Vec3::ZERO;
                    let mut wsum = 0.0f32;
                    for k in 0..8 {
                        if w[k] > 0.0 && (idx[k] as usize) < skin.len() {
                            acc += skin[idx[k] as usize].transform_point3(pi) * w[k];
                            wsum += w[k];
                        }
                    }
                    if wsum > 0.0 {
                        acc /= wsum;
                        if !acc.is_finite() {
                            bad += 1;
                            continue;
                        }
                        min = min.min(acc);
                        max = max.max(acc);
                    }
                }
                if std::env::var("UMODEL_ANIM_REFIT").is_ok() && min.is_finite() && max.is_finite()
                {
                    self.camera.target = (min + max) * 0.5;
                    self.camera.distance = (max - min).length().max(20.0) * 1.35;
                }
                if std::env::var("UMODEL_ANIM_DEBUG").is_ok() {
                    let rest = mesh
                        .bounds_min
                        .into_iter()
                        .zip(mesh.bounds_max)
                        .collect::<Vec<_>>();
                    eprintln!(
                        "ANIM_BOUNDS min={:?} max={:?} bones={} nonfinite={} camera_target={:?} camera_distance={:.1} rest={:?}",
                        min,
                        max,
                        skin.len(),
                        bad,
                        self.camera.target,
                        self.camera.distance,
                        rest
                    );
                    for label in [
                        "Root",
                        "Bip001",
                        "Bip001Pelvis",
                        "Bip001Spine2",
                        "Bip001Head",
                        "Bip001LHand",
                    ] {
                        if let Some(index) = self.bones.iter().position(|b| b.name == label) {
                            let p = posed[index].transform_point3(Vec3::ZERO);
                            let r = self.bone_ref_world[index].transform_point3(Vec3::ZERO);
                            eprintln!(
                                "  BONE {label} world=({:.1},{:.1},{:.1}) rest=({:.1},{:.1},{:.1})",
                                p.x, p.y, p.z, r.x, r.y, r.z
                            );
                        }
                    }
                }
            }
        }
        self.renderer.set_pose(&skin);
        if self.show_skeleton {
            let lines = self.skeleton_lines();
            self.renderer.set_skeleton_lines(&lines);
        }
        self.render_viewport();
    }

    fn load_animations(&mut self, cx: &mut Context<Self>) {
        if self.animation_loading || self.loading {
            return;
        }
        let Some(mesh_index) = self.current_mesh else {
            self.status = "Load a mesh before loading animations".to_string();
            cx.notify();
            return;
        };
        let Some(session) = self.session.take() else {
            return;
        };
        self.animation_loading = true;
        self.status = "Loading animations…".to_string();
        cx.notify();
        cx.spawn(async move |this, cx| {
            let (session, infos, count) = cx
                .background_executor()
                .spawn(async move {
                    session.load_character_animations(mesh_index as i32, 0);
                    let count = session.animation_count(mesh_index as i32).max(0);
                    let mut infos = Vec::with_capacity(count as usize);
                    for i in 0..count {
                        infos.push(AnimationInfo {
                            name: session.animation_name(mesh_index as i32, i),
                            frames: session.animation_frame_count(mesh_index as i32, i),
                            rate: session.animation_rate(mesh_index as i32, i),
                            additive: session.animation_additive(mesh_index as i32, i),
                        });
                    }
                    (session, infos, count)
                })
                .await;
            let _ = this.update(cx, |this, cx| {
                this.session = Some(session);
                this.animation_loading = false;
                let mut infos = infos;
                // Only full-body (non-additive) clips are complete animations.
                // The additive ribbon/hair tracks are secondary layers that
                // require a base pose, so they are not listed on their own.
                infos.retain(|anim| anim.additive == 0);
                infos.sort_by(|a, b| a.name.cmp(&b.name));
                let full_body = infos.len();
                this.animations = infos;
                this.status = format!("Loaded {full_body} full-body animations");
                if count > 0 && std::env::var("UMODEL_ANIM_AUTOPLAY").is_ok() {
                    let wanted = std::env::var("UMODEL_ANIM_NAME").ok();
                    let index = wanted
                        .as_deref()
                        .and_then(|needle| {
                            this.animations
                                .iter()
                                .position(|anim| anim.name.contains(needle))
                        })
                        .unwrap_or(0);
                    if std::env::var("UMODEL_ANIM_DEBUG").is_ok() {
                        eprintln!(
                            "autoplay selected index={} name={} additive={}",
                            index, this.animations[index].name, this.animations[index].additive
                        );
                    }
                    this.selected_animation = Some(index);
                    this.animation_time = std::env::var("UMODEL_ANIM_TIME")
                        .ok()
                        .and_then(|value| value.parse::<f32>().ok())
                        .unwrap_or(0.0);
                    if std::env::var("UMODEL_ANIM_TIME").is_ok() {
                        this.animation_speed = 0.0;
                    }
                    this.animation_playing = true;
                    this.last_animation_tick = Some(Instant::now());
                }
                cx.notify();
            });
        })
        .detach();
    }

    fn select_animation(&mut self, index: usize, cx: &mut Context<Self>) {
        if index >= self.animations.len() {
            return;
        }
        self.selected_animation = Some(index);
        self.animation_time = 0.0;
        self.status = format!("Animation: {}", self.animations[index].name);
        self.apply_animation_pose(cx);
        self.frame_current_pose();
        self.render_viewport();
        cx.notify();
    }

    fn toggle_playback(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if self.selected_animation.is_none() {
            self.status = "Select an animation first".to_string();
            cx.notify();
            return;
        }
        self.animation_playing = !self.animation_playing;
        if self.animation_playing {
            let duration = self
                .selected_animation
                .and_then(|index| self.animations.get(index))
                .map(|anim| anim.duration())
                .unwrap_or(0.0);
            if duration > 0.0 && self.animation_time >= duration - 0.001 {
                self.animation_time = 0.0;
            }
            self.last_animation_tick = Some(Instant::now());
            self.start_animation_loop(window, cx);
            self.status = "Playing".to_string();
        } else {
            self.status = "Paused".to_string();
        }
        cx.notify();
    }

    fn start_animation_loop(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if self.animation_loop_running {
            return;
        }
        self.animation_loop_running = true;
        schedule_animation_tick(window, cx.entity());
    }

    fn tick_animation(&mut self, cx: &mut Context<Self>) {
        if !self.animation_playing {
            return;
        }
        let now = Instant::now();
        let dt = self
            .last_animation_tick
            .map(|last| now.duration_since(last).as_secs_f32())
            .unwrap_or(0.0)
            .min(0.1);
        self.last_animation_tick = Some(now);
        let Some(index) = self.selected_animation else {
            return;
        };
        let duration = self
            .animations
            .get(index)
            .map(|anim| anim.duration())
            .unwrap_or(0.0)
            .max(0.001);
        let next = self.animation_time + dt * self.animation_speed;
        let stopped = if self.animation_loop {
            self.animation_time = next.rem_euclid(duration);
            false
        } else if next >= duration {
            self.animation_time = duration;
            self.animation_playing = false;
            self.status = "Paused".to_string();
            true
        } else {
            self.animation_time = next;
            false
        };
        let work_start = Instant::now();
        self.apply_animation_pose(cx);
        if std::env::var("UMODEL_PERF_DEBUG").is_ok() {
            self.perf_ticks = self.perf_ticks.wrapping_add(1);
            if self.perf_ticks % 30 == 0 {
                eprintln!(
                    "PERF tick interval={:.1}ms pose+render={:.1}ms",
                    dt * 1000.0,
                    work_start.elapsed().as_secs_f32() * 1000.0
                );
            }
        }
        // The 3D view already updated; rebuild the GPUI panel only a few times
        // per second so the timeline label does not thrash the whole UI.
        let ui_ms = std::env::var("UMODEL_ANIM_UI_MS")
            .ok()
            .and_then(|value| value.parse::<u128>().ok())
            .unwrap_or(33);
        if self
            .last_ui_sync
            .map_or(true, |last| last.elapsed().as_millis() >= ui_ms)
        {
            self.last_ui_sync = Some(Instant::now());
            cx.notify();
        }
        if stopped {
            cx.notify();
        }
    }

    fn toggle_animation_loop(&mut self, cx: &mut Context<Self>) {
        self.animation_loop = !self.animation_loop;
        cx.notify();
    }

    fn apply_animation_pose(&mut self, cx: &mut Context<Self>) {
        let (Some(object_index), Some(anim_index)) = (self.current_mesh, self.selected_animation)
        else {
            self.bone_local.clear();
            self.apply_pose(cx);
            return;
        };
        let additive = self
            .animations
            .get(anim_index)
            .map(|anim| anim.additive)
            .unwrap_or(0);
        let mut locals = {
            let Some(session) = self.session.as_ref() else {
                return;
            };
            session.sample_animation(object_index as i32, anim_index as i32, self.animation_time)
        };
        if locals.len() != self.bones.len() {
            return;
        }
        // Keep the character in place: strip locational root motion (the game
        // applies it through code/motion warping, which a viewer does not run).
        for (index, bone) in self.bones.iter().enumerate() {
            let is_root = bone.parent_index < 0 || bone.parent_index as usize >= index;
            if is_root {
                if let Some(local) = locals.get_mut(index) {
                    local.position = bone.position;
                }
            }
        }
        if additive != 0 {
            // WuWa's exposed sequences are additive local-space ribbon/secondary
            // tracks: each key is a delta from the reference pose. Compose the
            // delta onto the bind rotation and keep the reference translation
            // (the additive base pose itself is not shipped with these assets).
            for (index, local) in locals.iter_mut().enumerate() {
                if let Some(bone) = self.bones.get(index) {
                    let reference = normalize_quat(bone.orientation);
                    let delta = normalize_quat(local.orientation);
                    let composed = reference * delta;
                    local.orientation = [composed.x, composed.y, composed.z, composed.w];
                    local.position = bone.position;
                }
            }
        }
        self.bone_local = locals;
        self.apply_pose(cx);
    }

    fn cycle_animation_speed(&mut self, cx: &mut Context<Self>) {
        self.animation_speed = if self.animation_speed < 0.75 {
            1.0
        } else if self.animation_speed < 1.25 {
            1.5
        } else if self.animation_speed < 1.75 {
            2.0
        } else {
            0.5
        };
        cx.notify();
    }

    fn clear_animation(&mut self, cx: &mut Context<Self>) {
        self.animation_playing = false;
        self.selected_animation = None;
        self.animation_time = 0.0;
        self.bone_local.clear();
        self.apply_pose(cx);
        cx.notify();
    }
}

fn schedule_animation_tick(window: &mut Window, entity: Entity<UModelApp>) {
    window.on_next_frame(move |window, app| {
        if !entity.read(app).animation_playing {
            entity.update(app, |this, _| this.animation_loop_running = false);
            return;
        }
        entity.update(app, |this, cx| this.tick_animation(cx));
        schedule_animation_tick(window, entity);
    });
}

fn pan_camera(camera: &mut OrbitCamera, dx: f32, dy: f32) {
    let cos_pitch = camera.pitch.cos();
    let forward = Vec3::new(
        -cos_pitch * camera.yaw.cos(),
        -cos_pitch * camera.yaw.sin(),
        -camera.pitch.sin(),
    );
    let right = forward.cross(Vec3::Z).normalize_or_zero();
    let up = right.cross(forward).normalize_or_zero();
    let scale = camera.distance * 0.0015;
    camera.target -= right * (dx * scale);
    camera.target += up * (dy * scale);
}

fn normalize_quat(values: [f32; 4]) -> Quat {
    let raw = Quat::from_xyzw(values[0], values[1], values[2], values[3]);
    if raw.length_squared() > 1e-8 {
        raw.normalize()
    } else {
        Quat::IDENTITY
    }
}

/// Compose local bone transforms into world matrices. `locals` holds sampled
/// animation transforms (empty = use the mesh reference pose); `extra_pose`
/// holds manual rotations layered on top.
fn compute_bone_worlds(bones: &[BoneInfo], locals: &[BonePose], extra_pose: &[Quat]) -> Vec<Mat4> {
    let mut worlds = vec![Mat4::IDENTITY; bones.len()];
    for (index, bone) in bones.iter().enumerate() {
        let (position, base) = match locals.get(index) {
            Some(local) => (
                Vec3::from_array(local.position),
                normalize_quat(local.orientation),
            ),
            None => (
                Vec3::from_array(bone.position),
                normalize_quat(bone.orientation),
            ),
        };
        let extra = extra_pose.get(index).copied().unwrap_or(Quat::IDENTITY);
        let parent = bone.parent_index;
        let has_parent = parent >= 0 && (parent as usize) < index;
        let (parent_axis, parent_origin) = if has_parent {
            let world = worlds[parent as usize];
            (Mat3::from_mat4(world).transpose(), world.w_axis.truncate())
        } else {
            (Mat3::IDENTITY, Vec3::ZERO)
        };

        // Replicates UEViewer's CCoords: local axis rows, then
        // A_world = A_local * A_parent and P_world = P_parent + A_parent * P_local.
        let local_rotation = if has_parent {
            extra * base
        } else {
            (extra * base).conjugate()
        };
        let axis = Mat3::from_quat(local_rotation) * parent_axis;
        let origin = parent_origin + parent_axis.transpose() * position;
        // CCoords::UnTransformPoint applies the transposed axis.
        worlds[index] = Mat4::from_translation(origin) * Mat4::from_mat3(axis.transpose());
    }
    worlds
}

const MATERIAL_PALETTE: [[u8; 4]; 12] = [
    [188, 112, 112, 255],
    [112, 160, 188, 255],
    [150, 188, 112, 255],
    [188, 164, 112, 255],
    [160, 112, 188, 255],
    [112, 188, 168, 255],
    [188, 132, 160, 255],
    [132, 148, 188, 255],
    [176, 176, 112, 255],
    [140, 176, 140, 255],
    [188, 132, 112, 255],
    [132, 164, 176, 255],
];

fn material_color(name: &str) -> [u8; 4] {
    let mut hash: u32 = 2166136261;
    for byte in name.bytes() {
        hash ^= byte as u32;
        hash = hash.wrapping_mul(16777619);
    }
    MATERIAL_PALETTE[(hash as usize) % MATERIAL_PALETTE.len()]
}

fn render_image(
    renderer: &mut ViewportRenderer,
    camera: OrbitCamera,
) -> anyhow::Result<Arc<RenderImage>> {
    let mut rgba = renderer.render_rgba(camera)?;
    // GPUI's RenderImage expects BGRA byte order.
    for pixel in rgba.chunks_exact_mut(4) {
        pixel.swap(0, 2);
    }
    let (width, height) = renderer.size();
    if let Ok(path) = std::env::var("UMODEL_ANIM_SNAPSHOT") {
        static SNAPSHOT_START: OnceLock<Instant> = OnceLock::new();
        static SNAPSHOT_TAKEN: AtomicBool = AtomicBool::new(false);
        let start = SNAPSHOT_START.get_or_init(Instant::now);
        let delay_ms = std::env::var("UMODEL_ANIM_SNAPSHOT_MS")
            .ok()
            .and_then(|value| value.parse::<u64>().ok())
            .unwrap_or(12000);
        if start.elapsed().as_millis() as u64 >= delay_ms
            && !SNAPSHOT_TAKEN.swap(true, Ordering::SeqCst)
        {
            let mut rgb = rgba.clone();
            for pixel in rgb.chunks_exact_mut(4) {
                pixel.swap(0, 2);
            }
            if let Some(buffer) = image::RgbaImage::from_raw(width, height, rgb) {
                let _ = buffer.save(&path);
            }
        }
    }
    let buffer = image::RgbaImage::from_raw(width, height, rgba)
        .ok_or_else(|| anyhow::anyhow!("invalid viewport image buffer"))?;
    let frame = image::Frame::new(buffer);
    Ok(Arc::new(RenderImage::new(SmallVec::from_elem(frame, 1))))
}

const DEFAULT_ROOT: &str = r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content";

fn app_dir() -> std::path::PathBuf {
    std::env::current_exe()
        .ok()
        .and_then(|path| path.parent().map(|parent| parent.to_path_buf()))
        .unwrap_or_else(|| std::path::PathBuf::from("."))
}

fn config_path() -> std::path::PathBuf {
    app_dir().join("ueviewer.ini")
}

fn load_config() -> Config {
    let mut config = Config {
        timeline_open: true,
        ..Config::default()
    };
    let Ok(text) = std::fs::read_to_string(config_path()) else {
        return config;
    };
    for line in text.lines() {
        let Some((key, value)) = line.split_once('=') else {
            continue;
        };
        let value = value.trim();
        match key.trim() {
            "game_id" => config.game_id = value.parse().unwrap_or(0),
            "game_name" => config.game_name = value.to_string(),
            "root" => config.root = value.to_string(),
            "package" => config.package = value.to_string(),
            "search" => config.search = value.to_string(),
            "format" => config.format = value.to_string(),
            "library_width" => config.library_width = value.parse().unwrap_or(0.0),
            "inspector_width" => config.inspector_width = value.parse().unwrap_or(0.0),
            "library_collapsed" => config.library_collapsed = value == "1",
            "inspector_collapsed" => config.inspector_collapsed = value == "1",
            "timeline_open" => config.timeline_open = value != "0",
            "window_x" => config.window_x = value.parse().unwrap_or(0.0),
            "window_y" => config.window_y = value.parse().unwrap_or(0.0),
            "window_w" => config.window_w = value.parse().unwrap_or(0.0),
            "window_h" => config.window_h = value.parse().unwrap_or(0.0),
            "window_maximized" => config.window_maximized = value == "1",
            _ => {}
        }
    }
    // The old discovery default filtered everything down to Lili. The browser
    // now shows the full asset tree by default.
    if config.search == "R2T1Lili" {
        config.search.clear();
    }
    config
}

fn save_config(config: &Config) {
    let path = config_path();
    if let Some(parent) = path.parent() {
        let _ = std::fs::create_dir_all(parent);
    }
    let text = format!(
        "game_id={}\ngame_name={}\nroot={}\npackage={}\nsearch={}\nformat={}\n\
library_width={:.1}\ninspector_width={:.1}\nlibrary_collapsed={}\ninspector_collapsed={}\ntimeline_open={}\n\
window_x={:.1}\nwindow_y={:.1}\nwindow_w={:.1}\nwindow_h={:.1}\nwindow_maximized={}\n",
        config.game_id,
        config.game_name,
        config.root,
        config.package,
        config.search,
        config.format,
        config.library_width,
        config.inspector_width,
        config.library_collapsed as u8,
        config.inspector_collapsed as u8,
        config.timeline_open as u8,
        config.window_x,
        config.window_y,
        config.window_w,
        config.window_h,
        config.window_maximized as u8,
    );
    if let Err(error) = std::fs::write(&path, text) {
        eprintln!("config save failed: {error}");
    }
}

fn keys_file_path() -> std::path::PathBuf {
    let beside_exe = app_dir().join("keys.json");
    if beside_exe.exists() {
        return beside_exe;
    }
    let cwd = std::env::current_dir()
        .unwrap_or_else(|_| std::path::PathBuf::from("."))
        .join("keys.json");
    if cwd.exists() {
        return cwd;
    }
    beside_exe
}

fn extract_hex_token(line: &str) -> Option<String> {
    let bytes = line.as_bytes();
    let mut index = 0;
    while index + 66 <= bytes.len() {
        if bytes[index] == b'0' && (bytes[index + 1] == b'x' || bytes[index + 1] == b'X') {
            let mut hex = String::with_capacity(64);
            let mut valid = true;
            for offset in 0..64 {
                let byte = bytes[index + 2 + offset];
                if !byte.is_ascii_hexdigit() {
                    valid = false;
                    break;
                }
                hex.push(byte as char);
            }
            let after = bytes.get(index + 66).copied();
            if valid && after.map_or(true, |byte| !byte.is_ascii_hexdigit()) {
                return Some(format!("0x{}", hex.to_ascii_uppercase()));
            }
        }
        index += 1;
    }
    None
}

fn read_keys_file(path: &std::path::Path) -> (String, Vec<AesKeyEntry>) {
    let Ok(text) = std::fs::read_to_string(path) else {
        return (String::new(), Vec::new());
    };
    let mut main_key = String::new();
    let mut keys = Vec::new();
    let mut pending_guid: Option<String> = None;
    for line in text.lines() {
        if line.contains("\"mainKey\"") {
            if let Some(key) = extract_hex_token(line) {
                main_key = key;
            }
            continue;
        }
        if line.contains("\"guid\"") {
            if let Some(start) = line.find("\"guid\"") {
                if let Some(colon) = line[start..].find(':') {
                    let rest = &line[start + colon + 1..];
                    if let Some(open) = rest.find('"') {
                        if let Some(close) = rest[open + 1..].find('"') {
                            pending_guid = Some(rest[open + 1..open + 1 + close].to_string());
                        }
                    }
                }
            }
        }
        if line.contains("\"key\"") {
            if let Some(key) = extract_hex_token(line) {
                let guid = pending_guid
                    .take()
                    .unwrap_or_else(|| format!("Dynamic key {}", keys.len() + 1));
                keys.push(AesKeyEntry { guid, key });
            }
        }
    }
    (main_key, keys)
}

fn escape_json(value: &str) -> String {
    value.replace('\\', "\\\\").replace('"', "\\\"")
}

fn write_keys_file(
    path: &std::path::Path,
    main_key: &str,
    keys: &[AesKeyEntry],
) -> std::io::Result<()> {
    if let Some(parent) = path.parent() {
        let _ = std::fs::create_dir_all(parent);
    }
    let mut out = String::new();
    out.push_str("{\n  \"dynamicKeys\": [\n");
    for (index, entry) in keys.iter().enumerate() {
        out.push_str("    {\n");
        out.push_str(&format!(
            "      \"guid\": \"{}\",\n",
            escape_json(&entry.guid)
        ));
        out.push_str(&format!("      \"key\": \"{}\"\n", escape_json(&entry.key)));
        out.push_str("    }");
        if index + 1 < keys.len() {
            out.push(',');
        }
        out.push('\n');
    }
    out.push_str("  ],\n");
    out.push_str(&format!("  \"mainKey\": \"{}\"\n", escape_json(main_key)));
    out.push_str("}\n");
    std::fs::write(path, out)
}

fn valid_aes_key(value: &str) -> bool {
    let value = value.trim();
    if !(value.starts_with("0x") || value.starts_with("0X")) {
        return false;
    }
    let hex = &value[2..];
    hex.len() == 64 && hex.bytes().all(|byte| byte.is_ascii_hexdigit())
}

fn load_default() -> LoadedState {
    let config = load_config();
    let root = std::env::var("UMODEL_GAME_PATH")
        .ok()
        .or_else(|| (!config.root.is_empty()).then(|| config.root.clone()))
        .unwrap_or_else(|| DEFAULT_ROOT.to_string());
    let package = std::env::var("UMODEL_PACKAGE")
        .ok()
        .or_else(|| (!config.package.is_empty()).then(|| config.package.clone()))
        .unwrap_or_else(|| "R2T1LiliMd10011".to_string());
    let search = std::env::var("UMODEL_SEARCH")
        .ok()
        .or_else(|| (!config.search.is_empty()).then(|| config.search.clone()))
        .unwrap_or_else(|| "R2T1Lili".to_string());
    let game_id = if config.game_id > 0 {
        config.game_id
    } else {
        GAME_WUTHERING_WAVES
    };
    load_workspace(&root, &package, &search, game_id)
}

fn load_workspace(root: &str, package: &str, _search: &str, game_id: i32) -> LoadedState {
    let session = Session::new().expect("core session");
    // This build of the core targets Wuthering Waves. Never leave the global
    // game override at -1: the WuWa package path is not safe under the generic
    // UE4 profile.
    let game_id = if game_id > 0 {
        game_id
    } else {
        GAME_WUTHERING_WAVES
    };
    session.set_game_override(game_id);
    println!("Scanning {root}");
    if !session.set_root(&root) {
        let error = session.last_error();
        return LoadedState {
            session,
            packages: Vec::new(),
            selected_package: None,
            objects: Vec::new(),
            mesh_index: None,
            status: format!("Failed to scan game: {error}"),
        };
    }

    // Mount the whole game, not a single character: the browser searches and
    // filters all packages in memory.
    let found = session.find_packages("");
    let mut packages: Vec<(String, String)> = found
        .names
        .into_iter()
        .zip(found.paths.into_iter())
        .collect();
    packages.sort_unstable_by(|a, b| a.1.cmp(&b.1));

    println!("Loading {package}");
    if !session.load_package(&package) {
        let error = session.last_error();
        return LoadedState {
            session,
            packages,
            selected_package: None,
            objects: Vec::new(),
            mesh_index: None,
            status: format!("Failed to load package: {error}"),
        };
    }

    let mut objects = Vec::with_capacity(session.object_count().max(0) as usize);
    for i in 0..session.object_count() {
        objects.push((session.object_name(i), session.object_class(i)));
    }

    let mesh_index = objects.iter().position(|(_, class)| is_mesh_class(class));
    let status = match mesh_index {
        Some(_) => format!("{} objects", objects.len()),
        None => "No mesh object found in package".to_string(),
    };
    let selected_package = packages
        .iter()
        .find(|(name, _)| {
            name.strip_suffix(".uasset")
                .is_some_and(|stem| stem.eq_ignore_ascii_case(package))
        })
        .or_else(|| packages.iter().find(|(_, path)| path.contains(package)))
        .map(|(_, path)| path.clone());

    LoadedState {
        session,
        packages,
        selected_package,
        objects,
        mesh_index,
        status,
    }
}

fn ui_button(
    id: &'static str,
    label: impl Into<SharedString>,
    primary: bool,
    icon: Option<IconName>,
) -> Stateful<Div> {
    let base = div()
        .id(id)
        .h(px(32.))
        .px(px(13.))
        .rounded(px(theme::RADIUS_SM))
        .flex()
        .flex_row()
        .items_center()
        .justify_center()
        .gap(px(6.))
        .cursor_pointer();
    let styled = if primary {
        base.bg(theme::accent())
            .text_color(theme::accent_text())
            .hover(|s| s.bg(theme::accent_warm()))
    } else {
        base.bg(theme::surface_soft())
            .text_color(theme::text_secondary())
            .border_1()
            .border_color(theme::border())
            .hover(|s| s.bg(theme::surface_hover()).text_color(theme::text()))
    };
    styled
        .children(icon.map(|name| Icon::new(name).size(px(14.))))
        .child(Label::new(label).text_size(px(12.)))
}

fn ui_small_button(
    id: &'static str,
    label: impl Into<SharedString>,
    active: bool,
) -> Stateful<Div> {
    div()
        .id(id)
        .h(px(26.))
        .px(px(9.))
        .rounded(px(7.))
        .flex()
        .items_center()
        .justify_center()
        .cursor_pointer()
        .bg(if active {
            theme::accent_soft()
        } else {
            theme::surface_soft()
        })
        .text_color(if active {
            theme::accent_warm()
        } else {
            theme::text_secondary()
        })
        .border_1()
        .border_color(if active {
            theme::selection_border()
        } else {
            theme::border()
        })
        .hover(|s| s.bg(theme::surface_hover()).text_color(theme::text()))
        .child(Label::new(label).text_size(px(11.)))
}

fn ui_badge(id: &'static str, label: impl Into<SharedString>) -> Stateful<Div> {
    div()
        .id(id)
        .h(px(22.))
        .px(px(8.))
        .rounded(px(6.))
        .flex()
        .items_center()
        .bg(theme::overlay())
        .border_1()
        .border_color(theme::border())
        .child(
            Label::new(label)
                .text_size(px(10.))
                .text_color(theme::text_secondary()),
        )
}

fn ui_icon_button(id: &'static str, icon: IconName, active: bool) -> Stateful<Div> {
    div()
        .id(id)
        .size(px(30.))
        .rounded(px(7.))
        .flex()
        .items_center()
        .justify_center()
        .cursor_pointer()
        .bg(if active {
            theme::accent_soft()
        } else {
            theme::transparent()
        })
        .text_color(if active {
            theme::accent_warm()
        } else {
            theme::text_secondary()
        })
        .hover(|s| s.bg(theme::surface_hover()).text_color(theme::text()))
        .child(Icon::new(icon).size(px(15.)))
}

fn ui_stat_row(
    id: &'static str,
    label: &'static str,
    value: impl Into<SharedString>,
) -> Stateful<Div> {
    div()
        .id(id)
        .flex()
        .flex_row()
        .items_center()
        .justify_between()
        .gap(px(10.))
        .child(
            Label::new(label)
                .text_size(px(11.))
                .text_color(theme::text_tertiary()),
        )
        .child(
            Label::new(value.into())
                .text_size(px(11.5))
                .text_color(theme::text_secondary()),
        )
}

fn ui_tab(id: &'static str, label: &'static str, active: bool) -> Stateful<Div> {
    div()
        .id(id)
        .flex_1()
        .h(px(28.))
        .rounded(px(6.))
        .flex()
        .items_center()
        .justify_center()
        .cursor_pointer()
        .bg(if active {
            theme::surface_raised()
        } else {
            theme::transparent()
        })
        .text_color(if active {
            theme::text()
        } else {
            theme::text_tertiary()
        })
        .hover(|s| s.text_color(theme::text()))
        .child(Label::new(label).text_size(px(11.5)))
}

fn ui_field(id: &'static str, label: &'static str, input: &Entity<InputState>) -> Stateful<Div> {
    div()
        .id(id)
        .flex()
        .flex_col()
        .gap(px(5.))
        .child(
            Label::new(label)
                .text_size(px(11.))
                .text_color(theme::text_secondary()),
        )
        .child(Input::new(input).w_full())
}

fn ui_empty(
    id: &'static str,
    icon: IconName,
    title: &'static str,
    body: &'static str,
) -> Stateful<Div> {
    div()
        .id(id)
        .flex_1()
        .flex()
        .flex_col()
        .items_center()
        .justify_center()
        .gap(px(8.))
        .p(px(24.))
        .child(
            div()
                .size(px(42.))
                .rounded(px(12.))
                .bg(theme::surface_soft())
                .flex()
                .items_center()
                .justify_center()
                .child(
                    Icon::new(icon)
                        .size(px(20.))
                        .text_color(theme::text_tertiary()),
                ),
        )
        .child(
            Label::new(title)
                .text_size(px(13.))
                .font_weight(FontWeight::MEDIUM),
        )
        .child(
            Label::new(body)
                .text_size(px(11.5))
                .text_color(theme::text_tertiary()),
        )
}

impl UModelApp {
    fn keys_total(&self) -> usize {
        self.keys.len() + usize::from(!self.main_key.is_empty())
    }

    fn visible_objects(&self, query: &str) -> Vec<usize> {
        let needle = query.to_lowercase();
        self.objects
            .iter()
            .enumerate()
            .filter(|(_, (name, class))| {
                let matches_filter = match self.object_filter {
                    // Morph targets are modifiers shown in Details, not
                    // standalone entries in the object library.
                    ObjectFilter::All => !class.contains("MorphTarget"),
                    ObjectFilter::Meshes => is_mesh_class(class),
                };
                matches_filter && (needle.is_empty() || name.to_lowercase().contains(&needle))
            })
            .map(|(index, _)| index)
            .collect()
    }

    fn open_package_picker(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.show_package_picker = true;
        self.show_keys = false;
        self.show_export = false;
        self.show_settings = false;
        self.viewport_dirty = true;
        self.query.update(cx, |state, cx| state.focus(window, cx));
        cx.notify();
    }

    fn open_keys(&mut self, cx: &mut Context<Self>) {
        self.show_keys = true;
        self.show_package_picker = false;
        self.show_export = false;
        self.show_settings = false;
        self.viewport_dirty = true;
        cx.notify();
    }

    fn open_export(&mut self, cx: &mut Context<Self>) {
        self.show_export = true;
        self.show_package_picker = false;
        self.show_keys = false;
        self.show_settings = false;
        self.viewport_dirty = true;
        cx.notify();
    }

    fn open_settings(&mut self, cx: &mut Context<Self>) {
        self.show_settings = true;
        self.show_package_picker = false;
        self.show_keys = false;
        self.show_export = false;
        self.viewport_dirty = true;
        cx.notify();
    }

    fn close_sheets(&mut self, cx: &mut Context<Self>) {
        self.show_package_picker = false;
        self.show_keys = false;
        self.show_export = false;
        self.show_settings = false;
        self.viewport_dirty = true;
        cx.notify();
    }

    fn render_topbar(&self, cx: &mut Context<Self>) -> AnyElement {
        let game_name = self.game_name.clone();
        let package_name = self.package_name.clone();
        let keys = self.keys_total();
        let keys_dirty = self.keys_dirty;
        let library_open = !self.library_collapsed;
        let inspector_open = !self.inspector_collapsed;

        div()
            .h(px(theme::TITLEBAR_H))
            .flex_shrink_0()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(10.))
            .px(px(14.))
            .border_b_1()
            .border_color(theme::divider())
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(8.))
                    .child(
                        div()
                            .size(px(26.))
                            .rounded(px(8.))
                            .bg(linear_gradient(
                                135.0,
                                linear_color_stop(theme::accent(), 0.0),
                                linear_color_stop(theme::accent_warm(), 1.0),
                            ))
                            .flex()
                            .items_center()
                            .justify_center()
                            .child(
                                Label::new("U")
                                    .text_size(px(13.))
                                    .font_weight(FontWeight::BOLD)
                                    .text_color(theme::accent_text()),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_col()
                            .child(
                                Label::new("UEViewer")
                                    .text_size(px(12.))
                                    .font_weight(FontWeight::BOLD),
                            )
                            .child(
                                Label::new("ASSET STUDIO")
                                    .text_size(px(8.))
                                    .text_color(theme::text_muted()),
                            ),
                    ),
            )
            .child(div().w(px(1.)).h(px(20.)).bg(theme::divider()))
            .child(
                div()
                    .id("top-workspace")
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(6.))
                    .cursor_pointer()
                    .rounded(px(6.))
                    .px(px(4.))
                    .py(px(2.))
                    .hover(|s| s.bg(theme::surface_hover()))
                    .on_click(cx.listener(|this, _, _, cx| this.open_settings(cx)))
                    .child(
                        Icon::new(IconName::Gamepad2)
                            .size(px(13.))
                            .text_color(theme::text_tertiary()),
                    )
                    .child(
                        Label::new(game_name)
                            .text_size(px(11.5))
                            .text_color(theme::text_secondary()),
                    )
                    .child(
                        Icon::new(IconName::ChevronRight)
                            .size(px(11.))
                            .text_color(theme::text_muted()),
                    )
                    .child(
                        Label::new(package_name)
                            .text_size(px(10.5))
                            .text_color(theme::text_tertiary())
                            .truncate(),
                    ),
            )
            .child(div().flex_1())
            .child(
                div()
                    .id("top-search")
                    .h(px(30.))
                    .w(px(270.))
                    .px(px(9.))
                    .rounded(px(8.))
                    .bg(theme::surface_soft())
                    .border_1()
                    .border_color(theme::border())
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(7.))
                    .cursor_pointer()
                    .hover(|s| {
                        s.bg(theme::surface_hover())
                            .border_color(theme::border_strong())
                    })
                    .on_click(
                        cx.listener(|this, _, window, cx| this.open_package_picker(window, cx)),
                    )
                    .child(
                        Icon::new(IconName::Search)
                            .size(px(13.))
                            .text_color(theme::text_tertiary()),
                    )
                    .child(
                        Label::new("Search packages")
                            .text_size(px(11.5))
                            .text_color(theme::text_tertiary()),
                    )
                    .child(div().flex_1())
                    .child(theme::count_chip(self.packages.len())),
            )
            .child(
                ui_icon_button("top-library", IconName::PanelLeft, library_open).on_click(
                    cx.listener(|this, _, _, cx| {
                        this.library_collapsed = !this.library_collapsed;
                        this.viewport_dirty = true;
                        cx.notify();
                    }),
                ),
            )
            .child(
                ui_icon_button("top-inspector", IconName::PanelRight, inspector_open).on_click(
                    cx.listener(|this, _, _, cx| {
                        this.inspector_collapsed = !this.inspector_collapsed;
                        this.viewport_dirty = true;
                        cx.notify();
                    }),
                ),
            )
            .child(
                div()
                    .id("top-keys")
                    .h(px(30.))
                    .px(px(9.))
                    .rounded(px(7.))
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(6.))
                    .cursor_pointer()
                    .bg(if keys_dirty {
                        theme::accent_soft()
                    } else {
                        theme::surface_soft()
                    })
                    .border_1()
                    .border_color(if keys_dirty {
                        theme::selection_border()
                    } else {
                        theme::border()
                    })
                    .hover(|s| s.bg(theme::surface_hover()))
                    .on_click(cx.listener(|this, _, _, cx| this.open_keys(cx)))
                    .child(
                        Icon::new(IconName::KeyRound)
                            .size(px(13.))
                            .text_color(if keys_dirty {
                                theme::accent_warm()
                            } else {
                                theme::text_secondary()
                            }),
                    )
                    .child(
                        Label::new("Keys")
                            .text_size(px(11.))
                            .text_color(theme::text_secondary()),
                    )
                    .child(theme::count_chip(keys))
                    .children(keys_dirty.then(|| theme::dot(theme::warning()))),
            )
            .child(
                ui_icon_button("top-settings", IconName::Settings, self.show_settings)
                    .on_click(cx.listener(|this, _, _, cx| this.open_settings(cx))),
            )
            .into_any_element()
    }

    fn render_workspace(&self, cx: &mut Context<Self>) -> AnyElement {
        let group = h_resizable("workspace")
            .with_state(&self.workspace_state)
            .child(
                resizable_panel()
                    .visible(!self.library_collapsed)
                    .size(px(self.library_width))
                    .size_range(px(240.)..px(520.))
                    .child(self.render_library(cx)),
            )
            .child(
                resizable_panel()
                    .size_range(px(420.)..px(100000.))
                    .child(self.render_viewport_panel(cx)),
            )
            .child(
                resizable_panel()
                    .visible(!self.inspector_collapsed)
                    .size(px(self.inspector_width))
                    .size_range(px(280.)..px(560.))
                    .child(self.render_inspector(cx)),
            );

        div()
            .flex_1()
            .min_h_0()
            .flex()
            .child(group)
            .into_any_element()
    }

    fn render_statusbar(&self) -> AnyElement {
        let counts = format!(
            "{} packages · {} objects · {} animations · {} bones",
            theme::format_count(self.packages.len()),
            theme::format_count(self.objects.len()),
            theme::format_count(self.animations.len()),
            theme::format_count(self.bones.len())
        );
        let backend = if self.overlay_active {
            if self.overlay_hidden() {
                "GPU paused"
            } else {
                "GPU overlay"
            }
        } else {
            "CPU readback"
        };
        let status_icon: AnyElement = if self.loading {
            Spinner::new()
                .color(theme::accent_warm())
                .into_any_element()
        } else {
            theme::dot(theme::success()).into_any_element()
        };
        div()
            .h(px(theme::STATUS_H))
            .flex_shrink_0()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(8.))
            .px(px(12.))
            .border_t_1()
            .border_color(theme::divider())
            .bg(theme::bg())
            .child(
                div()
                    .size(px(14.))
                    .flex()
                    .items_center()
                    .justify_center()
                    .child(status_icon),
            )
            .child(
                Label::new(self.status.clone())
                    .text_size(px(10.5))
                    .text_color(theme::text_secondary())
                    .truncate(),
            )
            .child(div().flex_1())
            .child(
                Label::new(counts)
                    .text_size(px(10.))
                    .text_color(theme::text_muted()),
            )
            .child(theme::dot(theme::text_muted()))
            .child(
                Label::new(backend)
                    .text_size(px(10.))
                    .text_color(theme::text_muted()),
            )
            .into_any_element()
    }

    fn render_library(&self, cx: &mut Context<Self>) -> AnyElement {
        let objects = self.objects.clone();
        let query = self.asset_query.read(cx).value().to_string();
        let filter = self.object_filter;
        let visible = self.visible_objects(&query);
        let selected = self.selected_object;
        let current_mesh = self.current_mesh;
        let package_name = self.package_name.clone();
        let loading = self.loading;
        let entity = cx.entity();

        let meshes: Vec<usize> = visible
            .iter()
            .copied()
            .filter(|index| {
                objects
                    .get(*index)
                    .is_some_and(|(_, class)| is_mesh_class(class))
            })
            .collect();
        let others: Vec<usize> = visible
            .iter()
            .copied()
            .filter(|index| {
                objects
                    .get(*index)
                    .is_some_and(|(_, class)| !is_mesh_class(class))
            })
            .collect();
        let has_meshes = !meshes.is_empty();
        let mut rows: Vec<LibraryRow> = Vec::new();
        if has_meshes {
            rows.push(LibraryRow::Header("Meshes", meshes.len()));
            rows.extend(meshes.into_iter().map(LibraryRow::Object));
        }
        if filter == ObjectFilter::All && !others.is_empty() {
            rows.push(LibraryRow::Header("Other objects", others.len()));
            rows.extend(others.into_iter().map(LibraryRow::Object));
        }
        let visible_count = visible.len();

        let list: AnyElement = if loading && objects.is_empty() {
            div()
                .flex_1()
                .flex()
                .items_center()
                .justify_center()
                .gap(px(8.))
                .child(Spinner::new().color(theme::accent_warm()))
                .child(
                    Label::new("Loading package…")
                        .text_size(px(11.))
                        .text_color(theme::text_tertiary()),
                )
                .into_any_element()
        } else if objects.is_empty() {
            ui_empty(
                "library-empty",
                IconName::Package,
                "No objects",
                "Choose a package from the package picker.",
            )
            .into_any_element()
        } else if !has_meshes && filter == ObjectFilter::Meshes {
            ui_empty(
                "library-no-mesh",
                IconName::Box,
                "No mesh in this package",
                "Switch to All objects or open another package.",
            )
            .into_any_element()
        } else if rows.is_empty() {
            ui_empty(
                "library-empty-filter",
                IconName::Search,
                "Nothing matches",
                "Try a different search or switch to All objects.",
            )
            .into_any_element()
        } else {
            let list_objects = objects.clone();
            let list_rows = rows.clone();
            let list_entity = entity.clone();
            uniform_list("library-objects", rows.len(), move |range, _, _| {
                let objects = list_objects.clone();
                let rows = list_rows.clone();
                let entity = list_entity.clone();
                range
                    .map(|row| match &rows[row] {
                        LibraryRow::Header(label, count) => div()
                            .id(SharedString::from(format!("library-head-{label}")))
                            .h(px(28.))
                            .w_full()
                            .px(px(10.))
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_between()
                            .child(
                                Label::new(*label)
                                    .text_size(px(9.))
                                    .text_color(theme::text_muted()),
                            )
                            .child(theme::count_chip(*count))
                            .into_any_element(),
                        LibraryRow::Object(index) => {
                            let index = *index;
                            let (name, class) = objects[index].clone();
                            let is_mesh = is_mesh_class(&class);
                            let active = selected == Some(index) || current_mesh == Some(index);
                            let entity = entity.clone();
                            div()
                                .relative()
                                .id(SharedString::from(format!("library-object-{index}")))
                                .h(px(30.))
                                .w_full()
                                .px(px(8.))
                                .flex()
                                .flex_row()
                                .items_center()
                                .gap(px(7.))
                                .rounded(px(theme::RADIUS_SM))
                                .cursor_pointer()
                                .bg(if active {
                                    theme::selection()
                                } else {
                                    theme::transparent()
                                })
                                .hover(|style| style.bg(theme::surface_hover()))
                                .children(active.then(|| theme::selection_pill()))
                                .child(
                                    Icon::new(if is_mesh {
                                        IconName::Box
                                    } else {
                                        IconName::FileBox
                                    })
                                    .size(px(13.))
                                    .text_color(if is_mesh {
                                        theme::accent()
                                    } else {
                                        theme::text_tertiary()
                                    }),
                                )
                                .child(
                                    div()
                                        .flex_1()
                                        .min_w_0()
                                        .child(Label::new(name).text_size(px(11.5)).truncate()),
                                )
                                .child(
                                    Label::new(if is_mesh { "mesh" } else { "object" })
                                        .text_size(px(9.))
                                        .text_color(if is_mesh {
                                            theme::accent_warm()
                                        } else {
                                            theme::text_muted()
                                        }),
                                )
                                .on_click(move |_, _, app: &mut App| {
                                    let entity = entity.clone();
                                    entity
                                        .update(app, move |this, cx| this.select_object(index, cx));
                                })
                                .into_any_element()
                        }
                    })
                    .collect::<Vec<_>>()
            })
            .flex_1()
            .min_h_0()
            .into_any_element()
        };

        div()
            .h_full()
            .min_w_0()
            .flex()
            .flex_col()
            .bg(theme::surface())
            .child(
                div()
                    .flex_shrink_0()
                    .flex()
                    .flex_col()
                    .gap(px(6.))
                    .p(px(10.))
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(7.))
                            .child(
                                Icon::new(IconName::Boxes)
                                    .size(px(14.))
                                    .text_color(theme::text_tertiary()),
                            )
                            .child(
                                Label::new("Objects")
                                    .text_size(px(12.5))
                                    .font_weight(FontWeight::BOLD),
                            )
                            .child(theme::count_chip(visible_count))
                            .child(div().flex_1())
                            .child(ui_small_button("library-change", "Change", false).on_click(
                                cx.listener(|this, _, window, cx| {
                                    this.open_package_picker(window, cx)
                                }),
                            )),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(6.))
                            .child(
                                Icon::new(IconName::Package)
                                    .size(px(12.))
                                    .text_color(theme::text_muted()),
                            )
                            .child(
                                Label::new(package_name)
                                    .text_size(px(10.5))
                                    .text_color(theme::text_tertiary())
                                    .truncate(),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(6.))
                            .h(px(28.))
                            .px(px(7.))
                            .rounded(px(7.))
                            .bg(theme::surface_soft())
                            .border_1()
                            .border_color(theme::border())
                            .child(
                                Icon::new(IconName::Search)
                                    .size(px(12.))
                                    .text_color(theme::text_tertiary()),
                            )
                            .child(
                                div().flex_1().min_w_0().child(
                                    Input::new(&self.asset_query)
                                        .appearance(false)
                                        .bordered(false)
                                        .w_full(),
                                ),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(3.))
                            .child(
                                ui_small_button(
                                    "library-meshes",
                                    "Meshes",
                                    filter == ObjectFilter::Meshes,
                                )
                                .on_click(cx.listener(
                                    |this, _, _, cx| {
                                        this.object_filter = ObjectFilter::Meshes;
                                        cx.notify();
                                    },
                                )),
                            )
                            .child(
                                ui_small_button(
                                    "library-all",
                                    "All objects",
                                    filter == ObjectFilter::All,
                                )
                                .on_click(cx.listener(
                                    |this, _, _, cx| {
                                        this.object_filter = ObjectFilter::All;
                                        cx.notify();
                                    },
                                )),
                            )
                            .child(div().flex_1())
                            .child(
                                Label::new("Morphs in Details")
                                    .text_size(px(9.))
                                    .text_color(theme::text_muted()),
                            ),
                    ),
            )
            .child(theme::divider_line())
            .child(list)
            .into_any_element()
    }

    fn render_viewport_panel(&self, cx: &mut Context<Self>) -> AnyElement {
        let mesh_label = self
            .current_mesh
            .and_then(|index| self.objects.get(index).map(|(name, _)| name.clone()))
            .unwrap_or_else(|| "No mesh selected".to_string());
        let lod_label = format!("LOD {}/{}", self.lod + 1, self.lod_count);
        let show_skeleton = self.show_skeleton;

        div()
            .flex_1()
            .min_w_0()
            .h_full()
            .flex()
            .flex_col()
            .child(
                div()
                    .h(px(42.))
                    .flex_shrink_0()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(8.))
                    .px(px(12.))
                    .border_b_1()
                    .border_color(theme::divider())
                    .bg(theme::surface())
                    .child(
                        Icon::new(IconName::Box)
                            .size(px(14.))
                            .text_color(theme::accent()),
                    )
                    .child(
                        div().flex_1().min_w_0().child(
                            Label::new(mesh_label)
                                .text_size(px(12.5))
                                .font_weight(FontWeight::MEDIUM)
                                .truncate(),
                        ),
                    )
                    .child(theme::pill(lod_label, theme::info()))
                    .child(
                        ui_icon_button("viewport-skeleton", IconName::Bone, show_skeleton)
                            .on_click(cx.listener(|this, _, _, cx| this.toggle_skeleton(cx))),
                    )
                    .child(
                        ui_small_button("viewport-lod", "LOD", false)
                            .on_click(cx.listener(|this, _, _, cx| this.next_lod(cx))),
                    )
                    .child(
                        ui_icon_button("viewport-frame", IconName::Camera, false)
                            .on_click(cx.listener(|this, _, _, cx| this.reset_camera(cx))),
                    )
                    .child(
                        ui_icon_button("viewport-reset", IconName::RefreshCcw, false)
                            .on_click(cx.listener(|this, _, _, cx| this.reset_pose(cx))),
                    )
                    .child(
                        ui_button("viewport-export", "Export", true, Some(IconName::Download))
                            .on_click(cx.listener(|this, _, _, cx| this.open_export(cx))),
                    ),
            )
            .child(
                div()
                    .flex_1()
                    .min_h_0()
                    .p(px(8.))
                    .child(self.render_viewport_card(cx)),
            )
            .child(self.render_timeline(cx))
            .into_any_element()
    }

    fn render_timeline(&self, cx: &mut Context<Self>) -> AnyElement {
        let Some(selected) = self.selected_animation else {
            return div().into_any_element();
        };
        let Some(animation) = self.animations.get(selected) else {
            return div().into_any_element();
        };
        let total = animation.duration();
        let progress = if total > 0.0 {
            (self.animation_time / total).clamp(0.0, 1.0)
        } else {
            0.0
        };
        let time_label = format!("{:.1}s / {:.1}s", self.animation_time, total);
        let clip = animation.name.clone();
        let playing = self.animation_playing;
        let open = self.timeline_open;
        let speed = self.animation_speed;
        let looped = self.animation_loop;
        let timeline_rect = self.timeline_rect.clone();

        let controls = div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(6.))
            .child(
                ui_small_button(
                    "timeline-play",
                    if playing { "Pause" } else { "Play" },
                    playing,
                )
                .on_click(cx.listener(|this, _, window, cx| this.toggle_playback(window, cx))),
            )
            .child(
                Label::new(clip)
                    .text_size(px(10.5))
                    .text_color(theme::text_secondary())
                    .truncate(),
            )
            .child(div().flex_1())
            .child(
                Label::new(time_label)
                    .text_size(px(9.5))
                    .text_color(theme::text_tertiary()),
            )
            .child(
                ui_small_button("timeline-speed", format!("{speed:.1}x"), false)
                    .on_click(cx.listener(|this, _, _, cx| this.cycle_animation_speed(cx))),
            )
            .child(
                ui_small_button(
                    "timeline-loop",
                    if looped { "Loop" } else { "Once" },
                    looped,
                )
                .on_click(cx.listener(|this, _, _, cx| this.toggle_animation_loop(cx))),
            )
            .child(
                ui_icon_button(
                    "timeline-toggle",
                    if open {
                        IconName::ChevronDown
                    } else {
                        IconName::ChevronUp
                    },
                    false,
                )
                .on_click(cx.listener(|this, _, _, cx| {
                    this.timeline_open = !this.timeline_open;
                    this.persist_config();
                    cx.notify();
                })),
            );

        let mut bar = div()
            .flex_shrink_0()
            .flex()
            .flex_col()
            .gap(px(4.))
            .px(px(12.))
            .py(px(6.))
            .border_t_1()
            .border_color(theme::divider())
            .bg(theme::surface())
            .child(controls);
        if open {
            bar = bar.child(
                div()
                    .h(px(18.))
                    .w_full()
                    .flex()
                    .items_center()
                    .cursor_pointer()
                    .on_children_prepainted(move |bounds, _, _| {
                        if let Some(bounds) = bounds.first() {
                            *timeline_rect.borrow_mut() = Some((
                                f32::from(bounds.origin.x),
                                f32::from(bounds.origin.y),
                                f32::from(bounds.size.width),
                                f32::from(bounds.size.height),
                            ));
                        }
                    })
                    .on_mouse_down(
                        MouseButton::Left,
                        cx.listener(|this, event: &MouseDownEvent, _, cx| {
                            let Some((x, _y, width, _height)) = *this.timeline_rect.borrow() else {
                                return;
                            };
                            let total = this
                                .selected_animation
                                .and_then(|index| this.animations.get(index))
                                .map(|animation| animation.duration())
                                .unwrap_or(0.0);
                            if total <= 0.0 || width <= 1.0 {
                                return;
                            }
                            let fraction =
                                ((f32::from(event.position.x) - x) / width).clamp(0.0, 1.0);
                            this.animation_time = fraction * total;
                            this.apply_animation_pose(cx);
                            this.render_viewport();
                            cx.notify();
                        }),
                    )
                    .child(
                        div()
                            .h(px(6.))
                            .w_full()
                            .rounded(px(999.))
                            .bg(theme::surface_soft())
                            .child(
                                div()
                                    .h(px(6.))
                                    .w(relative(progress))
                                    .rounded(px(999.))
                                    .bg(theme::accent()),
                            ),
                    ),
            );
        }
        bar.into_any_element()
    }

    fn render_package_picker(&self, cx: &mut Context<Self>) -> AnyElement {
        let packages = Rc::clone(&self.packages);
        let query = self.query.read(cx).value().to_string();
        let filtered = self.visible_packages(&query);
        let total = packages.len();
        let shown = filtered.as_ref().map_or(total, |matching| matching.len());
        let category = self.package_category;
        let selected_package = self.selected_package.clone();
        let recent = self.recent_packages.clone();
        let entity = cx.entity();

        let results: AnyElement = if shown == 0 {
            ui_empty(
                "picker-no-results",
                IconName::Search,
                "No packages found",
                "Try another name or category.",
            )
            .into_any_element()
        } else {
            let list_packages = Rc::clone(&packages);
            let list_filter = filtered.clone();
            let list_selected = selected_package.clone();
            let list_entity = entity.clone();
            uniform_list("package-picker-results", shown, move |range, _, _| {
                let packages = Rc::clone(&list_packages);
                let filter = list_filter.clone();
                let selected = list_selected.clone();
                let entity = list_entity.clone();
                range
                    .map(|row| {
                        let index = filter.as_ref().map_or(row, |matching| matching[row]);
                        let (name, path) = packages[index].clone();
                        let is_selected = selected.as_deref() == Some(path.as_str());
                        let click_path = path.clone();
                        let entity = entity.clone();
                        div()
                            .id(SharedString::from(format!("picker-package-{index}")))
                            .w_full()
                            .h(px(46.))
                            .px(px(10.))
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(8.))
                            .rounded(px(theme::RADIUS_SM))
                            .cursor_pointer()
                            .bg(if is_selected {
                                theme::selection()
                            } else {
                                theme::transparent()
                            })
                            .hover(|style| style.bg(theme::surface_hover()))
                            .child(Icon::new(IconName::Package).size(px(14.)).text_color(
                                if is_selected {
                                    theme::accent()
                                } else {
                                    theme::text_tertiary()
                                },
                            ))
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .flex_1()
                                    .min_w_0()
                                    .child(Label::new(name).text_size(px(11.5)).truncate())
                                    .child(
                                        Label::new(path)
                                            .text_size(px(9.))
                                            .text_color(theme::text_muted())
                                            .truncate(),
                                    ),
                            )
                            .children(is_selected.then(|| theme::pill("current", theme::accent())))
                            .on_click(move |_, _, app: &mut App| {
                                let entity = entity.clone();
                                let click_path = click_path.clone();
                                entity.update(app, move |this, cx| {
                                    this.load_package(click_path, cx);
                                    this.show_package_picker = false;
                                    this.viewport_dirty = true;
                                    cx.notify();
                                });
                            })
                            .into_any_element()
                    })
                    .collect::<Vec<_>>()
            })
            .flex_1()
            .min_h_0()
            .into_any_element()
        };

        let recent_bar: AnyElement = if recent.is_empty() {
            div().into_any_element()
        } else {
            let chips: Vec<AnyElement> = recent
                .iter()
                .take(4)
                .enumerate()
                .map(|(index, (name, path))| {
                    let click_path = path.clone();
                    let entity = cx.entity();
                    div()
                        .id(SharedString::from(format!("picker-recent-{index}")))
                        .h(px(24.))
                        .max_w(px(210.))
                        .px(px(8.))
                        .rounded(px(6.))
                        .bg(theme::surface_soft())
                        .border_1()
                        .border_color(theme::border())
                        .flex()
                        .items_center()
                        .cursor_pointer()
                        .hover(|style| style.bg(theme::surface_hover()))
                        .child(
                            Label::new(name.clone())
                                .text_size(px(9.5))
                                .text_color(theme::text_secondary())
                                .truncate(),
                        )
                        .on_click(move |_, _, app: &mut App| {
                            let entity = entity.clone();
                            let click_path = click_path.clone();
                            entity.update(app, move |this, cx| {
                                this.load_package(click_path, cx);
                                this.show_package_picker = false;
                                this.viewport_dirty = true;
                                cx.notify();
                            });
                        })
                        .into_any_element()
                })
                .collect();
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(5.))
                .child(
                    Label::new("Recent")
                        .text_size(px(9.))
                        .text_color(theme::text_muted()),
                )
                .children(chips)
                .into_any_element()
        };

        let header = div()
            .flex_shrink_0()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(8.))
            .px(px(14.))
            .py(px(10.))
            .border_b_1()
            .border_color(theme::divider())
            .child(
                Icon::new(IconName::Package)
                    .size(px(16.))
                    .text_color(theme::accent()),
            )
            .child(
                Label::new("Open package")
                    .text_size(px(14.))
                    .font_weight(FontWeight::BOLD),
            )
            .child(theme::count_chip(total))
            .child(div().flex_1())
            .child(
                Label::new(format!("{} shown", theme::format_count(shown)))
                    .text_size(px(9.5))
                    .text_color(theme::text_muted()),
            )
            .child(
                ui_icon_button("picker-close", IconName::X, false)
                    .on_click(cx.listener(|this, _, _, cx| this.close_sheets(cx))),
            );

        let search = div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(6.))
            .h(px(32.))
            .px(px(8.))
            .rounded(px(7.))
            .bg(theme::surface_soft())
            .border_1()
            .border_color(theme::border())
            .child(
                Icon::new(IconName::Search)
                    .size(px(13.))
                    .text_color(theme::text_tertiary()),
            )
            .child(
                div().flex_1().min_w_0().child(
                    Input::new(&self.query)
                        .appearance(false)
                        .bordered(false)
                        .w_full(),
                ),
            );

        let categories = div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(3.))
            .child(
                ui_small_button("picker-cat-all", "All", category == PackageCategory::All)
                    .on_click(cx.listener(|this, _, _, cx| {
                        this.package_category = PackageCategory::All;
                        cx.notify();
                    })),
            )
            .child(
                ui_small_button(
                    "picker-cat-characters",
                    "Characters",
                    category == PackageCategory::Characters,
                )
                .on_click(cx.listener(|this, _, _, cx| {
                    this.package_category = PackageCategory::Characters;
                    cx.notify();
                })),
            )
            .child(
                ui_small_button(
                    "picker-cat-weapons",
                    "Weapons",
                    category == PackageCategory::Weapons,
                )
                .on_click(cx.listener(|this, _, _, cx| {
                    this.package_category = PackageCategory::Weapons;
                    cx.notify();
                })),
            )
            .child(
                ui_small_button(
                    "picker-cat-environment",
                    "Environment",
                    category == PackageCategory::Environment,
                )
                .on_click(cx.listener(|this, _, _, cx| {
                    this.package_category = PackageCategory::Environment;
                    cx.notify();
                })),
            )
            .child(
                ui_small_button(
                    "picker-cat-effects",
                    "Effects",
                    category == PackageCategory::Effects,
                )
                .on_click(cx.listener(|this, _, _, cx| {
                    this.package_category = PackageCategory::Effects;
                    cx.notify();
                })),
            )
            .child(
                ui_small_button("picker-cat-ui", "UI", category == PackageCategory::Ui).on_click(
                    cx.listener(|this, _, _, cx| {
                        this.package_category = PackageCategory::Ui;
                        cx.notify();
                    }),
                ),
            )
            .child(
                ui_small_button(
                    "picker-cat-audio",
                    "Audio",
                    category == PackageCategory::Audio,
                )
                .on_click(cx.listener(|this, _, _, cx| {
                    this.package_category = PackageCategory::Audio;
                    cx.notify();
                })),
            );

        div()
            .absolute()
            .inset_0()
            .flex()
            .items_center()
            .justify_center()
            .bg(rgba(0x050608B8))
            .child(
                theme::panel()
                    .w(px(920.))
                    .h(px(600.))
                    .flex()
                    .flex_col()
                    .child(header)
                    .child(
                        div()
                            .flex_shrink_0()
                            .flex()
                            .flex_col()
                            .gap(px(6.))
                            .px(px(12.))
                            .py(px(8.))
                            .child(search)
                            .child(categories)
                            .child(recent_bar),
                    )
                    .child(theme::divider_line())
                    .child(results)
                    .child(
                        div()
                            .flex_shrink_0()
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_between()
                            .px(px(14.))
                            .py(px(7.))
                            .border_t_1()
                            .border_color(theme::divider())
                            .child(
                                Label::new(format!(
                                    "{} of {} packages",
                                    theme::format_count(shown),
                                    theme::format_count(total)
                                ))
                                .text_size(px(9.5))
                                .text_color(theme::text_muted()),
                            )
                            .child(
                                Label::new("Click a package to open it")
                                    .text_size(px(9.5))
                                    .text_color(theme::text_muted()),
                            ),
                    )
                    .with_animation(
                        "package-picker",
                        Animation::new(Duration::from_millis(150))
                            .with_easing(|t| 1.0 - (1.0 - t).powi(3)),
                        |this, delta| this.opacity(delta),
                    ),
            )
            .into_any_element()
    }

    fn render_welcome(&self, cx: &mut Context<Self>) -> AnyElement {
        let loading = self.loading;
        let status = self.status.clone();
        let keys = self.keys_total();
        let root = self.root_path.clone();
        let card = div()
            .w(px(760.))
            .p(px(28.))
            .rounded(px(18.))
            .bg(theme::surface())
            .border_1()
            .border_color(theme::border())
            .shadow(vec![
                BoxShadow::new(px(0.), px(28.), hsla(0.0, 0.0, 0.0, 0.6))
                    .blur_radius(px(64.)),
            ])
            .flex()
            .flex_col()
            .gap(px(14.))
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(12.))
                    .child(
                        div()
                            .size(px(46.))
                            .rounded(px(13.))
                            .bg(linear_gradient(
                                135.0,
                                linear_color_stop(theme::accent(), 0.0),
                                linear_color_stop(theme::accent_warm(), 1.0),
                            ))
                            .flex()
                            .items_center()
                            .justify_center()
                            .child(
                                Label::new("U")
                                    .text_size(px(22.))
                                    .font_weight(FontWeight::BOLD)
                                    .text_color(theme::accent_text()),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_col()
                            .child(
                                Label::new("UEViewer")
                                    .text_size(px(22.))
                                    .font_weight(FontWeight::BOLD),
                            )
                            .child(
                                Label::new("Unreal Asset Studio")
                                    .text_size(px(11.))
                                    .text_color(theme::text_tertiary()),
                            ),
                    ),
            )
            .child(
                Label::new(
                    "Mount Wuthering Waves to browse all 534,211 packages, inspect any character, and export meshes.",
                )
                .text_size(px(12.5))
                .text_color(theme::text_secondary()),
            )
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(8.))
                    .child(if loading {
                        Spinner::new()
                            .color(theme::accent_warm())
                            .into_any_element()
                    } else {
                        Icon::new(IconName::TriangleAlert)
                            .size(px(14.))
                            .text_color(theme::warning())
                            .into_any_element()
                    })
                    .child(
                        Label::new(if loading {
                            "Scanning game files…".to_string()
                        } else {
                            status
                        })
                        .text_size(px(11.))
                        .text_color(if loading {
                            theme::text_tertiary()
                        } else {
                            theme::warning()
                        })
                        .truncate(),
                    ),
            )
            .child(theme::divider_line())
            .child(
                Label::new("Game folder")
                    .text_size(px(11.))
                    .text_color(theme::text_secondary()),
            )
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(6.))
                    .child(
                        div()
                            .flex_1()
                            .min_w_0()
                            .child(Input::new(&self.settings_root).w_full()),
                    )
                    .child(
                        ui_button(
                            "welcome-browse",
                            "Browse",
                            false,
                            Some(IconName::FolderOpen),
                        )
                        .on_click(cx.listener(|this, _, _, cx| this.open_game_folder(cx))),
                    ),
            )
            .child(
                Label::new("Point at …\\Client\\Content so the SD/UHD texture paks are mounted too.")
                    .text_size(px(9.5))
                    .text_color(theme::text_muted()),
            )
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(8.))
                    .child(
                        ui_button("welcome-open", "Open game", true, Some(IconName::Box))
                            .on_click(cx.listener(|this, _, window, cx| {
                                this.apply_settings(window, cx)
                            })),
                    )
                    .child(
                        ui_button(
                            "welcome-keys",
                            "AES keys",
                            false,
                            Some(IconName::KeyRound),
                        )
                        .on_click(cx.listener(|this, _, _, cx| this.open_keys(cx))),
                    )
                    .child(div().flex_1())
                    .child(theme::pill(
                        format!("{keys} keys"),
                        if keys > 0 {
                            theme::success()
                        } else {
                            theme::danger()
                        },
                    )),
            )
            .child(
                Label::new(root)
                    .text_size(px(9.5))
                    .text_color(theme::text_muted())
                    .truncate(),
            );

        div()
            .absolute()
            .inset_0()
            .flex()
            .items_center()
            .justify_center()
            .bg(linear_gradient(
                160.0,
                linear_color_stop(theme::window_top(), 0.0),
                linear_color_stop(theme::window_bottom(), 1.0),
            ))
            .child(
                div().absolute().right(px(60.)).bottom(px(40.)).child(
                    Icon::new(IconName::Gamepad2)
                        .size(px(280.))
                        .text_color(theme::surface_soft()),
                ),
            )
            .child(card.with_animation(
                "welcome-card",
                Animation::new(Duration::from_millis(280)).with_easing(|t| 1.0 - (1.0 - t).powi(3)),
                |this, delta| this.opacity(delta),
            ))
            .into_any_element()
    }

    fn render_keys_sheet(&self, cx: &mut Context<Self>) -> AnyElement {
        div()
            .absolute()
            .inset_0()
            .flex()
            .items_center()
            .justify_center()
            .bg(theme::overlay())
            .child(
                theme::panel()
                    .w(px(1040.))
                    .h(px(680.))
                    .flex()
                    .flex_col()
                    .child(
                        div()
                            .flex_1()
                            .min_h_0()
                            .flex()
                            .flex_col()
                            .child(self.render_keys(cx)),
                    )
                    .with_animation(
                        "keys-sheet",
                        Animation::new(Duration::from_millis(160))
                            .with_easing(|t| 1.0 - (1.0 - t).powi(3)),
                        |this, delta| this.opacity(delta),
                    ),
            )
            .into_any_element()
    }

    fn render_export_drawer(&self, cx: &mut Context<Self>) -> AnyElement {
        div()
            .absolute()
            .inset_0()
            .bg(rgba(0x05060866))
            .flex()
            .justify_end()
            .child(
                theme::panel()
                    .w(px(460.))
                    .h_full()
                    .flex()
                    .flex_col()
                    .child(
                        div()
                            .flex_1()
                            .min_h_0()
                            .flex()
                            .flex_col()
                            .child(self.render_exports(cx)),
                    )
                    .with_animation(
                        "export-drawer",
                        Animation::new(Duration::from_millis(180))
                            .with_easing(|t| 1.0 - (1.0 - t).powi(3)),
                        |this, delta| this.mr(px(-460. + 460. * delta)),
                    ),
            )
            .into_any_element()
    }

    fn render_viewport_card(&self, cx: &mut Context<Self>) -> AnyElement {
        let mesh_label = self
            .current_mesh
            .and_then(|index| self.objects.get(index).map(|(name, _)| name.clone()))
            .unwrap_or_else(|| "No mesh loaded".to_string());
        let lod_label = format!("LOD {}/{}", self.lod + 1, self.lod_count);
        let wireframe = self.wireframe;
        let show_grid = self.show_grid;
        let viewport_rect = self.viewport_rect.clone();
        let viewport_entity = cx.entity();
        let overlay_active = self.overlay_active;
        let image = self.image.clone();

        div()
            .relative()
            .flex_1()
            .min_w_0()
            .h_full()
            .rounded(px(theme::RADIUS))
            .overflow_hidden()
            .border_1()
            .border_color(theme::border())
            .bg(linear_gradient(
                160.0,
                linear_color_stop(theme::viewport_top(), 0.0),
                linear_color_stop(theme::viewport_bottom(), 1.0),
            ))
            .on_children_prepainted(move |bounds, _, app| {
                if let Some(bounds) = bounds.first() {
                    let next = (
                        f32::from(bounds.origin.x),
                        f32::from(bounds.origin.y),
                        f32::from(bounds.size.width),
                        f32::from(bounds.size.height),
                    );
                    let changed = {
                        let mut slot = viewport_rect.borrow_mut();
                        let changed = *slot != Some(next);
                        *slot = Some(next);
                        changed
                    };
                    if changed {
                        viewport_entity.update(app, |this, cx| {
                            this.viewport_dirty = true;
                            cx.notify();
                        });
                    }
                }
            })
            .on_mouse_down(
                MouseButton::Left,
                cx.listener(|this, event: &MouseDownEvent, _, _| {
                    this.drag_mode = Some(DragMode::Orbit);
                    this.drag_start =
                        Some((f32::from(event.position.x), f32::from(event.position.y)));
                    this.last_mouse =
                        Some((f32::from(event.position.x), f32::from(event.position.y)));
                }),
            )
            .on_mouse_down(
                MouseButton::Right,
                cx.listener(|this, event: &MouseDownEvent, _, _| {
                    this.drag_mode = Some(DragMode::Pan);
                    this.last_mouse =
                        Some((f32::from(event.position.x), f32::from(event.position.y)));
                }),
            )
            .on_mouse_move(cx.listener(|this, event: &MouseMoveEvent, _, cx| {
                let Some(mode) = this.drag_mode else {
                    return;
                };
                let expected = match mode {
                    DragMode::Orbit => MouseButton::Left,
                    DragMode::Pan => MouseButton::Right,
                };
                if event.pressed_button != Some(expected) {
                    this.drag_mode = None;
                    this.last_mouse = None;
                    return;
                }
                let position = (f32::from(event.position.x), f32::from(event.position.y));
                if let Some(last) = this.last_mouse {
                    let dx = position.0 - last.0;
                    let dy = position.1 - last.1;
                    match mode {
                        DragMode::Orbit => {
                            this.camera.yaw -= dx * 0.01;
                            this.camera.pitch = (this.camera.pitch + dy * 0.01).clamp(-1.45, 1.45);
                        }
                        DragMode::Pan => pan_camera(&mut this.camera, dx, dy),
                    }
                    this.render_viewport();
                    if !this.overlay_active {
                        cx.notify();
                    }
                }
                this.last_mouse = Some(position);
            }))
            .on_mouse_up(
                MouseButton::Left,
                cx.listener(|this, event: &MouseUpEvent, _, cx| {
                    this.drag_mode = None;
                    this.last_mouse = None;
                    this.pick_bone(event.position, cx);
                }),
            )
            .on_mouse_up(
                MouseButton::Right,
                cx.listener(|this, _, _, _| {
                    this.drag_mode = None;
                    this.last_mouse = None;
                }),
            )
            .on_scroll(cx.listener(|this, event: &ScrollEvent, _, cx| {
                let delta = match event.delta {
                    ScrollDelta::Pixels(p) => f32::from(p.y),
                    ScrollDelta::Lines(p) => p.y * 30.0,
                };
                let factor = (-delta * 0.0015).exp();
                this.camera.distance = (this.camera.distance * factor).clamp(0.05, 10000.0);
                this.render_viewport();
                if !this.overlay_active {
                    cx.notify();
                }
            }))
            .child({
                let base = div().absolute().inset_0();
                if overlay_active {
                    base
                } else {
                    base.flex()
                        .items_center()
                        .justify_center()
                        .child(img(image).object_fit(ObjectFit::Contain).w_full().h_full())
                }
            })
            .child(
                div()
                    .absolute()
                    .top(px(10.))
                    .left(px(10.))
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(6.))
                    .child(ui_badge("mesh-badge", mesh_label))
                    .child(ui_badge("lod-badge", lod_label)),
            )
            .child(
                div()
                    .absolute()
                    .top(px(10.))
                    .right(px(10.))
                    .flex()
                    .flex_row()
                    .gap(px(4.))
                    .child(
                        ui_small_button("wire-toggle", "Wire", wireframe)
                            .on_click(cx.listener(|this, _, _, cx| this.toggle_wireframe(cx))),
                    )
                    .child(
                        ui_small_button("grid-toggle", "Grid", show_grid)
                            .on_click(cx.listener(|this, _, _, cx| this.toggle_grid(cx))),
                    ),
            )
            .child(
                div()
                    .absolute()
                    .bottom(px(10.))
                    .left(px(10.))
                    .px(px(9.))
                    .py(px(5.))
                    .rounded(px(6.))
                    .bg(theme::overlay())
                    .border_1()
                    .border_color(theme::border())
                    .child(
                        Label::new("Left-drag orbit  ·  Right-drag pan  ·  Scroll zoom")
                            .text_size(px(10.))
                            .text_color(theme::text_tertiary()),
                    ),
            )
            .child(
                div()
                    .absolute()
                    .bottom(px(10.))
                    .right(px(10.))
                    .flex()
                    .flex_row()
                    .gap(px(4.))
                    .child(
                        ui_small_button("view-spin", "Spin", false)
                            .on_click(cx.listener(|this, _, _, cx| this.rerender(cx))),
                    )
                    .child(
                        ui_small_button("view-bone", "Bone", false)
                            .on_click(cx.listener(|this, _, _, cx| this.rotate_selected_bone(cx))),
                    )
                    .child(
                        ui_small_button("view-reset-pose", "Pose", false)
                            .on_click(cx.listener(|this, _, _, cx| this.reset_pose(cx))),
                    )
                    .child(
                        ui_small_button("view-clear-morph", "Morph", false)
                            .on_click(cx.listener(|this, _, _, cx| this.clear_morph(cx))),
                    ),
            )
            .into_any_element()
    }

    fn render_inspector(&self, cx: &mut Context<Self>) -> AnyElement {
        let tab = self.inspector_tab;
        let entity = cx.entity();

        let tabs = div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(2.))
            .p(px(4.))
            .m(px(8.))
            .rounded(px(9.))
            .bg(theme::surface_soft())
            .child(
                ui_tab("tab-details", "Details", tab == InspectorTab::Objects).on_click(
                    cx.listener(|this, _, _, cx| {
                        this.inspector_tab = InspectorTab::Objects;
                        cx.notify();
                    }),
                ),
            )
            .child(
                ui_tab("tab-skeleton", "Skeleton", tab == InspectorTab::Skeleton).on_click(
                    cx.listener(|this, _, _, cx| {
                        this.inspector_tab = InspectorTab::Skeleton;
                        cx.notify();
                    }),
                ),
            )
            .child(
                ui_tab("tab-animation", "Animation", tab == InspectorTab::Animation).on_click(
                    cx.listener(|this, _, _, cx| {
                        this.inspector_tab = InspectorTab::Animation;
                        cx.notify();
                    }),
                ),
            )
            .child(
                ui_tab("tab-materials", "Materials", tab == InspectorTab::Materials).on_click(
                    cx.listener(|this, _, _, cx| {
                        this.inspector_tab = InspectorTab::Materials;
                        cx.notify();
                    }),
                ),
            )
            .child(
                ui_icon_button("inspector-collapse", IconName::PanelRightClose, false).on_click(
                    cx.listener(|this, _, _, cx| {
                        this.inspector_collapsed = true;
                        this.viewport_dirty = true;
                        cx.notify();
                    }),
                ),
            );

        let content: AnyElement = match tab {
            InspectorTab::Objects => {
                let current_mesh = self.current_mesh;
                if current_mesh.is_none() {
                    ui_empty(
                        "details-no-mesh",
                        IconName::Box,
                        "No mesh selected",
                        "Pick a mesh in the object library.",
                    )
                    .into_any_element()
                } else {
                    let index = current_mesh.unwrap();
                    let (name, class) = self
                        .objects
                        .get(index)
                        .cloned()
                        .unwrap_or_else(|| ("Unknown".to_string(), String::new()));
                    let package_path = self.selected_package.clone().unwrap_or_default();
                    let morph_names = self.morph_names.clone();
                    let active_morphs = self.active_morphs.clone();
                    let morph_entity = entity.clone();
                    let top = div()
                        .flex_shrink_0()
                        .flex()
                        .flex_col()
                        .gap(px(7.))
                        .p(px(12.))
                        .child(theme::eyebrow("MESH"))
                        .child(
                            div()
                                .flex()
                                .flex_row()
                                .items_center()
                                .gap(px(7.))
                                .child(
                                    Icon::new(IconName::Box)
                                        .size(px(16.))
                                        .text_color(theme::accent()),
                                )
                                .child(
                                    Label::new(name)
                                        .text_size(px(13.))
                                        .font_weight(FontWeight::BOLD)
                                        .truncate(),
                                ),
                        )
                        .child(
                            Label::new(class)
                                .text_size(px(10.))
                                .text_color(theme::text_tertiary()),
                        )
                        .child(
                            Label::new(package_path)
                                .text_size(px(9.))
                                .text_color(theme::text_muted())
                                .truncate(),
                        )
                        .child(theme::divider_line())
                        .child(ui_stat_row(
                            "details-lod",
                            "LOD",
                            format!("{} / {}", self.lod + 1, self.lod_count),
                        ))
                        .child(ui_stat_row(
                            "details-bones",
                            "Bones",
                            theme::format_count(self.bones.len()),
                        ))
                        .child(ui_stat_row(
                            "details-animations",
                            "Animations",
                            theme::format_count(self.animations.len()),
                        ))
                        .child(ui_stat_row(
                            "details-materials",
                            "Materials",
                            theme::format_count(self.materials.len()),
                        ))
                        .child(ui_stat_row(
                            "details-sections",
                            "Sections",
                            theme::format_count(self.mesh_sections.len()),
                        ))
                        .child(
                            div()
                                .flex()
                                .flex_row()
                                .items_center()
                                .gap(px(4.))
                                .pt(px(3.))
                                .child(ui_small_button("details-frame", "Frame", false).on_click(
                                    cx.listener(|this, _, _, _| this.frame_current_pose()),
                                ))
                                .child(
                                    ui_small_button("details-reset", "Reset", false).on_click(
                                        cx.listener(|this, _, _, cx| this.reset_pose(cx)),
                                    ),
                                )
                                .child(
                                    ui_small_button("details-clear-morphs", "Clear", false)
                                        .on_click(
                                            cx.listener(|this, _, _, cx| this.clear_morph(cx)),
                                        ),
                                )
                                .child(div().flex_1())
                                .child(
                                    ui_button(
                                        "details-export",
                                        "Export",
                                        true,
                                        Some(IconName::Download),
                                    )
                                    .on_click(cx.listener(|this, _, _, cx| this.open_export(cx))),
                                ),
                        );

                    let morph_header = div()
                        .flex_shrink_0()
                        .flex()
                        .flex_row()
                        .items_center()
                        .justify_between()
                        .px(px(12.))
                        .py(px(6.))
                        .child(
                            div()
                                .flex()
                                .flex_row()
                                .items_center()
                                .gap(px(6.))
                                .child(
                                    Label::new("Morph targets")
                                        .text_size(px(10.))
                                        .text_color(theme::text_secondary()),
                                )
                                .child(theme::count_chip(morph_names.len())),
                        )
                        .child(
                            Label::new(format!("{} active", active_morphs.len()))
                                .text_size(px(9.))
                                .text_color(theme::text_muted()),
                        );

                    let morph_body: AnyElement = if morph_names.is_empty() {
                        div()
                            .flex_1()
                            .flex()
                            .items_center()
                            .justify_center()
                            .child(
                                Label::new("No morph targets on this mesh")
                                    .text_size(px(10.))
                                    .text_color(theme::text_muted()),
                            )
                            .into_any_element()
                    } else {
                        uniform_list("inspector-morphs", morph_names.len(), move |range, _, _| {
                            let names = morph_names.clone();
                            let active = active_morphs.clone();
                            let entity = morph_entity.clone();
                            range
                                .map(|index| {
                                    let is_active = active.contains(&index);
                                    let name = names[index].clone();
                                    let entity = entity.clone();
                                    div()
                                        .id(SharedString::from(format!("morph-{index}")))
                                        .h(px(28.))
                                        .w_full()
                                        .px(px(10.))
                                        .flex()
                                        .flex_row()
                                        .items_center()
                                        .gap(px(7.))
                                        .rounded(px(theme::RADIUS_SM))
                                        .cursor_pointer()
                                        .bg(if is_active {
                                            theme::accent_soft()
                                        } else {
                                            theme::transparent()
                                        })
                                        .hover(|style| style.bg(theme::surface_hover()))
                                        .child(
                                            div()
                                                .size(px(14.))
                                                .rounded(px(4.))
                                                .border_1()
                                                .border_color(if is_active {
                                                    theme::accent()
                                                } else {
                                                    theme::border_strong()
                                                })
                                                .bg(if is_active {
                                                    theme::accent_soft()
                                                } else {
                                                    theme::transparent()
                                                })
                                                .flex()
                                                .items_center()
                                                .justify_center()
                                                .children(is_active.then(|| {
                                                    Icon::new(IconName::Check)
                                                        .size(px(10.))
                                                        .text_color(theme::accent_warm())
                                                })),
                                        )
                                        .child(div().flex_1().min_w_0().child(
                                            Label::new(name.clone()).text_size(px(10.5)).truncate(),
                                        ))
                                        .on_click(move |_, _, app: &mut App| {
                                            let entity = entity.clone();
                                            let name = name.clone();
                                            entity.update(app, move |this, cx| {
                                                this.apply_morph(name, cx)
                                            });
                                        })
                                        .into_any_element()
                                })
                                .collect::<Vec<_>>()
                        })
                        .flex_1()
                        .min_h_0()
                        .into_any_element()
                    };

                    div()
                        .flex_1()
                        .min_h_0()
                        .flex()
                        .flex_col()
                        .child(top)
                        .child(theme::divider_line())
                        .child(morph_header)
                        .child(morph_body)
                        .into_any_element()
                }
            }
            InspectorTab::Skeleton => {
                let bones = self.bones.clone();
                let selected_bone = self.selected_bone;
                let show_skeleton = self.show_skeleton;
                let plane = entity.clone();
                div()
                    .flex_1()
                    .min_h_0()
                    .flex()
                    .flex_col()
                    .child(
                        div()
                            .flex_shrink_0()
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_between()
                            .px(px(12.))
                            .py(px(7.))
                            .child(
                                div()
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .gap(px(6.))
                                    .child(
                                        Label::new("Skeleton")
                                            .text_size(px(12.))
                                            .font_weight(FontWeight::BOLD),
                                    )
                                    .child(theme::count_chip(bones.len())),
                            )
                            .child(
                                div()
                                    .flex()
                                    .flex_row()
                                    .gap(px(3.))
                                    .child(
                                        ui_small_button(
                                            "skeleton-toggle",
                                            if show_skeleton { "Hide" } else { "Show" },
                                            show_skeleton,
                                        )
                                        .on_click(
                                            cx.listener(|this, _, _, cx| this.toggle_skeleton(cx)),
                                        ),
                                    )
                                    .child(
                                        ui_small_button("skeleton-lod", "LOD", false).on_click(
                                            cx.listener(|this, _, _, cx| this.next_lod(cx)),
                                        ),
                                    ),
                            ),
                    )
                    .child(theme::divider_line())
                    .child(
                        uniform_list("inspector-bones", bones.len(), move |range, _, _| {
                            let bones = bones.clone();
                            let plane = plane.clone();
                            range
                                .map(|index| {
                                    let bone = &bones[index];
                                    let selected = selected_bone == Some(index);
                                    let plane = plane.clone();
                                    div()
                                        .relative()
                                        .id(SharedString::from(format!("bone-row-{index}")))
                                        .h(px(26.))
                                        .w_full()
                                        .px(px(10.))
                                        .flex()
                                        .flex_row()
                                        .items_center()
                                        .gap(px(7.))
                                        .rounded(px(theme::RADIUS_SM))
                                        .cursor_pointer()
                                        .bg(if selected {
                                            theme::selection()
                                        } else {
                                            theme::transparent()
                                        })
                                        .hover(|style| style.bg(theme::surface_hover()))
                                        .children(selected.then(|| theme::selection_pill()))
                                        .child(
                                            div().flex_1().min_w_0().child(
                                                Label::new(bone.name.clone())
                                                    .text_size(px(10.5))
                                                    .truncate(),
                                            ),
                                        )
                                        .child(
                                            Label::new(format!("p{}", bone.parent_index))
                                                .text_size(px(9.))
                                                .text_color(theme::text_muted()),
                                        )
                                        .on_click(move |_, _, app: &mut App| {
                                            let plane = plane.clone();
                                            plane.update(app, move |this, cx| {
                                                this.select_bone(index, cx)
                                            });
                                        })
                                        .into_any_element()
                                })
                                .collect::<Vec<_>>()
                        })
                        .flex_1()
                        .min_h_0(),
                    )
                    .into_any_element()
            }
            InspectorTab::Animation => {
                let animations = self.animations.clone();
                let selected_animation = self.selected_animation;
                let animation_playing = self.animation_playing;
                let animation_loading = self.animation_loading;
                let plane = entity.clone();
                div()
                    .flex_1()
                    .min_h_0()
                    .flex()
                    .flex_col()
                    .child(
                        div()
                            .flex_shrink_0()
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_between()
                            .px(px(12.))
                            .py(px(7.))
                            .child(
                                div()
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .gap(px(6.))
                                    .child(
                                        Label::new("Animation")
                                            .text_size(px(12.))
                                            .font_weight(FontWeight::BOLD),
                                    )
                                    .child(theme::count_chip(animations.len())),
                            )
                            .child(
                                div()
                                    .flex()
                                    .flex_row()
                                    .gap(px(3.))
                                    .child(
                                        ui_small_button(
                                            "animation-load",
                                            if animation_loading { "Loading" } else { "Load" },
                                            false,
                                        )
                                        .on_click(
                                            cx.listener(|this, _, _, cx| this.load_animations(cx)),
                                        ),
                                    )
                                    .child(
                                        ui_small_button(
                                            "animation-play",
                                            if animation_playing { "Pause" } else { "Play" },
                                            animation_playing,
                                        )
                                        .on_click(
                                            cx.listener(|this, _, window, cx| {
                                                this.toggle_playback(window, cx)
                                            }),
                                        ),
                                    )
                                    .child(
                                        ui_icon_button(
                                            "animation-reset",
                                            IconName::RefreshCcw,
                                            false,
                                        )
                                        .on_click(
                                            cx.listener(|this, _, _, cx| this.clear_animation(cx)),
                                        ),
                                    ),
                            ),
                    )
                    .child(theme::divider_line())
                    .child(
                        uniform_list(
                            "inspector-animations",
                            animations.len(),
                            move |range, _, _| {
                                let animations = animations.clone();
                                let plane = plane.clone();
                                range
                                    .map(|index| {
                                        let animation = &animations[index];
                                        let selected = selected_animation == Some(index);
                                        let plane = plane.clone();
                                        div()
                                            .relative()
                                            .id(SharedString::from(format!(
                                                "animation-row-{index}"
                                            )))
                                            .h(px(28.))
                                            .w_full()
                                            .px(px(10.))
                                            .flex()
                                            .flex_row()
                                            .items_center()
                                            .gap(px(7.))
                                            .rounded(px(theme::RADIUS_SM))
                                            .cursor_pointer()
                                            .bg(if selected {
                                                theme::selection()
                                            } else {
                                                theme::transparent()
                                            })
                                            .hover(|style| style.bg(theme::surface_hover()))
                                            .children(selected.then(|| theme::selection_pill()))
                                            .child(
                                                div().flex_1().min_w_0().child(
                                                    Label::new(animation.name.clone())
                                                        .text_size(px(10.5))
                                                        .truncate(),
                                                ),
                                            )
                                            .child(
                                                Label::new(format!("{:.1}s", animation.duration()))
                                                    .text_size(px(9.))
                                                    .text_color(theme::text_muted()),
                                            )
                                            .on_click(move |_, _, app: &mut App| {
                                                let plane = plane.clone();
                                                plane.update(app, move |this, cx| {
                                                    this.select_animation(index, cx)
                                                });
                                            })
                                            .into_any_element()
                                    })
                                    .collect::<Vec<_>>()
                            },
                        )
                        .flex_1()
                        .min_h_0(),
                    )
                    .child(theme::divider_line())
                    .child(
                        Label::new("Select a clip to show the timeline below the viewport.")
                            .text_size(px(9.))
                            .text_color(theme::text_muted())
                            .px(px(12.))
                            .py(px(6.)),
                    )
                    .into_any_element()
            }
            InspectorTab::Materials => {
                let materials = self.materials.clone();
                let colorize = self.colorize_materials;
                let rows: Vec<AnyElement> = materials
                    .iter()
                    .enumerate()
                    .map(|(index, material)| {
                        let diffuse = if material.diffuse_name.is_empty() {
                            "(no diffuse)".to_string()
                        } else {
                            material.diffuse_name.clone()
                        };
                        div()
                            .id(SharedString::from(format!("material-row-{index}")))
                            .w_full()
                            .px(px(10.))
                            .py(px(6.))
                            .rounded(px(theme::RADIUS_SM))
                            .hover(|style| style.bg(theme::surface_hover()))
                            .child(
                                div()
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .gap(px(6.))
                                    .child(
                                        Label::new(format!("{index:02}"))
                                            .text_size(px(9.))
                                            .text_color(theme::text_muted()),
                                    )
                                    .child(
                                        div().flex_1().min_w_0().child(
                                            Label::new(material.name.clone())
                                                .text_size(px(10.5))
                                                .truncate(),
                                        ),
                                    ),
                            )
                            .child(
                                Label::new(format!("{} · {}", material.class_name, diffuse))
                                    .text_size(px(9.))
                                    .text_color(theme::text_tertiary())
                                    .truncate(),
                            )
                            .into_any_element()
                    })
                    .collect();
                div()
                    .flex_1()
                    .min_h_0()
                    .flex()
                    .flex_col()
                    .child(
                        div()
                            .flex_shrink_0()
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_between()
                            .px(px(12.))
                            .py(px(7.))
                            .child(
                                div()
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .gap(px(6.))
                                    .child(
                                        Label::new("Materials")
                                            .text_size(px(12.))
                                            .font_weight(FontWeight::BOLD),
                                    )
                                    .child(theme::count_chip(materials.len())),
                            )
                            .child(
                                ui_small_button(
                                    "materials-color",
                                    if colorize { "Grey" } else { "Color" },
                                    colorize,
                                )
                                .on_click(
                                    cx.listener(|this, _, _, cx| this.toggle_material_colors(cx)),
                                ),
                            ),
                    )
                    .child(theme::divider_line())
                    .child(
                        div()
                            .flex_1()
                            .min_h_0()
                            .p(px(6.))
                            .overflow_y_scrollbar()
                            .children(rows),
                    )
                    .into_any_element()
            }
        };

        div()
            .h_full()
            .min_w_0()
            .flex()
            .flex_col()
            .bg(theme::surface())
            .child(tabs)
            .child(theme::divider_line())
            .child(content)
            .into_any_element()
    }

    fn render_keys(&self, cx: &mut Context<Self>) -> AnyElement {
        let keys = self.keys.clone();
        let main_key = self.main_key.clone();
        let reveal_main = self.reveal_main_key;
        let revealed = self.revealed_key;
        let dirty = self.keys_dirty;
        let keys_path = self.keys_path.display().to_string();
        let total = self.keys_total();
        let entity = cx.entity();

        let header = div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(12.))
            .child(
                div()
                    .flex()
                    .flex_col()
                    .gap(px(3.))
                    .flex_1()
                    .child(theme::eyebrow("SECURITY"))
                    .child(
                        Label::new("AES keys")
                            .text_size(px(24.))
                            .font_weight(FontWeight::BOLD),
                    )
                    .child(
                        Label::new(keys_path)
                            .text_size(px(10.5))
                            .text_color(theme::text_tertiary())
                            .truncate(),
                    ),
            )
            .child(
                ui_button(
                    "keys-import",
                    "Import…",
                    false,
                    Some(IconName::FolderSearch),
                )
                .on_click(cx.listener(|this, _, _, cx| this.import_keys(cx))),
            )
            .child(
                ui_button(
                    "keys-save",
                    "Save & reload",
                    true,
                    Some(IconName::RefreshCw),
                )
                .on_click(cx.listener(|this, _, _, cx| this.persist_keys(true, cx))),
            )
            .child(
                ui_icon_button("keys-close", IconName::X, false)
                    .on_click(cx.listener(|this, _, _, cx| this.close_sheets(cx))),
            );

        let list_keys = keys.clone();
        let list_entity = entity.clone();
        let key_row = move |index: usize| -> AnyElement {
            let entry = &list_keys[index];
            let is_revealed = revealed == Some(index);
            let shown = if is_revealed {
                entry.key.clone()
            } else if entry.key.len() > 10 {
                format!(
                    "0x{}……{}",
                    &entry.key[2..6],
                    &entry.key[entry.key.len() - 4..]
                )
            } else {
                entry.key.clone()
            };
            let copy_key = entry.key.clone();
            let plane = list_entity.clone();
            let plane_copy = list_entity.clone();
            let plane_remove = list_entity.clone();
            div()
                .relative()
                .id(SharedString::from(format!("key-{index}")))
                .w_full()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(8.))
                .px(px(10.))
                .py(px(7.))
                .mb(px(1.))
                .rounded(px(theme::RADIUS_SM))
                .hover(|s| s.bg(theme::surface_hover()))
                .child(
                    Icon::new(IconName::KeyRound)
                        .size(px(13.))
                        .text_color(theme::accent()),
                )
                .child(
                    div()
                        .flex()
                        .flex_col()
                        .flex_1()
                        .min_w_0()
                        .child(Label::new(entry.guid.clone()).text_size(px(11.)).truncate())
                        .child(
                            Label::new(shown)
                                .text_size(px(9.5))
                                .text_color(theme::text_tertiary())
                                .truncate(),
                        ),
                )
                .child(
                    div()
                        .id(SharedString::from(format!("key-eye-{index}")))
                        .size(px(24.))
                        .rounded(px(6.))
                        .flex()
                        .items_center()
                        .justify_center()
                        .cursor_pointer()
                        .hover(|s| s.bg(theme::surface_soft()))
                        .child(
                            Icon::new(if is_revealed {
                                IconName::EyeOff
                            } else {
                                IconName::Eye
                            })
                            .size(px(12.))
                            .text_color(theme::text_tertiary()),
                        )
                        .on_click(move |_, _, app: &mut App| {
                            let plane = plane.clone();
                            plane.update(app, move |this, cx| {
                                this.revealed_key = if this.revealed_key == Some(index) {
                                    None
                                } else {
                                    Some(index)
                                };
                                cx.notify();
                            });
                        }),
                )
                .child(
                    div()
                        .id(SharedString::from(format!("key-copy-{index}")))
                        .size(px(24.))
                        .rounded(px(6.))
                        .flex()
                        .items_center()
                        .justify_center()
                        .cursor_pointer()
                        .hover(|s| s.bg(theme::surface_soft()))
                        .child(
                            Icon::new(IconName::Copy)
                                .size(px(12.))
                                .text_color(theme::text_tertiary()),
                        )
                        .on_click(move |_, _, app: &mut App| {
                            let plane = plane_copy.clone();
                            let copy_key = copy_key.clone();
                            plane.update(app, move |this, cx| this.copy_text(copy_key.clone(), cx));
                        }),
                )
                .child(
                    div()
                        .id(SharedString::from(format!("key-trash-{index}")))
                        .size(px(24.))
                        .rounded(px(6.))
                        .flex()
                        .items_center()
                        .justify_center()
                        .cursor_pointer()
                        .hover(|s| s.bg(theme::surface_soft()))
                        .child(
                            Icon::new(IconName::Trash)
                                .size(px(12.))
                                .text_color(theme::danger()),
                        )
                        .on_click(move |_, _, app: &mut App| {
                            let plane = plane_remove.clone();
                            plane.update(app, move |this, cx| this.remove_key(index, cx));
                        }),
                )
                .into_any_element()
        };

        let key_panel = theme::panel()
            .flex_1()
            .min_w_0()
            .min_h_0()
            .flex()
            .flex_col()
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_between()
                    .px(px(14.))
                    .py(px(10.))
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(7.))
                            .child(
                                Label::new("Key ring")
                                    .text_size(px(12.5))
                                    .font_weight(FontWeight::BOLD),
                            )
                            .child(theme::count_chip(total))
                            .children(
                                dirty.then(|| theme::pill("Unsaved changes", theme::warning())),
                            ),
                    )
                    .child(
                        Label::new("keys.json")
                            .text_size(px(10.))
                            .text_color(theme::text_muted()),
                    ),
            )
            .child(theme::divider_line())
            .child(if keys.is_empty() {
                ui_empty(
                    "keys-empty",
                    IconName::KeyRound,
                    "No AES keys",
                    "Add a key or import an existing keys.json to open encrypted packages.",
                )
                .into_any_element()
            } else {
                div()
                    .flex()
                    .flex_col()
                    .flex_1()
                    .min_h_0()
                    .p(px(6.))
                    .child(
                        uniform_list("keys-list", keys.len(), move |range, _, _| {
                            range.map(|index| key_row(index)).collect::<Vec<_>>()
                        })
                        .flex_1()
                        .min_h_0(),
                    )
                    .into_any_element()
            });

        let main_shown = if reveal_main {
            main_key.clone()
        } else if main_key.len() > 10 {
            format!("0x{}……{}", &main_key[2..6], &main_key[main_key.len() - 4..])
        } else if main_key.is_empty() {
            "Not set".to_string()
        } else {
            main_key.clone()
        };
        let main_copy = main_key.clone();
        let main_panel = theme::panel()
            .p(px(14.))
            .flex()
            .flex_col()
            .gap(px(8.))
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_between()
                    .child(theme::eyebrow("MAIN KEY"))
                    .child(theme::pill(
                        if main_key.is_empty() {
                            "Not set"
                        } else {
                            "Loaded"
                        },
                        if main_key.is_empty() {
                            theme::danger()
                        } else {
                            theme::success()
                        },
                    )),
            )
            .child(
                Label::new(main_shown)
                    .text_size(px(11.))
                    .text_color(theme::text_secondary())
                    .truncate(),
            )
            .child(
                div()
                    .flex()
                    .flex_row()
                    .gap(px(4.))
                    .child(
                        ui_small_button(
                            "keys-main-reveal",
                            if reveal_main { "Hide" } else { "Reveal" },
                            reveal_main,
                        )
                        .on_click(cx.listener(|this, _, _, cx| {
                            this.reveal_main_key = !this.reveal_main_key;
                            cx.notify();
                        })),
                    )
                    .child(ui_small_button("keys-main-copy", "Copy", false).on_click(
                        cx.listener(move |this, _, _, cx| this.copy_text(main_copy.clone(), cx)),
                    )),
            );

        let add_panel = theme::panel()
            .p(px(14.))
            .flex()
            .flex_col()
            .gap(px(10.))
            .child(theme::eyebrow("ADD KEY"))
            .child(ui_field(
                "keys-field-name",
                "Name / GUID",
                &self.key_name_input,
            ))
            .child(ui_field("keys-field-value", "Key", &self.key_value_input))
            .child(
                ui_button("keys-add", "Add key", true, Some(IconName::Plus))
                    .on_click(cx.listener(|this, _, _, cx| this.add_key(cx))),
            )
            .child(
                Label::new("A key is 0x followed by 64 hex characters.")
                    .text_size(px(10.))
                    .text_color(theme::text_muted()),
            );

        let info_panel = theme::panel()
            .p(px(14.))
            .flex()
            .flex_col()
            .gap(px(8.))
            .child(theme::eyebrow("HOW IT WORKS"))
            .child(
                Label::new(
                    "Saving writes keys.json next to the app, reloads the core key ring and rescans the mounted game.",
                )
                .text_size(px(10.5))
                .text_color(theme::text_tertiary()),
            )
            .child(theme::divider_line())
            .child(ui_stat_row(
                "keys-stat-dynamic",
                "Dynamic keys",
                keys.len().to_string(),
            ))
            .child(ui_stat_row(
                "keys-stat-main",
                "Main key",
                if main_key.is_empty() { "—" } else { "set" },
            ));

        div()
            .flex_1()
            .min_h_0()
            .overflow_hidden()
            .flex()
            .flex_col()
            .gap(px(14.))
            .p(px(20.))
            .child(header)
            .child(
                div()
                    .flex_1()
                    .min_h_0()
                    .flex()
                    .flex_row()
                    .gap(px(14.))
                    .child(key_panel)
                    .child(
                        div()
                            .w(px(340.))
                            .flex_shrink_0()
                            .flex()
                            .flex_col()
                            .gap(px(12.))
                            .child(main_panel)
                            .child(add_panel)
                            .child(info_panel),
                    ),
            )
            .into_any_element()
    }

    fn render_exports(&self, cx: &mut Context<Self>) -> AnyElement {
        let export_format = self.export_format.clone();
        let export_dir = self.export_dir.clone();
        let exporting = self.exporting;
        let message = self.export_message.clone();
        if std::env::var("UMODEL_EXPORT_DEBUG").is_ok() {
            eprintln!("render_exports message={message:?}");
        }
        let mesh_label = self
            .current_mesh
            .and_then(|index| self.objects.get(index).map(|(name, _)| name.clone()))
            .unwrap_or_else(|| "No mesh loaded".to_string());
        let mesh_class = self
            .current_mesh
            .and_then(|index| self.objects.get(index).map(|(_, class)| class.clone()))
            .unwrap_or_default();
        let materials = self.materials.len();
        let bones = self.bones.len();
        let sections = self.mesh_sections.len();
        let lod = self.lod;
        let lod_count = self.lod_count;

        let format_card = |id: &'static str,
                           value: &'static str,
                           title: &'static str,
                           body: &'static str,
                           extension: &'static str| {
            let selected = export_format.eq_ignore_ascii_case(value);
            div()
                .id(id)
                .flex_1()
                .p(px(12.))
                .rounded(px(9.))
                .bg(if selected {
                    theme::accent_soft()
                } else {
                    theme::surface_soft()
                })
                .border_1()
                .border_color(if selected {
                    theme::selection_border()
                } else {
                    theme::border()
                })
                .cursor_pointer()
                .hover(|s| s.bg(theme::surface_hover()))
                .flex()
                .flex_col()
                .gap(px(3.))
                .child(
                    div()
                        .flex()
                        .flex_row()
                        .items_center()
                        .justify_between()
                        .child(
                            Label::new(title)
                                .text_size(px(12.))
                                .font_weight(FontWeight::MEDIUM),
                        )
                        .children(selected.then(|| {
                            Icon::new(IconName::Check)
                                .size(px(13.))
                                .text_color(theme::accent_warm())
                        })),
                )
                .child(
                    Label::new(body)
                        .text_size(px(10.))
                        .text_color(theme::text_tertiary()),
                )
                .child(
                    Label::new(extension)
                        .text_size(px(9.5))
                        .text_color(theme::text_muted()),
                )
        };

        let formats = div()
            .flex()
            .flex_col()
            .gap(px(6.))
            .child(
                div()
                    .flex()
                    .flex_row()
                    .gap(px(6.))
                    .child(
                        format_card(
                            "fmt-uemodel",
                            "uemodel",
                            "UEViewer",
                            "Native mesh export",
                            ".uemodel",
                        )
                        .on_click(cx.listener(|this, _, _, cx| {
                            this.export_format = "uemodel".to_string();
                            cx.notify();
                        })),
                    )
                    .child(
                        format_card("fmt-gltf", "gltf", "glTF", "Scene interchange", ".glb")
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.export_format = "gltf".to_string();
                                cx.notify();
                            })),
                    ),
            )
            .child(
                div()
                    .flex()
                    .flex_row()
                    .gap(px(6.))
                    .child(
                        format_card("fmt-psk", "psk", "PSK", "Unreal skeletal mesh", ".psk")
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.export_format = "psk".to_string();
                                cx.notify();
                            })),
                    )
                    .child(
                        format_card("fmt-md5", "md5", "MD5", "id Tech character", ".md5").on_click(
                            cx.listener(|this, _, _, cx| {
                                this.export_format = "md5".to_string();
                                cx.notify();
                            }),
                        ),
                    ),
            );

        let destination =
            div()
                .flex()
                .flex_col()
                .gap(px(6.))
                .child(
                    Label::new("Destination")
                        .text_size(px(11.))
                        .text_color(theme::text_secondary()),
                )
                .child(
                    div()
                        .flex()
                        .flex_row()
                        .items_center()
                        .gap(px(6.))
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .child(Input::new(&self.export_dir_input).w_full()),
                        )
                        .child(
                            ui_button("export-browse", "Browse", false, Some(IconName::FolderOpen))
                                .on_click(cx.listener(|this, _, window, cx| {
                                    this.browse_export_dir(window, cx)
                                })),
                        )
                        .child(ui_small_button("export-open", "Open", false).on_click(
                            cx.listener(|this, _, _, cx| {
                                this.open_export_folder();
                                cx.notify();
                            }),
                        )),
                );

        let banner: Option<AnyElement> = message.as_ref().map(|(text, ok)| {
            let color = if *ok {
                theme::success()
            } else {
                theme::danger()
            };
            let mut fill = color;
            fill.a = 0.1;
            div()
                .p(px(10.))
                .rounded(px(7.))
                .bg(fill)
                .border_1()
                .border_color(fill)
                .child(
                    Label::new(text.clone())
                        .text_size(px(11.))
                        .text_color(color),
                )
                .into_any_element()
        });

        let form = theme::panel()
            .flex_1()
            .min_w_0()
            .p(px(18.))
            .flex()
            .flex_col()
            .gap(px(14.))
            .child(theme::eyebrow("FORMAT"))
            .child(formats)
            .child(theme::divider_line())
            .child(theme::eyebrow("DESTINATION"))
            .child(destination)
            .children(banner)
            .child(theme::divider_line())
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(8.))
                    .child(
                        Label::new(format!(
                            "Write {mesh_label} as .{}",
                            if export_format.is_empty() {
                                "uemodel"
                            } else {
                                &export_format
                            }
                        ))
                        .text_size(px(11.))
                        .text_color(theme::text_tertiary())
                        .truncate(),
                    )
                    .child(div().flex_1())
                    .child(
                        ui_button(
                            "export-run",
                            if exporting {
                                "Exporting…"
                            } else {
                                "Export now"
                            },
                            !exporting,
                            Some(IconName::Download),
                        )
                        .on_click(cx.listener(|this, _, _, cx| {
                            if !this.exporting {
                                this.export_now(cx);
                            }
                        })),
                    ),
            );

        let summary = theme::panel()
            .w_full()
            .p(px(16.))
            .flex()
            .flex_col()
            .gap(px(8.))
            .child(theme::eyebrow("SELECTED MESH"))
            .child(
                Label::new(mesh_label)
                    .text_size(px(14.))
                    .font_weight(FontWeight::BOLD)
                    .truncate(),
            )
            .child(
                Label::new(mesh_class)
                    .text_size(px(10.5))
                    .text_color(theme::text_tertiary()),
            )
            .child(theme::divider_line())
            .child(ui_stat_row(
                "export-stat-lod",
                "LOD",
                format!("{} / {}", lod + 1, lod_count),
            ))
            .child(ui_stat_row(
                "export-stat-sections",
                "Sections",
                sections.to_string(),
            ))
            .child(ui_stat_row(
                "export-stat-materials",
                "Materials",
                materials.to_string(),
            ))
            .child(ui_stat_row("export-stat-bones", "Bones", bones.to_string()))
            .child(theme::divider_line())
            .child(theme::eyebrow("OUTPUT FOLDER"))
            .child(
                Label::new(export_dir)
                    .text_size(px(10.5))
                    .text_color(theme::text_secondary())
                    .truncate(),
            )
            .child(
                ui_small_button("export-open-summary", "Open folder", false).on_click(cx.listener(
                    |this, _, _, cx| {
                        this.open_export_folder();
                        cx.notify();
                    },
                )),
            );

        let header = div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(12.))
            .child(
                div()
                    .flex()
                    .flex_col()
                    .gap(px(3.))
                    .flex_1()
                    .child(theme::eyebrow("OUTPUT"))
                    .child(
                        Label::new("Export")
                            .text_size(px(24.))
                            .font_weight(FontWeight::BOLD),
                    )
                    .child(
                        Label::new("Write the selected mesh to disk in the format you need.")
                            .text_size(px(11.5))
                            .text_color(theme::text_tertiary()),
                    ),
            )
            .child(
                ui_button(
                    "export-open-header",
                    "Open folder",
                    false,
                    Some(IconName::FolderOpen),
                )
                .on_click(cx.listener(|this, _, _, cx| {
                    this.open_export_folder();
                    cx.notify();
                })),
            )
            .child(
                ui_icon_button("export-close", IconName::X, false)
                    .on_click(cx.listener(|this, _, _, cx| this.close_sheets(cx))),
            );

        div()
            .flex_1()
            .min_h_0()
            .overflow_y_scrollbar()
            .p(px(22.))
            .child(
                div()
                    .w_full()
                    .max_w(px(1460.))
                    .flex()
                    .flex_col()
                    .gap(px(16.))
                    .child(header)
                    .child(
                        div()
                            .flex()
                            .flex_col()
                            .gap(px(16.))
                            .child(summary)
                            .child(form),
                    ),
            )
            .into_any_element()
    }
}

impl Render for UModelApp {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        if self.animation_playing && !self.animation_loop_running {
            self.start_animation_loop(window, cx);
        }

        // Keep the persisted pane widths in sync with the resizable state.
        {
            let sizes = self.workspace_state.read(cx).sizes();
            if sizes.len() == 3 && !self.library_collapsed && !self.inspector_collapsed {
                let library = f32::from(sizes[0]);
                let inspector = f32::from(sizes[2]);
                if library > 100.0 {
                    self.library_width = library;
                }
                if inspector > 100.0 {
                    self.inspector_width = inspector;
                }
            }
        }

        if self.overlay_active {
            if self.overlay_hidden() {
                if let Some(overlay) = self.overlay.as_mut() {
                    overlay.hide();
                }
            } else if self.viewport_dirty {
                self.viewport_dirty = false;
                self.render_viewport();
            } else {
                let _ = self.sync_overlay_geometry();
            }
        }

        if std::env::var("UMODEL_FORCE_REDRAW").is_ok() {
            match render_image(&mut self.renderer, self.camera) {
                Ok(image) => self.image = image,
                Err(error) => eprintln!("viewport render failed: {error:#}"),
            }
            let entity = cx.entity();
            window.on_next_frame(move |_, app| {
                entity.update(app, |_, cx| cx.notify());
            });
        }

        let topbar = self.render_topbar(cx);
        let workspace = self.render_workspace(cx);
        let statusbar = self.render_statusbar();

        let mut root = div()
            .relative()
            .size_full()
            .flex()
            .flex_col()
            .bg(linear_gradient(
                160.0,
                linear_color_stop(theme::window_top(), 0.0),
                linear_color_stop(theme::window_bottom(), 1.0),
            ))
            .text_color(theme::text())
            .child(topbar)
            .child(workspace)
            .child(statusbar);

        if self.welcome_visible() {
            root = root.child(self.render_welcome(cx));
        }
        if self.show_package_picker {
            root = root.child(self.render_package_picker(cx));
        }
        if self.show_keys {
            root = root.child(self.render_keys_sheet(cx));
        }
        if self.show_export {
            root = root.child(self.render_export_drawer(cx));
        }
        if self.show_settings {
            root = root.child(self.render_settings(cx));
        }
        root
    }
}

fn window_bounds_from_config(config: &Config, cx: &App) -> WindowBounds {
    if config.window_w > 0.0 && config.window_h > 0.0 {
        let bounds = Bounds::new(
            point(px(config.window_x), px(config.window_y)),
            size(px(config.window_w), px(config.window_h)),
        );
        if config.window_maximized {
            WindowBounds::Maximized(bounds)
        } else {
            WindowBounds::Windowed(bounds)
        }
    } else {
        let display = cx.primary_display().map(|display| display.visible_bounds());
        let bounds = if let Some(display) = display {
            let width = if display.size.width > px(1480.) {
                px(1400.)
            } else {
                display.size.width - px(80.)
            };
            let height = if display.size.height > px(960.) {
                px(880.)
            } else {
                display.size.height - px(80.)
            };
            let dx = (f32::from(display.size.width) - f32::from(width)) / 2.0;
            let dy = (f32::from(display.size.height) - f32::from(height)) / 2.0;
            Bounds::new(
                point(display.origin.x + px(dx), display.origin.y + px(dy)),
                size(width, height),
            )
        } else {
            Bounds::new(point(px(60.), px(40.)), size(px(1400.), px(880.)))
        };
        WindowBounds::Windowed(bounds)
    }
}

fn main() {
    application()
        .with_assets(gpui_kit::assets::AllAssets)
        .run(|cx| {
            init(cx);
            gpui_kit::component::Theme::change(gpui_kit::component::ThemeMode::Dark, None, cx);
            let config = load_config();
            let window_bounds = window_bounds_from_config(&config, cx);
            open_window(
                WindowOptions {
                    window_bounds: Some(window_bounds),
                    titlebar: Some(TitlebarOptions {
                        title: Some("UEViewer · Unreal Asset Studio".into()),
                        ..Default::default()
                    }),
                    window_min_size: Some(size(px(1100.), px(720.))),
                    ..Default::default()
                },
                cx,
                |window, cx| {
                    let app =
                        cx.new(|cx| UModelApp::new(window, cx).expect("failed to create viewport"));
                    app.update(cx, |app, cx| {
                        app.start_loading(cx);
                        app.install_window_hooks(window, cx);
                    });
                    app
                },
            )
            .detach_and_log_err(cx);
        });
}
