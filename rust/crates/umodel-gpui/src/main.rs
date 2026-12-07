use gpui_kit::component::{
    button::{Button, ButtonVariants},
    label::Label,
};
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
}

impl UModelApp {
    fn new(mesh: Option<MeshData>, status: String) -> anyhow::Result<Self> {
        let mut renderer = ViewportRenderer::new(VIEWPORT_WIDTH, VIEWPORT_HEIGHT)?;
        if let Some(mesh) = &mesh {
            renderer.set_mesh(&mesh.positions, &mesh.normals, &mesh.uvs, &mesh.indices)?;
        }
        let image = render_image(&mut renderer, 0.0)?;
        Ok(Self {
            renderer,
            image,
            angle: 0.0,
            frame: 0,
            status,
        })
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

fn load_default_mesh() -> (Option<MeshData>, String) {
    let root = std::env::var("UMODEL_GAME_PATH").unwrap_or_else(|_| {
        r"C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content\Paks".to_string()
    });
    let package = std::env::var("UMODEL_PACKAGE").unwrap_or_else(|_| "R2T1LiliMd10011".to_string());

    let Some(session) = Session::new() else {
        return (None, "Core session creation failed".to_string());
    };
    session.set_game_override(16777634); // GAME_WutheringWaves
    println!("Loading {package} from {root}");
    if !session.set_root(&root) {
        return (None, format!("Failed to scan game: {}", session.last_error()));
    }
    if !session.load_package(&package) {
        return (None, format!("Failed to load package: {}", session.last_error()));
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
                return (Some(mesh), status);
            }
            return (None, format!("No mesh data for {name}: {}", session.last_error()));
        }
    }
    (None, "No mesh object found in package".to_string())
}

impl Render for UModelApp {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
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
                    .child(Label::new(self.status.clone()))
                    .child(Label::new(format!("frame {}", self.frame)))
                    .child(
                        Button::new("rotate")
                            .primary()
                            .label("Rotate")
                            .on_click(cx.listener(|this, _, _, cx| this.rerender(cx))),
                    ),
            )
            .child(
                div()
                    .flex_1()
                    .w_full()
                    .items_center()
                    .justify_center()
                    .child(
                        img(self.image.clone())
                            .object_fit(ObjectFit::Contain)
                            .w_full()
                            .h_full(),
                    ),
            )
    }
}

fn main() {
    let (mesh, status) = load_default_mesh();
    application()
        .with_assets(assets::Assets)
        .run(move |cx| {
            init(cx);
            open_window(WindowOptions::default(), cx, move |_, cx| {
                let mesh = mesh;
                let status = status.clone();
                cx.new(move |_| {
                    UModelApp::new(mesh, status).expect("failed to create viewport")
                })
            })
            .detach_and_log_err(cx);
        });
}
