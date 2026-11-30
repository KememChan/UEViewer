# Development and Baseline Commands

This document records the repeatable build, run and verification commands for
UE Viewer (UModel), plus the baseline captured on 2026-11-30.

## Repository layout notes

- The application project is `UmodelTool/umodel.project`; `build.sh` builds it
  by default.
- Small standalone tools (for example `Tools/TypeInfo`) have their own
  `*.project` file and a `build.sh` that sources the top-level `build.sh`.
- Unit and fixture tests live in `Tests/` (see `Tests/README.md`).
- A stale `umodel.exe` from the upstream history is still tracked even though
  it is a build output; it is the only tracked build artifact left.
  Untracking it requires a dedicated `git rm --cached umodel.exe` commit,
  which the stabilization agent is not allowed to stage. Do not add new
  binaries; `.gitignore` already covers `umodel*_*.exe`, `*.pdb`, `dist/`
  and `obj/`.

## Windows x64 build

The canonical command (PowerShell) is:

```powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH
& 'C:\BuildTools\bin\bash.exe' build.sh --64
```

`build.sh` regenerates `obj/umodel-vc-win64.mak` with `Tools/genmake`, invokes
jom/nmake, and then copies the executable and runtime DLLs into `dist/`.
The build exits non-zero on any compile or link failure.

A clean build is obtained by removing the object directory first:

```powershell
Remove-Item -Recurse -Force obj\umodel-win64
```

`obj/`, `dist/` and the generated `*.exe`/`*.pdb` files are build outputs and
must not be committed.

### Save a build log

```powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH
& 'C:\BuildTools\bin\bash.exe' build.sh --64 *> baseline-build.log
```

A reference log from the baseline below is stored in
`Docs/ai/baseline-build-2026-11-30.log`.

## Linux build

On a Linux host with GCC/g++, GNU make, Perl and the OpenGL, zlib and libpng
development headers installed:

```bash
./build.sh
```

The script detects `linux64` automatically. Windows-only UI code is excluded by
`UmodelTool/umodel.project`. A Linux build is currently only verified manually;
see the "Known baseline gaps" section.

## Smoke tests

After every build, run the two non-interactive commands:

```powershell
& .\umodel_64.exe -version
& .\umodel_64.exe -help
```

Both must exit with status 0 and print the version banner / usage text. They do
not require a game installation. Note that the program loads `keys.json` from the
working directory and prints only the key count, never key material.

## Unit and fixture tests

```powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH
& 'C:\BuildTools\bin\bash.exe' build.sh --tests --64
& .\Tests\tests.exe
```

Linux:

```bash
./build.sh --tests
./Tests/tests
```

`build.sh --tests` forwards the remaining options (for example `--64`) to
`Tests/build.sh`. The test executable is self-contained: it uses synthetic
fixtures in `Tests/fixtures/` only, never commercial game assets. Exit code 0
means all tests passed; a failing check prints `FAIL:` and exits with code 1.
Fixtures are regenerated with `python Tests/tools/gen_fixtures.py`.

A sanitizer build of the tests is available on both platforms. Linux uses
ASan+UBSan:

```bash
./build.sh --tests --sanitize
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ./Tests/tests
```

Windows x64 uses MSVC AddressSanitizer (UBSan is not available in MSVC):

```powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH
& 'C:\BuildTools\bin\bash.exe' build.sh --tests --sanitize --64
# The ASan runtime DLL lives in the MSVC bin directory.
$env:PATH='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\<version>\bin\Hostx64\x64;'+$env:PATH
$env:ASAN_OPTIONS='detect_leaks=0'
.\Tests\tests.exe
```

MSVC has no UBSan runtime. On Windows, a UBSan-equivalent run is possible
with MinGW-w64 GCC 15 in trap mode, which emits `ud2` and needs no libubsan
DLL. It is not wired into `build.sh` because the genmake `TARGET=mingw32`
path still emits the obsolete `-mno-cygwin` flag and assumes system libraries.
The verified recipe is:

1. Generate the makefile from `Tests/`:
   `../Tools/genmake tests.project TARGET=mingw32 > ../obj/tests-mingw-w64.mak`.
2. In the makefile, remove `-mno-cygwin`, add
   `-fsanitize=undefined -fsanitize-trap=undefined -fno-sanitize-recover=undefined -g`
   to the first-party options, link the vendored zlib objects and the Win32
   import libraries, and drop `-ldl -lGL -lpng -lSDL2`.
