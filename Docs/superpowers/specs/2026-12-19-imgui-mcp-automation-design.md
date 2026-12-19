# ImGui UEViewer MCP automation design

Date: 2026-12-19
Status: Draft for approval
Repo: `C:\Users\Kem\Documents\Coding\UEViewer` (master)

## Intent and why

Give an AI debugging agent (and the developer via OpenCode) an MCP server that can
inspect and drive the **classic C++ UEViewer UI** (`umodel_64.exe`, the ImGui
frontend used for Silver Palace and the other games) without touching the user's
mouse, keyboard, focus or desktop.

The agent needs to:

- run or attach to the live app, query what is on screen (startup dialog, package
  browser, 3D viewer, settings, modals, progress) and read app logs;
- perform semantic actions: choose game/path, search and open packages, toggle
  viewer display modes, move the camera, change lighting, select/play/scrub
  animations, change export settings, etc.;
- fall back to generic UI interaction (mouse click/drag/scroll, text typing, key
  presses) on ImGui controls when there is no semantic command;
- take a native screenshot of the app's rendered frame (3D viewport + ImGui) at
  any time, as PNG, without capturing the desktop or moving the cursor.

The key constraint is **non-interference**: while the agent debugs, the user
keeps full control of their PC. No `SendInput`, no `PostMessage` mouse/keyboard
injection, no `SDL_SetRelativeMouseMode` / `SDL_WarpMouseInWindow`, no desktop
screen capture, and no focus stealing.

## Goals

- A C++ automation module inside `umodel_64.exe` (Windows GUI mode) that exposes
  a loopback-only control endpoint driven on the app's main thread.
- Semantic state and commands covering all app modes and the core Silver Palace
  debugging workflows (open/browse packages, view meshes, camera/lighting,
  animations, export options).
- Generic ImGui input injection (mouse, wheel, text, keys) that works across the
  main viewer loop and every modal loop without OS input.
- Native `glReadPixels` screenshots captured on the render thread immediately
  before buffer swap in every screen, returned as PNG by the MCP server.
- A zero-dependency Node.js stdio MCP server in `Tools/UModelMcp/` that:
  - launches the app with optional arguments/env or attaches to an already
    running instance;
  - captures stdout/stderr logs of a launched instance;
  - exposes MCP tools with clear schemas and returns MCP image content for
    screenshots.
- Project-level OpenCode MCP registration so the tools are available in this
  repository immediately.
- Existing CLI behaviour (`-version`, `-help`, export/list modes) and the Rust
  GPUI frontend are unchanged.

## Non-goals / anti-goals

- No automation of the old Win32/GDI UI, the Rust GPUI frontend, or external OS
  windows/apps.
- No desktop capture, no OS-level input injection, no moving/hiding/warping the
  real cursor, no stealing keyboard focus from another application.
- No support for driving native Windows file picker dialogs opened by
  `IFileOpenDialog`; automation sets paths programmatically instead.
- No new dependency bundle ecosystem (no Rust/Electron/npm install); Node MCP
  server uses only Node built-ins.
- Not a replacement for unit tests or the existing game/CLI test scripts.
- Do not commit game files, keys, or generated screenshots.

## Constraints

- Target app: C++ `umodel_64.exe` built by `build.sh --64` from
  `UmodelTool/umodel.project` (Windows x64, MSVC). `UI/*.cpp` is globbed into the
  build automatically; `HAS_UI=1`, `RENDERING=1`.
- Renderer/UI stack: SDL2 + OpenGL2 + Dear ImGui (vendored in `libs/imgui`),
  custom UI in `UI/` and `Viewers/ViewerUI.cpp`.
- Every app screen has its own modal loop that polls SDL events every 16 ms and
  ends with `SDL_GL_SwapWindow`:
  - `CApplication::VisualizerLoop()` / `Display()` (main 3D viewer + ImGui
    menu/inspector/animation studio);
  - `UIPackageDialog::Show()` / `DrawOneFrame()`;
  - `UIStartupDialog::Show()` / `DrawOneFrame()`;
  - `UISettingsDialog::Show()` / `DrawOneFrame()`;
  - `UIProgressDialog::DrawFrame()`;
  - `UIModals::ShowErrorModal()`, `ShowUE4Version()`, `ShowUE4AesKey()`.
  - Note: `UIModals::RenderActiveModals()` draws popup modals inside whichever
    loop is active.
