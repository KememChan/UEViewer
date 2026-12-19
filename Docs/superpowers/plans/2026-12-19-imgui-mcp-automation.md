# ImGui UEViewer MCP Automation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Give an AI debugging agent a non-interfering MCP server for the C++/ImGui `umodel_64.exe` viewer: inspect state, drive semantic and ImGui UI actions, read logs, and take native OpenGL screenshots without moving the user's mouse/keyboard/focus or capturing the desktop.

**Architecture:** A Windows-only C++ automation module in `UI/UIAutomation.h/.cpp` runs a loopback HTTP/token server on a background thread and executes queued operations on the main thread via `UIAutomation::Pump()` hooks in the viewer loop and every modal loop. It injects ImGui IO events for generic UI input, calls existing C++/viewer APIs for semantic actions, tees `appPrintf`/`appNotify` into an in-memory log ring, and reads the OpenGL framebuffer with `glReadPixels` immediately before each `SDL_GL_SwapWindow`. A zero-dependency Node.js stdio MCP server in `Tools/UModelMcp/` launches/attaches to the app, encodes raw RGBA to PNG, keeps child process logs, and exposes MCP tools.

**Tech Stack:** C++14 / MSVC x64, SDL2, OpenGL2, Dear ImGui, Winsock2, classic UEViewer UI code; Node.js 26 built-ins only (`node:http`, `node:child_process`, `node:zlib`, `node:test`, `fetch`).

**Spec:** `Docs/superpowers/specs/2026-12-19-imgui-mcp-automation-design.md`

## Global Constraints

- Target: Windows x64 `umodel_64.exe` built with `build.sh --64` from `UmodelTool/umodel.project`; `UI/*.cpp` is globbed automatically. Do not change headless/core-only projects or the Rust GPUI frontend.
- No OS-level input or desktop capture in the automation path: no `SendInput`, `mouse_event`, `keybd_event`, `PostMessage` input, `SetForegroundWindow`, `SDL_WarpMouseInWindow`, `SDL_SetRelativeMouseMode`, `SDL_ShowCursor`, or OS screen capture. The automation must not focus, raise, move, resize, minimize, or warp the user's window/cursor.
- UI clicks/drags/typing use ImGui IO events only (`ImGuiIO::AddMousePosEvent`, `AddMouseButtonEvent`, `AddMouseWheelEvent`, `AddKeyEvent`, `AddInputCharactersUTF8`), applied after `ImGui_ImplSDL2_NewFrame()` and before `ImGui::NewFrame()`. Camera/viewport actions call existing C++ APIs directly.
- Screenshots are raw RGBA8 from `glReadPixels` on the render thread immediately before `SDL_GL_SwapWindow`; Node flips rows and encodes PNG. No desktop/window capture APIs.
- Control endpoint: bind `127.0.0.1:0` only, random token required in header `X-Umodel-Token`, discovery file `umodel-automation.json` next to the executable, JSON form `{ "pid", "port", "token", "exe", "args", "started" }`. Single automation instance per executable directory; enabled by default in Windows GUI mode unless `UMODEL_AUTOMATION=0`/`off`; never started in CLI/headless modes.
- In-app log ring (approximately 2000 lines / 2 MB) via optional `GAppLogSink` hook in `Core/Core.cpp`; `get_logs` uses it for launched and attached instances.
- Node MCP server: zero npm dependencies, Node built-ins only, pure MCP JSON-RPC on stdout (never write logs to stdout); diagnostics go to stderr.
- Do not commit game files, AES keys, generated screenshots, build outputs, or binaries. Existing CLI behaviour (`-version`, `-help`, export/list) and `Tests/tests.exe` must keep working.

## Review Focus

1. **Input while another app owns focus / real cursor elsewhere:** synthetic click/type/key must reach ImGui widgets and never move/warp the real cursor or steal focus. Test: live input smoke checks `imgui.mouse_pos`, `imgui.click_count`, and static grep of the automation path for forbidden cursor/focus APIs (Task 7).
2. **Modal screens still pump and capture:** startup, package browser, settings, progress, error/version/key modal loops must service commands and screenshots; a missed loop stalls the agent. Test: browser/settings screenshots and commands in Tasks 6, 8, 10.
3. **Attached/manual instance logs and single-discovery lifecycle:** a manually launched app has no child pipe, yet `get_logs` must work, stale discovery files must be ignored, `app_launch` must warn on reused args, and `force_new` must quit the old instance cleanly. Test: live state smoke and server tests in Tasks 3, 5, 11.
4. **Screenshot fidelity and error paths:** screenshots include 3D + ImGui, change after UI state changes, have correct dimensions, and return a clear error when the window is minimized/not rendering. Test: Task 6 live screenshot smoke and Task 10 modal screenshots.
5. **Bad/hostile requests do not crash or block:** wrong token, unknown op/action, missing/invalid params, huge form bodies, and IP timeouts return structured `{ok:false,error}` without killing the app or hanging the server. Test: bridge/server tests Tasks 2–4, live error checks Tasks 5/8/9.

---

### Task 1: Node PNG encoder

**Files:**
- Create: `Tools/UModelMcp/png.mjs`
- Test: `Tools/UModelMcp/test/png.test.mjs`

**Interfaces:**
- Produces: `export function encodePng(width, height, rgba, { bottomUp = true } = {}) -> Buffer` — RGBA8 (4 bytes/pixel) input; when `bottomUp` is true, input row 0 is the OpenGL bottom row and is flipped to top-down; returns an 8-bit RGBA PNG (signature 8, color type 6, filter type 0 rows, zlib deflate via `node:zlib`).

- [ ] **Step 1: Write the failing test**

Create `Tools/UModelMcp/test/png.test.mjs` using `node:test` and `node:assert/strict`. Assert:
- `encodePng(2, 2, pixels, { bottomUp: false })` starts with PNG signature `89 50 4e 47 0d 0a 1a 0a`, has `IHDR` width 2, height 2, bit depth 8, color type 6 at bytes 16..25.
- Inflating concatenated `IDAT` chunks yields `height * (1 + width * 4)` bytes, each row starts with filter byte 0, and pixel bytes equal input.
- With `bottomUp: true`, rows are reversed after flushing.
- A different-sized image (3×1) round-trips too; wrong buffer length throws `RangeError`.

Run: `node --test Tools/UModelMcp/test/png.test.mjs`
Expected: FAIL with module-not-found / missing export.

- [ ] **Step 2: Implement `Tools/UModelMcp/png.mjs`**

Implement CRC32 table, chunk writer `length + type + data + crc32(type+data)`, `IHDR`, `IDAT` (`zlib.deflateSync` level 6), `IEND`; validate `width > 0`, `height > 0`, `rgba.length === width * height * 4`. Do not add dependencies or write anything to stdout.

- [ ] **Step 3: Run test to verify it passes**

Run: `node --test Tools/UModelMcp/test/png.test.mjs`
Expected: PASS.

- [ ] **Step 4: Commit**

```bash
git add Tools/UModelMcp/png.mjs Tools/UModelMcp/test/png.test.mjs
git commit -m "Add zero-dependency PNG encoder for MCP screenshots"
```

---

### Task 2: Node bridge utilities (form/discovery/RPC/log ring/exe resolution)

**Files:**
- Create: `Tools/UModelMcp/bridge.mjs`
- Test: `Tools/UModelMcp/test/bridge.test.mjs`

**Interfaces:**
- Produces:
  - `encodeForm(params)`: encodes a flat object of strings/numbers/booleans into `x-www-form-urlencoded` (booleans become `1`/`0`, undefined/null omitted, keys/values percent-encoded).
  - `decodeForm(text)`: inverse for tests/protocol checks; duplicate keys resolved consistently (document last-wins in code).
  - `discoveryPath(exePath)`: returns `<dirname(exePath)>/umodel-automation.json`.
  - `readDiscovery(exePath)`: reads/parses the discovery file and returns `{ pid, port, token, exe, args, started }` or `null`; validates types (`pid` integer > 0, `port` 1..65535, `token` non-empty string) and returns `null` for missing/corrupt files.
  - `isPidAlive(pid)`: returns boolean using `process.kill(pid, 0)` (catch `ESRCH` as false, `EPERM` as true).
  - `resolveExePath(explicit, env, repoRoot)`: order explicit → `env.UMODEL_EXE` → `<repoRoot>/umodel_64.exe` → `<repoRoot>/dist/umodel_64.exe`, return first existing file path or throw `Error("UMODEL_EXE not found ...")`.
  - `class LogRing`: `constructor(maxLines=2000, maxBytes=2*1024*1024)`, `append(chunkOrString)` splits lines, `tail(lines)`, `text()`, `clear()`; bounded by both limits.
  - `class BridgeClient`: `constructor({ port, token, host='127.0.0.1', timeoutMs=10000 })`; `async rpc(op, params = {}, { timeoutMs } = {})` POSTs form body to `http://host:port/rpc` with `X-Umodel-Token`, parses JSON, returns `result` or throws `Error` from `{ok:false,error}`/HTTP/network/timeout (use `AbortSignal.timeout`); `async screenshot()` calls `rpc('screenshot', {})` and returns `{ width, height, rgba: Buffer }` from `result.pixels_base64` (base64 decode).

