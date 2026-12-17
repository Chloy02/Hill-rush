<!--
SPDX-FileCopyrightText: 2026 Hill Rush contributors
SPDX-License-Identifier: CC-BY-SA-4.0
-->
# Contributing to Hill Rush

Thank you for helping. This page explains how a change gets in. Everyone who takes part follows the [Code of Conduct](CODE_OF_CONDUCT.md).

## Before you start

- Read [docs/DESIGN.md](docs/DESIGN.md) for the architecture, and the decisions in [docs/decisions/](docs/decisions/).
- Build and run the tests as the [README](README.md) describes (`./run.sh` sets up CMake for you).

## Workflow

1. **Test what you change in `sim` and `net`.** Add a case under `tests/` and run `./build/bin/hillrush_tests` (pass part of a test name to run only matching tests). These layers decide what every player sees, so a behaviour without a test is not finished.
2. **Keep the licensing check green:** `./scripts/check-reuse.sh` (see below). GitHub CI builds, tests and checks licensing on every pull request.
3. **Write a short, imperative commit subject** ("Add ghost races", "Fix wheelie detection"), with the why in the body.
4. **Sign off every commit** under the [Developer Certificate of Origin](https://developercertificate.org/). `git commit -s` adds the `Signed-off-by:` line, which certifies that you wrote the change or have the right to submit it under the project's licences. There is no CLA.

## Licensing headers

Hill Rush is free software under the GNU General Public License, version 3 or later ([COPYING](COPYING)), and follows the [REUSE](https://reuse.software/) specification. Every file you write starts with two SPDX tags, written in the file's own comment syntax:

<!-- REUSE-IgnoreStart -->
```cpp
// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later
```
<!-- REUSE-IgnoreEnd -->

The licence depends on what the file is:

- `GPL-3.0-or-later` for code and scripts;
- `CC-BY-SA-4.0` for documentation;
- `CC0-1.0` for trivial configuration.

A file that cannot hold a comment, such as an image or a font, is covered in `REUSE.toml` instead. `./scripts/check-reuse.sh` runs `reuse lint` and must pass; it needs the pinned tool once:

```sh
python3 -m venv .tools/venv && .tools/venv/bin/pip install reuse==6.2.0
```

## Code style

- C++20, in the namespace `hr`. Layers: `core`, `sim` and `net` have no graphics; `game` holds everything raylib.
- Naming: types `PascalCase`, functions and variables `camelCase`, members end with an underscore (`trailing_`), constants `kName`, files `PascalCase.cpp` / `PascalCase.hpp`.
- Comments say *why*, not *what*.
- `third_party/` holds unmodified upstream code, so never edit it. To update a dependency, replace its tree from the new release and update [third_party/README.md](third_party/README.md).
