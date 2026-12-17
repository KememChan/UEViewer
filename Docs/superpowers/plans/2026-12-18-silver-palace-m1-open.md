# Silver Palace M1 (Open) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make classic UEViewer (master) load Silver Palace's AES keys, mount all of its IoStore v7/pak containers with latest-wins patch precedence, and open UE5.4 Zen packages so packages can be listed and their names/imports/exports/classes walked.

**Architecture:** Asset-driven native C++ port. Extend UEViewer's existing key store, IoStore reader, game file scan and UnPackage IoStore loader with only the UE5.4/Silver Palace pieces needed, using CUE4Parse (Apache-2.0, local reference copy at `C:\Users\Kem\AppData\Local\Temp\opencode\cue4\CUE4Parse-master`) as the format oracle. M2 (View) and M3 (Export) get separate plans after M1 probes the real assets.

**Tech Stack:** C++14 (MSVC / Gildor BuildTools), UEViewer classic codebase, AES-256, Oodle, IoStore (utoc/ucas), UE5.4 Zen package format.

**Spec:** `docs/superpowers/specs/2026-12-18-silver-palace-support-design.md`

## Global Constraints

- Target is 64-bit `umodel_64.exe`. Build from repo root: `$env:PATH="C:\BuildTools\bin;$env:PATH"; bash build.sh --64`.
- Game root for verification: `$GAME = "C:\Users\Kem\Epic Games\SilverPalaceLauncherEpic\epic\Game\Silver Palace Epic\SilverPalace"`.
- Key file for verification (never committed to repo):
  `$KEYS = "C:\Users\Kem\AppData\Local\Temp\opencode\silverpalace-keys.json"`;
  download once with `Invoke-WebRequest -UseBasicParsing 'https://raw.githubusercontent.com/formagGinoo/silverpalace-keys/main/global/keys.json' -OutFile $KEYS`.
  It has 1 `mainKey` + 648 `dynamicKeys` = 649 unique keys. In the JSON, GUID strings are FGuid A/B/C/D uint32 hex (e.g. `B7D04593...`), which corresponds to little-endian serialized bytes in .utoc headers.
- Game key facts: 3 utocs in `Content\Paks` (all zero key GUID -> mainKey) + 760 utocs in `Saved\PersistentDownloadDir\Paks` (382 with non-zero key GUIDs -> dynamicKeys) + 1 in `Saved\Paks\BaseResource`. All 760 downloaded utocs have a same-named `.pak` pair. Only `Content\Paks\global.utoc` exists and supplies global names/meta. IoStore toc version is 7; containers are Compressed|Encrypted|Indexed; pak footer is version 11 with 5 compression-method slots (already matches `FPakInfo::Size8a` = 221, master reads 4 methods but ignores the 5th).
- AE5/UE5 package constants: Silver Palace = custom UE5.4; CUE4Parse `EGame.cs` has `GAME_SilverPalace = GAME_UE5_4 + 3`.
- `Ar.ArVer` stays the UE4 file version (522-class) so existing UE4 gates keep working; UE5 version goes in new `Ar.ArVerUE5`. Gate new behavior with `Ar.Game >= GAME_UE5_0` / `Ar.Game == GAME_SilverPalace`.
- Do not change behavior of UE1–UE4 paths outside these gates. Keep C++ style (tabs, `guard()`, `appPrintf`, existing containers).
- Do not commit game files or keys; `git status` after each task should contain only intended source/doc changes.

## Review Focus

- Key file edge cases: BOM/whitespace, quoted keys, optional `0x`, legacy plain-key files, and GUID byte order vs .utoc header (verified by the non-zero-GUID DLC container in Task 3).
- IoStore v7 layout: perfect-hash seeds/overflow arrays before compression blocks, directory index offset, encrypted directory index with GUID-selected key, zero-GUID fallback to mainKey (Task 3).
- Patch precedence: version folders ordered numerically (`1.0.1.2` before `1.0.1.11`), non-`_P` before `_P`, later mounts override earlier duplicates, one bad container must not abort mounting (Task 4).
- UE5.3+ Zen package differences: no UE4 graph data/export bundles, `PublicExportHash` instead of `GlobalImportIndex`, imports resolved through container-header store entries and imported public export hashes, export data base offset = `HeaderSize` (Tasks 5–6).
- Scale: ~764 containers / ~42 GB; mount should complete without crashes, keep package listing unique (latest wins), and log per-container failures cleanly (Task 7).

