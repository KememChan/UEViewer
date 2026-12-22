# Per-game game path and automatic AES key fetching

## Goal

When a user selects a specific game directory in the UE Viewer startup dialog, remember the folder, its detected or overridden game, and optional AES key JSON URL/file for that directory, and automatically load those keys when opening it. Saved directories appear in a startup dropdown so the user can switch between games (for example Wuthering Waves and Silver Palace) in one click. For Silver Palace, entering `https://formagGinoo.github.io/silverpalace-keys/global/keys.json` once should make later launches open the game without a separate key download step.

## Constraints

- Classic C++ UEViewer UI (Win32 `UIStartupDialog`), Windows builds only for the network fetch.
- Do not add a Fetch button, status panel, or other extra UI. Keep only the existing startup controls plus the per-game key URL/file field and remembered path behavior.
- Do not hardcode Silver Palace's key URL; the user supplies it once.
- Never commit keys, game files, or generated key caches.
- Command-line `-aes=` remains an explicit override and suppresses automatic fetching.

## Approaches considered

- **Per-directory profiles + automatic layout detection + native WinHTTP fetch (chosen):** store profiles keyed by normalized directory path, auto-detect Wuthering Waves and Silver Palace layouts (with generic UE4/UE5 `Build.version` fallback and a manual override), fetch the configured JSON when that directory is opened, parse it with the existing FModel `keys.json` parser, and cache the fetched JSON per directory for offline fallback.
- **Single global key URL:** less code, but changing games overwrites the path/URL and does not match "for each game".
- **External PowerShell downloader:** depends on a shell helper and complicates error handling; native WinHTTP fits the existing Windows application.

## Design

### Startup UI

- A "Saved Game Directories" dropdown lists remembered directories with their detected game and AES key tooltip. Selecting one saves the current directory profile and switches path, detected/selected game, override state, and AES URL.
- Existing "Game Installation Directory" field remains; changing it loads the matching directory profile (if any) and runs automatic detection.
- A read-only line shows "Auto-detected: <game>" (or "Not detected"). The manual "Override auto-detected game engine" selectors remain for unknown or misdetected directories.
- The AES key JSON URL or local file field is always visible (not only while override is checked) and is saved per directory.
- When OK is pressed, save the current directory profile (path, game ID, override flag, AES URL) and set `GameOverride` from the detected/overridden game.

### Persistence

- Keep `umodel.cfg` compatible; add the current `AesKeyUrl` and `GameOverrideEnabled` flag as normal properties.
- Store per-directory profiles in `umodel_games.cfg` next to `umodel.cfg`/`umodel_64.exe`. Profiles contain `GameId`, `GamePath`, `OverrideGame`, and `AesKeyUrl`; legacy files without `OverrideGame` remain readable.
- Profiles are runtime configuration only and are not committed.

### Automatic key loading

- On startup dialog confirmation, after saving the directory profile, resolve the auto-detected or overridden game and fetch/load the profile URL/file before scanning/mounting game files.
- Also run the same automatic fetch after command-line parsing when a profile exists for the selected directory path (or a legacy profile exists for the selected game) and `-aes=` was not supplied.
- If the source starts with `http://` or `https://`, download the JSON using Windows WinHTTP. If it is not a URL, treat it as a local JSON file.
- Parse the JSON with the existing key parser (`mainKey` and GUID-keyed `dynamicKeys`; legacy hex-key text fallback remains).
- Save successfully fetched JSON to `keys_cache/<safe game tag>_<path hash>.json` next to the executable, with `keys_cache/` ignored by git. If a later network fetch fails, fall back to the cached JSON for that directory (and then a legacy per-game cache) and log a clear message.
- Fetch failures are logged; the application continues to the existing key prompt/error flow rather than adding new dialogs.

### Automatic detection

- Wuthering Waves: `Client/Content/Paks/pakchunk0-WindowsNoEditor.pak`, or `Client/Content/Paks` plus `Wuthering Waves.exe`/`LocalGameResources.json`.
- Silver Palace: canonical `Content/Paks/global.utoc` + `pakchunk0-Project-WindowsClient.utoc`, including when the selected folder is the launcher root containing `SilverPalace/`.
- Generic UE4/UE5: `Engine/Build/Build.version` major/minor version.
- Detection walks a few parent directories so selecting `Client`, `Paks`, or `Content` still identifies the game.
