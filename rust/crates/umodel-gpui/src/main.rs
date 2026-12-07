use gpui_kit::component::scroll::ScrollableElement;
use gpui_kit::component::{
    button::{Button, ButtonVariants},
    input::{Input, InputState},
    label::Label,
};
use gpui_kit::*;
use smallvec::SmallVec;
use std::sync::Arc;
use umodel_core_sys::Session;
use umodel_viewport::{ViewportRenderer, ViewportSection, ViewportTexture};

const VIEWPORT_WIDTH: u32 = 1100;
const VIEWPORT_HEIGHT: u32 = 700;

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
    angle: f32,
    frame: u64,
    status: String,
    session: Option<Session>,
    query: Entity<InputState>,
    packages: Vec<(String, String)>, // (short name, path)
    objects: Vec<(String, String)>,  // (name, class)
    loading: bool,
}

impl UModelApp {
    fn new(window: &mut Window, cx: &mut Context<Self>) -> anyhow::Result<Self> {
        let mut renderer = ViewportRenderer::new(VIEWPORT_WIDTH, VIEWPORT_HEIGHT)?;
        renderer.clear();
        let image = render_image(&mut renderer, 0.0)?;
        let query_text =
            std::env::var("UMODEL_SEARCH").unwrap_or_else(|_| "R2T1Lili".to_string());
        let query = cx.new(|cx| InputState::new(window, cx).default_value(query_text));
        Ok(Self {
            renderer,
            image,
            angle: 0.0,
            frame: 0,
            status: "Scanning game files…".to_string(),
            session: None,
            query,
            packages: Vec::new(),
            objects: Vec::new(),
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
            this.update(cx, |this, cx| this.apply_loaded(loaded, cx)).ok();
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
        let result = {
            let Some(session) = self.session.as_ref() else {
                return;
            };
            if session.load_package(&path) {
                let mut objects = Vec::with_capacity(session.object_count().max(0) as usize);
                for i in 0..session.object_count() {
                    objects.push((session.object_name(i), session.object_class(i)));
                }
                Ok(objects)
            } else {
                Err(session.last_error())
            }
        };
        match result {
            Ok(objects) => {
                self.objects = objects;
                self.status = format!("{} objects", self.objects.len());
                let first_mesh = self
                    .objects
                    .iter()
                    .position(|(_, class)| class.contains("Mesh"));
                if let Some(index) = first_mesh {
                    self.load_mesh(index, cx);
                } else {
                    cx.notify();
                }
            }
            Err(error) => {
                self.status = format!("Load failed: {error}");
                cx.notify();
            }
        }
    }

    fn load_mesh(&mut self, object_index: usize, cx: &mut Context<Self>) {
        let fetched = {
            let Some(session) = self.session.as_ref() else {
                return;
            };
            let mesh = match session.mesh_data(object_index as i32, 0) {
                Some(mesh) => mesh,
                None => {
                    let error = session.last_error();
                    self.status = format!("Mesh failed: {error}");
                    cx.notify();
                    return;
                }
            };
            let raw_sections = session.mesh_sections(object_index as i32, 0);
            let materials = session.materials(object_index as i32, 0);
            let mut sections = Vec::with_capacity(raw_sections.len());
            let mut textured = 0;
            for section in &raw_sections {
                let texture = session
                    .material_texture(object_index as i32, 0, section.material_index, 0)
                    .and_then(|texture| {
                        let expected =
                            texture.width as usize * texture.height as usize * 4;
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
            Ok::<_, String>((mesh, sections, materials, textured))
        };
        let (mesh, sections, materials, textured) = match fetched {
            Ok(value) => value,
            Err(error) => {
                self.status = format!("Mesh failed: {error}");
                cx.notify();
                return;
            }
        };
        if let Err(error) = self.renderer.set_mesh_sections(
            &mesh.positions,
            &mesh.normals,
            &mesh.uvs,
            &mesh.indices,
            &sections,
        ) {
            self.status = format!("Viewport failed: {error:#}");
            cx.notify();
            return;
        }
        self.angle = 0.0;
        match render_image(&mut self.renderer, self.angle) {
            Ok(image) => self.image = image,
            Err(error) => eprintln!("viewport render failed: {error:#}"),
        }
        if let Some((name, class)) = self.objects.get(object_index) {
            let diffuse = materials
                .iter()
                .filter(|m| !m.diffuse_name.is_empty())
                .count();
            self.status = format!(
                "{name} ({class})  {} verts / {} tris  {} sections, {} materials, {} diffuse, {} textured",
                mesh.positions.len(),
                mesh.indices.len() / 3,
                sections.len(),
                materials.len(),
                diffuse,
                textured
            );
        }
        cx.notify();
    }

    fn rerender(&mut self, cx: &mut Context<Self>) {
        self.frame = self.frame.wrapping_add(1);
        self.angle += 0.25;
        match render_image(&mut self.renderer, self.angle) {
            Ok(image) => self.image = image,
            Err(error) => eprintln!("viewport render failed: {error:#}"),
        }
        cx.notify();
    }
}

fn render_image(renderer: &mut ViewportRenderer, angle: f32) -> anyhow::Result<Arc<RenderImage>> {
    let rgba = renderer.render_rgba(angle)?;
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

    let search = std::env::var("UMODEL_SEARCH").unwrap_or_else(|_| "R2T1Lili".to_string());
    let found = session.find_packages(&search);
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

    let mesh_index = objects
        .iter()
        .position(|(_, class)| class.contains("Mesh"));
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

        div()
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
                    .child(Label::new(self.status.clone()))
                    .child(
                        Button::new("rotate")
                            .label("Rotate")
                            .on_click(cx.listener(|this, _, _, cx| this.rerender(cx))),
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
                            .w(px(280.))
                            .p_1()
                            .border_l_1()
                            .border_color(rgb(0x30343a))
                            .overflow_y_scrollbar()
                            .children(objects.into_iter().enumerate().map(|(i, (name, class))| {
                                let is_mesh = class.contains("Mesh");
                                div()
                                    .id(SharedString::from(format!("obj-{i}")))
                                    .px_2()
                                    .py_1()
                                    .cursor_pointer()
                                    .hover(|style| style.bg(rgb(0x262a30)))
                                    .child(Label::new(format!("{name}  [{class}]")))
                                    .on_click(cx.listener(move |this, _, _, cx| {
                                        if is_mesh {
                                            this.load_mesh(i, cx);
                                        }
                                    }))
                            })),
                    ),
            )
    }
}

fn main() {
    application()
        .with_assets(assets::Assets)
        .run(|cx| {
            init(cx);
            open_window(WindowOptions::default(), cx, |window, cx| {
                let app = cx
                    .new(|cx| UModelApp::new(window, cx).expect("failed to create viewport"));
                app.update(cx, |app, cx| app.start_loading(cx));
                app
            })
            .detach_and_log_err(cx);
        });
}
