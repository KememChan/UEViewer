use glam::{Mat3, Mat4, Quat, Vec3};
mod overlay;
mod theme;

use gpui_kit::assets::IconName;
use gpui_kit::component::scroll::ScrollableElement;
use gpui_kit::component::{
    Icon,
    input::{Input, InputState},
    label::Label,
};
use gpui_kit::*;
use smallvec::SmallVec;
use std::cell::RefCell;
use std::rc::Rc;
use std::sync::Arc;
use std::sync::OnceLock;
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Instant;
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

struct UModelApp {
    renderer: ViewportRenderer,
    overlay: Option<overlay::OverlayWindow>,
    overlay_active: bool,
    image: Arc<RenderImage>,
    camera: OrbitCamera,
    drag_mode: Option<DragMode>,
    last_mouse: Option<(f32, f32)>,
    frame: u64,
    status: String,
    session: Option<Session>,
    query: Entity<InputState>,
    packages: Vec<(String, String)>, // (short name, path)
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
    show_settings: bool,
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
        let root_text = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
            r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content".to_string()
        });
        let package_text =
            std::env::var("UMODEL_PACKAGE").unwrap_or_else(|_| "R2T1LiliMd10011".to_string());
        let query_text = std::env::var("UMODEL_SEARCH").unwrap_or_else(|_| "R2T1Lili".to_string());
        let query = cx.new(|cx| InputState::new(window, cx).default_value(query_text.clone()));
        let settings_root = cx.new(|cx| InputState::new(window, cx).default_value(root_text));
        let settings_package = cx.new(|cx| InputState::new(window, cx).default_value(package_text));
        let settings_search = cx.new(|cx| InputState::new(window, cx).default_value(query_text));
        let export_format_text =
            std::env::var("UMODEL_EXPORT_FORMAT").unwrap_or_else(|_| "uemodel".to_string());
        let settings_export_format =
            cx.new(|cx| InputState::new(window, cx).default_value(export_format_text.clone()));
        Ok(Self {
            renderer,
            overlay: overlay_window,
            overlay_active,
            image,
            camera,
            drag_mode: None,
            last_mouse: None,
            frame: 0,
            status: "Scanning game files…".to_string(),
            session: None,
            query,
            packages: Vec::new(),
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
            show_settings: false,
            settings_root,
            settings_package,
            settings_search,
            settings_export_format,
            export_format: export_format_text,
            current_mesh: None,
            export_dir: std::env::var("UMODEL_EXPORT_DIR")
                .unwrap_or_else(|_| "exported".to_string()),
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
        self.packages = packages;
        self.selected_package = selected_package;
        self.objects = objects;
        self.loading = false;
        match mesh_index {
            Some(index) => self.load_mesh(index, cx),
            None => {
                self.status = status;
                cx.notify();
            }
        }
    }

    fn search(&mut self, cx: &mut Context<Self>) {
        if self.loading {
            return;
        }
        let query = self.query.read(cx).value().to_string();
        let result = {
            let Some(session) = self.session.as_ref() else {
                return;
            };
            session.find_packages(&query)
        };
        self.packages = result
            .names
            .into_iter()
            .zip(result.paths.into_iter())
            .collect();
        self.status = format!("{} package(s)", self.packages.len());
        cx.notify();
    }

    fn load_package(&mut self, path: String, cx: &mut Context<Self>) {
        if self.loading {
            return;
        }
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

            this.update(cx, |this, cx| {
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
                            .position(|(_, class)| class.contains("Mesh"));
                        if let Some(index) = first_mesh {
                            this.load_mesh(index, cx);
                        } else {
                            cx.notify();
                        }
                    }
                }
            })
            .ok();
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
        self.frame = self.frame.wrapping_add(1);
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
        let overlay = self.overlay.as_mut()?;
        if self.show_settings {
            overlay.hide();
            return None;
        }
        let rect = (*self.viewport_rect.borrow())?;
        let view = overlay_view_rect(rect)?;
        Some(overlay.place(view))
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

    fn export_mesh(&mut self, cx: &mut Context<Self>) {
        let Some(index) = self.current_mesh else {
            self.status = "Load a mesh before exporting".to_string();
            cx.notify();
            return;
        };
        let directory = match std::env::var("UMODEL_EXPORT_DIR") {
            Ok(directory) => directory,
            Err(_) => {
                let mut dialog = rfd::FileDialog::new().set_title("Choose export folder");
                let start = std::path::Path::new(&self.export_dir);
                if start.exists() {
                    dialog = dialog.set_directory(start);
                }
                match dialog.pick_folder() {
                    Some(path) => path.to_string_lossy().into_owned(),
                    None => {
                        self.status = "Export cancelled".to_string();
                        cx.notify();
                        return;
                    }
                }
            }
        };
        self.export_dir = directory.clone();
        if let Err(error) = std::fs::create_dir_all(&directory) {
            self.status = format!("Export directory failed: {error}");
            cx.notify();
            return;
        }
        let format = match self.export_format.to_lowercase().as_str() {
            "gltf" | "glb" => 1,
            "psk" => 2,
            "md5" => 3,
            _ => 0,
        };
        let format_name = match format {
            1 => "glTF",
            2 => "PSK",
            3 => "MD5",
            _ => "uemodel",
        };
        let exported = {
            let Some(session) = self.session.as_ref() else {
                return;
            };
            session.export_mesh_format(index as i32, &directory, format)
        };
        if exported {
            self.status = format!("Exported {format_name} to {directory}");
        } else {
            let error = self
                .session
                .as_ref()
                .map(|session| session.last_error())
                .unwrap_or_default();
            self.status = format!("Export failed: {error}");
        }
        cx.notify();
    }

    fn apply_settings(&mut self, cx: &mut Context<Self>) {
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
            "R2T1LiliMd10011".to_string()
        } else {
            package
        };
        let search = if search.is_empty() {
            "R2T1Lili".to_string()
        } else {
            search
        };
        self.show_settings = false;
        self.viewport_dirty = true;
        let previous = self.session.take();
        self.loading = true;
        self.status = format!("Scanning {root}…");
        cx.notify();

        cx.spawn(async move |this, cx| {
            let loaded = cx
                .background_executor()
                .spawn(async move {
                    if let Some(previous) = previous {
                        previous.clear_objects();
                        drop(previous);
                    }
                    load_workspace(&root, &package, &search)
                })
                .await;
            this.update(cx, |this, cx| this.apply_loaded(loaded, cx))
                .ok();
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
                    .child(field("settings-root", "Game root", &self.settings_root))
                    .child(field("settings-package", "Package", &self.settings_package))
                    .child(field(
                        "settings-search",
                        "Package search",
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
                            .justify_end()
                            .gap(px(6.))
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
                                    .on_click(
                                        cx.listener(|this, _, _, cx| this.apply_settings(cx)),
                                    ),
                            ),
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
            this.update(cx, |this, cx| {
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
            })
            .ok();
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
        self.animation_time =
            (self.animation_time + dt * self.animation_speed).rem_euclid(duration);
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
            .unwrap_or(90);
        if self
            .last_ui_sync
            .map_or(true, |last| last.elapsed().as_millis() >= ui_ms)
        {
            self.last_ui_sync = Some(Instant::now());
            cx.notify();
        }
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

    fn seek_animation(&mut self, delta_seconds: f32, cx: &mut Context<Self>) {
        let Some(index) = self.selected_animation else {
            return;
        };
        let duration = self
            .animations
            .get(index)
            .map(|anim| anim.duration())
            .unwrap_or(0.0)
            .max(0.001);
        self.animation_time = (self.animation_time + delta_seconds).rem_euclid(duration);
        self.apply_animation_pose(cx);
        cx.notify();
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

fn load_default() -> LoadedState {
    let root = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content".to_string()
    });
    let package = std::env::var("UMODEL_PACKAGE").unwrap_or_else(|_| "R2T1LiliMd10011".to_string());
    let search = std::env::var("UMODEL_SEARCH").unwrap_or_else(|_| "R2T1Lili".to_string());
    load_workspace(&root, &package, &search)
}

fn load_workspace(root: &str, package: &str, search: &str) -> LoadedState {
    let session = Session::new().expect("core session");
    session.set_game_override(16777634); // GAME_WutheringWaves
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

    let found = session.find_packages(search);
    let packages: Vec<(String, String)> = found
        .names
        .into_iter()
        .zip(found.paths.into_iter())
        .collect();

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

    let mesh_index = objects.iter().position(|(_, class)| class.contains("Mesh"));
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
        .h(px(30.))
        .px(px(12.))
        .rounded(px(7.))
        .flex()
        .items_center()
        .justify_center()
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
    styled.child(
        div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(6.))
            .children(icon.map(|name| Icon::new(name).size(px(14.))))
            .child(Label::new(label).text_xs()),
    )
}

fn ui_small_button(
    id: &'static str,
    label: impl Into<SharedString>,
    active: bool,
) -> Stateful<Div> {
    div()
        .id(id)
        .h(px(24.))
        .px(px(8.))
        .rounded(px(6.))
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
            theme::accent()
        } else {
            theme::text_secondary()
        })
        .border_1()
        .border_color(if active {
            theme::selection_border()
        } else {
            theme::border()
        })
        .hover(|s| s.bg(theme::surface_hover()))
        .child(Label::new(label).text_xs())
}