---

### Task 1: UE5 version scaffolding and Silver Palace game tag

**Files:**
- Create: `Unreal/UE5Version.h`
- Modify: `Unreal/UnCore.h` (EGame enum ~line 395, FArchive ~line 530)
- Modify: `Unreal/GameDatabase.cpp` (GListOfGames UE4 section, `GetEngineName`)

**Interfaces:**
- Consumes: existing `GAME_UE4(x)`, `GAME_ENGINE`, `enum EGame`, `FindGameTag`/`GetGameTag`.
- Produces: `GAME_UE5_BASE = 0x2000000`, `#define GAME_UE5(x) (GAME_UE5_BASE + ((x) << 4))`, `GAME_UE5_0 = GAME_UE5(0)`, `GAME_SilverPalace = GAME_UE5(4) + 3`; `FArchive::ArVerUE5` (`int`, default 0, copied in `SetupFrom`); `enum EUnrealEngineObjectUE5Version` (INITIAL_VERSION=1000 through IMPORT_TYPE_HIERARCHIES=1018, in CUE4Parse order); `enum EZenPackageVersion { Initial=0, DataResourceTable, ImportedPackageNames, ExportDependencies, InlineBulkDataSection, LatestPlusOne, Latest = LatestPlusOne - 1 }`; game switch tag `sp` mapped to `GAME_SilverPalace`.

- [ ] **Step 1: Verification check (fails now)**

Run: `$env:PATH="C:\BuildTools\bin;$env:PATH"; bash build.sh --64; .\umodel_64.exe -taglist | Select-String -Pattern 'Silver Palace'`
Expected before change: no output (tag missing).

- [ ] **Step 2: Implement UE5 version header and game enum**

Create `Unreal/UE5Version.h` with the two enums from CUE4Parse (`ObjectVersion.cs` for EUnrealEngineObjectUE5Version, `FZenPackageSummary.cs` for EZenPackageVersion). In `UnCore.h` add the GAME_UE5 macros and enum values, add `ArVerUE5` to FArchive. In `GameDatabase.cpp` add `G("Silver Palace", sp, GAME_SilverPalace)` in the games table, `case GAME_UE5_BASE: return "Unreal engine 5";` in `GetEngineName`, and ensure `-game=sp` resolves via `FindGameTag`.

- [ ] **Step 3: Verification check (passes)**

Run: `.\umodel_64.exe -taglist | Select-String -Pattern 'Silver Palace'` and `.\umodel_64.exe -game=sp -version`
Expected: tag line shows `sp  Silver Palace`; version output prints with no `unknown game tag`.

- [ ] **Step 4: Commit**

```bash
git add Unreal/UE5Version.h Unreal/UnCore.h Unreal/GameDatabase.cpp
git commit -m "Add UE5 version space and Silver Palace game tag"
```

---

### Task 2: GUID-aware AES keys and FModel keys.json loader

**Files:**
- Modify: `Unreal/UnCore.h` (near `extern TArray<FString> GAesKeys;`, ~line 2728)
- Modify: `Unreal/UnCoreCompression.cpp` (near `GAesKeys`, ~line 563)
- Modify: `UmodelTool/Main.cpp` (`LoadAesKeysFromJson`, `AutoLoadAesKeys`)

**Interfaces:**
- Consumes: `FGuid` serialization (`A,B,C,D` int32 LE on disk), `CheckHexAesKey(FString&)` in Main.cpp, `GAesKeys`.
- Produces (in UnCore.h/.cpp):
  - `struct FAesDynamicKey { FGuid Guid; FString Key; };`
  - `extern FString GAesMainKey;`
  - `extern TArray<FAesDynamicKey> GAesDynamicKeys;`
  - `const FString* FindAesKeyForGuid(const FGuid& Guid);` — non-zero Guid: returns matched dynamic key or NULL; zero Guid: returns `&GAesMainKey` if non-empty, else `&GAesKeys[0]` if any, else NULL.
