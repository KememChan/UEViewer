# UEViewer (ImGui) MCP automation bridge

A zero-dependency Node.js MCP server and an in-app C++ automation bridge for the classic
C++/SDL2/OpenGL/ImGui `umodel_64.exe` (the frontend with Silver Palace support).

The agent can inspect app state, drive UI and viewer actions, read logs and capture native
screenshots **without moving the user's mouse/keyboard, stealing focus, or capturing the desktop**.

## How it works

- `UI/UIAutomation.h/.cpp` (Windows UI build) starts a loopback HTTP server on `127.0.0.1:0`
  during GUI startup (`UIManager::Init`). It is disabled with `UMODEL_AUTOMATION=0` or `off`.
- A discovery file `umodel-automation.json` is written next to `umodel_64.exe`:
  `{ "pid", "port", "token", "exe", "args", "started" }`. The random token is required in the
  `X-Umodel-Token` header on every `POST /rpc` request. There is one automation instance per
  executable directory (last started wins; stale dead-PID files are ignored and replaced).
- The background socket thread queues requests; the main thread executes them in
  `UIAutomation::Pump()` from the viewer loop and every modal loop (startup, package browser,
  settings, progress, error/version/AES modals). Requests return JSON
  `{"ok":true,"result":...}` or `{"ok":false,"error":"..."}`.
- **Logs:** `appPrintf`/`appNotify` tee into a bounded in-memory ring (2000 lines / 2 MB) via an
  optional `GAppLogSink` hook, so `get_logs` works for launched *and* attached instances. The
  Node server also captures stdout/stderr of children it spawns as a crash/startup fallback.
- **Screenshots:** `UIAutomation::OnFrameRendered()` runs immediately before every
  `SDL_GL_SwapWindow` (main viewer and all modal screens) and captures the OpenGL framebuffer
  with `glReadPixels`. Node flips rows and encodes PNG with `node:zlib`. No desktop or window
  capture APIs are used; the real cursor and focus are never touched.
- **Input:** UI input is injected directly into ImGui IO (`AddMousePosEvent`, `AddMouseButtonEvent`,
  `AddMouseWheelEvent`, `AddKeyEvent`, `AddInputCharactersUTF8`) after `ImGui_ImplSDL2_NewFrame()`
  and before `ImGui::NewFrame()`, stepped across frames. No `SendInput`, `SetForegroundWindow`,
  `SDL_WarpMouseInWindow`, `SDL_SetRelativeMouseMode` or `PostMessage` is used. Viewport camera,
  lighting, display toggles, animations, package browser and settings actions call existing C++
  methods directly.

## Running

OpenCode project config `opencode.json` registers the server as `ueviewer` (OpenCode V2 shape
`mcp.servers`). For older V1 clients use the same entry directly under `mcp` with `"enabled": true`.
To register globally with the CLI (V2):

```sh
opencode mcp add ueviewer -- node Tools/UModelMcp/server.mjs
```

Env vars:

| Variable | Meaning |
| --- | --- |
| `UMODEL_EXE` | Path to `umodel_64.exe` (otherwise repo `umodel_64.exe`, then `dist/umodel_64.exe`). |
| `UMODEL_AUTOMATION=0` / `off` | Disable the in-app listener in a GUI run. |
| `UMODEL_TEST_SILVER=1` | Enable optional Silver Palace section in `live-viewer.mjs` (with `UMODEL_SILVER_PATH`, `UMODEL_SILVER_KEYS` overrides if needed). |

Launch/attach behavior (`app_launch`):

- If a healthy instance is found (live PID + `state` RPC) and `force_new` is not set, it is reused.
  A warning is returned if requested `args`/`env`/`working_dir` could not be applied.
- `force_new: true` asks the existing instance to `quit`, waits up to 5s for it to disappear, then
  spawns a new process with `UMODEL_AUTOMATION=1`.
- A new launch waits up to 15s for the discovery file matching the child PID and returns logs on
  timeout/failure. The MCP server never kills processes it did not spawn except via quit RPC.

Example Silver Palace launch (from repo root):

```js
app_launch({ args: ["-game=sp", "-aes=keys.json", "-path=C:/path/to/SilverPalace"] })
// or launch with no args to drive the Startup Options dialog:
app_launch({})
startup({ action: 'set', path: 'C:/path/to/SilverPalace', game_tag: 'sp', override: true })
startup({ action: 'confirm' })
```

## MCP tools

All tools return MCP text content; errors are `isError: true` with an `Error:` message. Screenshots
also return an MCP image content item (`image/png`).

### App and state

