use anyhow::Result;
use raw_window_handle::{HasWindowHandle, RawWindowHandle};
use std::num::NonZeroIsize;
use windows::Win32::Foundation::{HWND, LPARAM, LRESULT, POINT, WPARAM};
use windows::Win32::Graphics::Gdi::ClientToScreen;
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::UI::HiDpi::GetDpiForWindow;
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DefWindowProcW, GWLP_HWNDPARENT, HTTRANSPARENT, MoveWindow, RegisterClassW,
    SW_HIDE, SW_SHOWNOACTIVATE, SetWindowLongPtrW, ShowWindow, WM_NCHITTEST, WNDCLASSW,
    WS_EX_NOACTIVATE, WS_EX_TOOLWINDOW, WS_POPUP,
};
use windows::core::{PCWSTR, w};

const CLASS_NAME: PCWSTR = w!("UModelGpuiViewportOverlay");

static CLASS_REGISTERED: std::sync::OnceLock<()> = std::sync::OnceLock::new();

unsafe extern "system" fn overlay_wndproc(
    hwnd: HWND,
    msg: u32,
    wparam: WPARAM,
    lparam: LPARAM,
) -> LRESULT {
    if msg == WM_NCHITTEST {
        // Let mouse input fall through to the GPUI window under the overlay.
        return LRESULT(HTTRANSPARENT as isize);
    }
    unsafe { DefWindowProcW(hwnd, msg, wparam, lparam) }
}

/// A native, click-through popup window that a wgpu swapchain presents into.
/// Presenting directly to this window removes the CPU readback + image upload
/// round trip used by the RenderImage path.
pub struct OverlayWindow {
    hwnd: HWND,
    hinstance: windows::Win32::Foundation::HINSTANCE,
    parent: HWND,
    last_rect: Option<(i32, i32, i32, i32)>,
    visible: bool,
}

impl OverlayWindow {
    pub fn create(window: &impl HasWindowHandle) -> Result<Self> {
        let raw = window.window_handle()?;
        let RawWindowHandle::Win32(parent_handle) = raw.as_raw() else {
            anyhow::bail!("host window is not Win32");
        };
        let parent = HWND(parent_handle.hwnd.get() as *mut core::ffi::c_void);
        unsafe {
            let module = GetModuleHandleW(None)?;
            let hinstance = windows::Win32::Foundation::HINSTANCE(module.0);
            CLASS_REGISTERED.get_or_init(|| {
                let wc = WNDCLASSW {
                    lpfnWndProc: Some(overlay_wndproc),
                    hInstance: hinstance,
                    lpszClassName: CLASS_NAME,
                    ..Default::default()
                };
                RegisterClassW(&wc);
            });
            let hwnd = CreateWindowExW(
                WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                CLASS_NAME,
                w!(""),
                WS_POPUP,
                0,
                0,
                1,
                1,
                Some(parent),
                None,
                Some(hinstance),
                None,
            )?;
            // Owned by the GPUI window so it stacks above it and hides with it.
            SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, parent.0 as isize);
            Ok(Self {
                hwnd,
                hinstance,
                parent,
                last_rect: None,
                visible: false,
            })
        }
    }

    pub fn raw_window_handle(&self) -> RawWindowHandle {
        let mut handle = raw_window_handle::Win32WindowHandle::new(
            NonZeroIsize::new(self.hwnd.0 as isize).unwrap(),
        );
        handle.hinstance = NonZeroIsize::new(self.hinstance.0 as isize);
        RawWindowHandle::Win32(handle)
    }

    /// Move/resize the overlay to the logical viewport rect and return its
    /// physical pixel size.
    pub fn place(&mut self, rect: (f32, f32, f32, f32)) -> (u32, u32) {
        unsafe {
            let mut origin = POINT { x: 0, y: 0 };
            let _ = ClientToScreen(self.parent, &mut origin);
            let scale = GetDpiForWindow(self.parent) as f32 / 96.0;
            let x = origin.x + (rect.0 * scale).round() as i32;
            let y = origin.y + (rect.1 * scale).round() as i32;
            let w = ((rect.2 * scale).round() as i32).max(1);
            let h = ((rect.3 * scale).round() as i32).max(1);
            let next = (x, y, w, h);
            if self.last_rect != Some(next) {
                let _ = MoveWindow(self.hwnd, x, y, w, h, false);
                self.last_rect = Some(next);
            }
            if !self.visible {
                let _ = ShowWindow(self.hwnd, SW_SHOWNOACTIVATE);
                self.visible = true;
            }
            if std::env::var("UMODEL_OVERLAY_DEBUG").is_ok() {
                eprintln!(
                    "overlay place: logical={:?} scale={scale:.3} physical=({x},{y},{w},{h})",
                    rect
                );
            }
            (w as u32, h as u32)
        }
    }

    pub fn hide(&mut self) {
        if self.visible {
            unsafe {
                let _ = ShowWindow(self.hwnd, SW_HIDE);
            }
            self.visible = false;
            self.last_rect = None;
        }
    }
}

impl Drop for OverlayWindow {
    fn drop(&mut self) {
        unsafe {
            let _ = windows::Win32::UI::WindowsAndMessaging::DestroyWindow(self.hwnd);
        }
    }
}