- ImGui's SDL2 backend (`libs/imgui/backends/imgui_impl_sdl2.cpp`) calls
  `SDL_GetGlobalMouseState` every frame while the window is focused and
  `MouseButtonsDown == 0`, overwriting `io.MousePos` with the real cursor.
  Synthetic UI input must therefore be applied after `ImGui_ImplSDL2_NewFrame()`
  and before `ImGui::NewFrame()` (or otherwise suppress that fallback while
  automation mouse input is active).
- `CApplication::OnMouseButton` / `OnMouseMove` call `SDL_SetRelativeMouseMode`
  and `SDL_WarpMouseInWindow`. Automation must not route synthetic UI clicks
  through SDL mouse events; viewport camera changes go through direct C++
  functions or the existing viewer methods.
- `CUmodelApp::FilterEvent` forwards every SDL event to
  `UIManager::ProcessEvent`; ImGui UI state is driven through ImGui IO, which
  is independent of SDL input events.
- App log output uses `appPrintf` (stdout, and `-log=<file>` when requested).
  Pipes are supported by `Main.cpp` (`setvbuf`/handle duplication), so a parent
  process can capture stdout/stderr.
- Windows build only; the automation feature is compiled/active only for the
  Windows UI build (`HAS_UI`/`_WIN32`). The headless core library build must not
  depend on `UI/`.

## Approaches considered

1. **In-app automation bridge + Node MCP server (chosen)** — add a small C++
   loopback endpoint to the ImGui app plus a zero-dependency Node stdio MCP
   server. Input is injected into ImGui IO / semantic app APIs, screenshots are
   read from the OpenGL framebuffer, and the server launches or attaches to the
   live app. Reliable, supports all modal loops, never affects the real cursor or
   desktop, works while the app is unfocused/covered, and allows attaching to a
   manually started app.
2. **External Windows automation only** — a standalone MCP using Win32 window
   messages/UI Automation and `PrintWindow`/Windows Graphics Capture. Rejected:
   ImGui exposes no accessibility tree, OpenGL window capture is unreliable,
   and SDL's real-mouse fallback/relative mode makes external synthetic input
   fragile and potentially cursor-affecting.
3. **Embedded stdio MCP inside the app** — make `umodel_64.exe` speak MCP on
   stdout directly. Rejected: stdout is used by `appPrintf`, one app process
   would be tied to one MCP client session, and attaching to an already running
   debugging session would be impossible.

## Design

### 1. C++ automation module

New files under `UI/` (compiled automatically on Windows):
`UI/UIAutomation.h`, `UI/UIAutomation.cpp` (wrapped in `#if HAS_UI && _WIN32` as
appropriate). Small hooks are added to existing loops/files listed below.

#### Lifecycle and discovery

- Start in GUI mode after ImGui/SDL setup (`UIManager::Init` / `OnInitGL`), and
  shut down in `UIManager::Shutdown` (close socket, stop thread, remove discovery
  file). Enabled by default in GUI builds; `UMODEL_AUTOMATION=0` (or `off`)
  disables it.
- The background thread binds a Winsock2 listening socket to `127.0.0.1:0`
  (ephemeral port), picks a random hex token, and writes a discovery file next
  to the executable (same directory as `umodel_64.exe`):
  `umodel-automation.json` = `{ "pid": <pid>, "port": <port>, "token": "<hex>",
  "exe": "<path>", "args": [...], "started": <unix_ms> }`.
  Write atomically (temp file + rename). On clean exit remove it only if it
  still belongs to this PID. The MCP server validates the PID/connection/token
  and ignores stale files.
- **Single automation instance per executable directory (builder-check call).**
  The app is a single-window desktop tool; per-PID discovery files and an
  instance picker are unnecessary complexity. Two manually started copies of
  the same executable share the discovery path and the last one wins; the MCP
  server always targets the instance in the discovery file.
  - `app_launch` reuses a healthy existing instance by default and returns
    `reused: true`; if the caller passed `args`/`env`/`working_dir` that differ
    from the existing instance, it returns an explicit warning in the result
    (never silent).
  - `force_new: true` asks the existing healthy instance to quit via the `quit`
    op, waits for its discovery file/process to disappear (timeout returns an
    error, no forced kill of processes the server did not spawn), then launches
    the new instance.
