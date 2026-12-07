use gpui_kit::component::{
    button::{Button, ButtonVariants},
    input::{Input, InputState},
    label::Label,
};
use gpui_kit::component::scroll::ScrollableElement;
use gpui_kit::*;
use smallvec::SmallVec;
use std::sync::Arc;
use umodel_core_sys::{MeshData, Session};
use umodel_viewport::ViewportRenderer;

const VIEWPORT_WIDTH: u32 = 1100;
const VIEWPORT_HEIGHT: u32 = 700;

struct UModelApp {
    renderer: ViewportRenderer,
    image: Arc<RenderImage>,
    angle: f32,
    frame: u64,
    status: String,
    session: Session,
    query: Entity<InputState>,
    packages: Vec<(String, String)>, // (short name, path)
    objects: Vec<(String, String)>,  // (name, class)
}

impl UModelApp {
    fn new(
        window: &mut Window,
        cx: &mut Context<Self>,
        session: Session,
        mesh: Option<MeshData>,
        status: String,
    ) -> anyhow::Result<Self> {
        let mut renderer = ViewportRenderer::new(VIEWPORT_WIDTH, VIEWPORT_HEIGHT)?;
        if let Some(mesh) = &mesh {
            renderer.set_mesh(&mesh.positions, &mesh.normals, &mesh.uvs, &mesh.indices)?;
        }
        let image = render_image(&mut renderer, 0.0)?;
        let query = cx.new(|cx| InputState::new(window, cx).default_value("R2T1Lili"));
        let object_count = session.object_count();
        let mut objects = Vec::with_capacity(object_count.max(0) as usize);
        for i in 0..object_count {
            objects.push((session.object_name(i), session.object_class(i)));
        }
        let mut app = Self {
            renderer,
            image,
            angle: 0.0,
            frame: 0,
            status,
            session,
            query,
            packages: Vec::new(),
            objects,
        };
        app.search(cx);
        Ok(app)
    }

    fn search(&mut self, cx: &mut Context<Self>) {
        let query = self.query.read(cx).value().to_string();
        let list = self.session.find_packages(&query);
        self.packages = list
            .names
            .into_iter()
            .zip(list.paths.into_iter())
            .collect();
        self.status = format!("{} package(s)", self.packages.len());
        cx.notify();
    }

    fn load_package(&mut self, path: String, cx: &mut Context<Self>) {
        if !self.session.load_package(&path) {
            self.status = format!("Load failed: {}", self.session.last_error());
            cx.notify();
            return;
        }
        self.objects.clear();
        for i in 0..self.session.object_count() {
            self.objects.push((
                self.session.object_name(i),
                self.session.object_class(i),
            ));
        }
        self.status = format!("{} objects", self.objects.len());
        // Auto-select the first mesh in the package.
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

    fn load_mesh(&mut self, object_index: usize, cx: &mut Context<Self>) {
        let Some(mesh) = self.session.mesh_data(object_index as i32, 0) else {
            self.status = format!("Mesh failed: {}", self.session.last_error());
            cx.notify();
            return;
        };
        if let Err(err) = self
            .renderer
            .set_mesh(&mesh.positions, &mesh.normals, &mesh.uvs, &mesh.indices)
        {
            self.status = format!("Viewport failed: {err:#}");
            cx.notify();
            return;
        }
        self.angle = 0.0;
        match render_image(&mut self.renderer, self.angle) {
            Ok(image) => self.image = image,
            Err(err) => self.status = format!("Render failed: {err:#}"),
        }
        if let Some((name, class)) = self.objects.get(object_index) {
            self.status = format!(
                "{name} ({class})  {} verts / {} tris",
                mesh.positions.len(),
                mesh.indices.len() / 3
            );
        }
        cx.notify();
    }

    fn rerender(&mut self, cx: &mut Context<Self>) {
        self.frame = self.frame.wrapping_add(1);
        self.angle += 0.25;
        match render_image(&mut self.renderer, self.angle) {
            Ok(image) => self.image = image,
            Err(err) => eprintln!("viewport render failed: {err:#}"),
        }
        cx.notify();
    }
}

fn render_image(
    renderer: &mut ViewportRenderer,
    angle: f32,
) -> anyhow::Result<Arc<RenderImage>> {
    let rgba = renderer.render_rgba(angle)?;
    let (width, height) = renderer.size();
    let buffer = image::RgbaImage::from_raw(width, height, rgba)
        .ok_or_else(|| anyhow::anyhow!("invalid viewport image buffer"))?;
    let frame = image::Frame::new(buffer);
    Ok(Arc::new(RenderImage::new(SmallVec::from_elem(frame, 1))))
}

fn load_default() -> (Session, Option<MeshData>, String) {
    let root = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content\Paks".to_string()
    });
    let package = std::env::var("UMODEL_PACKAGE").unwrap_or_else(|_| "R2T1LiliMd10011".to_string());

    let session = Session::new().expect("core session");
    session.set_game_override(16777634); // GAME_WutheringWaves
    println!("Loading {package} from {root}");
    if !session.set_root(&root) {
        let error = session.last_error();
        return (session, None, format!("Failed to scan game: {error}"));
    }
    if !session.load_package(&package) {
        let error = session.last_error();
        return (session, None, format!("Failed to load package: {error}"));
    }
    for i in 0..session.object_count() {
        let class = session.object_class(i);
        if class.contains("Mesh") {
            let name = session.object_name(i);
            if let Some(mesh) = session.mesh_data(i, 0) {
                let status = format!(
                    "{} ({})  {} verts / {} tris",
                    name,
                    class,
                    mesh.positions.len(),
                    mesh.indices.len() / 3
                );
                return (session, Some(mesh), status);
            }
            let error = session.last_error();
            return (session, None, format!("No mesh data for {name}: {error}"));
        }
    }
    (session, None, "No mesh object found in package".to_string())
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
    let (session, mesh, status) = load_default();
    application()
        .with_assets(assets::Assets)
        .run(move |cx| {
            init(cx);
            open_window(WindowOptions::default(), cx, move |window, cx| {
                let mesh = mesh;
                let status = status.clone();
                let session = session;
                cx.new(move |cx| {
                    UModelApp::new(window, cx, session, mesh, status)
                        .expect("failed to create viewport")
                })
            })
            .detach_and_log_err(cx);
        });
}