- [ ] **Step 1: Write failing tests `Tools/UModelMcp/test/bridge.test.mjs`**

Use `node:test`, `node:assert/strict`, `node:http`, `node:fs`, `node:os`, `node:path`. Tests:
- `encodeForm({op:'click', x:10, mods:'ctrl,shift', empty:undefined, flag:true})` → exact string with `flag=1`, no `empty`, `x=10`; percent-encodes spaces/UTF-8/non-ASCII; `decodeForm(encodeForm(obj))` matches.
- `readDiscovery` returns null for missing file, invalid JSON, missing token/port, and returns parsed object for a valid temp file; `discoveryPath` uses exe dir.
- `resolveExePath` picks explicit, env, root, dist in order using temp directories (create dummy files).
- `LogRing` splits chunks across boundaries, drops oldest beyond maxLines and maxBytes, `clear()` empties.
- Mock `http.createServer` on port 0 asserts request is POST `/rpc`, header token matches, body decodes to expected op/params; responds `{"ok":true,"result":{"value":42}}`; `BridgeClient.rpc` resolves to result. Test `ok:false` rejects with server error string, non-200 rejects, `screenshot` decodes base64 into Buffer.

Run: `node --test Tools/UModelMcp/test/bridge.test.mjs`
Expected: FAIL module-not-found.

- [ ] **Step 2: Implement `Tools/UModelMcp/bridge.mjs`**

Implement the exported functions/classes above using Node built-ins only. `BridgeClient` sends `Content-Type: application/x-www-form-urlencoded` and `Connection: close`; errors include op name and status. Keep all helpers independent of the MCP server for reuse by tests/live scripts.

- [ ] **Step 3: Run test to verify it passes**

Run: `node --test Tools/UModelMcp/test/bridge.test.mjs`
Expected: PASS.

- [ ] **Step 4: Commit**

```bash
git add Tools/UModelMcp/bridge.mjs Tools/UModelMcp/test/bridge.test.mjs
git commit -m "Add MCP bridge form, discovery, RPC and log helpers"
```

---

### Task 3: Node MCP stdio server core and base tools

**Files:**
- Create: `Tools/UModelMcp/server.mjs`
- Create: `Tools/UModelMcp/test/mcp-client.mjs`
- Test: `Tools/UModelMcp/test/server.test.mjs`

**Interfaces:**
- `server.mjs`: executable ESM script; reads newline-delimited JSON-RPC from stdin, writes only JSON-RPC responses to stdout. Supports `initialize` (echo client protocolVersion or `"2024-11-05"`; capabilities `{tools:{}}`; serverInfo `{name:"ueviewer-mcp",version:"0.1.0"}`), `notifications/initialized` (ignore), `ping` (`{}`), `tools/list`, `tools/call`. Unknown method returns JSON-RPC error `-32601`; malformed JSON line returns `-32700`. Tool errors return `{content:[{type:"text",text:"Error: ..."}], isError:true}` rather than crashing.
- Config via env: `UMODEL_EXE` (exe path override); launch must set `UMODEL_AUTOMATION=1` (unless existing discovery is reused). `repoRoot` = `path.resolve(import.meta.dirname, '../..')`.
- State held by server process: resolved exe path (updated when `app_launch` has `exe_path`), optional child `ChildProcess`, `LogRing`, cached discovery.
- Base tools (names exact):
  - `app_launch`: `{ exe_path?, args?: string[], env?: Record<string,string>, working_dir?: string, force_new?: boolean }`. Reads discovery; if healthy (pid alive + RPC `state` succeeds) and `!force_new`, returns `{ reused:true, pid, exe, args, warnings:[] }` adding a warning string if any of `args/env/working_dir` were provided and differ from discovery/unknown; if `force_new` and healthy, RPC `quit` existing and wait up to 5s for discovery disappearance/pid exit, error on timeout. Otherwise spawns exe with args, merged env with `UMODEL_AUTOMATION: '1'`, `cwd: working_dir || repoRoot`, stdio pipes; appends stdout/stderr to `LogRing`; waits up to 15s for discovery file whose pid matches child; on timeout/kill error includes log tail; returns `{ reused:false, pid, exe, args, warnings:[] }`.
  - `app_quit`: `{}`; calls `rpc('quit',{})`; if child spawned by this server wait for exit up to 5s then kill only that child; return `{ ok:true }`.
  - `get_state`: `{}`; requires discovery+healthy connection (error `"UEViewer automation endpoint not found/running; call app_launch"` if none); returns `rpc('state',{})` result as JSON text.
  - `wait_for`: `{ mode?, viewer_object?: boolean, timeout_ms?: number=30000, interval_ms?: number=100 }`; polls `get_state` until `mode` matches and/or `Boolean(state.viewer?.object_name)` equals `viewer_object`; returns state JSON or error on timeout.
  - `get_logs`: `{ tail?: number=200, clear?: boolean }`; calls `rpc('logs',{tail, clear?})` if app reachable; returns combined text with app logs and any child process log tail (labeled); if app unreachable/returns error, returns child `LogRing.tail(tail)` if non-empty else error text.
  - `clear_logs`: `{}`; calls `rpc('logs',{clear:'1'})` when reachable and clears local `LogRing`; returns `{ ok:true }`.
  - `screenshot`: `{ save_path?: string }`; calls `BridgeClient.screenshot()`, encodes PNG via `encodePng(width,height,rgba,{bottomUp:true})`, if `save_path` writes file (create parent dirs), returns content array `[{type:'text', text:'Screenshot WxH...'}, {type:'image', mimeType:'image/png', data: png.toString('base64')}]`.
- This task's `tools/list` includes exactly the base tools above; Task 4 adds remaining tools.

**Test helper `Tools/UModelMcp/test/mcp-client.mjs`:**
- Exports `class McpSession { constructor({ env = {}, cwd = repoRoot } = {}) }; async start(); async request(method, params); async notify(method, params); async callTool(name, args); async close(); }` spawning `process.execPath [serverPath]` with `env: { ...process.env, ...env }`, line-buffering stdout JSON, matching ids; helper collects stderr for diagnostics; `callTool` returns the JSON-RPC `result` object (`content`, `isError`).

- [ ] **Step 1: Write failing server test `Tools/UModelMcp/test/server.test.mjs`**

Create temp dir with dummy `umodel_64.exe` and a fake HTTP app server (Node `http` on port 0) that parses form bodies and implements `state`, `logs`, `screenshot`, `quit` (record received ops; `state` returns fixed `{"app":{"mode":"startup","pid":1234},"viewer":null}`; `logs` returns lines; `screenshot` returns 2×2 known RGBA base64; on `quit` responds ok and deletes discovery file). Write valid discovery file with token/port using the test process pid as pid. Spawn `McpSession` with `UMODEL_EXE=<temp>/umodel_64.exe`. Assert:
- `initialize` result has serverInfo name and tools capability; `tools/list` contains base tool names.
- `get_state` returns fake state text.
- `screenshot({})` returns content with image item whose base64 PNG has PNG signature and IHDR 2×2; `save_path` writes valid PNG file.
- `get_logs` includes fake app log lines; `clear_logs` sends `clear=1`.
- `wait_for({mode:'startup',timeout_ms:1000})` returns the state text; `wait_for({mode:'viewer',timeout_ms:200})` returns `isError:true` timeout without hanging.
- `app_launch({})` returns `reused: true` without spawning; with `args:['-foo']` includes warning.
- `app_quit({})` returns ok and fake server received `op=quit`.
- Unknown tool returns `isError:true`; invalid JSON line yields `-32700` response; server stays alive.
- stdout contains no non-JSON lines.

Run: `node --test Tools/UModelMcp/test/server.test.mjs`
Expected: FAIL (server.mjs missing).

- [ ] **Step 2: Implement `server.mjs` and `mcp-client.mjs`**

Implement JSON-RPC loop, tool registry with JSON schemas, discovery/health/RPC via `bridge.mjs`, process spawn/log capture, PNG conversion/content result, error conversion. Keep `server.mjs` focused; put helper logic in `bridge.mjs` where reusable.

- [ ] **Step 3: Run test to verify it passes**

Run: `node --test Tools/UModelMcp/test/server.test.mjs`
Expected: PASS. Also rerun Tasks 1–2 tests.

- [ ] **Step 4: Commit**