- Protocol: minimal HTTP/1.1 on loopback. `POST /rpc` with
  `Content-Type: application/x-www-form-urlencoded` body containing scalar
  parameters (`op=...&key=value...`) and header `X-Umodel-Token: <token>`.
  Responses are JSON `{ "ok": true, "result": ... }` or
  `{ "ok": false, "error": "..." }`. A `POST /screenshot` request (or
  `op=screenshot` JSON/base64 response) returns raw RGBA8 top-down or bottom-up
  pixel bytes with width/height metadata; Node decodes it and encodes PNG.
  - Implementation note: prefer `op=screenshot` returning JSON with
    `width`, `height`, `pixels_base64` (RGBA, bottom-up from GL) so all requests
    use one JSON response shape; Node flips rows and encodes PNG. Keep the
    parameter parser trivial (percent-decoding, `+` as space).
- Request handling:
  - Background socket thread accepts connections, parses one request, checks
    token, decodes form params, pushes an `AutomationRequest` into a shared
    queue (mutex + condition variable) and waits on a per-request completion
    condition with a timeout (e.g. 10 s default, longer for exports). No app
    state is touched off the main thread.
  - Main thread calls `UIAutomation::Pump()` once per loop iteration in:
    `CApplication::VisualizerLoop`, `UIPackageDialog::Show`,
    `UIStartupDialog::Show`, `UISettingsDialog::Show`,
    `UIProgressDialog::DrawFrame`, and the modal loops in `UIModals.cpp`
    (`ShowErrorModal`, `ShowUE4Version`, `ShowUE4AesKey`).
    `Pump()` moves queued requests to the active state, executes semantic ops
    that do not open a nested modal synchronously, advances frame-stepped input
    sequences, and starts/continues deferred modal-opening actions. It must only
    run outside an active ImGui frame.
  - For block-opening requests (`open_package_browser`, `open_settings`,
    `confirm`/open package selection), the command schedules the same deferred
    action mechanism as the menu (`UIManager::DeferShowPackageUI` etc., or a
    small automation action queue processed in `ProcessDeferredActions`), and
    the HTTP request completes immediately with a status; the client polls state
    / waits for the next mode. This prevents a nested modal loop from blocking
    the request until the modal closes.
  - App quit command sets quit/close state and pushes an `SDL_QUIT` event (or
    equivalent flags) so whichever loop is active ([including modal loops])
    exits cleanly.

#### Screenshots (native, render-thread)

- `UIAutomation::OnFrameRendered()` is called immediately before every
  `SDL_GL_SwapWindow`:
  - in `CApplication::Display()` (main 3D viewer after `UIManager::Render()`,
    i.e. right after/before `BeforeSwap()`);
  - in `UIPackageDialog::DrawOneFrame`, `UIStartupDialog::DrawOneFrame`,
    `UISettingsDialog::DrawOneFrame`, `UIProgressDialog::DrawFrame`, and the
    modal draw paths in `UIModals.cpp`.
- If a screenshot request is pending, it reads the current window framebuffer:
  `SDL_GetWindowSize` + `glFinish` + `glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,...)`,
  stores width/height/pixels and completes the pending request. No desktop or
  OS capture APIs are used. Screenshots include the 3D scene and ImGui overlays,
  and exclude the OS cursor/titlebar (the app's own ImGui title/menu is
  included). If the main window is minimized/hidden and `Display`/`DrawFrame`
  is not drawing, the request returns a clear error.
- While no screenshot request is pending the hook does nothing (only a cheap
  bool check).

#### Frame-safe ImGui input injection

- Add a shared frame-start helper, e.g. `UIManager::BeginFrame()` (declared in
  `UI/UIManager.h`, used by `UIManager::NewFrame`, `ViewerUI::NewFrame`, and all
  modal draw paths):
  `ImGui_ImplOpenGL2_NewFrame(); ImGui_ImplSDL2_NewFrame();`
  `UIAutomation::BeforeImGuiNewFrame(); ImGui::NewFrame();`
