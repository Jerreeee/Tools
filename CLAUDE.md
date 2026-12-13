# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Repository Overview

This is a collection of independent system utility tools and project folders, each in its own subdirectory. Each tool is self-contained with no shared code or build dependencies between them. See the `CLAUDE.md` in each subfolder for details.

- **`Linux-Scaling/`** — Per-app UI scaling system for Linux (Bash scripts)
- **`KeyboardRemap/`** — Belgian AZERTY keyboard remapping (Windows + X11)
- **`ScreenBrightness/`** — Pins the laptop panel to a fixed brightness at login, against Windows adaptive dimming, re-applying automatically after sleep or a power-source change, plus a Win+Alt+B hotkey (AutoHotkey v2 + WMI)
- **`SandLetters/`** — Beach-lettering planner: how big to dig names into the sand to read them from an apartment window, and when the shadows work (single-file HTML + Canvas)
- **`HouseAsBuilt/`** — Documenting an existing house's cables, pipes, ducts and devices as one IFC model in Blender + Bonsai (planning docs — brief + modelling convention, no model yet)
- **`convention_check/`** — Checks the C++ coding conventions clang-format cannot, for any project, each rule turned on by the project's `.convention-check.yaml` (C++23, CMake); used by the ECS repository as a submodule

## How the repository is organised

* **One folder per tool on `main`.** All work happens there: a branch off `main`, merged back into `main`. The folder is the tool's whole world: its code, its docs (`CLAUDE.md`, and a README if it has users), its build files, and its own `.gitignore` and `.gitattributes` when it needs them. Nothing a tool needs lives outside its folder, because its branch (below) carries only the folder. The root `.gitignore` is only a safety net for `main`.
* **One branch per tool, generated.** Every tool is also published as a branch named like its folder (`convention_check`, `HouseAsBuilt`, `KeyboardRemap`, `Linux-Scaling`, `SandLetters`, `ScreenBrightness`), holding only that folder at its root, with that folder's history. `publish-tool-branch.sh` makes it from `main` with `git subtree split`:
  * `./publish-tool-branch.sh <tool> --push` after a change to that tool is merged into `main`;
  * `./publish-tool-branch.sh --all --push` for every tool at once (also fine when only one changed: an unchanged tool's branch stays where it is);
  * a new tool folder gets its branch with its first publish.

  Never commit on a tool's branch: the next publish would refuse to move it (the split is deterministic and only moves a branch forward).
* **Using a tool from another repository.** Take its branch as a git submodule, so that repository gets that tool alone: `git submodule add -b <tool> https://github.com/Jerreeee/Tools.git extern/<tool>`. The submodule is pinned to a commit; `git submodule update --remote extern/<tool>` and a commit there move it to the branch's latest. Today the ECS repository (https://github.com/Jerreeee/ECS-Test) takes `convention_check` this way.
* **Commit messages:** `Add <Tool>: what it is` for a new tool, `<Tool>: what changed` otherwise.