```bash
git add Tools/UModelMcp/server.mjs Tools/UModelMcp/test/mcp-client.mjs Tools/UModelMcp/test/server.test.mjs
git commit -m "Add stdio MCP server core with launch, state, logs and screenshot tools"
```

---

### Task 4: Node MCP generic input and semantic tool families

**Files:**
- Modify: `Tools/UModelMcp/server.mjs`
- Test: `Tools/UModelMcp/test/tools.test.mjs`

**Interfaces:**
- Add MCP tools (all forward via `BridgeClient.rpc`; only provided params are sent; booleans encoded as `'1'`/`'0'`; commas for mod lists):
  - `mouse_move`: `{ x, y }` → `rpc('mouse_move',{x,y})`.
  - `click`: `{ x, y, button?='left', clicks?=1, mods?: string[] }` → `rpc('click',{x,y,button,clicks,mods:mods.join(',')})`.
  - `drag`: `{ x1,y1,x2,y2, button?='left', steps?=8, mods?: string[] }` → `rpc('drag', {...})`.
  - `scroll`: `{ x,y,dy,dx?=0 }` → `rpc('scroll',{x,y,dy,dx})`.
  - `type_text`: `{ text }` → `rpc('type_text',{text})`.
  - `key`: `{ combo }` → `rpc('key',{combo})`.
  - `app_key`: `{ combo }` → `rpc('app_key',{combo})`.
  - `startup`: `{ action: 'set'|'confirm'|'cancel', path?, game_tag?, aes_url?, override?, skeletal?, animation?, static?, vert?, texture?, morph?, lightmap?, sound?, scaleform?, facefx?, platform?, compression? }` → `rpc('startup', { action, mapped params })`.
  - `package_browser`: `{ action: 'open_browser'|'open'|'append'|'export'|'cancel'|'set_filter'|'set_folder_filter'|'select_folder'|'select_package'|'add_selection'|'clear_selection'|'select_all'|'set_flat_view'|'set_include_subfolders'|'set_sort'|'scan'|'cancel_scan', ... }`; `open_browser` forwards `rpc('open_package_browser',{append?})`; all others `rpc('package_browser',{action, ...})` with allowed params per action (`text`, `path`, `name`, `value`, `column`, `ascending`, `force`).
  - `viewer`: `{ action, ... }` → `rpc('viewer',{action, ...})`; actions: `next_model`, `prev_model`, `camera_set` (`yaw?,pitch?,roll?,distance?`), `camera_orbit` (`yaw_delta,pitch_delta`), `camera_zoom` (`delta`), `camera_pan` (`dx,dy`), `camera_focus`, `camera_reset`, `camera_set_mode` (`mode`), `camera_set_fov` (`fov`), `light_set` (`mode?,intensity?,yaw?,pitch?`), `light_reset`, `set_wireframe` (`value`), `toggle_wireframe`, `toggle_normals`, `toggle_vertex_colors`, `toggle_material_ids`, `toggle_bone_labels`, `toggle_sockets`, `cycle_skeleton`, `set_skeleton` (`mode`), `toggle_influences`, `cycle_lod`, `set_lod` (`index`), `cycle_uv`, `set_uv` (`index`), `set_mesh_layout` (`mode, spacing?`), `anim_select` (`index?|name?`), `anim_play` (`loop?,speed?`), `anim_pause`, `anim_toggle`, `anim_set_frame` (`frame`), `anim_step` (`delta`), `anim_set_speed` (`speed`), `anim_set_loop` (`value`), `anim_cycle` (`delta`), `anim_export` (`index`), `viewer_ui_set_visible` (`value`), `inspector_set_visible` (`value`), `inspector_set_tab` (`tab`), `anim_panel_set_visible` (`value`), `anim_panel_set_expanded` (`value`), `anim_filter_set` (`text`), `anim_filter_type_set` (`type`), `fps_hud_set` (`value`), `export` (`format,out_dir?`). `viewer` export RPC uses `{ timeoutMs: 180000 }`.
  - `settings`: `{ action: 'open'|'set'|'confirm'|'cancel', ... }`; `open` → `rpc('open_settings',{})`; `set` accepts `export_path,dds,skel_format,static_format,texture_format,mesh_lods,uncooked,groups,no_overwrite,materials,mesh_only,compress_uemodel,save_path,keep_structure`; other actions no params.
- Validation: unknown action for a family, missing required field (e.g. `click` without x/y, `viewer` action missing required arg), or unknown fields → `isError:true` text result without contacting RPC.

- [ ] **Step 1: Write failing tests `Tools/UModelMcp/test/tools.test.mjs`**

Reuse fake HTTP app + `McpSession` pattern from `server.test.mjs`; have fake app echo parsed form params in result and record calls. Assert:
- `tools/list` includes all 18 tool names: `app_launch, app_quit, get_state, wait_for, get_logs, clear_logs, screenshot, mouse_move, click, drag, scroll, type_text, key, app_key, startup, package_browser, viewer, settings`.
- `click({x:10,y:20,button:'right',clicks:2,mods:['ctrl','shift']})` sends `op=click&x=10&y=20&button=right&clicks=2&mods=ctrl%2Cshift` (verify decoded).
- `package_browser({action:'open_browser',append:true})` sends op `open_package_browser` with `append=1`; `package_browser({action:'set_filter',text:'foo bar'})` sends op `package_browser`, action `set_filter`, text.
- `viewer({action:'camera_set',yaw:90,pitch:15,distance:300})` sends `op=viewer`, `action=camera_set`, values; `viewer({action:'anim_select',name:'Idle'})` sends action/name; `viewer({action:'export',format:'gltf',out_dir:'C:/tmp/out'})` forwards.
- `startup({action:'set',path:'C:/Game',game_tag:'sp',override:true,skeletal:true})` maps booleans to 1 and forwards.
- `settings({action:'open'})` sends op `open_settings`; `settings({action:'set',export_path:'C:/out',skel_format:'gltf'})` sends op `settings`, action set.
- Validation errors: `click({x:1})`, `viewer({action:'nope'})`, `settings({action:'set',bogus:1})` return `isError:true` and fake app records no RPC call.

Run: `node --test Tools/UModelMcp/test/tools.test.mjs`
Expected: FAIL (tools missing).

- [ ] **Step 2: Implement tool registry additions in `server.mjs`**

Define per-tool schemas and small validation/forwarding helpers; keep `tools/list` descriptions concise (mention "does not move the real mouse"). Ensure numbers are finite and sent as decimal strings; strings must be strings; unknown fields rejected for semantic tools.

- [ ] **Step 3: Run all Node tests**

Run: `node --test Tools/UModelMcp/test`
Expected: PASS for png, bridge, server, tools tests.

- [ ] **Step 4: Commit**

```bash
git add Tools/UModelMcp/server.mjs Tools/UModelMcp/test/tools.test.mjs
git commit -m "Add generic input and semantic MCP tool families"
```

---

### Task 5: C++ automation bridge skeleton, log sink, modes, state/logs/quit

**Files:**
- Create: `UI/UIAutomation.h`, `UI/UIAutomation.cpp`
- Modify: `Core/Core.h`, `Core/Core.cpp` (log sink hook)
- Modify: `UI/UIManager.cpp` (Init/Shutdown hooks)
- Modify: `Core/GlWindow.cpp` (Pump + ScreenScope in `VisualizerLoop`)
- Modify: `UI/UIPackageBrowser.cpp`, `UI/UIStartup.cpp`, `UI/UISettings.cpp`, `UI/UIProgress.cpp`, `UI/UIModals.cpp` (Pump + ScreenScope in each modal loop)
- Create: `Tools/UModelMcp/test/live-state.mjs`

**Interfaces:**
- `Core/Core.h`: `extern void (*GAppLogSink)(const char* text, int len);` defined as `NULL` in `Core.cpp`; `appPrintf` calls it with `buf, len` while holding `GLogMutex`; `appNotify` calls it with the formatted notification line while holding `GLogMutex`. Safe to leave null (headless/core builds).
- `UI/UIAutomation.h` (namespace `UIAutomation`):
  - `void Init(); void Shutdown();`
  - `void Pump();` drains request queue and executes ops on main thread; only called outside an active ImGui frame; has a re-entrancy guard so nested `Pump()` calls (e.g., progress dialog during a synchronous export handler) return immediately.
  - `void BeforeImGuiFrame();` (no-op until Task 7)
  - `void OnFrameRendered();` (no-op until Task 6)
  - `void PushScreen(const char* name); void PopScreen();`
  - `struct ScreenScope { explicit ScreenScope(const char* name); ~ScreenScope(); };`