- `BeforeImGuiNewFrame()` applies scheduled synthetic input to `ImGui::GetIO()`
  for this frame:
  - mouse: `AddMousePosEvent(x,y)`, `AddMouseButtonEvent(button,down)`,
    `AddMouseWheelEvent(dx,dy)`; synthetic mouse position/buttons are re-asserted
    **after** `ImGui_ImplSDL2_NewFrame()` so the backend's real-cursor fallback
    cannot move the logical mouse (the real OS cursor is not touched);
  - keyboard: `AddKeyEvent(ImGuiKey_..., down)`, modifier keys, and
    `AddInputCharactersUTF8(text)` for text; key mapping from names
    (`enter`, `escape`, `tab`, `backspace`, arrows, letters, `ctrl+...`, etc.).
  - synthetic mouse state persists across frames while automation is driving the
    UI; real SDL events continue to work if the user physically uses the app.
    No `SDL_SetRelativeMouseMode`, `SDL_WarpMouseInWindow`, or OS input calls are
    ever made by the automation module.
- Input commands are frame-stepped scripts (one step per rendered frame) so
  ImGui observes proper down/up transitions:
  - `click(x,y,button=left,clicks=1,modifiers=[])`: move → down → up (repeat for
    double-click within double-click time); `mouse_move(x,y)`;
  - `drag(x1,y1,x2,y2,button=left,steps=8,modifiers=[])`: move → down →
    interpolated moves → up; `scroll(x,y,dy,dx)`;
  - `type_text(text)`: enqueue UTF-8 characters (optionally chunked over frames
    if large);
  - `key(combo)`: key down/up for named key/combo.
  - The HTTP request for an input op waits until its script finishes or a short
    timeout expires, so the next tool call sees the resulting UI state.
  - Viewport camera drag/pan/zoom and other app keyboard shortcuts must not use
    SDL mouse/key simulation; use the semantic viewer commands below or direct
    calls to `MoveCamera`, `SetCameraAngles`, `SetViewBounds`, etc.

#### State snapshot (`get_state` / `op=state`)

Return JSON with at least:

- app: `pid`, executable path, window title,size, minimized/hidden/focused
  flags, current mode (`startup`, `package_browser`, `viewer`, `settings`,
  `progress`, `error_modal`, `ue4_version_modal`, `ue4_aes_modal`,
  `loading`/unknown as appropriate), current `GError.History` (truncated) and
  whether error modal is open, recent toasts optional.
- startup (when active): `game_path`, `game_override` (enum/name),
  `aes_key_url`, asset type toggles, `platform`, `package_compression`,
  selected engine/game display names.
- package browser (when active): `all_count`, `displayed_count`,
  `filter`, `folder_filter`, `selected_folder`, `flat_view`,
  `include_subfolders`, `sort_column`, `sort_ascending`, selection count and
  selected package relative paths (capped, e.g. 500), first N displayed package
  names/paths + scanned counts (e.g. 200), scan state
  (`active/cancelled/completed/success/current/total/current_file/title`).
- viewer: current object name/class, loaded package names, viewer kind,
  mesh info (LOD count/index, UV count/index, mesh/section/bone/material counts
  where accessible), display flags (`wireframe`, normals, vertex colors,
  material IDs, bone labels, sockets, skeleton display mode, influences),
  animation state (anim set name, sequence count, names capped, selected index
  and name, current frame, max frames, rate/fps, playing, loop, speed,
  retargeting mode if exposed), camera (`yaw`, `pitch`, `distance`,
  `rot_origin`, `mode`, `fov`), lighting (`mode`, `intensity`, `yaw`,
  `pitch`), layout mode/spacing, appended mesh count, `ViewerUI` visibility,
  active inspector tab, animation panel visibility/expanded/filter/filter type.
- settings (when active): export options (destination path, mesh/texture
  formats, LOD/gzip/mesh-only flags, etc.) from active dialog copy or
  `GSettings` as accessible.
- progress (when active): title, description, current package, index/total,
  cancelled flag.
- modals: which popup/modals are open (about/error/scan/version/key).

#### Semantic commands

