#!/bin/bash
# SPDX-FileCopyrightText: 2026 Hill Rush contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the release packages:
#   dist/HillRush-<version>-x86_64.AppImage   runs anywhere, no install needed
#   dist/hillrush_<version>_amd64.deb          Debian / Ubuntu / Mint / Pop!_OS
#   dist/hillrush-<version>-linux-x86_64.tar.gz  any distro, with install.sh
#   dist/hillrush-<version>-1.x86_64.rpm       Fedora / RHEL / AlmaLinux / openSUSE
#   dist/HillRush-<version>-x86_64.flatpak     any distro with Flatpak
# Compilation happens in a glibc 2.28 container (packaging/Dockerfile) so the
# binary runs on old and new distros alike; every package holds that same binary.
# Needs: docker (privileged containers for Flatpak), dpkg-deb, tar.
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
version=$(sed -n 's/^ *VERSION \([0-9][0-9.]*\)$/\1/p' "$root/CMakeLists.txt" | head -1)
id=io.github.hillrush.HillRush
image=hillrush-build:1
flatpak_image=ghcr.io/flathub-infra/flatpak-github-actions:freedesktop-25.08
stage="$root/build-release"
dist="$root/dist"
cache="$root/packaging/.cache"

echo "== Hill Rush $version"
rm -rf "$stage"
mkdir -p "$stage/out" "$dist"
umask 022

# --- tools ------------------------------------------------------------------
mkdir -p "$cache"
fetch() {
    local url=$1 file=$2 sha=$3
    if [ ! -f "$cache/$file" ]; then
        echo "downloading $file"
        curl -sSfL --retry 3 -o "$cache/$file" "$url"
    fi
    echo "$sha  $cache/$file" | sha256sum -c --quiet
}
fetch https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage \
    appimagetool-x86_64.AppImage ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
fetch https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 \
    runtime-x86_64 2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
# The AppImage runtime links libfuse statically; its library's licence (LGPL 2.1) goes into the AppImage.
fetch https://raw.githubusercontent.com/libfuse/libfuse/fuse-3.15.0/LGPL2.txt \
    libfuse-3.15.0-LGPL2.txt dc626520dcd53a22f727af3ee42c770e56c97a64fe3adb063799d8ab032fe551

# --- compile + test in the portable build container ---------------------------
docker build -q -t "$image" -f "$root/packaging/Dockerfile" "$root/packaging" >/dev/null
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$root":/src:ro -v "$stage/out":/out \
    "$image" /src/packaging/container-build.sh

