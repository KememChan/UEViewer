# Per-game path and automatic AES key fetching Implementation Plan

> **Status:** implemented in this session.

**Goal:** Remember a game folder and optional AES key JSON URL/file per selected game, and automatically fetch/load the keys when opening that game.

**Architecture:** Extend the existing `CStartupSettings` with a per-game profile list stored in `umodel_games.cfg`. Add a small Windows WinHTTP/key-source module that uses the existing FModel `keys.json` parser and caches downloaded JSON. Wire the startup dialog to remember/restore path+URL per game and call the automatic fetch before game mounting.

**Tech Stack:** C++14, classic Win32 `UIStartupDialog`, WinHTTP, existing `LoadAesKeysFromJson` parser.

**Spec:** `Docs/superpowers/specs/2026-12-18-per-game-aes-key-profiles-design.md`

## Global Constraints

- No Fetch button, status panel, or extra auto-fetch UI; only the optional AES key URL/file field is added.
- Keys/game payloads/key caches must never be committed.
- Explicit `-aes=` CLI option suppresses automatic fetching.
- Keep `umodel.cfg` backward-compatible; profiles live in `umodel_games.cfg`.

---

### Task 1: Per-game profile persistence

**Files:** `UmodelTool/UmodelSettings.h`, `UmodelTool/UmodelSettings.cpp`

- [x] Add `CGameProfile { int GameId; FString GamePath; FString AesKeyUrl; }`.
- [x] Add `FString AesKeyUrl` and `TArray<CGameProfile> GameProfiles` to `CStartupSettings`; serialize `AesKeyUrl` in `umodel.cfg`.
- [x] Add `FindGameProfile(int GameId)`, `SetGameProfile(int GameId, const char* GamePath, const char* AesKeyUrl)`.
- [x] Load/save profiles in `CUmodelSettings::Load()` / `Save()` using `umodel_games.cfg` next to `umodel.cfg`.
- [x] Ensure `Reset()` clears profiles and the active URL.

### Task 2: AES JSON text parser and automatic fetch module

**Files:** `UmodelTool/GameKeys.h`, `UmodelTool/GameKeys.cpp`, `UmodelTool/Main.cpp`

- [x] Split `LoadAesKeysFromJson` into a file wrapper and exported `LoadAesKeysFromJsonText(const char* buffer, const char* sourceName, FString* OutPrimaryKey, int* OutKeyCount, int* OutDynamicCount)`; expose both via `GameKeys.h`.
- [x] Implement WinHTTP GET download for `http://`/`https://` URLs with timeout/status/size checks.
- [x] Implement `FetchAndLoadGameAesKeys(int GameId, const char* Source, FString& OutStatus)`:
  - local non-URL path -> existing file loader;
  - URL -> download, parse via `LoadAesKeysFromJsonText`, cache to `keys_cache/<game-tag>.json` next to the executable;
  - network failure -> load cached JSON if present; otherwise report error.
- [x] Implement `GetGameKeyCachePath(int GameId, char* OutBuf, int BufSize)`.

### Task 3: Startup dialog remembers path/URL per selected game

**Files:** `UI/FileControls.h`, `UI/FileControls.cpp`, `UmodelTool/StartupDialog.h`, `UmodelTool/StartupDialog.cpp`

- [x] Add `UIFilePathEditor::SetPath(const char*)` to refresh the edit control after programmatic changes.
- [x] Add an optional "AES key JSON URL or file" text field under the override-game group; no button/status widget.
- [x] Track `CurrentProfileGame`; when the game combo changes, save current path/URL to the old game profile and load the new game's remembered path/URL (clearing URL if new game has no profile, keeping path as a starting point).
- [x] On dialog confirmation, save the current path/URL under the selected override game (when override is checked).
- [x] Load the saved profile for `Opt.GameOverride` before creating controls so reopening the app pre-populates that game's path/URL.

### Task 4: Automatic fetch on game open, ignore cache, verification

**Files:** `UmodelTool/Main.cpp`, `.gitignore`

- [x] After command-line parsing/settings apply and before mounting game files, if `!GExplicitAesKeys` and the selected/saved game profile has an AES key URL, call `FetchAndLoadGameAesKeys` and log the result.
- [x] Add `keys_cache/` to `.gitignore`.
- [x] Build with `bash build.sh --64`.
- [x] Verify:
  - profile file load/save and remembered path/URL via temp config;
  - local JSON source loads and caches through the fetch path;
  - real Silver Palace URL fetch works (or local HTTP server as deterministic test), and cache fallback works offline;
  - explicit `-aes=` still suppresses fetch;
  - no extra Fetch button/status UI exists.
- [x] Update this plan/verification notes and commit.

## Verification log (2026-12-18)

- **Build:** `bash build.sh --64` exited successfully (`Linking umodel_64.exe`, `Distribution ready in dist/`).
- **Auto-fetch + real mount (temp copy of the built exe, profile `GameId=33554499` with local HTTP URL):**
  - log: `Loaded 649 AES key(s) from http://127.0.0.1:8766/keys.json (648 GUID-keyed)`
  - log: `Fetched 649 AES key(s) from http://127.0.0.1:8766/keys.json (cached)`
  - `Mounting 782 Silver Palace container(s)` succeeded and `-list '*M_NewHair.uasset*'` found the package.
  - cache written as `keys_cache/sp.json` (94069 bytes).
