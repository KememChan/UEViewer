# Per-game game path and automatic AES key fetching

## Goal

When a user selects a specific game in the UE Viewer startup dialog, remember the selected game folder and optional AES key JSON URL/file for that game, and automatically load those keys when opening the game. For Silver Palace, entering `https://formagGinoo.github.io/silverpalace-keys/global/keys.json` once should make later launches open the game without a separate key download step.

## Constraints

- Classic C++ UEViewer UI (Win32 `UIStartupDialog`), Windows builds only for the network fetch.
- Do not add a Fetch button, status panel, or other extra UI. Keep only the existing startup controls plus the per-game key URL/file field and remembered path behavior.
- Do not hardcode Silver Palace's key URL; the user supplies it once.
- Never commit keys, game files, or generated key caches.
- Command-line `-aes=` remains an explicit override and suppresses automatic fetching.

## Approaches considered

- **Per-game profiles + native WinHTTP fetch (chosen):** store profiles keyed by the selected game override, fetch the configured JSON when the game is opened, parse it with the existing FModel `keys.json` parser, and cache the fetched JSON for offline fallback.
- **Single global key URL:** less code, but changing games overwrites the path/URL and does not match "for each game".
- **External PowerShell downloader:** depends on a shell helper and complicates error handling; native WinHTTP fits the existing Windows application.

## Design

### Startup UI

- Existing "Path to game files" field remains.
- Existing "Override game detection" engine/game selectors remain.
- Add one field under them: AES key JSON URL or local file path (optional).
- No button. When the selected game changes, remember the current path and URL under the previous game and load the newly selected game's remembered path and URL.
- When OK is pressed, save the current path and URL under the selected game.

### Persistence

- Keep `umodel.cfg` compatible; add the current `AesKeyUrl` as a normal string property.
- Store per-game profiles in `umodel_games.cfg` next to `umodel.cfg`/`umodel_64.exe`. Profiles contain `GameId`, `GamePath`, and `AesKeyUrl`.
- Profiles are runtime configuration only and are not committed.

### Automatic key loading

- On startup dialog confirmation, after saving the profile, if a game override is selected and its URL/file is non-empty, fetch/load the keys before scanning/mounting game files.
- Also run the same automatic fetch after command-line parsing when a saved profile exists for the selected/forced game and `-aes=` was not supplied.
- If the source starts with `http://` or `https://`, download the JSON using Windows WinHTTP. If it is not a URL, treat it as a local JSON file.
- Parse the JSON with the existing key parser (`mainKey` and GUID-keyed `dynamicKeys`; legacy hex-key text fallback remains).
- Save successfully fetched JSON to `keys_cache/<safe game tag>.json` next to the executable, with `keys_cache/` ignored by git. If a later network fetch fails, fall back to the cached JSON and log a clear message.
- Fetch failures are logged; the application continues to the existing key prompt/error flow rather than adding new dialogs.
