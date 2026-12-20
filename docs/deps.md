# Dependency Management

metis supports adding external C and C++ dependencies to your project via CMake [FetchContent](https://cmake.org/cmake/help/latest/module/FetchContent.html). Dependencies are declared during `metis init` and validated before any files are created.

Once a project is initialized, the `metis deps` subcommand inspects and manages the live dependency manifests (CMake FetchContent, `conanfile.py`, or `vcpkg.json`) in the current repository. Deterministic manifest dependencies can be locked and verified with `metis deps lock` and `metis deps verify`.

```bash
metis deps [lock|verify] [OPTIONS]
```

---

## `metis deps` Subcommand

`metis deps` reads the dependency manifests found in the current repository and reports or edits them. It detects all three manifest types and inspects every one that is present.

### Inspect options

| Option | Description |
|--------|-------------|
| `--verbose, -V` | Show detailed per-dependency output |
| `--tree, -t` | Display dependencies as a tree |
| `--graph, -g` | Generate a dependency graph |
| `--check-updates, -u` | Query registered sources for newer versions |

```bash
# Show every declared dependency
metis deps

# Show a dependency tree
metis deps --tree

# Show which dependencies have newer versions available
metis deps --check-updates
```

`deps` (without options) validates each resolved dependency: its version, whether it is installed locally (Conan/vcpkg), whether a lockfile is present, duplicates across sources, and fetchability.

### Manage options

| Option | Description |
|--------|-------------|
| `--add <name> <version>` | Add a dependency |
| `--remove <name>` | Remove a dependency |
| `--update <name> <version>` | Change a dependency's version |
| `--source <conan\|vcpkg\|cmake>` | Restrict to a single manifest |
| `--yes, -y` | Skip confirmation prompts |

```bash
# Add fmt at version 11.0.2 to vcpkg.json
metis deps --add fmt 11.0.2 --source vcpkg

# Add spdlog to conanfile.py
metis deps --add spdlog 1.14.0 --source conan

# Change fmt's version in CMakeLists.txt
metis deps --update fmt 11.0.2 --source cmake

# Remove a dependency across every manifest that declares it
metis deps --remove fmt
```

- `--source` value:
  - `conan` edits `conanfile.py` (`self.requires("name/version")`)
  - `vcpkg` edits `vcpkg.json` (`dependencies` array of objects or plain strings)
  - `cmake` edits `CMakeLists.txt` (`FetchContent_Declare` / `FetchContent_MakeAvailable`)
- When `--source` is omitted, the operation applies to **every** manifest that contains the dependency.
- `--update` and `--add` require both a name and a version; `--remove` takes only a name.

---

## Deterministic Dependencies: Lock and Verify

Declare pinned dependencies in `.metis.toml`:

```toml
[[dependencies]]
name = "fmt"
source = "git"
url = "https://github.com/fmtlib/fmt.git"
ref = "11.0.2"

[[dependencies]]
name = "zlib"
source = "url"
url = "https://zlib.net/zlib-1.3.1.tar.gz"
sha256 = "9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23"
```

- `name` must start with a letter or underscore and contain only letters, digits, `_`, `.`, `+`, or `-`; names must be unique.
- `source` is `git` or `url`.
- `url` is required for both sources.
- `ref` is required for `git` dependencies.
- `sha256` is required for `url` dependencies and must be 64 lowercase hex characters.

### `metis deps lock`

`metis deps lock` resolves each `git` ref to a commit, fetches sources into
`.metis/cache/sources/`, hashes the fetched tree or file, and writes:

- `.metis.lock`: deterministic lockfile with packages sorted by name and no timestamps.
- `.metis/deps.cmake`: generated `FetchContent` declarations pointing at the cache.

The lockfile `[target]` records the project target triplet and standard. For a
C++ project:

```toml
[target]
triplet = "linux-x86_64-glibc-dynamic-cxx20"
os = "linux"
arch = "x86_64"
libc = "glibc"
crt = "dynamic"
cxx_standard = "20"
```

For a C project (`language = "c"`, `c_standard = "17"`):

```toml
[target]
triplet = "linux-x86_64-glibc-dynamic-c17"
os = "linux"
arch = "x86_64"
libc = "glibc"
crt = "dynamic"
language = "c"
c_standard = "17"
```

C triplets use the `-c<standard>` suffix; C++ triplets use `-cxx<standard>`.
`metis init` writes an initial `.metis.lock` and cache skeleton using the
project language and standard.

### `metis deps verify`

`metis deps verify` checks the lockfile and cache offline:

- `.metis.lock` exists and is readable.
- The detected target triplet matches the lock target. Changing `language`,
  `c_standard`, or `cxx_standard` causes a triplet mismatch.
- Manifest and lock dependencies match (names, sources, URLs, refs, and sha256).
- Cached git trees and URL files exist and match the locked commit and hash;
  dirty git cache worktrees fail verification.

Lockfiles without a `language` field load as C++ for backwards compatibility.
`deps lock` errors exit `1`; `deps verify` errors print `Error: ...` to stderr
and exit `6`. On success, `deps verify` prints `Dependencies verified` and exits
`0`.

---

## Overview

When you enable CMake scaffolding (`--enable-cmake` or interactive mode), metis can automatically generate `FetchContent_Declare` blocks in your `CMakeLists.txt`. Each dependency requires:

| Field | Description | Example |
|-------|-------------|---------|
| `name` | Package name (used for CMake target namespace) | `fmt` |
| `git_url` | HTTPS or SSH Git URL ending in `.git` | `https://github.com/fmtlib/fmt.git` |
| `git_tag` | Branch, tag, or commit SHA to fetch | `11.0.2`, `main`, `v3.4.0` |

---

## Quick Start

### Interactive Mode

```bash
cd my-project
metis init
```

When prompted for CMake options, answer `y` to **add dependencies**:

```
  add dependencies [n]: y

  enter dependency info (empty name to finish)

  dep name []: fmt
  git url [https://github.com/fmt/fmt.git]: https://github.com/fmtlib/fmt.git
  git tag [main]: 11.0.2
    ✓ added fmt

  dep name []: tomlplusplus
  git url [https://github.com/tomlplusplus/tomlplusplus.git]:
  git tag [main]: v3.4.0
    ✓ added tomlplusplus

  dep name []:
```

Press **Enter** at `dep name` with no input to finish.

### Non-Interactive (CLI)

```bash
metis init --enable-cmake \
  --add-dep fmt:https://github.com/fmtlib/fmt.git:11.0.2 \
  --add-dep tomlplusplus:https://github.com/marzer/tomlplusplus.git:v3.4.0
```

The `--add-dep` format is:

```
--add-dep <name>:<git_url>:<git_tag>
```

The `git_tag` is optional: if omitted, it defaults to `main`:

```bash
metis init --enable-cmake \
  --add-dep fmt:https://github.com/fmtlib/fmt.git
```

---

## Validation

metis performs **no format validation** on `--add-dep` entries at init time.
The CMake generator splits each entry on the first and last colon; an entry
without any colon is skipped silently. A missing tag falls back to `main`.

Use `metis deps` to validate resolved dependencies (versions, local
availability, lockfiles, duplicates).

---

## Generated CMakeLists.txt

For each validated dependency, metis generates:

```cmake
include(FetchContent)

FetchContent_Declare(
  fmt
  GIT_REPOSITORY https://github.com/fmtlib/fmt.git
  GIT_TAG 11.0.2
)

FetchContent_Declare(
  tomlplusplus
  GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
  GIT_TAG v3.4.0
)
```

`FetchContent_MakeAvailable(...)` and `target_link_libraries(...)` lines are
not generated; add them to suit your target setup.

With `--enable-conan`, `find_package(<name> REQUIRED)` is emitted instead of
FetchContent blocks, and a `conanfile.py` is generated.

---

## Target Linking Convention

metis assumes dependencies follow the standard CMake namespace convention:

```cmake
target_link_libraries(<your-target> PUBLIC
  <name>::<name>
)
```

If a library uses a different namespace (e.g., `spdlog::spdlog_header_only`), you may need to adjust the generated `CMakeLists.txt` manually after init.

---

## Dependency Strategy

Currently, metis only supports **FetchContent** for dependency management. The `CMakeConfig` struct reserves `DepedencyStrategy` for future expansion:

| Strategy | Status | Description |
|----------|--------|-------------|
| `FetchContent` | Supported | CMake-native, no external tools |
| `Conan` | Supported (`--enable-conan`) | Generates `conanfile.py` + `find_package` calls |
| `Vcpkg` | TODO | Microsoft vcpkg toolchain |

---

## Examples

### fmt + tomlplusplus (common stack)

```bash
metis init --enable-cmake \
  --add-dep fmt:https://github.com/fmtlib/fmt.git:11.0.2 \
  --add-dep tomlplusplus:https://github.com/marzer/tomlplusplus.git:v3.4.0
```

### Google Test for testing

```bash
metis init --enable-cmake --cmake-enable-testing \
  --add-dep googletest:https://github.com/google/googletest.git:v1.14.0
```

### spdlog (header-only friendly)

```bash
metis init --enable-cmake --cmake-target-type header-only \
  --add-dep spdlog:https://github.com/gabime/spdlog.git:v1.13.0
```

---

## Troubleshooting

| Symptom | Cause | Fix |
|---------|-------|-----|
| `✖ <dep>  [missing version]` | Dependency declared without a version | Add a version to the dep |
| `✖ <dep>  [invalid semver: x]` | Version is not valid semver | Use e.g. `10.2.1` |
| `✖ <dep>  [not installed locally]` | Conan/vcpkg manifest lists it but it is not available to CMake | Run `conan install` / `vcpkg install` |
| CMake configure fails with "FetchContent_Declare not found" | CMake < 3.11 | Upgrade to CMake ≥ 3.20 |
| `target_link_libraries` fails | Wrong namespace | Edit `CMakeLists.txt` to match library's exported target |
| Build fails after `FetchContent_MakeAvailable` | Network unreachable / private repo | Check connectivity or use SSH key auth |

---

## Notes

- **No network check at init time**: metis checks neither format nor reachability; the fetch happens at CMake configure time.
- **Order matters**: Dependencies are declared in the order you specify them. If `A` depends on `B`, declare `B` first.
- **Manual edits welcome**: After `init`, you can freely edit `CMakeLists.txt` to add `FIND_PACKAGE_ARGS`, `CMAKE_ARGS`, or switch to `ExternalProject`.