- `UIAutomation.cpp`:
  - Winsock2 initialized in `Init`; listener bound to `127.0.0.1:0`; background `std::thread`; random hex token >=16 chars; discovery file in executable dir via `GetModuleFileNameW`→UTF-8 path, atomic temp+replace with JSON escaping, fields `{pid,port,token,exe,args,started}`. Clean `Shutdown`: stop thread, close sockets, remove discovery only if its `pid` equals current pid. Disabled only when `UMODEL_AUTOMATION` is `0`/`off` (case-insensitive); enabled by default in GUI mode. `Init` is called from `UIManager::Init` (after ImGui init) so CLI/headless paths never start it.
  - HTTP/1.1 parser: only `POST /rpc`; require `X-Umodel-Token`; form body with `Content-Length` 0..65536; reject others with JSON error (401 bad token, 400/404/405 otherwise) and `{"ok":false,"error":"..."}`. Responses `HTTP/1.1 200 OK` JSON `{"ok":true,"result":...}` or `{"ok":false,"error":"..."}`, `Content-Type: application/json`, `Content-Length`, `Connection: close`. Handle partial send/recv loops and socket timeouts.
  - Form decoder supports percent escapes and `+`→space; params map `std::map<std::string,std::string>`.
  - Request queue: socket thread creates `shared_ptr<Request>` with op/params + completion mutex/cv/response, pushes to queue, waits up to 15s; main `Pump()` pops queue and executes. Ops implemented in this task: `state`, `logs`, `quit`; unknown/not-yet-implemented ops return `{"ok":false,"error":"unsupported op: <op>"}`. `quit` sets quit state and pushes `SDL_QUIT` via `SDL_PushEvent`; ensure main `VisualizerLoop` and every modal loop exit on `SDL_QUIT` and discovery file is removed on shutdown. (Check existing loops; add missing SDL_QUIT handling.)
  - `state` result subset: `{ app: { pid, exe, title, width, height, minimized, hidden, focused, mode, error_history }, imgui: { display_width, display_height, mouse_x, mouse_y, want_capture_mouse, want_capture_keyboard }, modals: { about:false, error:false, scan:false, ue4_version:false, ue4_aes:false } }` where title/size from SDL window (or empty/0 if none), `mode` = top screen scope or `"idle"`, `error_history` = `GError.History` capped ~2000 chars; imgui zeros until context exists.
  - `logs` op: params `tail` (default 200), optional `clear=1`; returns `{ lines: string[], next_id: number, cleared: boolean }` from in-app `LogRing` (2000 lines / 2MB, thread-safe mutex, monotonic id; sink registered in `Init`/unregistered in `Shutdown`; never call `appPrintf` from sink). `logs` should also accept `since` (optional id) if cheap; tail applied after filtering.
- Screen scope wiring: `VisualizerLoop` creates `UIAutomation::ScreenScope screen("viewer");` under `#if HAS_UI` and calls `UIAutomation::Pump();` each while-loop iteration; `UIPackageDialog::Show` scope `"package_browser"`; `UIStartupDialog::Show` `"startup"`; `UISettingsDialog::Show` `"settings"`; `UIModals::ShowErrorModal` `"error_modal"`; `ShowUE4Version` `"ue4_version_modal"`; `ShowUE4AesKey` `"ue4_aes_modal"`. Each loop calls `UIAutomation::Pump();` once per iteration outside ImGui frames (progress `DrawFrame` before NewFrame). `UIManager::Init` calls `UIAutomation::Init();`; `UIManager::Shutdown` calls `UIAutomation::Shutdown();` before ImGui shutdown. Guard Core includes/calls with `#if HAS_UI`.
- MSVC linking: `#pragma comment(lib, "ws2_32.lib")` in `UIAutomation.cpp` or add `ws2_32.lib` to `UmodelTool/umodel.project`.
- Live smoke script `Tools/UModelMcp/test/live-state.mjs`: imports `McpSession` and uses `node:child_process` for a raw app launch; env optional `UMODEL_EXE` (default repo exe); exits 0/1 with diagnostics and cleans up children/discovery in finally:
  1. Start MCP session; `app_launch({})`; assert returns `reused:false` and `pid` alive; `get_state({})` asserts `app.mode === "startup"` and `app.width > 0`; `get_logs({tail:50})` asserts non-empty text; `app_quit({})`; wait for pid/discovery gone.
  2. **Attached/manual instance + logs + reuse/force_new:** launch the real exe directly from the script (spawn `exe` with no args, env `{...process.env, UMODEL_AUTOMATION:'1'}`, stdio ignore so the MCP server has no child pipe), wait for `umodel-automation.json` with a live pid; start a new McpSession; call `app_launch({})` and assert `reused:true` and pid matches manual app; call `app_launch({args:['-ignored-test-arg']})` and assert `reused:true` plus `warnings.length > 0`; call `get_logs({tail:100})` and assert non-empty (proves in-app log ring works without child stdout pipe); call `app_launch({force_new:true, args:[]})` and assert `reused:false`, new pid differs, old manual pid exits and discovery file now has new pid; `app_quit({})`; cleanup. Also test stale discovery: write a valid-shape discovery file with a dead pid (e.g. pid 999999) next to the exe before starting MCP session, assert `get_state` reports endpoint not found/error rather than hanging, and `app_launch` replaces stale file with a fresh instance.

- [ ] **Step 1: Write failing live smoke script `Tools/UModelMcp/test/live-state.mjs` and build baseline**

Create script with all three live scenarios above; build current app: `$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --64`. Run `node Tools/UModelMcp/test/live-state.mjs`: expected FAIL (no discovery/listener/state).

- [ ] **Step 2: Implement `GAppLogSink`, `UIAutomation.h/.cpp` core, and loop hooks**

Implement interfaces above; ensure all functions safe when disabled/uninitialized; catch errors in op execution and return structured errors; no exceptions escape to socket thread.

- [ ] **Step 3: Build and run live smoke**

```powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH
& 'C:\BuildTools\bin\bash.exe' build.sh --64
node Tools/UModelMcp/test/live-state.mjs
```
Expected: build exit 0, script PASS for launch/state/logs/quit, attached manual-instance logs/reuse warning/stale discovery/force_new, and no leftover `umodel-automation.json` next to exe.

- [ ] **Step 4: Verify CLI unaffected**

Run `.\umodel_64.exe -version` and `.\umodel_64.exe -help` (exit 0); confirm no discovery file created.

- [ ] **Step 5: Commit**

```bash
git add UI/UIAutomation.h UI/UIAutomation.cpp Core/Core.h Core/Core.cpp UI/UIManager.cpp Core/GlWindow.cpp UI/UIPackageBrowser.cpp UI/UIStartup.cpp UI/UISettings.cpp UI/UIProgress.cpp UI/UIModals.cpp Tools/UModelMcp/test/live-state.mjs
git commit -m "Add ImGui automation bridge core with logs and state"
```

---

### Task 6: Native OpenGL screenshots in every screen

**Files:**
- Modify: `UI/UIAutomation.h`, `UI/UIAutomation.cpp`
- Modify: `Core/GlWindow.cpp`, `UI/UIPackageBrowser.cpp`, `UI/UIStartup.cpp`, `UI/UISettings.cpp`, `UI/UIProgress.cpp`, `UI/UIModals.cpp` (call `UIAutomation::OnFrameRendered()` immediately before every `SDL_GL_SwapWindow` in rendering paths)
- Create: `Tools/UModelMcp/test/live-screenshot.mjs`

**Interfaces:**
- C++ `screenshot` op: no params; `Pump()` sets pending screenshot request (if no SDL window/GL context return error); `OnFrameRendered()` if pending calls `glFinish(); glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,buf)` using `SDL_GetWindowSize`; encodes bytes with base64; completes request `{ width, height, format:"rgba", pixels_base64 }` (bottom-up as GL returns; Node flips). Only on main thread; no pending request → cheap no-op. If window minimized/hidden and no frames render, HTTP wait timeout returns error mentioning screenshot not captured.
- Wire `OnFrameRendered()` at all swaps: `CApplication::Display` right before `SDL_GL_SwapWindow` (after `BeforeSwap`), and each modal `DrawOneFrame`/`DrawFrame`/modal loop in `UI/*.cpp` right before `SDL_GL_SwapWindow`.
- Live script `Tools/UModelMcp/test/live-screenshot.mjs`: McpSession; launch app; get_state width/height; `screenshot({})` returns content with `type:'image', mimeType:'image/png'`; decode base64, check PNG signature and IHDR dimensions match state app width/height (or document/align state width/height with SDL_GetWindowSize); PNG size > 5000 bytes; inflate IDAT and assert pixel data has >1 distinct byte values/not uniform; `screenshot({save_path: tempPng})` writes file with PNG magic; `app_quit`; cleanup.

- [ ] **Step 1: Write failing live screenshot script**

Create script; run against Task 5 build: expected FAIL (unsupported screenshot op).

- [ ] **Step 2: Implement screenshot op and swap hooks**

Add base64 encoder, pending request capture/complete in `OnFrameRendered`, full socket send loop; add hooks at every swap site enumerated above.