# --- licences: every package ships COPYING, LICENSES/ and the third-party manifest ----
licenses="$stage/THIRD-PARTY-LICENSES.txt"
"$root/scripts/make-licence-manifest.sh" > "$licenses"
ship_licences() {  # $1 = the directory a package keeps its licences in
    install -Dm644 "$root/COPYING" "$1/COPYING"
    install -Dm644 "$licenses" "$1/THIRD-PARTY-LICENSES.txt"
    mkdir -p "$1/LICENSES"
    install -m644 "$root"/LICENSES/*.txt "$1/LICENSES/"
}
licensed() {  # $1 = that directory: the build stops unless the licences are there
    for f in COPYING LICENSES/GPL-3.0-or-later.txt THIRD-PARTY-LICENSES.txt; do
        [ -s "$1/$f" ] || { echo "error: ${1#"$stage/"}/$f is missing; every package must ship the licences" >&2; exit 1; }
    done
}

install_icons() {  # $1 = destination share dir
    for size in 32 48 64 128 256 512; do
        install -Dm644 "$stage/out/icons/$size.png" "$1/icons/hicolor/${size}x${size}/apps/$id.png"
    done
}

# --- AppImage -------------------------------------------------------------------
appdir="$stage/HillRush.AppDir"
install -Dm755 "$stage/out/hillrush" "$appdir/usr/bin/hillrush"
install -Dm644 "$root/packaging/linux/$id.desktop" "$appdir/usr/share/applications/$id.desktop"
install -Dm644 "$root/packaging/linux/$id.metainfo.xml" "$appdir/usr/share/metainfo/$id.appdata.xml"
install_icons "$appdir/usr/share"
ship_licences "$appdir/usr/share/doc/hillrush"
install -Dm644 "$cache/libfuse-3.15.0-LGPL2.txt" "$appdir/usr/share/doc/hillrush/appimage-runtime/libfuse-LGPL-2.1.txt"
licensed "$appdir/usr/share/doc/hillrush"
cp "$root/packaging/linux/$id.desktop" "$appdir/$id.desktop"
cp "$stage/out/icons/256.png" "$appdir/$id.png"
ln -s usr/bin/hillrush "$appdir/AppRun"
appimage="HillRush-$version-x86_64.AppImage"
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e VERSION="$version" \
    -v "$stage":/stage -v "$cache":/tools:ro "$image" sh -c "
        cp /tools/appimagetool-x86_64.AppImage /tmp/appimagetool && chmod +x /tmp/appimagetool &&
        cd /tmp && /tmp/appimagetool --no-appstream --runtime-file /tools/runtime-x86_64 \
            /stage/HillRush.AppDir /stage/$appimage"
install -m755 "$stage/$appimage" "$dist/$appimage"

# --- .deb --------------------------------------------------------------------------
pkg="$stage/deb"
install -Dm755 "$stage/out/hillrush" "$pkg/usr/games/hillrush"
mkdir -p "$pkg/usr/share/applications"
sed 's|^Exec=.*|Exec=/usr/games/hillrush|' "$root/packaging/linux/$id.desktop" > "$pkg/usr/share/applications/$id.desktop"
install -Dm644 "$root/packaging/linux/$id.metainfo.xml" "$pkg/usr/share/metainfo/$id.metainfo.xml"
install_icons "$pkg/usr/share"
ship_licences "$pkg/usr/share/doc/hillrush"
licensed "$pkg/usr/share/doc/hillrush"
cat > "$pkg/usr/share/doc/hillrush/copyright" <<'COPYRIGHT'
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: Hill Rush
Source: https://github.com/Chloy02/Hill-rush

Files: *
Copyright: 2026 Hill Rush contributors
License: GPL-3.0-or-later
Comment: The program also contains third-party code and a font under their own
 licences. They are listed in /usr/share/doc/hillrush/THIRD-PARTY-LICENSES.txt,
 with every licence text in /usr/share/doc/hillrush/LICENSES/.

License: GPL-3.0-or-later
 This program is free software: you can redistribute it and/or modify it under
 the terms of the GNU General Public License as published by the Free Software
 Foundation, either version 3 of the License, or (at your option) any later
 version.
 .
 On Debian systems, the complete text of the GNU General Public License
 version 3 can be found in "/usr/share/common-licenses/GPL-3", and with this
 package in /usr/share/doc/hillrush/COPYING.
COPYRIGHT
mkdir -p "$pkg/DEBIAN"
cat > "$pkg/DEBIAN/control" <<CONTROL
Package: hillrush
Version: $version
Architecture: amd64
Maintainer: Hill Rush contributors <hillrush@localhost>
Section: games
Priority: optional
Depends: libc6 (>= 2.28), libx11-6, libgl1, libxrandr2, libxinerama1, libxcursor1, libxi6
Recommends: libpulse0 | libasound2t64 | libasound2
Installed-Size: $(du -sk --exclude=DEBIAN "$pkg" | cut -f1)
Description: physics-based hill climb driving game
 Drive as far as you can over endless, ever steeper hills. Manage your fuel,
 collect coins, pull off flips and big air for bonuses, and spend your coins
 on upgrades, new vehicles and new stages.
CONTROL
deb="hillrush_${version}_amd64.deb"
dpkg-deb --root-owner-group -Zxz --build "$pkg" "$dist/$deb" >/dev/null

# --- tarball -------------------------------------------------------------------------
tarname="hillrush-$version-linux-x86_64"
tardir="$stage/$tarname"
install -Dm755 "$stage/out/hillrush" "$tardir/hillrush"
install -Dm755 "$root/packaging/install.sh" "$tardir/install.sh"
install -Dm755 "$root/packaging/uninstall.sh" "$tardir/uninstall.sh"
install -Dm644 "$root/packaging/linux/$id.desktop" "$tardir/$id.desktop"
for size in 32 48 64 128 256 512; do install -Dm644 "$stage/out/icons/$size.png" "$tardir/icons/$size.png"; done
ship_licences "$tardir"
licensed "$tardir"
install -Dm644 "$root/packaging/README-tarball.txt" "$tardir/README.txt"
tar -C "$stage" --owner=0 --group=0 -czf "$dist/$tarname.tar.gz" "$tarname"

# --- .rpm ------------------------------------------------------------------------------
ship_licences "$stage/out"  # hillrush.spec installs them from here
rpm="hillrush-$version-1.x86_64.rpm"
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$root/packaging/linux":/linux:ro -v "$stage":/stage "$image" sh -c "
        rpmbuild -bb --quiet --define '_topdir /tmp/rpm' --define 'hr_version $version' \
            --define 'hr_stage /stage/out' --define 'hr_linux /linux' /linux/hillrush.spec &&
        cp /tmp/rpm/RPMS/x86_64/$rpm /stage/ &&
        rpm -qlp /stage/$rpm > /stage/rpm-files.txt"
for f in COPYING LICENSES/GPL-3.0-or-later.txt THIRD-PARTY-LICENSES.txt; do
    grep -qx "/usr/share/licenses/hillrush/$f" "$stage/rpm-files.txt" ||
        { echo "error: the .rpm lacks /usr/share/licenses/hillrush/$f" >&2; exit 1; }
done
install -m644 "$stage/$rpm" "$dist/$rpm"

# --- Flatpak ---------------------------------------------------------------------------
# Flathub's builder image ships flatpak-builder and the runtime; bubblewrap needs --privileged.
fp="$stage/flatpak"
mkdir -p "$fp/files"
cp "$root/packaging/linux/$id.yml" "$fp/"
cp -r "$stage/out/hillrush" "$stage/out/icons" "$licenses" "$root/COPYING" "$root/LICENSES" \
    "$root/packaging/linux/$id.desktop" "$root/packaging/linux/$id.metainfo.xml" "$fp/files/"
flatpak="HillRush-$version-x86_64.flatpak"
docker run --rm --privileged -e HOST_IDS="$(id -u):$(id -g)" -v "$fp":/fp "$flatpak_image" bash -c "
        set -e
        trap 'chown -R \$HOST_IDS /fp' EXIT  # don't leave root-owned files behind
        cd /fp
        flatpak-builder --disable-rofiles-fuse --force-clean --repo=repo build $id.yml
        flatpak build-bundle --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo repo $flatpak $id"
licensed "$fp/build/files/share/licenses/$id"
install -m644 "$fp/$flatpak" "$dist/$flatpak"

(cd "$dist" && sha256sum "$appimage" "$deb" "$tarname.tar.gz" "$rpm" "$flatpak" > SHA256SUMS)
echo "== done"
ls -la "$dist"