- Loader behavior: keys.json parser recognizes FModel schema: `mainKey` (string, optional `0x`, 64 hex) stored in `GAesMainKey` and added to `GAesKeys`; `dynamicKeys` array objects with `guid` (32 hex -> FGuid A=first 8 hex, B=next 8, C=next 8, D=last 8, plain big-endian numeric parse per field) and `key` (optional `0x` + 64 hex) added to `GAesDynamicKeys` and to `GAesKeys` (dedup by key). Legacy hex/plain lists still work. Log line becomes `Loaded %d AES key(s) from %s (%d GUID-keyed)\n`. `AutoLoadAesKeys` also tries `<GamePath>/Content/Paks/keys.json`.

- [ ] **Step 1: Verification check (fails now)**

Run: `.\umodel_64.exe -aes=$KEYS -version`
Expected before change: `Loaded 649 AES key(s) from ...` with no GUID-keyed count.

- [ ] **Step 2: Implement key store and parser**

Add types/functions in UnCore.h/.cpp. Update `LoadAesKeysFromJson` to parse the FModel schema (and retain legacy scanning), update the log line, and add the Content/Paks candidate in `AutoLoadAesKeys`. Key strings passed to `appDecryptAES` stay in the existing binary-string format produced by `CheckHexAesKey` (32 raw bytes).

- [ ] **Step 3: Verification check (passes)**

Run: `.\umodel_64.exe -aes=$KEYS -version`
Expected: `Loaded 649 AES key(s) from ... (648 GUID-keyed)`.
Also run legacy check: `Set-Content "$env:TEMP\onekey.txt" '0x3389B9E5E78537D4E1F2A5955DDB390DE62A20AF5AED733E52B1FC7C93E2F6BA'; .\umodel_64.exe "-aes=@$env:TEMP\onekey.txt" -version`
Expected: `Loaded 1 AES key(s)`.

- [ ] **Step 4: Commit**

```bash
git add Unreal/UnCore.h Unreal/UnCoreCompression.cpp UmodelTool/Main.cpp
git commit -m "Load FModel GUID-keyed AES keys for Silver Palace"
```

---

### Task 3: IoStore v7 parsing and GUID key selection

**Files:**
- Modify: `Unreal/FileSystem/IOStoreFileSystem.cpp` (`EIoStoreTocVersion`, `FIoStoreTocHeader`, `FIoStoreTocResource::Read`, `FIOStoreFileSystem::AttachReader`)
- Modify: `Unreal/FileSystem/IOStoreFileSystem.h` if new members are needed

**Interfaces:**
- Consumes: `FindAesKeyForGuid` (Task 2), existing `appDecryptAES`, `FIoStoreTocHeader`, `FIOStoreFileSystem::PakEncryptionKey`.
- Produces: v7-capable `FIoStoreTocHeader` (sizeof == 144) and `FIoStoreTocResource::Read(FArchive& Ar, FString& PakEncryptionKey)` which sets `PakEncryptionKey` from `Header.EncryptionKeyGuid` when a match exists (zero GUID -> mainKey) and decrypts the directory index with it. Header fields: `ContainerFlags; uint8 EncryptionMethod; uint8 Reserved4[2]; uint32 TocChunkPerfectHashSeedsCount; uint64 PartitionSize; uint32 TocChunksWithoutPerfectHashCount; uint32 Reserved7; uint64 Reserved8[5];`.

- [ ] **Step 1: Verification check (fails now)**

Run: `.\umodel_64.exe -game=sp -aes=$KEYS -path="$GAME\Content\Paks" -list`
Expected before change: no valid package listing / unsupported format for v7 utocs.
Also run against a non-zero-GUID DLC folder:
`.\umodel_64.exe -game=sp -aes=$KEYS -path="$GAME\Saved\PersistentDownloadDir\Paks\DLC-1.0.0.1-ChineseTW-001" -list`
Expected before: key/format failure.

