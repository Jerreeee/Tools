# Tools

Small, independent tools and projects, one folder each. No tool shares code or a build with another; each folder's
`CLAUDE.md` says what it is and how to use it.

| Folder | What it is |
|---|---|
| [`convention_check/`](convention_check/) | Checks the C++ coding conventions clang-format cannot, each rule turned on by a project's `.convention-check.yaml` (C++23, CMake) |
| [`HouseAsBuilt/`](HouseAsBuilt/) | Documenting a house's cables, pipes, ducts and devices as one IFC model (Blender + Bonsai; planning docs) |
| [`KeyboardRemap/`](KeyboardRemap/) | Belgian AZERTY keyboard remapping (Windows + X11) |
| [`Linux-Scaling/`](Linux-Scaling/) | Per-app UI scaling for Linux (Bash) |
| [`SandLetters/`](SandLetters/) | Beach-lettering planner: how big to dig names into the sand to read them from a window (HTML + Canvas) |
| [`ScreenBrightness/`](ScreenBrightness/) | Pins a laptop panel's brightness against Windows dimming, with a hotkey (AutoHotkey v2) |

## One tool alone: its branch

Every tool is also a branch named like its folder, holding only that folder, with its history. To use one tool in
another repository without the rest, add its branch as a git submodule:

```sh
git submodule add -b convention_check https://github.com/Jerreeee/Tools.git extern/convention_check
git submodule update --remote extern/convention_check   # later: move to the tool's latest, then commit
```

The branches are generated from `main` by `publish-tool-branch.sh` (`git subtree split`): work happens in `main`,
then `./publish-tool-branch.sh <tool> --push` (or `--all --push`) brings the tool's branch up to date. Never commit
on a tool's branch. Because a branch carries only its folder, each tool keeps everything it needs there, its own
`.gitignore` included.