All semantic ops execute on the main thread via `Pump()`, using existing
methods/fields where possible. Grouped list (exact names/args set in the plan):

- app: `state`, `screenshot`, `quit`, `open_package_browser(append?)`,
  `open_settings`, `show_about`, optional `key` for app-level shortcuts.
- startup: `startup_set` (path/game tag or enum/override/AES URL/asset
  toggles/platform/compression), `startup_confirm`, `startup_cancel`.
- package browser: `browser_set_filter`, `browser_set_folder_filter`,
  `browser_select_folder(path)`, `browser_select_package(name|path)`,
  `browser_add_to_selection`, `browser_clear_selection`,
  `browser_set_flat_view`, `browser_set_include_subfolders`,
  `browser_set_sort(column, ascending)`, `browser_open`, `browser_append`,
  `browser_export`, `browser_cancel`, `browser_scan(force)`,
  `browser_cancel_scan`, `browser_select_all` / `none`. Requires adding small
  public automation methods to `UIPackageDialog` (set filter/selection/result)
  and a pointer to the active dialog (already static `GPackageDialog` in
  `UmodelApp.cpp`; expose via accessor/global).
- viewer: `viewer_next_model`/`viewer_prev_model`, `viewer_select_object`
  (index/name among UObject::GObjObjects? optional), camera commands
  (`camera_set` yaw/pitch/distance/pan helper, `camera_reset`, `camera_focus`,
  `camera_set_mode`, `camera_set_fov`, `camera_orbit(dyaw,dpitch)`,
  `camera_zoom(delta)`, `camera_pan(dx,dy)`), lighting commands (`light_set`
  mode/intensity/yaw/pitch, `light_reset`), display toggles (`toggle_wireframe`,
  `set_wireframe`, `toggle_normals`, `toggle_vertex_colors`,
  `toggle_material_ids`, `toggle_bone_labels`, `toggle_sockets`,
  `cycle_skeleton`/`set_skeleton`, `toggle_influences`, `cycle_lod`/
  `set_lod`, `cycle_uv`/`set_uv`, `set_mesh_layout`), animation (`anim_list`,
  `anim_select(index|name)`, `anim_play`, `anim_pause`, `anim_toggle`,
  `anim_set_frame`, `anim_step`, `anim_set_speed`, `anim_set_loop`,
  `anim_cycle(delta)`, `anim_export(index)`), UI (`viewer_ui_set_visible`,
  `inspector_set_visible`, `inspector_set_tab`, `anim_panel_set_visible`,
  `anim_panel_set_expanded`, `anim_filter_set`, `anim_filter_type_set`,
  `fps_hud_set`), `viewer_export(model|format|out_dir?)` (uses existing
  menu/export path; synchronously reports success/error; progress hooks keep
  automation responsive if needed).
- settings: `settings_set` (export path/format flags etc. on the active dialog
  or `GSettings`), `settings_confirm`, `settings_cancel`.

Commands that change state should mark UI dirty/notify as existing code does and
return a short result + perhaps the fresh state (or rely on next `get_state`).
Errors return `{ok:false,error}` without crashing the app; exceptions inside
actions are handled like existing UI wrappers (no uncaught exception across the
automation queue).

#### Additions to existing files

- `UI/UIManager.h/.cpp`: `BeginFrame()` helper used by all draw loops; init/shutdown
  automation in `Init`/`Shutdown`; maybe expose deferred action integration.