- [ ] **Step 2: Implement IoStore v7**

Add enum values `PerfectHash=4`, `PerfectHashWithOverflow=5`, `OnDemandMetaData=6`, `RemovedOnDemandMetaData=7`, `Latest = RemovedOnDemandMetaData`. Update header struct layout/normalization for old versions. In `FIoStoreTocResource::Read`: after chunk offsets, if version >= 5 read `ChunkPerfectHashSeeds[TocChunkPerfectHashSeedsCount]` then `ChunkIndicesWithoutPerfectHash[TocChunksWithoutPerfectHashCount]` (version==4: seeds only); then compression blocks, method names, signature skip, directory index (per CUE4Parse `FIoStoreTocResource`). Resolve `PakEncryptionKey` via `FindAesKeyForGuid(Header.EncryptionKeyGuid)` right after header read when helper returns non-NULL.

- [ ] **Step 3: Verification check (passes)**

Run the Content/Paks command above.
Expected: `global.utoc`, `pakchunk0-Project-WindowsClient.utoc`, `pakchunk0-BaseTableData-WindowsClient.utoc` load; package list prints non-empty paths (e.g. contains `/Game/`), no `unsupported format` message.
Run the DLC folder command above.
Expected: container loads and lists packages with no AES/key warning (proves FModel GUID byte order + dynamic key lookup).

- [ ] **Step 4: Commit**

```bash
git add Unreal/FileSystem/IOStoreFileSystem.cpp Unreal/FileSystem/IOStoreFileSystem.h
git commit -m "Support IoStore v7 headers and GUID-selected AES keys"
```

---

### Task 4: Silver Palace container discovery, latest-wins ordering, pak GUID keys

**Files:**
- Modify: `Unreal/FileSystem/GameFileSystem.cpp` (ScanGameDirectory / appSetRootDirectory)
- Modify: `Unreal/FileSystem/UnArchivePak.cpp` (`FPakVFS::AttachReader`, `DecryptPakIndex`)

**Interfaces:**
- Consumes: `FindAesKeyForGuid` (Task 2), `RegisterGameFile`, `FIOStoreFileSystem::LoadGlobalContainer`.
- Produces:
  - `static bool IsSilverPalaceLayout(const char* root);` (true when e.g. `root/Saved/PersistentDownloadDir/Paks` or `root/Content/Paks/global.utoc` + `Saved/Paks` layout exists).
  - `static void ScanSilverPalaceContainers(const char* root);` — gathers `.pak` containers under `Content/Paks`, `Saved/Paks`, `Saved/PersistentDownloadDir/Paks` (recursively) and `Plugins/**` (recursively), sorts ascending by precedence and calls `RegisterGameFile`. Precedence key: group (0 Content/Paks, 1 Saved/Paks, 2 Saved/PersistentDownloadDir/Paks, 3 Plugins); version tuple parsed from folder name (`Normal-1.0.0.10-001`, `Base-1.0.1.11-...`, `DLC-1.0.1.9-Text-001`, `Audio-1.0.0.20-English-001`) compared as numeric components (not strings); non-`_P` before `_P`; patch number parsed from `_NN_P` ascending; then case-insensitive relative path. Later registrations therefore override earlier duplicates. If the given root lacks the standard subfolders, fall back to scanning that root recursively.
  - In `appSetRootDirectory`: when `GForceGame == GAME_UNKNOWN` and `IsSilverPalaceLayout(dir)`, set `GForceGame = GAME_SilverPalace`; when `GForceGame == GAME_SilverPalace`, call `ScanSilverPalaceContainers` instead of `ScanGameDirectory`.
  - In `FPakVFS::AttachReader`: after reading `FPakInfo`, if `FindAesKeyForGuid(info.EncryptionKeyGuid)` returns a key, set `PakEncryptionKey` to it; `DecryptPakIndex` tries `PakEncryptionKey` first, then remaining `GAesKeys` on failure.

- [ ] **Step 1: Verification check (fails now)**

