<!--
SPDX-FileCopyrightText: 2026 Hill Rush contributors
SPDX-License-Identifier: CC-BY-SA-4.0
-->
# ADR-001: Licensing and FOSS standards

- **Status:** accepted
- **Date:** 2026-12-17

## Context

Until 1.3, Hill Rush's own code was marked proprietary ("All rights reserved") while it bundled permissively licensed libraries and a font. Its sole author wants it to be free software, set up the same way as their other game, Kart Rush.

## Decision

- **Licences.** Code and scripts: **GPL-3.0-or-later**. Documentation: **CC-BY-SA-4.0**. Trivial configuration: **CC0-1.0**. `COPYING` holds the unmodified GPLv3 text; `LICENSES/` holds every licence text that a file in the repository uses, and nothing else.
- **REUSE.** The project follows the [REUSE specification](https://reuse.software/) 3.3. Every file we write carries `SPDX-FileCopyrightText` and `SPDX-License-Identifier` tags; files that cannot (images, the font, vendored code) are covered in `REUSE.toml`. `scripts/check-reuse.sh` runs the pinned `reuse lint`; CI runs it on every push and pull request.
- **Copyright holder:** "Hill Rush contributors". Contributors keep the copyright in their work.
- **Third-party code and assets keep their own licences**, read from their own files and recorded in `REUSE.toml` and [third_party/README.md](../../third_party/README.md); nothing is relicensed. All are compatible with GPL-3.0-or-later: raylib and GLFW (Zlib), Box2D and ENet (MIT), the libraries raylib bundles (MIT, Unlicense, MIT-0, WTFPL, CC0-1.0, Apache-2.0, HPND), and the Lilita One font (OFL-1.1, shipped unmodified with its licence).
- **Release packages carry the licences.** `scripts/make-licence-manifest.sh` generates `THIRD-PARTY-LICENSES.txt` from `REUSE.toml` and the file headers; every package (AppImage, .deb, .rpm, Flatpak, .tar.gz and the Windows .zip) ships it with `COPYING` and `LICENSES/`, and the build fails if any is missing. The manifest also names the compiler runtimes linked into the programs and the AppImage runtime.
- **Contributions:** sign-off under the Developer Certificate of Origin (`git commit -s`); no CLA, so the project cannot be relicensed without its contributors.
- **Community:** the Contributor Covenant 2.1, with Mozilla's enforcement ladder, as `CODE_OF_CONDUCT.md`; `SECURITY.md` asks for private reports through GitHub.

## Consequences

- Anyone may use, study, change and share Hill Rush; changed versions they distribute must stay under the GPL and come with their source.
- A file without licensing information fails CI, so the rule holds as the project grows.
- Open points: the Code of Conduct and the security policy have no contact address yet (GitHub's private vulnerability reporting must be switched on in the repository's settings); the design mockups in `docs/mockups/` are not under the project's licence (see `REUSE.toml`).

## Alternatives considered

- **A permissive licence (MIT or Zlib)** would let others ship closed versions; the author wants changes to stay free.
- **GPL-3.0-only** would block a move to a later GPL version without every contributor's consent; "or later" matches Kart Rush.
- **A CLA** would let one party relicense everyone's work; the DCO is the lighter, more common choice for community projects.
