use gpui_kit::*;

pub const RADIUS: f32 = 12.0;
pub const RADIUS_SM: f32 = 8.0;
pub const TITLEBAR_H: f32 = 54.0;
pub const RAIL_W: f32 = 228.0;
pub const STATUS_H: f32 = 28.0;

fn tone(color: u32, alpha: f32) -> Hsla {
    let mut value: Hsla = rgb(color).into();
    value.a = alpha;
    value
}

// ---- surfaces -------------------------------------------------------------

pub fn window_top() -> Hsla {
    tone(0x15181D, 1.0)
}

pub fn window_bottom() -> Hsla {
    tone(0x0B0D10, 1.0)
}

pub fn bg() -> Hsla {
    tone(0x0E1014, 1.0)
}

pub fn surface() -> Hsla {
    tone(0x14171C, 0.97)
}

pub fn surface_raised() -> Hsla {
    tone(0x1A1E24, 0.98)
}

pub fn surface_soft() -> Hsla {
    tone(0xFFFFFF, 0.035)
}

pub fn surface_hover() -> Hsla {
    tone(0xFFFFFF, 0.06)
}

pub fn overlay() -> Hsla {
    tone(0x0A0C0F, 0.86)
}

pub fn transparent() -> Hsla {
    tone(0x000000, 0.0)
}

// ---- lines ----------------------------------------------------------------

pub fn border() -> Hsla {
    tone(0xFFFFFF, 0.075)
}

pub fn border_strong() -> Hsla {
    tone(0xFFFFFF, 0.14)
}

pub fn divider() -> Hsla {
    tone(0xFFFFFF, 0.055)
}

// ---- text -----------------------------------------------------------------

pub fn text() -> Hsla {
    tone(0xFFFFFF, 0.95)
}

pub fn text_secondary() -> Hsla {
    tone(0xFFFFFF, 0.66)
}

pub fn text_tertiary() -> Hsla {
    tone(0xFFFFFF, 0.44)
}

pub fn text_muted() -> Hsla {
    tone(0xFFFFFF, 0.3)
}

// ---- accent ---------------------------------------------------------------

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

// ---- semantic -------------------------------------------------------------

pub fn success() -> Hsla {
    tone(0x46D39A, 1.0)
}

pub fn warning() -> Hsla {
    tone(0xF2B35C, 1.0)
}

pub fn danger() -> Hsla {
    tone(0xFF6464, 1.0)
}

pub fn info() -> Hsla {
    tone(0x6AA9FF, 1.0)
}

// ---- viewport -------------------------------------------------------------

pub fn viewport_top() -> Hsla {
    tone(0x1A1E25, 1.0)
}

pub fn viewport_bottom() -> Hsla {
    tone(0x0C0E11, 1.0)
}

// ---- reusable pieces ------------------------------------------------------

/// The standard elevated panel used for cards and docks.
pub fn panel() -> Div {
    div()
        .rounded(px(RADIUS))
        .bg(surface())
        .border_1()
        .border_color(border())
        .overflow_hidden()
}

/// The short accent marker on the left edge of a selected row. The row must be relative.
pub fn selection_pill() -> Div {
    div()
        .absolute()
        .left(px(0.))
        .top(px(7.))
        .bottom(px(7.))
        .w(px(3.))
        .rounded(px(2.))
        .bg(accent())
}

/// Format a count with thousands separators.
pub fn format_count(value: usize) -> String {
    let digits = value.to_string();
    let mut out = String::with_capacity(digits.len() + digits.len() / 3);
    let length = digits.len();
    for (index, character) in digits.chars().enumerate() {
        if index > 0 && (length - index) % 3 == 0 {
            out.push(',');
        }
        out.push(character);
    }
    out
}

pub fn count_chip(count: usize) -> Div {
    div()
        .px(px(7.))
        .py(px(1.))
        .rounded(px(999.))
        .bg(surface_soft())
        .text_color(text_tertiary())
        .text_size(px(10.))
        .child(SharedString::from(format_count(count)))
}

/// Uppercase section label used in the rail and detail panes.
pub fn eyebrow(value: impl Into<SharedString>) -> Div {
    div()
        .px(px(10.))
        .text_size(px(10.))
        .font_weight(FontWeight::SEMIBOLD)
        .text_color(text_muted())
        .child(value.into())
}

/// A small colored dot.
pub fn dot(color: Hsla) -> Div {
    div().size(px(6.)).rounded(px(999.)).bg(color)
}

/// A one pixel divider that fills its parent width.
pub fn divider_line() -> Div {
    div().h(px(1.)).w_full().bg(divider())
}

/// A compact status pill.
pub fn pill(value: impl Into<SharedString>, color: Hsla) -> Div {
    let mut fill = color;
    fill.a = 0.14;
    div()
        .flex()
        .flex_row()
        .items_center()
        .gap(px(5.))
        .px(px(7.))
        .py(px(2.))
        .rounded(px(999.))
        .bg(fill)
        .text_color(color)
        .text_size(px(10.))
        .child(value.into())
}
