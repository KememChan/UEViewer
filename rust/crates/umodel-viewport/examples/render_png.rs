use umodel_viewport::ViewportRenderer;

fn main() -> anyhow::Result<()> {
    let mut renderer = ViewportRenderer::new(800, 600)?;
    let camera = renderer.default_camera();
    let rgba = renderer.render_rgba(camera)?;
    let img = image::RgbaImage::from_raw(800, 600, rgba).expect("image buffer");
    img.save("viewport.png")?;
    println!("wrote viewport.png");
    Ok(())
}
