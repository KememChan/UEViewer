use glam::{Mat3, Mat4, Quat, Vec3};
use gpui_kit::component::scroll::ScrollableElement;
use gpui_kit::component::{
    button::{Button, ButtonVariants},
    input::{Input, InputState},
    label::Label,
};
use gpui_kit::*;
use smallvec::SmallVec;
use std::sync::Arc;
use umodel_core_sys::{BoneInfo, MaterialInfo, MeshData, Session};
use umodel_viewport::{OrbitCamera, ViewportRenderer, ViewportSection, ViewportTexture};

const VIEWPORT_WIDTH: u32 = 1100;
const VIEWPORT_HEIGHT: u32 = 700;

#[derive(Clone, Copy, PartialEq, Eq)]
enum DragMode {
    Orbit,
    Pan,
}

struct LoadedState {
    session: Session,
    packages: Vec<(String, String)>,
    objects: Vec<(String, String)>,
    mesh_index: Option<usize>,
    status: String,
}

struct UModelApp {
    renderer: ViewportRenderer,
    image: Arc<RenderImage>,
    camera: OrbitCamera,
    drag_mode: Option<DragMode>,
    last_mouse: Option<(f32, f32)>,
    frame: u64,
    status: String,
    session: Option<Session>,
    query: Entity<InputState>,
    packages: Vec<(String, String)>, // (short name, path)
    objects: Vec<(String, String)>,  // (name, class)
    bones: Vec<BoneInfo>,
    bone_ref_world: Vec<Mat4>,
    bone_pose: Vec<Quat>, // extra local rotation applied on top of the ref pose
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
        let camera = renderer.default_camera();
        let image = render_image(&mut renderer, camera)?;
        let root_text = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
            r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content\Paks".to_string()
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
            image,
            camera,
            drag_mode: None,
            last_mouse: None,
            frame: 0,
            status: "Scanning game files…".to_string(),
            session: None,
            query,
            packages: Vec::new(),
            objects: Vec::new(),
            bones: Vec::new(),
            bone_ref_world: Vec::new(),
            bone_pose: Vec::new(),
            selected_bone: None,
            base_mesh: None,
            mesh_sections: Vec::new(),
            morph_names: Vec::new(),
            active_morphs: Vec::new(),
            materials: Vec::new(),
            colorize_materials: false,
            lod: 0,
            lod_count: 1,
            show_skeleton: false,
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
            objects,
            mesh_index,
            status,
        } = loaded;
        self.session = Some(session);
        self.packages = packages;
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
        self.bone_ref_world = compute_bone_worlds(&self.bones, &self.bone_pose);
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
        match render_image(&mut self.renderer, self.camera) {
            Ok(image) => self.image = image,
            Err(error) => eprintln!("viewport render failed: {error:#}"),
        }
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
        cx.notify();
    }

    fn rerender(&mut self, cx: &mut Context<Self>) {
        self.frame = self.frame.wrapping_add(1);
        self.camera.yaw += 0.25;
        self.redraw(cx);
    }

    fn redraw(&mut self, cx: &mut Context<Self>) {
        match render_image(&mut self.renderer, self.camera) {
            Ok(image) => self.image = image,
            Err(error) => eprintln!("viewport render failed: {error:#}"),
        }
        cx.notify();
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
            match render_image(&mut self.renderer, self.camera) {
                Ok(image) => self.image = image,
                Err(error) => eprintln!("viewport render failed: {error:#}"),
            }
            cx.notify();
        } else {
            self.apply_pose(cx);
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
        div()
            .absolute()
            .inset_0()
            .flex()
            .items_center()
            .justify_center()
            .bg(rgba(0x00000099))
            .child(
                div()
                    .flex()
                    .flex_col()
                    .gap_2()
                    .w(px(560.))
                    .p_4()
                    .bg(rgb(0x20242a))
                    .border_1()
                    .border_color(rgb(0x3a4048))
                    .child(Label::new("Workspace settings"))
                    .child(Label::new("Game root"))
                    .child(Input::new(&self.settings_root).w_full())
                    .child(Label::new("Package"))
                    .child(Input::new(&self.settings_package).w_full())
                    .child(Label::new("Package search"))
                    .child(Input::new(&self.settings_search).w_full())
                    .child(Label::new("Export format (uemodel / gltf / psk / md5)"))
                    .child(Input::new(&self.settings_export_format).w_full())
                    .child(
                        div()
                            .flex()
                            .flex_row()
                            .gap_2()
                            .justify_end()
                            .child(Button::new("settings-cancel").label("Cancel").on_click(
                                cx.listener(|this, _, _, cx| {
                                    this.show_settings = false;
                                    cx.notify();
                                }),
                            ))
                            .child(
                                Button::new("settings-apply")
                                    .primary()
                                    .label("Apply")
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
        let worlds = compute_bone_worlds(&self.bones, &self.bone_pose);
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
        self.camera = self.renderer.default_camera();
        self.status = "Camera reset".to_string();
        self.redraw(cx);
    }

    fn reset_pose(&mut self, cx: &mut Context<Self>) {
        for rotation in &mut self.bone_pose {
            *rotation = Quat::IDENTITY;
        }
        self.status = "Pose reset".to_string();
        self.apply_pose(cx);
    }

    fn apply_pose(&mut self, cx: &mut Context<Self>) {
        if self.bones.is_empty() {
            return;
        }
        let posed = compute_bone_worlds(&self.bones, &self.bone_pose);
        let mut skin = Vec::with_capacity(posed.len());
        for (world, reference) in posed.iter().zip(self.bone_ref_world.iter()) {
            skin.push(*world * reference.inverse());
        }
        self.renderer.set_pose(&skin);
        if self.show_skeleton {
            let lines = self.skeleton_lines();
            self.renderer.set_skeleton_lines(&lines);
        }
        match render_image(&mut self.renderer, self.camera) {
            Ok(image) => self.image = image,
            Err(error) => eprintln!("viewport render failed: {error:#}"),
        }
        cx.notify();
    }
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

fn compute_bone_worlds(bones: &[BoneInfo], pose: &[Quat]) -> Vec<Mat4> {
    let mut worlds = vec![Mat4::IDENTITY; bones.len()];
    for (index, bone) in bones.iter().enumerate() {
        let raw = Quat::from_xyzw(
            bone.orientation[0],
            bone.orientation[1],
            bone.orientation[2],
            bone.orientation[3],
        );
        let base = if raw.length_squared() > 1e-8 {
            raw.normalize()
        } else {
            Quat::IDENTITY
        };
        let extra = pose.get(index).copied().unwrap_or(Quat::IDENTITY);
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
        let origin = parent_origin + parent_axis.transpose() * Vec3::from_array(bone.position);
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
    let rgba = renderer.render_rgba(camera)?;
    let (width, height) = renderer.size();
    let buffer = image::RgbaImage::from_raw(width, height, rgba)
        .ok_or_else(|| anyhow::anyhow!("invalid viewport image buffer"))?;
    let frame = image::Frame::new(buffer);
    Ok(Arc::new(RenderImage::new(SmallVec::from_elem(frame, 1))))
}

fn load_default() -> LoadedState {
    let root = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content\Paks".to_string()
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

    LoadedState {
        session,
        packages,
        objects,
        mesh_index,
        status,
    }
}

impl Render for UModelApp {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let packages = self.packages.clone();
        let objects = self.objects.clone();
        let bones = self.bones.clone();
        let selected_bone = self.selected_bone;
        let morph_names = self.morph_names.clone();
        let active_morphs = self.active_morphs.clone();
        let materials = self.materials.clone();

        let mut root = div()
            .relative()
            .flex()
            .flex_col()
            .size_full()
            .bg(rgb(0x18191b))
            .text_color(rgb(0xe6e6e6))
            .child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap_3()
                    .p_2()
                    .border_b_1()
                    .border_color(rgb(0x30343a))
                    .child(Label::new("UEViewer GPUI"))
                    .child(Input::new(&self.query).w(px(260.)))
                    .child(
                        Button::new("search")
                            .primary()
                            .label("Search")
                            .on_click(cx.listener(|this, _, _, cx| this.search(cx))),
                    )
                    .child(
                        div()
                            .flex_1()
                            .min_w_0()
                            .overflow_hidden()
                            .child(Label::new(self.status.clone())),
                    )
                    .child(
                        Button::new("rotate")
                            .label("Rotate")
                            .on_click(cx.listener(|this, _, _, cx| this.rerender(cx))),
                    )
                    .child(
                        Button::new("rotate-bone")
                            .label("Rotate Bone")
                            .on_click(cx.listener(|this, _, _, cx| this.rotate_selected_bone(cx))),
                    )
                    .child(
                        Button::new("reset-pose")
                            .label("Reset Pose")
                            .on_click(cx.listener(|this, _, _, cx| this.reset_pose(cx))),
                    )
                    .child(
                        Button::new("reset-camera")
                            .label("Reset Cam")
                            .on_click(cx.listener(|this, _, _, cx| this.reset_camera(cx))),
                    )
                    .child(
                        Button::new("clear-morph")
                            .label("Clear Morph")
                            .on_click(cx.listener(|this, _, _, cx| this.clear_morph(cx))),
                    )
                    .child(
                        Button::new("export")
                            .label("Export")
                            .on_click(cx.listener(|this, _, _, cx| this.export_mesh(cx))),
                    )
                    .child(
                        Button::new("settings")
                            .label("Settings")
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.show_settings = true;
                                cx.notify();
                            })),
                    ),
            )
            .child(
                div()
                    .flex()
                    .flex_row()
                    .flex_1()
                    .w_full()
                    .overflow_hidden()
                    .child(
                        div()
                            .flex()
                            .flex_col()
                            .w(px(330.))
                            .p_1()
                            .border_r_1()
                            .border_color(rgb(0x30343a))
                            .overflow_y_scrollbar()
                            .children(packages.into_iter().enumerate().map(|(i, (name, path))| {
                                let path = path.clone();
                                div()
                                    .id(SharedString::from(format!("pkg-{i}")))
                                    .px_2()
                                    .py_1()
                                    .cursor_pointer()
                                    .hover(|style| style.bg(rgb(0x262a30)))
                                    .child(Label::new(name))
                                    .on_click(cx.listener(move |this, _, _, cx| {
                                        this.load_package(path.clone(), cx)
                                    }))
                            })),
                    )
                    .child(
                        div()
                            .flex_1()
                            .min_w_0()
                            .h_full()
                            .items_center()
                            .justify_center()
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(|this, event: &MouseDownEvent, _, _| {
                                    this.drag_mode = Some(DragMode::Orbit);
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
                                    this.redraw(cx);
                                }
                                this.last_mouse = Some(position);
                            }))
                            .on_mouse_up(
                                MouseButton::Left,
                                cx.listener(|this, _, _, _| {
                                    this.drag_mode = None;
                                    this.last_mouse = None;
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
                                this.redraw(cx);
                            }))
                            .child(
                                img(self.image.clone())
                                    .object_fit(ObjectFit::Contain)
                                    .w_full()
                                    .h_full(),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_col()
                            .w(px(310.))
                            .border_l_1()
                            .border_color(rgb(0x30343a))
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .flex_1()
                                    .min_h_0()
                                    .p_1()
                                    .child(Label::new(format!("Objects ({})", objects.len())))
                                    .child(
                                        div()
                                            .flex()
                                            .flex_col()
                                            .flex_1()
                                            .min_h_0()
                                            .overflow_y_scrollbar()
                                            .children(objects.into_iter().enumerate().map(
                                                |(i, (name, class))| {
                                                    let is_mesh = class.contains("Mesh");
                                                    let is_morph = class.contains("MorphTarget");
                                                    let morph_name = name.clone();
                                                    let morph_active = morph_names
                                                        .iter()
                                                        .position(|candidate| candidate == &name)
                                                        .is_some_and(|index| {
                                                            active_morphs.contains(&index)
                                                        });
                                                    div()
                                                        .id(SharedString::from(format!("obj-{i}")))
                                                        .px_2()
                                                        .py_1()
                                                        .cursor_pointer()
                                                        .bg(if morph_active {
                                                            rgb(0x333b47)
                                                        } else {
                                                            rgb(0x18191b)
                                                        })
                                                        .hover(|style| style.bg(rgb(0x262a30)))
                                                        .child(Label::new(format!(
                                                            "{name}  [{class}]"
                                                        )))
                                                        .on_click(cx.listener(
                                                            move |this, _, _, cx| {
                                                                if is_mesh {
                                                                    this.load_mesh(i, cx);
                                                                } else if is_morph {
                                                                    this.apply_morph(
                                                                        morph_name.clone(),
                                                                        cx,
                                                                    );
                                                                }
                                                            },
                                                        ))
                                                },
                                            )),
                                    ),
                            )
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .h(px(280.))
                                    .border_t_1()
                                    .border_color(rgb(0x30343a))
                                    .p_1()
                                    .child(
                                        div()
                                            .flex()
                                            .flex_row()
                                            .items_center()
                                            .justify_between()
                                            .child(Label::new(format!(
                                                "Skeleton ({})",
                                                bones.len()
                                            )))
                                            .child(
                                                div()
                                                    .flex()
                                                    .flex_row()
                                                    .gap_1()
                                                    .child(
                                                        Button::new("toggle-skeleton")
                                                            .label(if self.show_skeleton {
                                                                "Hide"
                                                            } else {
                                                                "Show"
                                                            })
                                                            .on_click(cx.listener(
                                                                |this, _, _, cx| {
                                                                    this.toggle_skeleton(cx)
                                                                },
                                                            )),
                                                    )
                                                    .child(
                                                        Button::new("next-lod")
                                                            .label("LOD")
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
                                            .overflow_y_scrollbar()
                                            .children(bones.into_iter().enumerate().map(
                                                |(i, bone)| {
                                                    let selected = selected_bone == Some(i);
                                                    div()
                                                        .id(SharedString::from(format!("bone-{i}")))
                                                        .px_2()
                                                        .py_1()
                                                        .cursor_pointer()
                                                        .bg(if selected {
                                                            rgb(0x333b47)
                                                        } else {
                                                            rgb(0x18191b)
                                                        })
                                                        .hover(|style| style.bg(rgb(0x262a30)))
                                                        .child(Label::new(format!(
                                                            "{}  (parent {})",
                                                            bone.name, bone.parent_index
                                                        )))
                                                        .on_click(cx.listener(
                                                            move |this, _, _, cx| {
                                                                this.select_bone(i, cx)
                                                            },
                                                        ))
                                                },
                                            )),
                                    ),
                            )
                            .child(
                                div()
                                    .flex()
                                    .flex_col()
                                    .h(px(170.))
                                    .border_t_1()
                                    .border_color(rgb(0x30343a))
                                    .p_1()
                                    .child(
                                        div()
                                            .flex()
                                            .flex_row()
                                            .items_center()
                                            .justify_between()
                                            .child(Label::new(format!(
                                                "Materials ({})",
                                                materials.len()
                                            )))
                                            .child(
                                                Button::new("toggle-material-colors")
                                                    .label(if self.colorize_materials {
                                                        "Grey"
                                                    } else {
                                                        "Color"
                                                    })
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
                                                        .px_2()
                                                        .py_1()
                                                        .child(Label::new(format!(
                                                            "{i}: {}  [{class}]  -> {diffuse}",
                                                            material.name,
                                                            class = material.class_name
                                                        )))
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
        open_window(WindowOptions::default(), cx, |window, cx| {
            let app = cx.new(|cx| UModelApp::new(window, cx).expect("failed to create viewport"));
            app.update(cx, |app, cx| app.start_loading(cx));
            app
        })
        .detach_and_log_err(cx);
    });
}
