use gpui_kit::*;

pub const RADIUS: f32 = 10.0;
pub const RADIUS_SM: f32 = 6.0;
pub const TITLEBAR_H: f32 = 56.0;

fn tone(color: u32, alpha: f32) -> Hsla {
    let mut value: Hsla = rgb(color).into();
    value.a = alpha;
    value
}

pub fn window_top() -> Hsla {
    tone(0x1C1F26, 1.0)
}

pub fn window_bottom() -> Hsla {
    tone(0x111318, 1.0)
}

pub fn surface() -> Hsla {
    tone(0x1B1E24, 0.94)
}

pub fn transparent() -> Hsla {
    tone(0x000000, 0.0)
}

pub fn surface_soft() -> Hsla {
    tone(0xFFFFFF, 0.035)
}

pub fn surface_hover() -> Hsla {
    tone(0xFFFFFF, 0.06)
}

pub fn overlay() -> Hsla {
    tone(0x0D0F13, 0.82)
}

pub fn border() -> Hsla {
    tone(0xFFFFFF, 0.08)
}

pub fn divider() -> Hsla {
    tone(0xFFFFFF, 0.06)
}

pub fn text() -> Hsla {
    tone(0xFFFFFF, 0.94)
}

pub fn text_secondary() -> Hsla {
    tone(0xFFFFFF, 0.64)
}

pub fn text_tertiary() -> Hsla {
    tone(0xFFFFFF, 0.42)
}

pub fn accent() -> Hsla {
    tone(0xFF6A1A, 1.0)
}

pub fn accent_warm() -> Hsla {
    tone(0xFFB36B, 1.0)
}

pub fn accent_soft() -> Hsla {
    tone(0xFF6A1A, 0.14)
}

pub fn accent_text() -> Hsla {
    tone(0x1A0D06, 1.0)
}

pub fn selection() -> Hsla {
    tone(0xFF6A1A, 0.12)
}

pub fn selection_border() -> Hsla {
    tone(0xFF6A1A, 0.55)
}

pub fn viewport_top() -> Hsla {
    tone(0x191D24, 1.0)
}

pub fn viewport_bottom() -> Hsla {
    tone(0x0D0F13, 1.0)
}

/// The short accent marker on the left edge of a selected row. The row must be relative.
pub fn selection_pill() -> Div {
    div()
        .absolute()
        .left(px(0.))
        .top(px(8.))
        .bottom(px(8.))
        .w(px(3.))
        .rounded(px(2.))
        .bg(accent())
}

pub fn count_chip(count: usize) -> Div {
    div()
        .px(px(7.))
        .py(px(1.))
        .rounded(px(999.))
        .bg(surface_soft())
        .text_color(text_tertiary())
        .text_size(px(10.))
        .child(SharedString::from(count.to_string()))
}