Run: `.\umodel_64.exe -game=sp -aes=$KEYS -path="$GAME" -list | Select-Object -First 40`
Expected before change: only top-level scan / few or no packages.

- [ ] **Step 2: Implement discovery, ordering and pak key GUID**

Implement helpers above. Ensure recursive scanning is not applied to unrelated non-SP games, and container failures are logged per file without aborting the rest. In `DecryptPakIndex` prefer the GUID-matched key but keep the existing brute-force fallback.

- [ ] **Step 3: Verification check (passes)**

Run: `$out = .\umodel_64.exe -game=sp -aes=$KEYS -path="$GAME" -list; $out | Select-String -Pattern 'WARNING: The provided encryption key|unsupported format|has no index'`
Expected: no matches (containers mount without errors). Package list count is large; `Found` summary mentions thousands of game files. Re-run the same command without `-game=sp` and confirm auto-detection still produces the same listing.

- [ ] **Step 4: Commit**

```bash
git add Unreal/FileSystem/GameFileSystem.cpp Unreal/FileSystem/UnArchivePak.cpp
git commit -m "Mount all Silver Palace containers with patch precedence"
```

---

### Task 5: Zen package header, versioning info, name map and export map

**Files:**
- Modify: `Unreal/UnrealPackage/UnPackage4.cpp` (`FPackageSummary` area, `UnPackage::LoadPackageIoStore`, `LoadExportTableIoStore`)
- Modify: `Unreal/UnrealPackage/UnPackage.h` (members `TArray<uint64> ExportPublicHashes;`, `TArray<uint64> ImportedPublicExportHashes;`, helper declaration)

**Interfaces:**
- Consumes: `ArVerUE5` (Task 1), `EZenPackageVersion`, `EUnrealEngineObjectUE5Version`, existing `LoadNameTableIoStore`/`SerializeFNameSerializedView`, `FExportMapEntry` (72 bytes; field at offset 56 is `PublicExportHash` in UE5), `FObjectExport`, `NameTable`.
- Produces:
  - `struct FZenPackageSummary` (bHasVersioningInfo, HeaderSize, Name, PackageFlags, CookedHeaderSize, ImportedPublicExportHashesOffset, ImportMapOffset, ExportMapOffset, ExportBundleEntriesOffset, and UE5.3+ DependencyBundleHeadersOffset/DependencyBundleEntriesOffset/ImportedPackageNamesOffset).
  - `struct FZenPackageVersioningInfo` (ZenVersion, FileVersionUE4, FileVersionUE5, LicenseeVersion, CustomVersionContainer).
  - `void UnPackage::LoadNameTableZen(const byte* Data, int DataSize, int& OutConsumed);` (name batch: int32 count; if 0 done; skip uint32 numStringBytes + uint64 hashVersion + count*8 hashes; read count serialized names with 2-byte header, UTF-8 path supported and UTF-16 aligned handled or logged).
  - UE5 branch in `LoadPackageIoStore`: reads Zen summary + versioning info if `bHasVersioningInfo != 0` (sets `ArVer`=FileVersionUE4, `ArVerUE5`=FileVersionUE5, `ArLicenseeVer`=LicenseeVersion, copies custom versions into `Summary.CustomVersionContainer`), cell offsets if `ArVerUE5 >= 1000+VERSE_CELLS` (1015), name batch at current position (reads full header `HeaderSize` bytes then parses at that offset), then tables from header offsets: imported hashes at `ImportedPublicExportHashesOffset` (count = (ImportMapOffset-ImportedPublicExportHashesOffset)/8), import map at `ImportMapOffset` (count = (ExportMapOffset-ImportMapOffset)/8), export map at `ExportMapOffset` (count = (CellImportMapOffset-ExportMapOffset)/sizeof(FExportMapEntry), cell import offset = ExportBundleEntriesOffset if version < VERSE_CELLS), filling `Summary.NameCount/ImportCount/ExportCount`, `ImportedPublicExportHashes`, `ExportPublicHashes`.
  - UE5 branch in `LoadExportTableIoStore`: no bundle loop; for i in 0..ExportCount-1 fill `SerialOffset=CookedSerialOffset`, `SerialSize`, `ObjectName`, `ClassName_IO=FindScriptEntryName(ClassIndex)`, `RealSerialOffset = PackageHeaderSize + CookedSerialOffset`, `PackageIndex=OuterIndex.Value+1`, `ExportPublicHashes[i]=E.GlobalImportIndex.Value` (PublicExportHash slot). UE5 calls pass `PackageHeaderSize = Sum.HeaderSize`.

