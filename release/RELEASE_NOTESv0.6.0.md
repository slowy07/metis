## v0.6.0: Compiler & Toolchain Management, Core CLI Restored

### What's Changed

- **`metis compiler` subcommand** -- detect, list, and resolve compilers on the machine (`metis compiler list [--installed]`, `metis compiler which <name>`), backed by a TOML compiler registry at `$XDG_DATA_HOME/metis/registry.toml`.
- **`metis toolchain` subcommand** -- manage and resolve toolchains: `list`, `which`, `use <id> [--global]`, `env [id]`, and `install <compiler[@version]> [--dry-run]`. Project-level pins live in `.metis.toml`, global pins in the user config, and `toolchain env` emits POSIX shell exports for the resolved default.
- **System package installer** -- `metis toolchain install gcc@13` now goes through the platform package manager (apt, dnf, zypper, pacman, brew, port) with a version-aware install check: already-present toolchains report honestly instead of re-running the manager, `--dry-run` prints the exact command, and unknown flags are rejected. apt maps to `g++-N`, dnf/zypper to `gcc-c++`, matching how each distro names its packages.
- **Workflow generation pins the toolchain** -- `generate-gha` / `generate-gitlab` read the resolved default toolchain and write it into the generated pipeline; output stays byte-identical when no toolchain is pinned. Both generators were also restored after being dropped earlier in the 0.6 cycle.
- **Core CLI restored** -- `init`, `install`, `sync`, `run`, `test`, `sanitizer`, `deps`, `build`, and `perf` were briefly lost when `src/main.cpp` was accidentally replaced by a stub mid-cycle; all nine are back with their help texts and `-c/--config`, guarded by new binary-level tests so the wiring cannot silently vanish again.
- **Dependency management wired up** -- `metis deps` inspect, `--tree`, `--graph`, `--check-updates`, plus `--add/--remove/--update` manifest editing across Conan, vcpkg, and CMake FetchContent, with duplicate and lockfile reporting.
- **Workspace member resolution** -- workspace members resolve when locating the project root for checks and config.
- **`[test]` and `[sanitizers]` parsing fixed** -- the TOML config repository no longer mis-parses those sections.
- **Packaging** -- minimal PKGBUILD added; Dockerfile updates for Alpine paths and musl (`GLOB_ONLYDIR` check); `wsign` compiler warnings fixed; CMake linker problem fixed; presentation now shows failure next steps only when tests actually fail (#33).

### Upgrade Notes

- `install-compiler` is gone; use `metis toolchain install <compiler[@version]>` instead (it installs from the system package manager rather than downloading archives).
- The old direct-download and SHA-256 verification path was removed along with the download architecture docs' subject; `docs/docs.md` still describes it and will be updated separately.

### Stats

- 22 commits since v0.5.0
- 183 tests across 37 suites, build warning-free