- `app_launch({ exe_path?, args?, env?, working_dir?, force_new? })` — launch or reuse instance.
- `app_quit({})` — quit cleanly (including from modal dialogs).
- `get_state({})` — JSON snapshot:
  - `app`: `pid, exe, title, width, height, minimized, hidden, focused, mode, error_history`.
    Modes: `startup`, `package_browser`, `viewer`, `settings`, `progress`, `error_modal`,
    `ue4_version_modal`, `ue4_aes_modal`, `idle`.
  - `imgui`: `display_width/height, mouse_x/y, mouse_down[3], click_count, want_capture_mouse/keyboard`.
  - `startup`, `package_browser`, `viewer`, `settings`, `progress` (null when inactive) and
    `modals: { about, error, scan, ue4_version, ue4_aes }`.
- `wait_for({ mode?, viewer_object?, timeout_ms?, interval_ms? })` — poll until `app.mode` matches
  and/or `Boolean(state.viewer.object_name) === viewer_object`.
- `get_logs({ tail?, clear? })`, `clear_logs({})` — in-app ring logs + spawned process logs.
- `screenshot({ save_path? })` — native OpenGL frame as PNG (3D + ImGui). Returns image content
  and optional saved file path. If the window is minimized/hidden and no frame renders, the request
  times out with a `screenshot not captured` error.

### Generic ImGui input (never moves the real mouse/focus)

- `mouse_move({ x, y })`
- `click({ x, y, button?: "left"|"right"|"middle", clicks?: 1..3, mods?: ["ctrl","shift","alt","super"] })`
- `drag({ x1, y1, x2, y2, button?, steps?, mods? })` — frame-stepped interpolation.
- `scroll({ x, y, dy, dx? })`
- `type_text({ text })` — UTF-8, chunked ≤256 characters/frame.
- `key({ combo })` — ImGui key combo: `enter`, `escape`, `tab`, `backspace`, `space`, arrows,
  `home/end`, `pageup/pagedown`, `a-z`, `0-9`, `f1..f12`, with `ctrl+/shift+/alt+` prefixes.
- `app_key({ combo })` — app/viewer shortcuts via the existing key handler (`w, n, c, m, b, a,
  s, l, f, r, h, space`, paging/arrows, etc.). Combos that block in modal loops or write files
  (`o`, `ctrl+o`, `alt+o`, `ctrl+x`, `ctrl+p`, `ctrl+s`, `alt+s`, `escape`, `alt+enter`) are rejected
  with guidance to use the semantic tools instead.

### Startup Options (`startup`)

`action: "set" | "confirm" | "cancel" | "select_saved"`. `set` fields: `path`, `game_tag` (e.g. `sp`, `ue4.27`),
`game_override` (numeric), `aes_url`, `override` (bool), asset flags `skeletal, animation, static,
vert, texture, morph, lightmap, sound, scaleform, facefx` (bools), `platform`
(`auto|pc|xbox360|ps3|ps4|switch|ios|android` or int), `compression` (`auto|lzo|zlib|lzx` or int).
`select_saved` takes exactly one of `path` or `index` and switches to that saved game directory.
Returns the updated `startup` snapshot, including `detected_game`, `detected_game_name`,
`selected_game`, `selected_game_name`, `game_override_enabled`, and `saved_directories`
(array of `{ index, path, game_id, game, aes_url, override }`).

### Package Browser (`package_browser`)

Actions (with required/optional params):

`open_browser` (`append?`) · `open` · `append` · `export` · `cancel` · `set_filter` (`text`) ·
`set_folder_filter` (`text`) · `select_folder` (`path`) · `select_package` (`name`) ·
`add_selection` (`name`) · `clear_selection` · `select_all` · `set_flat_view` (`value`) ·
`set_include_subfolders` (`value`) · `set_sort` (`column 0..5`, `ascending`) · `scan` (`force?`) ·
`cancel_scan`.

`select_package` / `add_selection` return `{ index, found }`; `select_folder` returns `{ found }`.
`open_browser` schedules the deferred browser dialog from the viewer.

### Viewer (`viewer`)

Actions and fields:

- Models: `next_model`, `prev_model`.
- Camera: `camera_set` (`yaw?, pitch?, roll?, distance?`), `camera_orbit` (`yaw_delta, pitch_delta`),
  `camera_zoom` (`delta`), `camera_pan` (`dx, dy`), `camera_focus`, `camera_reset`,
  `camera_set_mode` (`free|orbit` or 0/1), `camera_set_fov` (`fov 10..120`).
- Lighting: `light_set` (`mode?: unlit|studio|sunlight|headlamp`, `intensity? 0..3`, `yaw?`,
  `pitch?`), `light_reset`.
- Display: `set_wireframe` (`value`), `toggle_wireframe`, `toggle_normals`,
  `toggle_vertex_colors`, `toggle_material_ids`, `toggle_bone_labels`, `toggle_sockets`,
  `cycle_skeleton`, `set_skeleton` (`mesh|mesh_skel|skel` or 0..2), `toggle_influences`,
  `cycle_lod`, `set_lod` (`index`), `cycle_uv`, `set_uv` (`index`), `set_mesh_layout`
  (`multipart|side_by_side` or 0/1, `spacing? 20..500`).