- [ ] **Step 1: Verification check (fails now)**

Pick a sample path from Task 4's listing:
`$pkg = (.\umodel_64.exe -game=sp -aes=$KEYS -path="$GAME" -list | Select-String '/Game/' | Select-Object -First 1).Line.Trim()`
Run: `.\umodel_64.exe -game=sp -aes=$KEYS -path="$GAME" -pkginfo $pkg`
Expected before change: unpack/parse failure (UE4 package summary mismatch) or empty package info.

- [ ] **Step 2: Implement Zen summary/versioning/name/export parsing**

Add structures and the UE5 branches keeping the UE4 IoStore path untouched. `bIsUnversioned` for Zen without versioning info: default Silver Palace to UE5.4 constants instead of erroring.

- [ ] **Step 3: Verification check (passes)**

Run the `-pkginfo` command from Step 1.
Expected: package info prints NameCount > 0, ExportCount > 0, ImportCount matches header, no "Wrong package tag" / "unsupported" errors. Repeat with one package from the DLC folder to cover non-zero-GUID container path.

- [ ] **Step 4: Commit**

```bash
git add Unreal/UnrealPackage/UnPackage4.cpp Unreal/UnrealPackage/UnPackage.h
git commit -m "Read UE5 Zen package headers for Silver Palace"
```

---

### Task 6: Container header store entries and UE5 public-export-hash import resolution

**Files:**
- Modify: `Unreal/FileSystem/IOStoreFileSystem.cpp` (register container header store entries during `AttachReader`)
- Modify: `Unreal/FileSystem/IOStoreFileSystem.h` (declare lookup API)
- Modify: `Unreal/UnrealPackage/UnPackage4.cpp` (`LoadImportTableIoStore` UE5 path / new helper)

**Interfaces:**
- Consumes: `EIoChunkType::ContainerHeader`, `CreateReader(int chunkIndex)`, `FPackageId`, `FindPackageById`, `FindScriptEntryName`, `UnPackage::ImportedPublicExportHashes`, `ExportPublicHashes` (Task 5), `ImportHelper` / `FObjectImport`.
- Produces (IOStoreFileSystem.h/.cpp):
  - `void RegisterPackageImports(FPackageId PackageId, const TArray<FPackageId>& ImportedPackages);`
  - `const TArray<FPackageId>* FindPackageImports(FPackageId PackageId);` (last registered wins)
  - `FPackageId FindPackageIdForFile(const CGameFileInfo* File);`
  - In `AttachReader`: before `ChunkIds.Empty()` capture the `ContainerHeader` chunk index (if any); after directory registration parse that chunk (signature `0x496f436e`, version, container id, aligned package arrays for version 7 / classic arrays for lower versions: packageIds array, storeEntries; each `FFilePackageStoreEntry` for version >= NoExportInfo(3) is CArrayView<FPackageId> imported packages + 8-byte shader-hash view skip) and register each package's imports.
- UE5 import resolution in UnPackage4: in `LoadPackageIoStore` get `SelfId = FindPackageIdForFile(FileInfo)`, `ImportedIds = FindPackageImports(SelfId)`, build package file list via `FindPackageById` (missing ones counted, not fatal). For each import map entry in `LoadImportTableIoStore`: null skip; ScriptImport same as master (`FindScriptEntryName`); PackageImport decode `packageIndex = (Value & ((1ULL<<62)-1)) >> 32`, `hashIndex = (uint32)Value`, `exportHash = ImportedPublicExportHashes[hashIndex]`; find file = ImportedIds[packageIndex] -> `FindPackageById` -> load package silently -> find export whose `ExportPublicHashes[j] == exportHash`; fill `Imp.ObjectName`, `Imp.ClassName` (target export class), `Imp.PackageIndex = -GetPackageImportIndex(pkgIndex) - 1` like existing helper; unresolved increments `CImportTableErrorStats.MissedImports` / leaves import empty.

