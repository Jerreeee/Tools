# convention_check

Checks the C++ coding conventions that clang-format cannot: brace style per statement kind, brace initialisation, naming patterns (`Try`/`Get` functions, member prefixes, pointer suffixes), member order, include spelling per module, namespaces per directory, banned constructs (C-style casts, naked `new`, `throw` in chosen areas), the size of functions, classes and files, and more. It knows nothing about any project: every rule is off until the project's `.convention-check.yaml` turns it on, with that project's values. Grew up in the ECS repository (https://github.com/Jerreeee/ECS-Test), which keeps its history here.

## Layout

| | |
|---|---|
| `src/` | The tool (C++23, no dependencies): `Main.cpp` (command line, files), `Config.cpp` + `Yaml.cpp` (the configuration), `Tokens.cpp` / `Statements.cpp` / `Structure.cpp` (a light C++ tokenizer and structure, not a parser), one `*Rules.cpp` per group of rules (`SizeRules.cpp`: the sizes), `Edits.cpp` (`--fix`) |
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
convention_check --config path/to/.convention-check.yaml --size-baseline [paths]  # size-allowances for today's sizes
```

Without a path it checks the configuration's `paths`; `read` adds directories it reads for modules and types without checking them (a dependency's headers). Paths in the configuration are relative to its own directory.

## Size limits and allowances

The rules `sizes.function` (`lines`, `nesting`), `sizes.class` (`functions`, `data`) and `sizes.file` (`source-lines`, `header-lines`) take the project's limits. Code over a limit is an error, unless the configuration's `size-allowances` lists it:

```yaml
size-allowances:
  - {path: src/Plan.cpp, lines: 2400, reason: "existing; not yet reviewed"}                     # the file
  - {path: src/Plan.cpp, function: "Plan::Read", lines: 130, nesting: 6, reason: "..."}       # a function
  - {path: include/x/Plan.h, class: Plan, functions: 52, data: 17, reason: "...", approved: yes}  # a class
```

* `path` is relative to the root; `function` or `class` is the name convention_check reports (qualified by the enclosing classes: `Plan::Read`, `Plan::Deck`; namespaces left out); neither: the whole file. Overloads share one entry. Each size names a measure the entry allows and how far; a measure it does not name keeps the limit (an error when over it). `reason` is required.
* A listed size over a limit is a **warning**: printed as `path:line: warning: ...`, it leaves the exit code 0. Only errors (and other violations) make it 1. An entry with `approved: yes` is the owner's agreement that the size is right: nothing is reported while the code stays within it; past it, a warning again.
* Every size message tells an agent to ask the owner before refactoring, splitting or restructuring anything because of it.
* How it counts: lines are physical lines (blank and comment lines included), of a function's body without the lines that hold only its braces, of a file all of them. Nesting counts control flow: an `if` with its `else if`s, a loop, a `switch`, a `try` is a level, a bare block none. A lambda or a local class is part of the function it is written in: its lines count towards that function, and its control flow continues that function's nesting. A class counts its member functions (constructors, destructors and operators included; not deleted ones, friends or macros such as `NAME(...)`) and its non-static data members, not those of its nested types, which count on their own.
* `--size-baseline` prints an entry for every size over a limit today (reason "existing; not yet reviewed"), to paste into the configuration when the limits are introduced.

## How projects get it: the `convention_check` branch

A project takes only this tool, not all of Tools: the branch `convention_check` holds this folder alone, at its root, with its history. Projects add it as a git submodule on that branch (`git submodule add -b convention_check https://github.com/Jerreeee/Tools.git extern/convention_check`) and build it with `add_subdirectory`. A project's pin moves with `git submodule update --remote` and a commit there.

Work on the tool happens here, in `main`. After a change is merged, publish it to the branch with `../publish-tool-branch.sh convention_check` (from the repository root: `./publish-tool-branch.sh convention_check`). Never commit on the `convention_check` branch itself: it is generated.

## Rules for changes

* Project knowledge goes in a project's configuration, never in the tool's code.
* Every rule or option gets a fixture test in `tests/`; `ctest` passes before a merge.
* A rule that a project relies on keeps its name and options; a renamed one breaks every project's configuration.