- Animation (skeletal viewer): `anim_select` (`index?` or `name?`), `anim_play` (`loop?, speed?`),
  `anim_pause`, `anim_toggle`, `anim_set_frame` (`frame`), `anim_step` (`delta`),
  `anim_set_speed` (`speed`), `anim_set_loop` (`value`), `anim_cycle` (`delta`),
  `anim_export` (`index`).
- ViewerUI: `viewer_ui_set_visible` (`value`), `inspector_set_visible` (`value`),
  `inspector_set_tab` (`view|mesh|shading|materials|stats|weapons` or 0..5),
  `anim_panel_set_visible` (`value`), `anim_panel_set_expanded` (`value`),
  `anim_filter_set` (`text`), `anim_filter_type_set` (`type 0..2`), `fps_hud_set` (`value`).
- Export: `export` (`format: psk|md5|gltf|uemodel`, `out_dir?`) — same route as File → Export
  Viewed Model; `out_dir` becomes the current export path and `format` updates the in-memory
  skeletal/static mesh format settings (visible in Options), not just this one export. For `psk`
  and `uemodel`, if models are appended in the viewer, the export combines the base and appended
  scene models into one base-named model file (shared-skeleton parts keep their rig, attached
  props are rigid-bound, materials/textures are written beside it in one flat folder named after
  the viewed model by default); with no appended models the single-model behavior is unchanged, and
  `md5`/`gltf` remain base-only.

State `viewer` includes object name/class, viewer kind, loaded packages, LOD/UV counts/indices,
display flags, layout, `skeleton`, `animation` (set name, names, selected index/name, frame,
num_frames, rate, playing, loop, speed), `camera` (yaw/pitch/roll/distance/fov/mode/target),
`lighting`, and `ui` visibility/tabs/filter fields.

### Options dialog (`settings`)

`action: "open" | "set" | "confirm" | "cancel"`. `set` accepts `export_path`, `dds`,
`skel_format` / `static_format` (`psk|md5|gltf|uemodel` or int), `texture_format`
(`tga|tga_uncomp|png` or int), `mesh_lods`, `uncooked`, `groups`, `no_overwrite`, `materials`,
`mesh_only`, `flat_export`, `compress_uemodel`, `save_path`, `keep_structure`. `flat_export`
defaults to true and writes the model, materials, metadata and textures directly into a folder named
after the viewed model inside the selected export folder instead of package-relative subfolders.
`confirm` persists to `umodel.cfg`
(like pressing OK); `cancel` discards changes.

## Tests

Node unit tests (no app needed):

```powershell
node --test Tools/UModelMcp/test
```

Live smoke scripts (build `umodel_64.exe` first with `build.sh --64`; they launch/quit the app and
backup/restore local `umodel.cfg`, `umodel_games.cfg`, `imgui.ini`):

```powershell
node Tools/UModelMcp/test/live-state.mjs       # launch/attach logs, stale discovery, reuse/force_new
node Tools/UModelMcp/test/live-screenshot.mjs  # startup modal PNG dimensions/content/save_path
node Tools/UModelMcp/test/live-input.mjs       # mouse_move/click/drag/scroll/type/key, click_count
node Tools/UModelMcp/test/live-browser.mjs     # startup dialog + package browser actions/state
node Tools/UModelMcp/test/live-viewer.mjs      # fixture viewer camera/lighting/UI/errors
node Tools/UModelMcp/test/live-settings.mjs    # settings persistence/cancel, modal screenshot/quit
$env:UMODEL_TEST_SILVER='1'; node Tools/UModelMcp/test/live-viewer.mjs  # optional Silver Palace section
```

## Troubleshooting

- **`get_state` says endpoint not found/running:** call `app_launch`, or start the app with
  `UMODEL_AUTOMATION=1` (default when unset). CLI modes (`-version`, `-help`, export/list) do not
  start the listener. A stale `umodel-automation.json` with a dead PID is ignored and replaced on
  the next launch.
- **Screenshot timed out:** the window may be minimized/hidden so no frame is rendered, or a
  long synchronous operation (e.g. export) holds the main thread. Restore/keep the window visible
  or wait for `wait_for` to reach the target mode.
- **Native file picker dialogs** (Browse in startup/settings/export) are OS dialogs and are not
  automated; set paths with `startup`/`settings`/`viewer` fields instead.
- **Modal loops:** all screens pump automation; if a new modal loop is added to the UI, wire
  `UIAutomation::Pump()`, `UIManager::BeginFrame()` and `UIAutomation::OnFrameRendered()` like the
  existing loops.