- [ ] **Step 1: Verification check (fails now)**

Run `.\umodel_64.exe -game=sp -aes=$KEYS -path="$GAME" -pkginfo $pkg` and `.\umodel_64.exe -game=sp -aes=$KEYS -path="$GAME" -list $pkg`.
Expected before change: UE5 package imports are unresolved (missed imports warning / class names empty or None).

- [ ] **Step 2: Implement container header import map and UE5 import resolution**

Parse container headers and register imports as above; add UE5 import helper and call it from `LoadPackageIoStore` instead of `LoadGraphData` when UE5. Ensure duplicate package ID registrations from later containers override earlier ones.

- [ ] **Step 3: Verification check (passes)**

Run both Step 1 commands plus the DLC package variant.
Expected: `-pkginfo` reports resolved imports with no `missed ... imports` warning for a typical package (or at most missing packages outside mounted content); `-list <pkg>` shows object names with real class names (e.g. `StaticMesh`, `Texture2D`, `Material`), not empty/None for classes.

- [ ] **Step 4: Commit**

```bash
git add Unreal/FileSystem/IOStoreFileSystem.cpp Unreal/FileSystem/IOStoreFileSystem.h Unreal/UnrealPackage/UnPackage4.cpp
git commit -m "Resolve UE5 Zen package imports via container headers"
```

---

### Task 7: Keys helper, usage docs and M1 end-to-end verification

**Files:**
- Create: `Tools/fetch-silverpalace-keys.ps1`
- Modify: `README.md` (short Silver Palace usage section)

**Interfaces:**
- Consumes: all previous tasks; keys endpoint `https://raw.githubusercontent.com/formagGinoo/silverpalace-keys/main/global/keys.json` (and `.../cn/keys.json` mentioned in docs).
- Produces: script downloads a keys endpoint to `keys.json` in cwd (or `-OutFile`); README documents `-game=sp -aes=keys.json -path=<SilverPalace root>` and notes keys are not committed/rotate.

- [ ] **Step 1: Write the helper script and README section**

Script parameters: `-OutFile` default `keys.json`, `-Cn` switch selecting `cn/keys.json`; downloads with `Invoke-WebRequest` and prints the saved path. README section: 4–6 lines stating UE5.4/WIP status, game path example, keys fetch command, and that M1 is Open (browse/inspect) with View/Export following.

- [ ] **Step 2: Full M1 acceptance run**

Run:
`$out = .\umodel_64.exe -game=sp -aes=$KEYS -path="$GAME" -list; $bad = $out | Select-String -Pattern 'WARNING: The provided encryption key|unsupported format|has no index|Wrong package tag'; $bad`
Expected: no bad lines; list is large; wall time acceptable (note seconds).
Then pick one package from the newest version folder and one from `Content\Paks`; run `-pkginfo` and `-list <pkg>` on both; expect valid counts/classes. Confirm `git status` has no `keys.json`, no game files; only intended source/doc changes.

- [ ] **Step 3: Commit**

```bash
git add Tools/fetch-silverpalace-keys.ps1 README.md
git commit -m "Document Silver Palace keys and M1 usage"
```

---

## Out of scope for this plan

- M2 (View: UE5.4/Silver Palace static mesh, skeletal mesh, texture, material, animation parsing + viewer) and M3 (Export) are planned in separate follow-up plans after M1 and asset probing, per the design doc.
- Classic `FPackageFileSummary::Serialize4` support for legacy -8/-9 loose `.uasset` files is deferred until probing confirms Silver Palace ships any: its IoStore packages use Zen summaries (`FZenPackageSummary` + `FZenPackageVersioningInfo`), which carry the UE5/custom versions needed by M2/M3.