- [ ] **Step 3: Build and run live screenshot smoke**

Build; `node Tools/UModelMcp/test/live-screenshot.mjs`; run Node tests and live-state. Expected PASS.

- [ ] **Step 4: Commit**

```bash
git add UI/UIAutomation.h UI/UIAutomation.cpp Core/GlWindow.cpp UI/UIPackageBrowser.cpp UI/UIStartup.cpp UI/UISettings.cpp UI/UIProgress.cpp UI/UIModals.cpp Tools/UModelMcp/test/live-screenshot.mjs
git commit -m "Capture native OpenGL screenshots from all ImGui screens"
```

---

### Task 7: Frame-safe ImGui input injection and central frame helper

**Files:**
- Modify: `UI/UIManager.h/.cpp` (add `UIManager::BeginFrame()`)
- Modify: `UI/UIAutomation.h/.cpp` (input scripts, `BeforeImGuiFrame`, input ops, state `imgui` fields)
- Modify: `Core/GlWindow.cpp`, `UI/UIPackageBrowser.cpp`, `UI/UIStartup.cpp`, `UI/UISettings.cpp`, `UI/UIProgress.cpp`, `UI/UIModals.cpp`, `Viewers/ViewerUI.cpp` (replace duplicated `ImGui_ImplOpenGL2_NewFrame(); ImGui_ImplSDL2_NewFrame(); ImGui::NewFrame();` with `UIManager::BeginFrame();`)
- Create: `Tools/UModelMcp/test/live-input.mjs`

**Interfaces:**
- `UIManager::BeginFrame()` (declared in `UI/UIManager.h`, implemented in `UIManager.cpp`): `ImGui_ImplOpenGL2_NewFrame(); ImGui_ImplSDL2_NewFrame(); UIAutomation::BeforeImGuiFrame(); ImGui::NewFrame();`. All draw loops (`UIManager::NewFrame`, `ViewerUI::NewFrame`, modal `DrawOneFrame`/`DrawFrame`, `UIModals.cpp`) use it. Grep `ImGui_ImplSDL2_NewFrame` afterward: only inside `UIManager::BeginFrame`.
- `UIAutomation::BeforeImGuiFrame()`: maintain persistent synthetic state (`bool pointerActive`, `float mouseX,mouseY`, `bool buttons[3]`, modifier flags); when `ImGui::GetIO()`/context exists:
  - each frame while `pointerActive`, queue `AddMousePosEvent(mouseX,mouseY)` (after SDL NewFrame so real cursor fallback is overridden); queue `AddMouseButtonEvent(index,down)` on state transitions; `AddMouseWheelEvent(dx,dy)` for scroll; modifier events `AddKeyEvent(ImGuiMod_Ctrl/Shift/Alt/Super, bool)`; key events `AddKeyEvent(ImGuiKey_..., bool)`; text `AddInputCharactersUTF8(text)`.
  - frame-stepped scripts one step per frame: `mouse_move` sets pointerActive/pos (complete after 1 frame); `click` move → down → up (repeat for clicks=2; button left/right/middle; mods held for script then cleared; complete after final frame rendered); `drag` move start → down → N interpolated moves → up; `scroll` move to x,y then wheel event for dy/dx; `type_text` chunks ≤256 UTF-8 chars per frame via AddInputCharactersUTF8; `key` parses combos (`enter,escape,tab,backspace,delete,left,right,up,down,home,end,pageup,pagedown,space,a-z,0-9,f1-f12` with `ctrl+`/`shift+`/`alt+` prefixes; key down one frame, key up next frame with modifiers held then cleared). Complete HTTP requests for input ops after final step's frame renders (coordinate with `OnFrameRendered`; timeouts if screen doesn't render).
  - Never call SDL mouse/key APIs, `SDL_SetRelativeMouseMode`, `SDL_WarpMouseInWindow`, `SDL_PushEvent` for input, or OS input. Real SDL events still work outside automation.
  - `app_key` op: parse `combo` to key code + mod bits matching `GApplication.ProcessKey` (`KEY_CTRL`/`KEY_SHIFT`/`KEY_ALT`; lowercase letters, `space`, `escape`, `enter`, `tab`, `home`, `end`, `pageup`, `pagedown`, arrows); call `GApplication.ProcessKey(key,true)` then `ProcessKey(key,false)` on main thread in `Pump`; reject combos that open modals/print/quit synchronously? Allow viewer/app keys; specifically reject `o`/`ctrl+o`/`alt+o`/`ctrl+shift+o` (tell caller to use semantic ops) and `s` with ctrl/alt? `Ctrl+S` screenshot could be allowed but writes TGA; reject `ctrl+s`/`alt+s` too to avoid disk writes? Plan decision: reject `o`/`ctrl+o`/`alt+o` and `ctrl+x` (export options modal) and `ctrl+p` (options modal) because they block in modal loops; allow viewer keys (`w,n,c,m,b,a,s,l,f,r,h,space,escape,arrows,pageup/pagedown,ctrl+left/right,alt+left/right` and ctrl combos for light/camera). Document rejection in error text.
