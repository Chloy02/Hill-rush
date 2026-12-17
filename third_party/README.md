<!--
SPDX-FileCopyrightText: 2026 Hill Rush contributors
SPDX-License-Identifier: CC-BY-SA-4.0
-->
# Third-party code

Every library is vendored here, so the game builds offline from this repository alone. The trees are upstream code, used unmodified.

| Name | Version | Upstream | Licence | Notes |
|---|---|---|---|---|
| raylib | `6.2` | https://github.com/raysan5/raylib/releases/tag/6.2 | Zlib | carries other libraries in `src/external/` (below) |
| Box2D | `3.1.1` | https://github.com/erincatto/box2d/releases/tag/v3.1.1 | MIT | most sources carry their own SPDX tags |
| ENet | `1.3.18` | http://enet.bespin.org/ | MIT | |

The release tarballs' URLs and checksums were not recorded when these trees were vendored; record them on the next update.

## Notes

- **raylib bundles other libraries.** `raylib/src/external/` carries code from other projects, such as GLFW, stb, miniaudio, cgltf and dr_libs. Each keeps the licence stated in its own file header; all are permissive and compatible with GPL-3.0-or-later. The game's raylib configuration (GLFW, X11 or Win32, OpenGL 3.3) compiles in only some of them.
- **How licensing is recorded.** `REUSE.toml` annotates each tree with the licence and copyright above, using `precedence = "closest"`, so upstream files that carry their own SPDX tags keep them. Inside `raylib/src/external/`, further entries give each bundled library the licence its own header states.
- **The manifest.** `scripts/make-licence-manifest.sh` reads the versions in the table above when it writes `THIRD-PARTY-LICENSES.txt` for the release packages, so keep the Name and Version columns as they are.

## Bundled assets

Third-party assets live under `assets/`, not here: the Lilita One font (OFL-1.1), with its `OFL.txt`.
