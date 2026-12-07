use std::fs;
use umodel_viewport::ViewportRenderer;

fn main() -> anyhow::Result<()> {
    let mut renderer = ViewportRenderer::new(800, 600)?;
    let rgba = renderer.render_rgba(0.65)?;
    let img = image::RgbaImage::from_raw(800, 600, rgba).expect("image buffer");
    img.save("viewport.png")?;
    println!("wrote viewport.png");
    Ok(())
}