- State `imgui` fields (updated each rendered frame): `display_width/height` (`io.DisplaySize`), `mouse_x/y` (`io.MousePos`), `mouse_down` 3 bools (`io.MouseDown[0..2]`), `want_capture_mouse`, `want_capture_keyboard`, `click_count` cumulative frames where `io.MouseClicked[0]` was true (read after frame's ImGui processing; persists). Also keep state `app.mode` etc.
- Live script `Tools/UModelMcp/test/live-input.mjs`: McpSession; launch app (startup dialog); get_state; read `imgui.display_width/height`; `mouse_move({x:200,y:200})`; get_state assert `imgui.mouse_x/y` approx 200 (tolerance 1); record `click_count`; `click({x:200,y:200,button:'left'})`; get_state assert click_count increased ≥1; call `drag({x1:100,y1:100,x2:140,y2:130,steps:3})`, `scroll({x:200,y:200,dy:-1})`, `type_text({text:'abc'})`, `key({combo:'tab'})`; assert all ok/no error and state alive; `app_quit`. Also run static grep command asserting forbidden APIs absent from `UI/UIAutomation.h/.cpp` (send/mouse/key/injection/foreground; `PostMessage` anywhere in those files).

- [ ] **Step 1: Write failing live input test**

Create `live-input.mjs`; run against Task 6 build: expected FAIL (unsupported input ops / no click_count). Run grep check: `rg -n "SDL_WarpMouseInWindow|SDL_SetRelativeMouseMode|SendInput|PostMessage|SetForegroundWindow|keybd_event|mouse_event" UI/UIAutomation.cpp UI/UIAutomation.h` → must stay empty.

- [ ] **Step 2: Implement `UIManager::BeginFrame`, input scripts/ops, state fields, replace frame-start calls**

Replace all three-call frame starts with `UIManager::BeginFrame()` (including `ViewerUI::NewFrame`, which can call `UIManager::BeginFrame()` if still referenced). Implement input queue/scripts and `OnFrameRendered` completion. Validate params; return structured errors.

- [ ] **Step 3: Build and run live input smoke + static check**

Build; `node Tools/UModelMcp/test/live-input.mjs`; grep forbidden APIs; rerun live-state/live-screenshot and Node tests. Expected PASS, no forbidden symbols.

- [ ] **Step 4: Commit**

```bash
git add UI/UIManager.h UI/UIManager.cpp UI/UIAutomation.h UI/UIAutomation.cpp Core/GlWindow.cpp UI/UIPackageBrowser.cpp UI/UIStartup.cpp UI/UISettings.cpp UI/UIProgress.cpp UI/UIModals.cpp Viewers/ViewerUI.cpp Tools/UModelMcp/test/live-input.mjs
git commit -m "Inject synthetic ImGui input without touching the real mouse or focus"
```

---

### Task 8: Startup dialog and package browser state/actions

**Files:**
- Modify: `UI/UIStartup.h/.cpp`, `UI/UIPackageBrowser.h/.cpp`, `UmodelTool/UmodelApp.h/.cpp`, `UI/UIAutomation.cpp`, `UI/UIModals.cpp` (modal open getters if cheap)
- Create: `Tools/UModelMcp/test/live-browser.mjs`
- Modify: `Tools/UModelMcp/server.mjs` / `test/tools.test.mjs` only if mapping/validation fixes discovered

**Interfaces:**
- `UIStartupDialog` public additions:
  - `const CStartupSettings& GetOptions() const`, `CStartupSettings& GetOptions()`, `bool& GetOverrideRef()`, `int& GetSelectedGameRef()`, `bool IsOverrideChecked() const`, `int GetSelectedGame() const`.
  - `void AutoConfirm() { bConfirmed=true; bDone=true; }`, `void AutoCancel() { bConfirmed=false; bDone=true; }`.
  - `static UIStartupDialog* GetActive();` set to `this` at start of `Show()`, cleared on all return paths.
- `UIPackageDialog` public additions:
  - Getters: `const char* GetSearchFilter() const`, `const char* GetFolderSearchFilter() const`, `bool IsFlatView() const`, `bool IsIncludeSubfolders() const`, `const PackageList& GetMultiSelection() const`, `bool IsAppendMode() const`, `bool IsDone() const`.
  - Mutators (implement in `.cpp`): `void AutoSetFilter(const char* text)` (copy then `FilterAndSort()`), `void AutoSetFolderFilter(const char* text)` (`UpdateFolderSearchFilter()`), `bool AutoSelectFolder(const char* path)` (including `""` root; set selected folder fields; `FilterAndSort()`; return found), `int AutoSelectPackage(const char* spec)` / `int AutoAddSelection(const char* spec)` (case-insensitive match against displayed then all packages by relative path, display/clean name, or final package name; select/add to `MultiSelection`; return index or -1), `void AutoClearSelection()`, `void AutoSelectAll()` (displayed), `void AutoSetFlatView(bool)`, `void AutoSetIncludeSubfolders(bool)`, `void AutoSetSort(int column, bool ascending)` (`SetSort`, clamp column 0..5), `void AutoFinish(EResult result)` (`ModalResult=result; bDone=true;`), `void AutoStartScan(bool force)` (selected if any else all via `StartScan`), `void AutoCancelScan()` (set cancellation under `ScanState.Mutex`).
  - `static UIPackageDialog* GetActive();` set at `Show` entry, cleared on all exit paths.
- `UI/UIAutomation.cpp` ops:
  - `open_package_browser`: param `append=0/1`; if already in package_browser mode return `{scheduled:false,already_open:true}`; call `UIManager::DeferShowPackageUI(append)`; return `{scheduled:true}`.
  - `startup`: requires active startup dialog else error; `action=set` maps params: `path`→`Opt.SetPath`, `game_tag`→`FindGameTag` (error unknown tag; sets `SelectedGameEnum`, override true), optional numeric `game_override`→same, `override` bool→override ref, `aes_url`→`Opt.AesKeyUrl`, bool asset flags `skeletal,animation,static,vert,texture,morph,lightmap,sound,scaleform,facefx`→`Opt.Use...`, `platform` accepts int or names `auto|pc|xbox360|ps3|ps4|switch|ios|android`→PLATFORM_*, `compression` int or names `auto|lzo|zlib|lzx`→COMPRESS_*; returns updated startup snapshot. `confirm`→AutoConfirm, `cancel`→AutoCancel. (Changes take effect after current frame.)
  - `package_browser`: requires active package dialog else error; actions map to mutators; `open`→AutoFinish(OPEN), `append`→AutoFinish(APPEND), `export`→AutoFinish(EXPORT), `cancel`→AutoFinish(CANCEL). `select_package`/`add_selection` return `{ index, found }` with ok true even when not found (found false) unless params invalid.
  - State `startup` object when active: `{ path, game_override, selected_game, override_checked, aes_url, use_skeletal_mesh, use_animation, use_static_mesh, use_vert_mesh, use_texture, use_morph_target, use_lightmap_texture, use_sound, use_scaleform, use_facefx, platform, package_compression }`, else null.
  - State `package_browser` object when active: `{ append_mode, all_count, displayed_count, filter, folder_filter, selected_folder_path, flat_view, include_subfolders, sort_column, sort_ascending, selected_count, selected:[relative paths up to 500], displayed:[{name,path,scanned,skeletal,static_meshes,animations,textures,size_kb} up to 200], scan:{active,cancelled,completed,success,current,total,current_file,title,force_rescan} }` else null. Use `CGameFileInfo` fields/methods (`GetRelativeName`, `GetPath`, `GetCleanName`, `IsPackageScanned`, counts, `SizeInKb`+`ExtraSizeInKb`).
  - `modals` update from added `UIModals` getters `IsAboutOpen()`, `IsErrorOpen()`, `IsPackageScanOpen()` and screen stack modes for version/key.
  - Mode resolution: if `UIProgressDialog::GetActive()` active return `"progress"` (add getter stub now if needed or defer to Task 10), else top screen scope or `"idle"`.
- Live script `Tools/UModelMcp/test/live-browser.mjs`:
  1. Launch startup dialog (`app_launch({})`): `get_state` assert `app.mode==="startup"`, `startup` non-null; call `startup({action:'set', path:'<repo>/Tests/fixtures', aes_url:'http://example.invalid/keys.json', override:true, animation:false})`; get_state assert path/aes_url/override_checked/use_animation false; set animation true; `screenshot` while startup modal returns image; `app_quit` (closes startup).
  2. Launch with fixture path: `app_launch({ args: ["-path=<repo>/Tests/fixtures", "-game=ue4.27"] })` — note config umodel.cfg may have saved Silver Palace settings but explicit `-path`/`-game` override; wait_for mode `"viewer"` timeout 60000; call `package_browser({action:'open_browser'})`; wait_for mode `"package_browser"` timeout 30000; get_state assert package_browser non-null, `all_count >= 0`; `set_filter text 'test'`, assert state filter; `set_folder_filter`, `select_folder path ""`, `set_flat_view true`, `set_include_subfolders true`, `set_sort column 5 ascending true`, `select_all`, `clear_selection`, `select_package name 'test'` (assert result ok with `found` boolean), `add_selection`; `screenshot` returns image; `cancel`; wait_for mode `"viewer"`; `app_quit`. Verify setup args reach viewer mode; if not, adjust test launch args based on actual app flow (does not change production behavior).
- Node server package_browser/startup mapping already matches; adjust if aliases needed.

- [ ] **Step 1: Write failing live browser script**

Create script; run against Task 7 build: expected FAIL (startup/package_browser ops/state missing).

- [ ] **Step 2: Add dialog methods, active pointers, modal getters, automation ops and state sections**

Implement interfaces; ensure active pointers/screen scopes clean on every exit path; thread-safe scan cancel; boolean parsing accepts `1/0/true/false`; invalid params return errors.

- [ ] **Step 3: Build and run live browser smoke + Node tests**

Build; `node Tools/UModelMcp/test/live-browser.mjs`; `node --test Tools/UModelMcp/test`; rerun prior live scripts. Expected PASS; no leftover discovery file.

- [ ] **Step 4: Commit**

```bash
git add UI/UIStartup.h UI/UIStartup.cpp UI/UIPackageBrowser.h UI/UIPackageBrowser.cpp UmodelTool/UmodelApp.h UmodelTool/UmodelApp.cpp UI/UIAutomation.cpp UI/UIModals.cpp Tools/UModelMcp/test/live-browser.mjs
git commit -m "Add startup and package browser automation state and actions"
```

---

### Task 9: Viewer state/actions, camera/lighting, ViewerUI, animation, export

**Files:**
- Modify: `Core/GlWindow.h/.cpp` (camera getters)
- Modify: `Viewers/ViewerUI.h/.cpp` (state getters/setters/actions)
- Modify: `Viewers/ObjectViewer.h`, `Viewers/MeshViewer.cpp`, `Viewers/SkelMeshViewer.cpp` (small getters/helpers only; keep ProcessKey behavior)
- Modify: `UI/UIMenuBar.h/.cpp` (export helper), `UI/UIAutomation.cpp` (viewer state/actions)
- Create: `Tools/UModelMcp/test/live-viewer.mjs`

**Interfaces:**
- `Core/GlWindow.h/.cpp`: add `void GetCameraRotation(float& yaw, float& pitch, float& roll);` returning values in same convention as `SetCameraAngles(yaw,pitch,roll)` (i.e. read `viewAngles[YAW]`, `[PITCH]`, `[ROLL]`), and `CVec3 GetCameraTarget();` returning `rotOrigin` (copy). Existing camera functions used unchanged.
- `Viewers/ViewerUI` additions:
  - `bool IsInspectorVisible(); void SetInspectorVisible(bool); int GetActiveInspectorTab(); void SetActiveInspectorTab(int);`
  - `bool IsAnimPanelVisible(); void SetAnimPanelVisible(bool); bool IsAnimTableExpanded(); void SetAnimTableExpanded(bool);`
  - `const char* GetAnimSearchFilter(); void SetAnimSearchFilter(const char*); int GetAnimFilterType(); void SetAnimFilterType(int);`
  - `bool GetAnimLoop(); void SetAnimLoop(bool); float GetAnimSpeed(); void SetAnimSpeed(float); bool IsAnimPlaying(); void PlayAnimation(bool loop, float speed); void PauseAnimation();` (update static state and active `CSkelMeshViewer` playback methods; existing `TogglePlayPause` delegates).
- Export helper in `UI/UIMenuBar.h`: `namespace UIMenuBar { bool ExportViewedModelAuto(CObjectViewer* viewer, const char* format, const char* outDir, FString& errorOut); }` implemented in `UIMenuBar.cpp` reusing existing `ExportViewedModel` logic with format names `psk|md5|gltf|uemodel`; if `outDir` non-empty set export path on `GSettings.Export` via `SetPath`/`Apply` (document that it changes current export path); set format fields for skel/static; return false with error message for missing viewer/object/unsupported mesh/md5 non-skel/exception (catch and reset `GError` like existing code); triggers existing BeginExport/EndExport and toast. Note helper runs on main thread outside ImGui frame; progress not involved (exports quick-ish).
- `UI/UIAutomation.cpp` `viewer` op actions:
  - `next_model`/`prev_model` → `GApplication.CycleModel(+1/-1)` in TRY/CATCH returning error on throw.
  - Camera: `camera_set` (any of `yaw,pitch,roll` update angles preserving omitted via GetCameraRotation; optional `distance` via SetCameraDistance), `camera_orbit` (`yaw_delta,pitch_delta` → MoveCamera(yawDelta,pitchDelta)), `camera_zoom` (`delta` → MoveCamera(0,0,delta)), `camera_pan` (`dx,dy` → MoveCamera(0,0,0,dx,dy)), `camera_focus` → FocusCameraOnPoint(GApplication.GetTrackedObjectOrigin()), `camera_reset` → ResetView(), `camera_set_mode` (`mode` free/orbit or 0/1 → SetCameraMode), `camera_set_fov` (`fov` → SetCameraFOV).
  - Lighting: `light_set` (`mode` unlit/studio/sunlight/headlamp or 0..3, `intensity` 0..3, `yaw` 0..360, `pitch` -85..85; validate/parse numbers), `light_reset` (unlit, 1.0, 45, 35).
  - Display (requires `GApplication.Viewer`; error if missing or unsupported): derive `CMeshViewer*`/`CSkelMeshViewer*`. `set_wireframe value`, `toggle_wireframe` (flip Wireframe), `toggle_normals` (toggle `DF_SHOW_NORMALS`), `toggle_vertex_colors`/`toggle_material_ids` (require `Inst`; toggle `bVertexColors`/`bColorMaterials`), `toggle_bone_labels`/`toggle_sockets` (skel only; toggle ShowLabels/ShowAttach), `cycle_skeleton` (ShowSkel = (ShowSkel+1)%3 matching existing key behavior; inspect SkelMeshViewer.cpp), `set_skeleton mode` clamp 0..2, `toggle_influences` (toggle `DF_SHOW_INFLUENCES`), `cycle_lod` (like existing 'l' handling using `MeshInst->LodIndex` over mesh Lods count), `set_lod index` validate range, `cycle_uv`/`set_uv index` validate against `Lods[LodIndex].NumTexCoords`, `set_mesh_layout mode` 0/1 sets `CMeshViewer::LayoutMode`; optional `spacing` 20..500 sets `CMeshViewer::ModelSpacing`; trigger `UpdateAppendedMeshTransforms()`/RecalculateBounds if existing UI does (inspect ViewerUI layout buttons).
  - Animation (requires `CSkelMeshViewer` with `GetSkelInst()` else error): `anim_select` `index` or `name` (case-insensitive in active anim set sequences; error if not found), call `SelectAnim(i)` and if `ViewerUI::IsAnimPlaying()` call `PlayCurrentAnim(loop,speed)`; `anim_play` optional `loop/speed` update ViewerUI state (SetAnimLoop/SetAnimSpeed) then `PlayAnimation(loop,speed)`; `anim_pause` → PauseAnimation; `anim_toggle` → toggle playback keeping current loop/speed; `anim_set_frame frame` clamp 0..NumFrames-1 → StopPlayback + SetAnimFrame; `anim_step delta` → ScrubAnim; `anim_set_speed speed` (>0) update ViewerUI and `SetAnimSpeed`; `anim_set_loop value` update ViewerUI loop, if playing reapply `PlayCurrentAnim`; `anim_cycle delta` → CycleAnim; `anim_export index` validate → ExportAnimation(index). Return `{ok?}` with updated animation summary maybe.
  - UI: `viewer_ui_set_visible value`, `inspector_set_visible value`, `inspector_set_tab` accepts names `view|mesh|shading|materials|stats|weapons` or 0..5, `anim_panel_set_visible`, `anim_panel_set_expanded`, `anim_filter_set text` copied to 128 buffer, `anim_filter_type_set type` 0..2, `fps_hud_set value`.
  - `export`: requires active viewer; `format` required one of `psk|md5|gltf|uemodel`, optional `out_dir`; calls `UIMenuBar::ExportViewedModelAuto`; returns `{exported:true,format,object}` or error.
- State `viewer` object when `GApplication.Viewer` non-null (else null), fields:
  `{ object_name, object_class, viewer_kind:"skel"|"static"|"vert"|"material"|"object", packages:[up to 50 relative/package names], lod_count, lod_index, uv_count, uv_index, wireframe, show_normals, show_influences, vertex_colors, material_ids, layout_mode, model_spacing, appended_mesh_count, skeleton:{show_skel,show_labels,show_attach}, animation:{anim_set_name,count,names:[up to 200],selected_index,selected_name,frame,num_frames,rate,playing,loop,speed} | null, camera:{yaw,pitch,roll,distance,fov,mode,target_x,target_y,target_z}, lighting:{mode,intensity,yaw,pitch}, ui:{visible,inspector_visible,inspector_tab,anim_panel_visible,anim_table_expanded,anim_filter,anim_filter_type,fps_hud_visible} }`.
  Get current object via `GApplication.Viewer->Object` (name/class), mesh LOD/UV counts via `CMeshViewer`/`Inst`/mesh types; animations via `CSkelMeshInstance`/`CSkelMeshViewer::GetActiveAnimSet()`, `GetAnim(0)`, `GetAnimFrame(0)`, `GetAnimRate(0)`, `GetAnimCount/GetAnimName` if accessible; guard nulls carefully.
- Live script `Tools/UModelMcp/test/live-viewer.mjs`:
  - Core run (no commercial assets): launch app with fixture path args (`-path=<repo>/Tests/fixtures`, `-game=ue4.27`) to reach `"viewer"` mode; assert state.viewer non-null; test camera_set/orbit/zoom/pan/fov/reset and assert state.camera values change/reset; light_set/reset assert state; UI toggles/state; screenshot before/after viewer UI toggle differ in bytes (decode or hash base64); invalid action/param error; app_quit.
  - Optional Silver Palace run: if env `UMODEL_SILVER_PATH` set-or default path exists and keys file exists (check `keys.json` repo root and/or temp path from design docs), launch with `args:["-game=sp","-aes="+keys,"-path="+gamePath]`, wait_for mode viewer timeout 180000, assert viewer.object_name non-empty; test display toggles/wireframe/skeleton/layout/camera/lighting; if animation count > 0 test anim_select by index/name, anim_play/pause/toggle/set_frame/step/set_speed/set_loop/cycle; screenshot before/after camera/orbit/toggle differs; do not run export to disk or use temp out_dir for a small static mesh only if safe; quit. Print SKIP note if assets/keys absent (keeps script runnable elsewhere); on this machine run it with Silver Palace configured.

- [ ] **Step 1: Write failing live viewer test**

Create script; run against Task 8 build: expected FAIL (viewer ops/state incomplete); verify fixture launch reaches viewer mode and adjust test if app flow differs (document actual args in script comment).

- [ ] **Step 2: Implement camera/UI getters, export helper, viewer state/actions**

Implement interfaces; use TRY/CATCH around throwing operations; return structured errors. Ensure no changes to ProcessKey behavior except helpers/getters.

- [ ] **Step 3: Build and run live viewer + all prior live + Node tests**

Build; run `live-viewer.mjs` (including Silver Palace section if available); rerun all live scripts + Node tests. Expected PASS.

- [ ] **Step 4: Commit**

```bash
git add Core/GlWindow.h Core/GlWindow.cpp Viewers/ViewerUI.h Viewers/ViewerUI.cpp Viewers/ObjectViewer.h Viewers/MeshViewer.cpp Viewers/SkelMeshViewer.cpp UI/UIMenuBar.h UI/UIMenuBar.cpp UI/UIAutomation.cpp Tools/UModelMcp/test/live-viewer.mjs
git commit -m "Add viewer automation state, controls, animations and export"
```

---

### Task 10: Settings dialog, progress and modal state/actions

**Files:**
- Modify: `UI/UISettings.h/.cpp`, `UI/UIProgress.h/.cpp`, `UI/UIModals.h/.cpp`, `UI/UIAutomation.cpp`
- Create: `Tools/UModelMcp/test/live-settings.mjs`

**Interfaces:**
- `UISettingsDialog` public additions: `static UISettingsDialog* GetActive();` set/cleared on all `Show` exit paths; `CUmodelSettings& GetOptions(); const CUmodelSettings& GetOptions() const; OptionsKind GetKind() const; void AutoConfirm() {bConfirmed=true;bDone=true;} void AutoCancel() {bConfirmed=false;bDone=true;}`.
- `UIProgressDialog` public additions: `static UIProgressDialog* GetActive();` (returns `GActiveProgress`), `const char* GetTitle() const`, `GetDescription() const`, `GetCurrentPackage() const`, `int GetCurrentIndex() const`, `GetTotalItems() const`; existing `IsActive()`/`IsCancelled()`.
- `UIModals` header/impl additions: `bool IsAboutOpen(); bool IsErrorOpen(); bool IsPackageScanOpen();`.
- `UI/UIAutomation.cpp` ops:
  - `open_settings`: if already in settings mode return `{scheduled:false,already_open:true}`; call `UIManager::DeferShowOptionsDialog()`; return `{scheduled:true}`.
  - `settings`: requires active settings dialog else error; `action=set` updates `GetOptions()` fields: `export_path`→`Export.SetPath`, `dds` bool→`ExportDdsTexture`, `skel_format`/`static_format` names `psk|md5|gltf|uemodel` or int 0..3→enum, `texture_format` names `tga|tga_uncomp|png` or int 0..2, `mesh_lods`→`ExportMeshLods`, `uncooked`→`SaveUncooked`, `groups`→`SaveGroups`, `no_overwrite`→`DontOverwriteFiles`, `materials`→`ExportMaterials`, `mesh_only`→`ExportMeshOnly`, `compress_uemodel`→`CompressUEModel`, `save_path`→`SavePackages.SetPath`, `keep_structure`→`KeepDirectoryStructure`; returns updated settings snapshot. `confirm`→AutoConfirm, `cancel`→AutoCancel.
  - State additions:
    - `settings` object when active: `{ kind:"full"|"export"|"save", show_export_options, show_save_options, export:{path,dds_texture,skeletal_mesh_format,static_mesh_format,texture_format,mesh_lods,uncooked,groups,dont_overwrite,materials,mesh_only,compress_uemodel}, save_packages:{path,keep_directory_structure} }`, else null.
    - `progress` object when `UIProgressDialog::GetActive()` active: `{ title, description, current_package, current_index, total_items, cancelled }`, else null.
    - `modals`: `{ about: IsAboutOpen(), error: IsErrorOpen(), scan: IsPackageScanOpen(), ue4_version: mode==="ue4_version_modal", ue4_aes: mode==="ue4_aes_modal" }`.
    - Mode resolution: if active progress return `"progress"`; else top screen scope; else `GApplication.IsWindowCreated()? "viewer":"idle"` (startup/browser/settings scopes cover their loops).
  - `quit` behavior verified from modal loops (startup/settings/browser/error): ensure SDL_QUIT ends each loop; progress DrawFrame sets cancelled on SDL_QUIT; main loop sets RequestingQuit on SDL_QUIT. Fix any loop where SDL_QUIT doesn't break/exit.
- Live script `Tools/UModelMcp/test/live-settings.mjs`:
  - Launch fixture viewer (same args as live-viewer); `settings({action:'open'})`; wait_for mode `"settings"`; state.settings non-null/kind `"full"`; `settings({action:'set', export_path:<tempDir>, skel_format:'gltf', texture_format:'png', mesh_only:true})`; assert state.settings reflects; screenshot while settings open returns image; `settings({action:'confirm'})`; wait_for mode `"viewer"`; state.settings null; reopen, set different values, `cancel`; reopen and assert previous confirmed values persisted (dialog copy starts from GSettings after confirm; verify).
  - Test modal quit: launch again with startup dialog, call `settings({action:'open'})`? startup dialog + options modal nested? safer: launch fixture viewer, open settings, call `app_quit`, assert MCP app_quit completes and discovery file disappears/pid gone. (Client may see connection closed; handle in script.)
  - Invalid format/action errors; app_quit cleanup.
- [ ] **Step 1: Write failing live settings script**

Create script; run against Task 9 build: expected FAIL (settings ops/state missing).

- [ ] **Step 2: Implement settings/progress/modals state and actions**

Implement interfaces; ensure active pointers/scopes cleanup; mode resolution; quit fixes.

- [ ] **Step 3: Build and run live settings + all prior live + Node tests**

Build; run all live scripts + Node tests. Expected PASS.

- [ ] **Step 4: Commit**

```bash
git add UI/UISettings.h UI/UISettings.cpp UI/UIProgress.h UI/UIProgress.cpp UI/UIModals.h UI/UIModals.cpp UI/UIAutomation.cpp Tools/UModelMcp/test/live-settings.mjs
git commit -m "Add settings, progress and modal automation state and actions"
```

---

### Task 11: Documentation, OpenCode registration, full verification

**Files:**
- Create: `Tools/UModelMcp/README.md`
- Create: `opencode.json` at repo root
- Test: run full verification suite

**Interfaces:**
- `opencode.json`:
```json
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "ueviewer": {
      "type": "local",
      "command": ["node", "Tools/UModelMcp/server.mjs"],
      "enabled": true
    }
  }
}
```
Verify OpenCode picks up project config (load opencode skill/docs if uncertain; if project config isn't merged, add same entry to user's `C:\Users\Kem\.config\opencode\opencode.json` and document both).
- `README.md`: architecture/non-interference guarantees; discovery file/protocol; env vars `UMODEL_EXE`, `UMODEL_AUTOMATION=0`; launch/attach behavior (single instance, reuse warnings, force_new); all MCP tools/actions/params with concise examples (launch Silver Palace via `-game=sp -aes=keys.json -path=...`, get_state, screenshot, click, viewer camera/animation, browser open/select, settings); how to run Node tests and live smoke scripts; troubleshooting (minimized screenshot error, stale discovery, attached logs); note native file picker dialogs are not automated.

- [ ] **Step 1: Write README and project `opencode.json`**

Create files; check OpenCode config schema against existing user config format (`mcp.<name>.type/command/enabled`).

- [ ] **Step 2: Run full verification suite**

From repo root (PowerShell):
1. `node --test Tools/UModelMcp/test` → all pass.
2. `$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --64` → exit 0, no new warnings.
3. Run live scripts: `live-state.mjs`, `live-screenshot.mjs`, `live-input.mjs`, `live-browser.mjs`, `live-viewer.mjs`, `live-settings.mjs` → all pass; no leftover `umodel-automation.json`; kill no other app processes.
4. CLI regression: `.\umodel_64.exe -version`, `.\umodel_64.exe -help` exit 0; no discovery file created.
5. Build/run existing tests: `build.sh --tests --64` then `.\Tests\tests.exe` → pass (or note if build environment unavailable; run since baseline says works).
6. Static grep: `rg -n "SendInput|mouse_event|keybd_event|SetForegroundWindow|SDL_WarpMouseInWindow|SDL_SetRelativeMouseMode|SDL_ShowCursor|PostMessage" UI/UIAutomation.cpp UI/UIAutomation.h` → no output.
7. Manual check: while app is driven by MCP (launch, click, open browser, screenshot), move/use the real mouse in another app; cursor must not jump/hide and the other app keeps focus.
8. `git status --short` → only intended source/docs/test files; no keys/game binaries/generated PNGs.

- [ ] **Step 3: Commit**

```bash
git status --short
git add Tools/UModelMcp/README.md opencode.json Docs/superpowers/specs/2026-12-19-imgui-mcp-automation-design.md Docs/superpowers/plans/2026-12-19-imgui-mcp-automation.md
git commit -m "Document and register the ImGui UEViewer MCP automation bridge"
```

Ensure no generated artifacts are staged.

---

## Self-review notes

- Spec coverage: Node PNG/bridge/MCP tools (Tasks 1–4); C++ log sink/discovery/HTTP/queue/modes/state/logs/quit (Task 5); native screenshots all screens (Task 6); ImGui input injection/state io/non-interference (Task 7); startup/package browser state/actions (Task 8); viewer/camera/lighting/ViewerUI/animation/export (Task 9); settings/progress/modals/quit (Task 10); docs/OpenCode/full verification (Task 11).
- Interface decisions locked: `BridgeClient.rpc(op, params, { timeoutMs })` supports longer export timeouts; C++ `Pump()` has a re-entrancy guard; progress mode resolved by active progress dialog before screen stack; Node `package_browser` action `open_browser` maps to RPC `open_package_browser`; `settings` action `open` maps to RPC `open_settings`.
- Environment note: Silver Palace is at `C:\Users\Kem\Epic Games\SilverPalaceLauncherEpic\epic\Game\Silver Palace Epic\SilverPalace`; keys may be at repo `keys.json` or temp path; optional viewer smoke must skip gracefully when absent and never commit keys.