# convention_check

Checks the C++ coding conventions that clang-format cannot: brace style per statement kind, brace initialisation, naming patterns (`Try`/`Get` functions, member prefixes, pointer suffixes), member order, include spelling per module, namespaces per directory, banned constructs (C-style casts, naked `new`, `throw` in chosen areas) and more. It knows nothing about any project: every rule is off until the project's `.convention-check.yaml` turns it on, with that project's values. Grew up in the ECS repository (https://github.com/Jerreeee/ECS-Test), which keeps its history here.

## Layout

| | |
|---|---|
| `src/` | The tool (C++23, no dependencies): `Main.cpp` (command line, files), `Config.cpp` + `Yaml.cpp` (the configuration), `Tokens.cpp` / `Statements.cpp` / `Structure.cpp` (a light C++ tokenizer and structure, not a parser), one `*Rules.cpp` per group of rules, `Edits.cpp` (`--fix`) |
| `tests/` | Fixture files: code with `// expect-error` marks (`--test-expect`) or an input and its expected `--fix` output (`--test-fix`), played under small fixture projects with configurations of their own (`project/`, `other/`, `configured/`) |
| `CMakeLists.txt` | Builds the tool; on its own also its tests, inside a project's build only the tool (`CONVENTION_CHECK_BUILD_TESTS`) |

## Build and test

```sh
cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build
```

Windows: MSYS2 UCRT64 (GCC 16) from `C:\msys64\ucrt64\bin`; Linux: GCC 13 or newer.

## Use

```sh
convention_check --config path/to/.convention-check.yaml [files or directories]   # list the violations
convention_check --fix <file>                                                     # fix the brace and declaration ones
convention_check --list-rules                                                     # every rule and its options
```

Without a path it checks the configuration's `paths`; `read` adds directories it reads for modules and types without checking them (a dependency's headers). Paths in the configuration are relative to its own directory.

## How projects get it: the `convention_check` branch

A project takes only this tool, not all of Tools: the branch `convention_check` holds this folder alone, at its root, with its history. Projects add it as a git submodule on that branch (`git submodule add -b convention_check https://github.com/Jerreeee/Tools.git extern/convention_check`) and build it with `add_subdirectory`. A project's pin moves with `git submodule update --remote` and a commit there.

Work on the tool happens here, in `main`. After a change is merged, publish it to the branch with `../publish-tool-branch.sh convention_check` (from the repository root: `./publish-tool-branch.sh convention_check`). Never commit on the `convention_check` branch itself: it is generated.

## Rules for changes

* Project knowledge goes in a project's configuration, never in the tool's code.
* Every rule or option gets a fixture test in `tests/`; `ctest` passes before a merge.
* A rule that a project relies on keeps its name and options; a renamed one breaks every project's configuration.
