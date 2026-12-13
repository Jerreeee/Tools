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

## Tools as branches of their own

Every tool is also published as a branch named like its folder, holding only that folder at its root, with its history: `./publish-tool-branch.sh <tool> [--push]` (git subtree split) makes it from `main` after each merged change, `./publish-tool-branch.sh --all --push` every tool's at once. Other repositories take a tool as a git submodule on its branch, so they get that tool alone (today the ECS repository takes `convention_check`). Work always happens in `main`, in the tool's folder; never commit on a tool's branch, which is generated. A new tool gets its branch with its first publish.