3. Compile `libs/lzo`, `libs/mspack`, `libs/lz4`, `libs/rijndael` and the
   vendored zlib without sanitizer instrumentation: their compile-time
   assertions contain deliberate signed-shift UB (LZO `miniacc.h`).
4. Build and run with `make -f ../obj/tests-mingw-w64.mak tests.exe` and
   `./tests.exe`. A trap exits with `0xC000001D`; run the binary under gdb to
   map the `ud2` to a source line. The same recipe works for `fuzz.project`.

Sanitizer objects go to `obj/<project>-<platform>-asan/` so they never mix
with the normal build. The same options work with `--fuzz` to run the mutation
harness under ASan.

Caveat: normal and sanitizer builds write the same output name
(`Tests/tests.exe`, `Tests/fuzz.exe`), and the generated makefile does not
track `SANITIZE` changes. After switching modes in the same tree, delete the
executable (or the whole `Tests/*.exe`) to force a relink; CI always starts
from a clean tree. Without the ASan runtime DLL on `PATH`, a sanitizer-linked
binary exits with `0xC0000135`.

## Fuzz harness

`Tests/Fuzz.cpp` (with the pak/decompression targets in `Tests/FuzzPak.cpp`)
is a self-contained, deterministic mutation fuzzer. It needs no libFuzzer or
AFL installation and runs on Windows and Linux:

```powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH
& 'C:\BuildTools\bin\bash.exe' build.sh --fuzz --64
.\Tests\fuzz.exe --iterations=2000
```

```bash
./build.sh --fuzz
./Tests/fuzz --iterations=2000
```

Targets: package summary plus name/import/export tables (UE2/UE3/UE4), FString,
TArray, pak index and file reads, IOStore TOC and block reads, block
decompression (zlib/LZO/LZX/LZ4) and the BC7Prep texture decoder. Seeds are the
synthetic fixtures plus small hand-written inputs. The driver mutates a seed, runs one target inside a
`try/catch` that turns `appError` into an ordinary rejection, and reports
accepted/rejected counts. A crash (ASan report, access violation, assertion
failure) aborts the process, which is what CI uses to gate the job.

Options: `--iterations=N` (default 500), `--seed=N` (deterministic PRNG seed)
and `--target=NAME`. The harness is time-boxed by the iteration count; 3000
iterations take about 1 s on the Windows x64 build.

`Fuzz.cpp` also provides a `LLVMFuzzerTestOneInput` entry point that runs
every target. To build with libFuzzer, compile the same sources with Clang
using `-DUMODEL_LIBFUZZER -fsanitize=fuzzer,address` (this path is not wired
into the build or verified here: the available toolchains are MSVC and GCC,
not Clang). The IOStore target writes a mutated `.utoc` plus a fixed `.ucas`
companion and exercises TOC validation, chunk/block offsets and block reads.

### Fixture workflow

`Tests/fixtures/` contains small, deterministic, non-proprietary binaries; no
commercial game data or encryption keys are used. To add or change a fixture:

1. Edit `Tests/tools/gen_fixtures.py` (the single source of truth).
2. Regenerate: `python Tests/tools/gen_fixtures.py`.
3. Add or update the assertion in `Tests/Main.cpp` or
   `Tests/RegressionTests.cpp`.
4. Rebuild and run the tests; commit the script and the regenerated binaries
   together.

Malformed fixtures are expected to raise through `appError` (or return NULL for
"not a package"); they must never read outside the file or allocate an
unreasonable amount of memory. `Tests/fixtures/README.md` documents each file.

## Game regression tests

`test.sh` still requires installed commercial games for the game modes and is
therefore not part of CI. For the synthetic suite, use the fixture mode (no
game installation needed):

```powershell
& 'C:\BuildTools\bin\bash.exe' test.sh --fixtures --64
```

```bash
./test.sh --fixtures
```

It builds `Tests/tests` (unless `--nobuild` is given) and runs it, returning
its exit code. Fixture tests are the supported replacement for game-based
regression runs in CI.

## Package scan cache

The package browser caches content-scan counters so a second start does not
re-scan the whole game directory.

- Location: `<directory of umodel executable>/UmodelCache/pkgcache_<hash>.dat`,
  where `<hash>` is a case-insensitive FNV hash of the normalized game root path.
- Layout (little-endian unless the archive is byte-swapped): magic `PGPC`,
  format version (currently 2), root-path hash, timestamp, entry count, root
  path string, then one record per scanned package: relative package name,
  file size (int64), file modification time (int64), skeletal/static/anim/texture
  counters (uint16 each). Strings use the normal `FString` serialization.