- **Offline cache fallback:** after stopping the local server, the same profile loaded `keys_cache/sp.json` and logged `Using 649 cached AES key(s) for sp (fetch failed: WinHTTP request failed (12029))`.
- **Offline without cache:** logged `WARNING: Unable to fetch AES keys from http://127.0.0.1:8766/keys.json: WinHTTP request failed (12029)` and continued to the normal package failure path.
- **Local file source:** profile `AesKeyUrl=C:/Users/Kem/AppData/Local/Temp/opencode/silverpalace-keys.json` logged `Loaded 649 AES key(s) from ...` and `Loaded 649 AES key(s) for game sp`.
- **Explicit `-aes=` override:** passing `-aes=<local keys.json>` loaded the explicit file and did not fetch the profile URL or create a cache.
- **Real URL:** profile `AesKeyUrl=https://formagGinoo.github.io/silverpalace-keys/global/keys.json` fetched and cached successfully (`Fetched 649 AES key(s) ... (cached)`).
- **Persistence:** `umodel_games.cfg` retained `GameId`, `GamePath`, and `AesKeyUrl` after app runs; `umodel.cfg` contains `AesKeyUrl = ""`; `umodel_games.cfg` and `keys_cache/` are gitignored.
- **UI smoke:** startup dialog opened with saved profile pre-populated: path edit `C:\Remembered\Game\Path`, URL edit `https://example.com/remembered-keys.json`, engine/game combos `Unreal engine 5` / `Silver Palace`. Only the `AES key JSON URL:` edit row was added; no Fetch button or status widget exists.
- **UI OK-save regression fixed (2026-12-19):** the first implementation read the edit controls after `ShowModal()` returned, when the child windows had already been destroyed; this overwrote `GamePath`/`AesKeyUrl` with empty strings and saved an empty profile. Control synchronization now happens in `UIStartupDialog::CanCloseDialog(false)` before the dialog closes. Automated UI test set the path/URL edits, clicked OK, and confirmed both values were saved to `umodel_games.cfg` and `umodel.cfg`. Typed URLs are also kept when switching to a game without an existing profile.

## Extension (2026-12-22): saved directories + automatic detection

- [x] Store profiles keyed by normalized directory path (`GameProfilePathEquals`), with `GameId`, `OverrideGame`, and `AesKeyUrl`; preserve legacy `umodel_games.cfg` profiles and migrate parent/child path aliases.
- [x] Add `appDetectGameFromDirectory`/`GetGameDisplayName`: Wuthering Waves (`Client/Content/Paks/pakchunk0-WindowsNoEditor.pak` or `Client/Content/Paks` + game marker) and Silver Palace (`Content/Paks/global.utoc` + `pakchunk0-Project-WindowsClient.utoc`, including launcher root with `SilverPalace/` child), with generic UE4/UE5 `Engine/Build/Build.version` fallback and parent-directory walking.
- [x] Startup UI: saved-directory dropdown with per-profile game/AES tooltip, visible auto-detected game label, always-visible AES URL field, auto-detection without override, and profile save/restore on switch/confirm.
- [x] Main key loading: resolve directory profile's detected/overridden game and AES URL before scanning; fall back to legacy per-game profile and per-directory URL cache `keys_cache/<tag>_<pathhash>.json` with legacy cache fallback; explicit `-aes=` still suppresses auto-fetch.
- [x] MCP `startup`: expose `detected_game(_name)`, `selected_game_name`, `saved_directories`, add `select_saved` action (path or index), and apply explicit fields after path-triggered profile loading.
- [x] Tests: C++ detection + directory profile tests; Node MCP forwarding/validation tests; live-browser auto-detect/state checks.
- [x] Configure local ignored configs with Wuthering Waves and Silver Palace saved profiles and verify switching/persistence/caching.

### Verification log (2026-12-22)

- **Build:** app and tests built (root and `dist\umodel_64.exe` hashes matched).
- **C++:** `Tests\tests.exe` -> `1206 checks, 0 failure(s)`.
- **Python:** `26 tests OK`.
- **Node:** `12 pass, 0 fail`.
- **Live smokes:** `live-browser`, `live-input`, `live-screenshot`, `live-settings`, `live-state`, `live-viewer` all passed.
- **Saved directory probe:** startup listed both configured directories; selecting Wuthering Waves auto-detected `Wuthering Waves` with its URL and no override; after confirm and fresh launch the directory persisted, and selecting Silver Palace by saved index restored `Silver Palace` detection/URL.
- **Key fetch/cache:** WuWa URL fetched to `keys_cache/wuwa_7BCA6BA6.json` (94082 bytes); Silver Palace URL fetched to `keys_cache/sp_61CA615F.json` (100014 bytes) while Silver Palace mounted 850 containers.