- `Core/GlWindow.cpp`: call `UIAutomation::OnFrameRendered()` before swap in
  `Display`; call `Pump()` in `VisualizerLoop` (and ensure non-UI/headless/core
  builds don't reference UI automation: guard with `#if HAS_UI`).
- `UI/UIPackageBrowser.cpp`, `UI/UIStartup.cpp`, `UI/UISettings.cpp`,
  `UI/UIProgress.cpp`, `UI/UIModals.cpp`: use `UIManager::BeginFrame()`, call
  `UIAutomation::Pump()` in each modal loop, call `OnFrameRendered()` before each
  swap; expose small getters/actions for semantic state/commands.
- `Viewers/ViewerUI.cpp`: expose state/actions used by semantic viewer commands;
  use `UIManager::BeginFrame` in `NewFrame` (or remove duplicate).
- `Viewers/SkelMeshViewer.cpp`/`MeshViewer.cpp`/`ObjectViewer.h`: add any
  missing getters/actions (e.g. camera/lighting already global; animation methods
  already exist); keep existing ProcessKey logic intact.
- `UmodelTool/UmodelApp.cpp`: expose active package dialog/browser pointer and
  any helper to open deferred modals; ensure quit/shutdown removes automation
  cleanly. `UmodelTool/UmodelApp.h` if needed for `ShowPackageUI` automation.
- `UmodelTool/umodel.project`: link `ws2_32.lib` for MSVC (or use
  `#pragma comment(lib, "ws2_32.lib")` in the automation module).
- `Core/Core.h`/`Core/Core.cpp`: optional `GAppLogSink` hook for the in-app log ring
  (null by default; no-op in headless builds).
- `UmodelTool/Main.cpp`: no significant change; automation init happens through
  existing GL/UI init; ensure CLI/headless paths never start the listener.

### 2. Node MCP server (`Tools/UModelMcp/`)

- Zero-dependency Node.js ESM script `server.mjs` speaking MCP JSON-RPC over
  stdio (initialize/initialized, tools/list, tools/call, ping; newline-delimited
  JSON). Tested with Node 26 already installed.
- In-app log capture (builder-check call): `Core/Core.cpp` gets a tiny optional
  log-sink function pointer (`GAppLogSink`) invoked from `appPrintf` and
  `appNotify` under the existing log mutex; it is null in headless/core builds.
  When automation is active, `UIAutomation` registers a bounded in-memory ring
  buffer (e.g. 2000 lines / 2 MB) and exposes it through the `logs` RPC op
  (tail/count/since-id, optional clear). This makes `get_logs` work for both
  MCP-launched and manually started/attached app instances. The Node server
  still captures stdout/stderr of children it spawns (useful for startup crashes
  before the listener is up and for exit diagnostics) and merges/falls back
  when the app ring is unavailable.
- Discovers/controls the app:
  - reads `umodel-automation.json` next to the configured executable; if healthy
    and token accepted, attaches; otherwise `launch_app` spawns the executable
    detached with optional args/env, pipes stdout/stderr into a bounded ring
    buffer (e.g. 2000 lines / 2 MB) and an optional log file, waits for the
    discovery file and token, and reuses the existing instance by default
    unless `force_new` is requested.
  - executable path resolution: explicit `exe_path` argument, then
    `UMODEL_EXE` env, then repo root `umodel_64.exe`, then `dist/umodel_64.exe`
    (the repo server knows its own location relative to the repo root).
  - `launch_app` args include optional `args` (e.g. `-game=sp`, `-path=...`,
    `-aes=...`), `env`, `working_dir`, `force_new`; ensures
    `UMODEL_AUTOMATION` is not disabled. `app_quit` calls `quit` (and only
    kills a child it spawned if needed).
  - HTTP requests to app: `fetch` POST to `http://127.0.0.1:<port>/rpc` with
    form body and token header; timeouts and clear connection errors. State
    polling helper `wait_for_state`/built-in wait in tools (e.g. after
    `browser_open` or `startup_confirm`, wait for mode transition/ready with
    timeout).
- MCP tools exposed (schemas with concise descriptions):
  - `app_launch`, `app_quit`, `get_state`, `wait_for` (mode/flag predicate),
    `get_logs` (tail/lines/filter; reads the in-app ring, with child pipe buffer
    as fallback), `clear_logs`.
  - `screenshot`: optional `save_path` (PNG saved to file) — requests raw RGBA
    from app, flips rows, encodes PNG with `node:zlib` (deflate) + CRC32, returns
    MCP image content `{type:"image", mimeType:"image/png", data:<base64>}` plus
    a text note with dimensions and saved path if any.
  - semantic tool families backed by C++ ops: `startup` (set/confirm/cancel),
    `package_browser` (action + params), `viewer` (action + params for camera,
    lighting, toggles, animation, UI, export), `settings` (set/confirm/cancel).
    Each tool validates names/enums, forwards to `/rpc`, returns result JSON
    (and optionally `get_state` summary).
  - generic UI tools: `click`, `mouse_move`, `drag`, `scroll`, `type_text`,
    `key`.
- Registration/documentation:
  - add project-level `opencode.json` MCP entry:
    `"ueviewer": { "type": "local", "command": ["node", "Tools/UModelMcp/server.mjs"], "enabled": true }`
    (verify OpenCode project config merge with global config; if project-level
    isn't picked up, document/add to user's opencode config).
  - `Tools/UModelMcp/README.md` documents env vars, discovery file, tools,
    protocol, and examples (launch with Silver Palace args, attach to running
    app, screenshot, click).
  - include a small Node self-test/client script (optional, not required for
    runtime) to verify PNG encoding and MCP stdio handshake/data path.

### 3. Non-interference guarantees (explicit)

- No `SendInput`, `mouse_event`, `keybd_event`, `PostMessage`/window message
  input, `SetForegroundWindow`, `SDL_WarpMouseInWindow`,
  `SDL_SetRelativeMouseMode`, `SDL_ShowCursor`, or OS screen capture code in
  the automation path.
- UI clicks/typing go only through ImGui IO event queues on the app's own
  main thread; they do not use the OS mouse or keyboard.
- The app may still be visible; the automation does not raise, focus, move,
  minimize, or resize the window. Screenshots read the OpenGL backbuffer
  directly.
- If the user moves the real mouse over the app while automation drives the
  synthetic pointer, the synthetic pointer takes precedence for the automated
  frame; no real cursor position is written.

## Verification and testing

- Build: `build.sh --64` (Windows MSVC x64) produces `umodel_64.exe` with zero
  new warnings; verify the new module is compiled only in the UI target and
  headless/core builds are unaffected.
- CLI regression: `umodel_64.exe -version` and `-help` exit 0 and do not start
  automation; `Tests/tests.exe` still passes (if rebuilt).
- Protocol/unit-level Node checks: PNG encoder produces valid PNG for known
  RGBA; form encoding/decoding; MCP `initialize`/`tools/list` handshake via
  stdio.
- Live GUI smoke test on Windows:
  - launch via MCP tool (with `-path`/Silver Palace path where available, or
    plain startup), verify discovery + `get_state` shows the expected mode;
  - `screenshot` returns a non-trivial PNG with expected window dimensions;
  - drive startup dialog/package browser via semantic commands and via
    synthetic ImGui mouse click/text input; verify selection/state changes and
    screenshots reflect them;
  - if a test/Silver Palace package is available, open it, verify viewer state,
    test camera/lighting/toggles, animation select/play/scrub, and screenshot
    before/after; verify log capture shows app output;
  - test attaching to an already-running app and `app_quit` clean exit;
  - verify no OS cursor movement/warp code exists in automation path (and no
    focus stealing while interacting with another window).
- Manual/visual check: user can keep moving the mouse and typing in other
  applications while the agent drives UEViewer and takes screenshots.

## Risks and mitigations

- **Missed modal loop hook** → commands/screenshots would stall in that screen.
  Mitigate by centralizing `BeginFrame`/`Pump`/`OnFrameRendered` hooks and
  wiring every loop listed in Constraints; state includes active mode; timeouts
  return clear errors. Add a test/tool to probe each reachable mode.
- **ImGui backend overwriting synthetic mouse pos** → apply synthetic mouse
  events after `ImGui_ImplSDL2_NewFrame()` and before `ImGui::NewFrame()`; keep
  synthetic position/buttons latched across frames; verify clicks work with an
  unrelated app focused and with UEViewer focused (real cursor untouched).
- **OpenGL context/thread issues for screenshots** → capture only on the render
  thread right before swap; never from socket/server thread; no FBO needed.
- **Nested modal/deferred action deadlocks** → commands that open modals only
  schedule them; HTTP requests for opening actions return immediately and MCP
  polls/wait_for_state; no mutex held while calling into UI.
- **Window minimized/hidden** → `Display()` early-outs; return descriptive
  screenshot error rather than trying to unminimize/move user's window.
- **Security** → loopback bind only, random token header, discovery file kept
  local; disable via env; no remote network interface.
- **Scope creep** → implement semantic commands for the documented flows first;
  generic ImGui input covers remaining controls; native file picker dialogs are
  driven by setting paths, not OS automation.