- Validation: magic, version and root hash must match. Each entry is applied only
  when the current file's size and modification time match the cached values
  (zero values in either side are treated as "unknown" and do not invalidate).
- Writes go to `<cache>.tmp` and are published with rename, so a crash never
  leaves a half-written cache in place. A corrupt/truncated cache is ignored
  (the browser starts with an empty scan state) and is replaced on the next save.
- Changing the record layout requires bumping `PKG_CACHE_VERSION` in
  `Unreal/UnrealPackage/PackageUtils.cpp`.

## Build hardening

- MSVC: `-GS-` was removed from `common.project`, so the compiler default
  stack cookie (`/GS`) is active. `/guard:cf` is considered but not enabled:
  the build still defines `WINXP=1`, control-flow guard is only enforced by
  the Windows 8.1+ loader, and combining matching compile/link flags with the
  legacy CRT target has not been verified here.
- GCC/Linux: `-fno-stack-protector` was replaced by
  `-fstack-protector-strong`. The old flag avoided a GLIBC_2.4 dependency, but
  the canary symbol has been in glibc since 2.4 (2006). Verified by generating
  a `TARGET=linux64` makefile: it now contains
  `-fstack-protector-strong` and no `-fno-stack-protector` (the Linux build
  itself is not run in this environment).
- `WARNINGS` is still empty and `/W4` / `-Wall -Wextra` are not enabled yet;
  see the Warnings section.

## Known limitations

- No Linux host/toolchain is available in this environment; Linux builds and
  the Linux ASan+UBSan CI job are not verified locally. Windows UBSan is run
  through the MinGW trap-mode recipe above.
- Third-party libraries are excluded from UBSan instrumentation; the LZO
  compile-time signed-shift assertion is the known example.
- CI workflow execution is configured but not run locally.
- `Tools/UITest/` still targets the removed Win32 UI and is excluded from the
  default build.
- IOStore fixtures cover a valid global container (no directory index), the
  TOC/table limits, chunk and block offsets, block sizes and a malformed
  directory-index size. A valid indexed directory, partitions, encryption,
  signatures and compressed blocks still need generated fixtures.
- `test.sh` needs commercial game installations; CI uses the synthetic fixture
  suite instead.
- Oodle support depends on the shipped `oo2core_9_win64.dll`; the SDK static
  library is absent in this checkout.
- Third-party decoders (Oodle, LZX/mspack, NVTT, detex, libpng, zlib) are used
  as vendored binaries/sources; sanitizer findings inside them are tracked
  separately from first-party findings.

## Baseline captured 2026-11-30

Environment: Windows x64, Visual Studio Build Tools 2022 (toolset 143,
14.44.35207), jom, commit `0c4e99a`.

| Item | Value |
| --- | --- |
| Build command | `build.sh --64` |
| Clean build time | 9.8 s |
| Compiler warnings | 0 |
| `umodel_64.exe` size | 2,087,936 bytes |
| `umodel_64.pdb` size | 15,994,880 bytes |
| `-version` | exits 0, prints banner and build 1593 |
| `-help` | exits 0, prints usage |
| Startup errors | none |

The Oodle SDK static library is absent in this checkout, so the build prints
`./libs/oodle/lib/Win64/oo2core_win64.lib doesn't exist` and Oodle support is
linked dynamically through `oo2core_9_win64.dll` when present.

### Known baseline gaps

- No Linux host or toolchain is available in this environment, so the Linux
  build and the ASan/UBSan build have not been verified yet. The commands above
  are the intended ones; record results here when a Linux host is available.
- CI (GitHub Actions) is configured for Windows x64, Linux and a
  sanitizer build, but workflow execution cannot be verified locally.

## Warnings

`WARNINGS` in `common.project` is currently empty for MSVC. Do not enable
`/W4` or `-Wall` globally without triaging the existing backlog first; the
baseline for first-party code is zero warnings at the current level.

A clean Windows x64 build with `WARNINGS += -W4` was measured on 2026-11-30:
1642 warnings (C4244 535, C4595 435, C4018 200, C4201 174, C4267 143, C4458 68,
C4189 23, C4456 14, C4305/C4101/C4996 6 each, plus a long tail). The largest
groups are integer conversions and signed/unsigned comparisons, so a future
/W4 batch should start with C4244/C4018/C4267 in one subsystem at a time.
The experiment was reverted; the shipped build stays at the default level.