fn ui_badge(id: &'static str, label: impl Into<SharedString>) -> Stateful<Div> {
    div()
        .id(id)
        .px(px(9.))
        .py(px(4.))
        .rounded(px(6.))
        .bg(theme::overlay())
        .border_1()
        .border_color(theme::border())
        .child(
            Label::new(label)
                .text_xs()
                .text_color(theme::text_secondary()),
        )
}

impl Render for UModelApp {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        if self.animation_playing && !self.animation_loop_running {
            self.start_animation_loop(window, cx);
        }
        if self.overlay_active {
            if self.viewport_dirty {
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
        let packages = self.packages.clone();
        let selected_package = self.selected_package.clone();
        let objects = self.objects.clone();
        let bones = self.bones.clone();
        let selected_bone = self.selected_bone;
        let morph_names = self.morph_names.clone();
        let active_morphs = self.active_morphs.clone();
        let materials = self.materials.clone();
        let current_mesh = self.current_mesh;
        let mesh_label = current_mesh
            .and_then(|index| self.objects.get(index).map(|(name, _)| name.clone()))
            .unwrap_or_else(|| "No mesh loaded".to_string());
        let lod_label = format!("LOD {}/{}", self.lod + 1, self.lod_count);
        let show_skeleton = self.show_skeleton;
        let colorize_materials = self.colorize_materials;
        let wireframe = self.wireframe;
        let show_grid = self.show_grid;
        let animations = self.animations.clone();
        let viewport_rect = self.viewport_rect.clone();
        let viewport_entity = cx.entity();
        let list_entity = cx.entity();
        let animation_loading = self.animation_loading;
        let selected_animation = self.selected_animation;
        let animation_playing = self.animation_playing;
        let animation_speed = self.animation_speed;
        let animation_total = selected_animation
            .and_then(|index| animations.get(index))
            .map(|anim| anim.duration())
            .unwrap_or(0.0);
        let animation_progress = if animation_total > 0.0 {
            (self.animation_time / animation_total).clamp(0.0, 1.0)
        } else {
            0.0
        };
        let animation_time_label = format!("{:.1}s / {:.1}s", self.animation_time, animation_total);

        let mut root = div()
            .relative()
            .flex()
            .flex_col()
            .size_full()
            .bg(linear_gradient(
                160.0,
                linear_color_stop(theme::window_top(), 0.0),
                linear_color_stop(theme::window_bottom(), 1.0),
            ))
            .text_color(theme::text())
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(12.))
                    .h(px(theme::TITLEBAR_H))
                    .px(px(14.))
                    .border_b_1()
                    .border_color(theme::divider())
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(9.))
                            .child(
                                div()
                                    .size(px(30.))
                                    .rounded(px(9.))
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
                                            .text_lg()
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
                                            .text_sm()
                                            .font_weight(FontWeight::BOLD),
                                    )
                                    .child(
                                        Label::new("GPUI VIEWER")
                                            .text_xs()
                                            .text_color(theme::text_tertiary()),
                                    ),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(6.))
                            .p(px(4.))
                            .rounded(px(9.))
                            .bg(theme::surface_soft())
                            .border_1()
                            .border_color(theme::border())
                            .child(
                                Input::new(&self.query)
                                    .appearance(false)
                                    .bordered(false)
                                    .w(px(250.)),
                            )
                            .child(
                                ui_button("search", "Search", true, Some(IconName::Search))
                                    .on_click(cx.listener(|this, _, _, cx| this.search(cx))),
                            ),
                    )
                    .child(
                        div().flex_1().min_w_0().overflow_hidden().child(
                            Label::new(self.status.clone())
                                .text_xs()
                                .text_color(theme::text_secondary())
                                .truncate(),
                        ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(4.))
                            .child(
                                ui_button("rotate", "Rotate", false, Some(IconName::RotateCw))
                                    .on_click(cx.listener(|this, _, _, cx| this.rerender(cx))),
                            )
                            .child(
                                ui_button(
                                    "rotate-bone",
                                    "Rotate Bone",
                                    false,
                                    Some(IconName::Bone),
                                )
                                .on_click(
                                    cx.listener(|this, _, _, cx| this.rotate_selected_bone(cx)),
                                ),
                            )
                            .child(
                                ui_button(
                                    "reset-pose",
                                    "Reset Pose",
                                    false,
                                    Some(IconName::RefreshCcw),
                                )
                                .on_click(cx.listener(|this, _, _, cx| this.reset_pose(cx))),
                            )
                            .child(
                                ui_button(
                                    "reset-camera",
                                    "Reset Cam",
                                    false,
                                    Some(IconName::Camera),
                                )
                                .on_click(cx.listener(|this, _, _, cx| this.reset_camera(cx))),
                            )
                            .child(
                                ui_button(
                                    "clear-morph",
                                    "Clear Morph",
                                    false,
                                    Some(IconName::Eraser),
                                )
                                .on_click(cx.listener(|this, _, _, cx| this.clear_morph(cx))),
                            )
                            .child(
                                ui_button("export", "Export", true, Some(IconName::Upload))
                                    .on_click(cx.listener(|this, _, _, cx| this.export_mesh(cx))),
                            )
                            .child(
                                ui_button("settings", "Settings", false, Some(IconName::Settings))
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.show_settings = true;
                                        cx.notify();
                                    })),
                            ),
                    ),
            )
            .child(
                div()
                    .flex()
                    .flex_row()
                    .flex_1()
                    .min_h_0()
                    .p(px(10.))
                    .gap(px(10.))
                    .child(
                        div()
                            .flex()
                            .flex_col()
                            .w(px(320.))
                            .min_h_0()
                            .rounded(px(theme::RADIUS))
                            .bg(theme::surface())
                            .border_1()
                            .border_color(theme::border())
                            .overflow_hidden()
                            .child(
                                div()
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .justify_between()
                                    .px(px(12.))
                                    .py(px(10.))
                                    .child(
                                        div()
                                            .flex()
                                            .flex_col()
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .items_center()
                                                    .gap(px(6.))
                                                    .child(
                                                        Icon::new(IconName::Package)
                                                            .size(px(14.))
                                                            .text_color(theme::text_secondary()),
                                                    )
                                                    .child(
                                                        Label::new("Packages")
                                                            .text_sm()
                                                            .font_weight(FontWeight::BOLD),
                                                    ),
                                            )
                                            .child(
                                                Label::new(format!("{} results", packages.len()))
                                                    .text_xs()
                                                    .text_color(theme::text_tertiary()),
                                            ),
                                    )
                                    .child(theme::count_chip(packages.len())),
                            )
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .flex_1()
                                    .min_h_0()
                                    .p(px(6.))
                                    .overflow_y_scrollbar()
                                    .children(packages.into_iter().enumerate().map(
                                        |(i, (name, path))| {
                                            let is_selected =
                                                selected_package.as_deref() == Some(path.as_str());
                                            let click_path = path.clone();
                                            div()
                                                .relative()
                                                .id(SharedString::from(format!("pkg-{i}")))
                                                .px(px(10.))
                                                .py(px(7.))
                                                .mb(px(1.))
                                                .rounded(px(theme::RADIUS_SM))
                                                .cursor_pointer()
                                                .bg(if is_selected {
                                                    theme::selection()
                                                } else {
                                                    theme::transparent()
                                                })
                                                .hover(|style| style.bg(theme::surface_hover()))
                                                .children(
                                                    is_selected.then(|| theme::selection_pill()),
                                                )
                                                .child(Label::new(name).text_sm().truncate())
                                                .on_click(cx.listener(move |this, _, _, cx| {
                                                    this.load_package(click_path.clone(), cx)
                                                }))
                                        },
                                    )),
                            ),
                    )
                    .child(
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
                                    this.drag_start = Some((
                                        f32::from(event.position.x),
                                        f32::from(event.position.y),
                                    ));
                                    this.last_mouse = Some((
                                        f32::from(event.position.x),
                                        f32::from(event.position.y),
                                    ));
                                }),
                            )
                            .on_mouse_down(
                                MouseButton::Right,
                                cx.listener(|this, event: &MouseDownEvent, _, _| {
                                    this.drag_mode = Some(DragMode::Pan);
                                    this.last_mouse = Some((
                                        f32::from(event.position.x),
                                        f32::from(event.position.y),
                                    ));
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
                                let position =
                                    (f32::from(event.position.x), f32::from(event.position.y));
                                if let Some(last) = this.last_mouse {
                                    let dx = position.0 - last.0;
                                    let dy = position.1 - last.1;
                                    match mode {
                                        DragMode::Orbit => {
                                            this.camera.yaw -= dx * 0.01;
                                            this.camera.pitch =
                                                (this.camera.pitch + dy * 0.01).clamp(-1.45, 1.45);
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
                                this.camera.distance =
                                    (this.camera.distance * factor).clamp(0.05, 10000.0);
                                this.render_viewport();
                                if !this.overlay_active {
                                    cx.notify();
                                }
                            }))
                            .child({
                                let base = div().absolute().inset_0();
                                if self.overlay_active {
                                    base
                                } else {
                                    base.flex().items_center().justify_center().child(
                                        img(self.image.clone())
                                            .object_fit(ObjectFit::Contain)
                                            .w_full()
                                            .h_full(),
                                    )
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
                                        ui_small_button("wire-toggle", "Wire", wireframe).on_click(
                                            cx.listener(|this, _, _, cx| this.toggle_wireframe(cx)),
                                        ),
                                    )
                                    .child(
                                        ui_small_button("grid-toggle", "Grid", show_grid).on_click(
                                            cx.listener(|this, _, _, cx| this.toggle_grid(cx)),
                                        ),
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
                                        Label::new(
                                            "Left-drag orbit  ·  Right-drag pan  ·  Scroll zoom",
                                        )
                                        .text_xs()
                                        .text_color(theme::text_tertiary()),
                                    ),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_col()
                            .w(px(340.))
                            .min_h_0()
                            .rounded(px(theme::RADIUS))
                            .bg(theme::surface())
                            .border_1()
                            .border_color(theme::border())
                            .overflow_hidden()
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .flex_1()
                                    .min_h_0()
                                    .child(
                                        div()
                                            .flex()
                                            .flex_row()
                                            .items_center()
                                            .justify_between()
                                            .px(px(12.))
                                            .py(px(9.))
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .items_center()
                                                    .gap(px(6.))
                                                    .child(
                                                        Icon::new(IconName::Box)
                                                            .size(px(14.))
                                                            .text_color(theme::text_secondary()),
                                                    )
                                                    .child(
                                                        Label::new("Objects")
                                                            .text_sm()
                                                            .font_weight(FontWeight::BOLD),
                                                    )
                                                    .child(theme::count_chip(objects.len())),
                                            ),
                                    )
                                    .child(
                                        div()
                                            .flex()
                                            .flex_col()
                                            .flex_1()
                                            .min_h_0()
                                            .px(px(6.))
                                            .pb(px(6.))
                                            .child({
                                                let objects = objects;
                                                let morph_names = morph_names.clone();
                                                let active_morphs = active_morphs.clone();
                                                let entity = list_entity.clone();
                                                uniform_list(
                                                    "objects-list",
                                                    objects.len(),
                                                    move |range, _, _| {
                                                        let morph_names = morph_names.clone();
                                                        let active_morphs = active_morphs.clone();
                                                        range
                                                            .map(|i| {
                                                                let (name, class) =
                                                                    objects[i].clone();
                                                                let is_mesh =
                                                                    class.contains("Mesh");
                                                                let is_morph = class
                                                                    .contains("MorphTarget");
                                                                let morph_active = morph_names
                                                                    .iter()
                                                                    .position(|candidate| {
                                                                        candidate == &name
                                                                    })
                                                                    .is_some_and(|index| {
                                                                        active_morphs
                                                                            .contains(&index)
                                                                    });
                                                                let mesh_active =
                                                                    current_mesh == Some(i);
                                                                let active =
                                                                    mesh_active || morph_active;
                                                                let dot = if is_mesh {
                                                                    theme::accent()
                                                                } else if is_morph {
                                                                    theme::accent_warm()
                                                                } else {
                                                                    theme::text_tertiary()
                                                                };
                                                                let morph_name = name.clone();
                                                                let entity = entity.clone();
                                                                div()
                                                                    .relative()
                                                                    .id(SharedString::from(format!(
                                                                        "obj-{i}"
                                                                    )))
                                                                    .flex()
                                                                    .flex_row()
                                                                    .items_center()
                                                                    .gap(px(7.))
                                                                    .px(px(8.))
                                                                    .py(px(6.))
                                                                    .mb(px(1.))
                                                                    .rounded(px(theme::RADIUS_SM))
                                                                    .cursor_pointer()
                                                                    .bg(if active {
                                                                        theme::selection()
                                                                    } else {
                                                                        theme::transparent()
                                                                    })
                                                                    .hover(|style| {
                                                                        style.bg(theme::surface_hover())
                                                                    })
                                                                    .children(
                                                                        active.then(|| {
                                                                            theme::selection_pill()
                                                                        }),
                                                                    )
                                                                    .child(
                                                                        div()
                                                                            .size(px(6.))
                                                                            .rounded(px(999.))
                                                                            .bg(dot),
                                                                    )
                                                                    .child(
                                                                        Label::new(name)
                                                                            .text_xs()
                                                                            .truncate(),
                                                                    )
                                                                    .child(div().flex_1())
                                                                    .child(
                                                                        Label::new(class)
                                                                            .text_xs()
                                                                            .text_color(theme::text_tertiary()),
                                                                    )
                                                                    .on_click(
                                                                        move |_, _, app: &mut App| {
                                                                            let morph_name =
                                                                                morph_name.clone();
                                                                            let entity = entity.clone();
                                                                            entity.update(
                                                                                app,
                                                                                move |this, cx| {
                                                                                    if is_mesh {
                                                                                        this.load_mesh(i, cx);
                                                                                    } else if is_morph {
                                                                                        this.apply_morph(
                                                                                            morph_name,
                                                                                            cx,
                                                                                        );
                                                                                    }
                                                                                },
                                                                            );
                                                                        },
                                                                    )
                                                            })
                                                            .collect::<Vec<_>>()
                                                    },
                                                )
                                                .flex_1()
                                                .min_h_0()
                                            })
                                    ),
                            )
                            .child(div().h(px(1.)).bg(theme::divider()))
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .h(px(250.))
                                    .min_h_0()
                                    .child(
                                        div()
                                            .flex()
                                            .flex_row()
                                            .items_center()
                                            .justify_between()
                                            .px(px(12.))
                                            .py(px(9.))
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .items_center()
                                                    .gap(px(6.))
                                                    .child(
                                                        Icon::new(IconName::Bone)
                                                            .size(px(14.))
                                                            .text_color(theme::text_secondary()),
                                                    )
                                                    .child(
                                                        Label::new("Skeleton")
                                                            .text_sm()
                                                            .font_weight(FontWeight::BOLD),
                                                    )
                                                    .child(theme::count_chip(bones.len())),
                                            )
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .gap(px(4.))
                                                    .child(
                                                        ui_small_button(
                                                            "toggle-skeleton",
                                                            if show_skeleton {
                                                                "Hide"
                                                            } else {
                                                                "Show"
                                                            },
                                                            show_skeleton,
                                                        )
                                                        .on_click(cx.listener(|this, _, _, cx| {
                                                            this.toggle_skeleton(cx)
                                                        })),
                                                    )
                                                    .child(
                                                        ui_small_button("next-lod", "LOD", false)
                                                            .on_click(cx.listener(
                                                                |this, _, _, cx| this.next_lod(cx),
                                                            )),
                                                    ),
                                            ),
                                    )
                                    .child(
                                        div()
                                            .flex()
                                            .flex_col()
                                            .flex_1()
                                            .min_h_0()
                                            .px(px(6.))
                                            .pb(px(6.))
                                            .child({
                                                let bones = bones;
                                                let selected_bone = selected_bone;
                                                let entity = list_entity.clone();
                                                uniform_list(
                                                    "skeleton-list",
                                                    bones.len(),
                                                    move |range, _, _| {
                                                        let entity = entity.clone();
                                                        range
                                                            .map(|i| {
                                                                let bone = &bones[i];
                                                                let selected =
                                                                    selected_bone == Some(i);
                                                                let entity = entity.clone();
                                                                div()
                                                                    .relative()
                                                                    .id(SharedString::from(format!(
                                                                        "bone-{i}"
                                                                    )))
                                                                    .flex()
                                                                    .flex_row()
                                                                    .items_center()
                                                                    .gap(px(7.))
                                                                    .px(px(8.))
                                                                    .py(px(5.))
                                                                    .mb(px(1.))
                                                                    .rounded(px(theme::RADIUS_SM))
                                                                    .cursor_pointer()
                                                                    .bg(if selected {
                                                                        theme::selection()
                                                                    } else {
                                                                        theme::transparent()
                                                                    })
                                                                    .hover(|style| {
                                                                        style.bg(theme::surface_hover())
                                                                    })
                                                                    .children(selected.then(|| {
                                                                        theme::selection_pill()
                                                                    }))
                                                                    .child(
                                                                        Label::new(bone.name.clone())
                                                                            .text_xs()
                                                                            .truncate(),
                                                                    )
                                                                    .child(div().flex_1())
                                                                    .child(
                                                                        Label::new(format!(
                                                                            "p{}",
                                                                            bone.parent_index
                                                                        ))
                                                                        .text_xs()
                                                                        .text_color(
                                                                            theme::text_tertiary(),
                                                                        ),
                                                                    )
                                                                    .on_click(
                                                                        move |_, _, app: &mut App| {
                                                                            let entity =
                                                                                entity.clone();
                                                                            entity.update(
                                                                                app,
                                                                                move |this, cx| {
                                                                                    this.select_bone(i, cx)
                                                                                },
                                                                            );
                                                                        },
                                                                    )
                                                            })
                                                            .collect::<Vec<_>>()
                                                    },
                                                )
                                                .flex_1()
                                                .min_h_0()
                                            })
                                    ),
                            )
                            .child(div().h(px(1.)).bg(theme::divider()))
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .h(px(232.))
                                    .min_h_0()
                                    .child(
                                        div()
                                            .flex()
                                            .flex_row()
                                            .items_center()
                                            .justify_between()
                                            .px(px(12.))
                                            .py(px(9.))
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .items_center()
                                                    .gap(px(6.))
                                                    .child(
                                                        Icon::new(IconName::Play)
                                                            .size(px(14.))
                                                            .text_color(theme::text_secondary()),
                                                    )
                                                    .child(
                                                        Label::new("Animation")
                                                            .text_sm()
                                                            .font_weight(FontWeight::BOLD),
                                                    )
                                                    .child(theme::count_chip(animations.len())),
                                            )
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .gap(px(4.))
                                                    .child(
                                                        ui_small_button(
                                                            "anim-load",
                                                            if animation_loading {
                                                                "Loading"
                                                            } else {
                                                                "Load"
                                                            },
                                                            false,
                                                        )
                                                        .on_click(cx.listener(|this, _, _, cx| {
                                                            this.load_animations(cx)
                                                        })),
                                                    )
                                                    .child(
                                                        ui_small_button(
                                                            "anim-play",
                                                            if animation_playing {
                                                                "Pause"
                                                            } else {
                                                                "Play"
                                                            },
                                                            animation_playing,
                                                        )
                                                        .on_click(cx.listener(
                                                            |this, _, window, cx| {
                                                                this.toggle_playback(window, cx)
                                                            },
                                                        )),
                                                    ),
                                            ),
                                    )
                                    .child(
                                        div()
                                            .flex()
                                            .flex_col()
                                            .flex_1()
                                            .min_h_0()
                                            .px(px(6.))
                                            .child({
                                                let animations = animations;
                                                let selected_animation = selected_animation;
                                                let entity = list_entity.clone();
                                                uniform_list("animation-list", animations.len(), move |range, _, _| {
                                                    let entity = entity.clone();
                                                    range
                                                        .map(|i| {
                                                            let anim = &animations[i];
                                                            let selected = selected_animation == Some(i);
                                                            let entity = entity.clone();
                                                            div()
                                                                .relative()
                                                                .id(SharedString::from(format!("anim-{i}")))
                                                                .flex()
                                                                .flex_row()
                                                                .items_center()
                                                                .gap(px(6.))
                                                                .px(px(8.))
                                                                .py(px(5.))
                                                                .mb(px(1.))
                                                                .rounded(px(theme::RADIUS_SM))
                                                                .cursor_pointer()
                                                                .bg(if selected {
                                                                    theme::selection()
                                                                } else {
                                                                    theme::transparent()
                                                                })
                                                                .hover(|style| style.bg(theme::surface_hover()))
                                                                .children(selected.then(|| theme::selection_pill()))
                                                                .child(Label::new(anim.name.clone()).text_xs().truncate())
                                                                .child(div().flex_1())
                                                                .child(
                                                                    Label::new(format!("{:.1}s", anim.duration()))
                                                                        .text_xs()
                                                                        .text_color(theme::text_tertiary()),
                                                                )
                                                                .on_click(move |_, _, app: &mut App| {
                                                                    let entity = entity.clone();
                                                                    entity.update(app, move |this, cx| this.select_animation(i, cx));
                                                                })
                                                        })
                                                        .collect::<Vec<_>>()
                                                })
                                                .flex_1()
                                                .min_h_0()
                                            })
                                    )
                                    .child(
                                        div()
                                            .flex()
                                            .flex_col()
                                            .gap(px(5.))
                                            .px(px(12.))
                                            .py(px(8.))
                                            .border_t_1()
                                            .border_color(theme::divider())
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .items_center()
                                                    .gap(px(8.))
                                                    .child(
                                                        div()
                                                            .h(px(5.))
                                                            .w(px(190.))
                                                            .rounded(px(999.))
                                                            .bg(theme::surface_soft())
                                                            .child(
                                                                div()
                                                                    .h(px(5.))
                                                                    .w(px(
                                                                        190.0 * animation_progress
                                                                    ))
                                                                    .rounded(px(999.))
                                                                    .bg(theme::accent()),
                                                            ),
                                                    )
                                                    .child(
                                                        Label::new(animation_time_label)
                                                            .text_xs()
                                                            .text_color(theme::text_tertiary()),
                                                    ),
                                            )
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .items_center()
                                                    .gap(px(4.))
                                                    .child(
                                                        ui_small_button("anim-back", "-1s", false)
                                                            .on_click(cx.listener(
                                                                |this, _, _, cx| {
                                                                    this.seek_animation(-1.0, cx)
                                                                },
                                                            )),
                                                    )
                                                    .child(
                                                        ui_small_button(
                                                            "anim-forward",
                                                            "+1s",
                                                            false,
                                                        )
                                                        .on_click(cx.listener(|this, _, _, cx| {
                                                            this.seek_animation(1.0, cx)
                                                        })),
                                                    )
                                                    .child(
                                                        ui_small_button(
                                                            "anim-reset",
                                                            "Reset",
                                                            false,
                                                        )
                                                        .on_click(cx.listener(|this, _, _, cx| {
                                                            this.clear_animation(cx)
                                                        })),
                                                    )
                                                    .child(div().flex_1())
                                                    .child(
                                                        ui_small_button(
                                                            "anim-speed",
                                                            format!("{:.1}x", animation_speed),
                                                            false,
                                                        )
                                                        .on_click(cx.listener(|this, _, _, cx| {
                                                            this.cycle_animation_speed(cx)
                                                        })),
                                                    ),
                                            ),
                                    ),
                            )
                            .child(div().h(px(1.)).bg(theme::divider()))
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .h(px(150.))
                                    .min_h_0()
                                    .child(
                                        div()
                                            .flex()
                                            .flex_row()
                                            .items_center()
                                            .justify_between()
                                            .px(px(12.))
                                            .py(px(9.))
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .items_center()
                                                    .gap(px(6.))
                                                    .child(
                                                        Icon::new(IconName::Layers)
                                                            .size(px(14.))
                                                            .text_color(theme::text_secondary()),
                                                    )
                                                    .child(
                                                        Label::new("Materials")
                                                            .text_sm()
                                                            .font_weight(FontWeight::BOLD),
                                                    )
                                                    .child(theme::count_chip(materials.len())),
                                            )
                                            .child(
                                                ui_small_button(
                                                    "toggle-material-colors",
                                                    if colorize_materials {
                                                        "Grey"
                                                    } else {
                                                        "Color"
                                                    },
                                                    colorize_materials,
                                                )
                                                .on_click(cx.listener(|this, _, _, cx| {
                                                    this.toggle_material_colors(cx)
                                                })),
                                            ),
                                    )
                                    .child(
                                        div()
                                            .flex()
                                            .flex_col()
                                            .flex_1()
                                            .min_h_0()
                                            .px(px(6.))
                                            .pb(px(6.))
                                            .overflow_y_scrollbar()
                                            .children(materials.into_iter().enumerate().map(
                                                |(i, material)| {
                                                    let diffuse =
                                                        if material.diffuse_name.is_empty() {
                                                            "(no diffuse)".to_string()
                                                        } else {
                                                            material.diffuse_name.clone()
                                                        };
                                                    div()
                                                        .id(SharedString::from(format!("mat-{i}")))
                                                        .px(px(8.))
                                                        .py(px(5.))
                                                        .mb(px(1.))
                                                        .rounded(px(theme::RADIUS_SM))
                                                        .hover(|style| {
                                                            style.bg(theme::surface_hover())
                                                        })
                                                        .child(
                                                            div()
                                                                .flex()
                                                                .flex_row()
                                                                .items_center()
                                                                .gap(px(6.))
                                                                .child(
                                                                    Label::new(format!("{i:02}"))
                                                                        .text_xs()
                                                                        .text_color(
                                                                            theme::text_tertiary(),
                                                                        ),
                                                                )
                                                                .child(
                                                                    Label::new(material.name)
                                                                        .text_xs()
                                                                        .truncate(),
                                                                ),
                                                        )
                                                        .child(
                                                            Label::new(format!(
                                                                "{} · {}",
                                                                material.class_name, diffuse
                                                            ))
                                                            .text_xs()
                                                            .text_color(theme::text_tertiary())
                                                            .truncate(),
                                                        )
                                                },
                                            )),
                                    ),
                            ),
                    ),
            );
        if self.show_settings {
            root = root.child(self.render_settings(cx));
        }
        root
    }
}

fn main() {
    application().with_assets(assets::Assets).run(|cx| {
        init(cx);
        gpui_kit::component::Theme::change(gpui_kit::component::ThemeMode::Dark, None, cx);
        open_window(WindowOptions::default(), cx, |window, cx| {
            let app = cx.new(|cx| UModelApp::new(window, cx).expect("failed to create viewport"));
            app.update(cx, |app, cx| app.start_loading(cx));
            app
        })
        .detach_and_log_err(cx);
    });
}
