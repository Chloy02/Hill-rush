# SPDX-FileCopyrightText: 2026 Hill Rush contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# RPM for Fedora, RHEL/AlmaLinux/Rocky, openSUSE. Packages the binary that
# scripts/build-release.sh already built and tested; it passes in
#   hr_version  the game version
#   hr_stage    the staging dir (hillrush, icons/, THIRD-PARTY-LICENSES.txt)
#   hr_linux    packaging/linux (desktop file, metainfo)
Name:           hillrush
Version:        %{hr_version}
Release:        1
Summary:        Physics-based hill climb driving game
License:        GPL-3.0-or-later
URL:            https://github.com/Chloy02/Hill-rush
ExclusiveArch:  x86_64

# GLFW loads the X11 extensions and OpenGL at run time, so rpm can't find them
# itself. Sonames instead of package names work on Fedora and openSUSE alike.
Requires:       libX11.so.6()(64bit)
Requires:       libXrandr.so.2()(64bit)
Requires:       libXinerama.so.1()(64bit)
Requires:       libXcursor.so.1()(64bit)
Requires:       libXi.so.6()(64bit)
Requires:       libGL.so.1()(64bit)
Recommends:     (libpulse.so.0()(64bit) or libasound.so.2()(64bit))

# Already stripped; no debuginfo package or post-install processing.
%global debug_package %{nil}
%global __os_install_post %{nil}
%define _build_id_links none

%description
Drive as far as you can over endless, ever steeper hills. Manage your fuel,
collect coins, pull off flips and big air for bonuses, and spend your coins
on upgrades, new vehicles and new stages. Race up to three friends online.

%install
install -Dm755 %{hr_stage}/hillrush %{buildroot}%{_bindir}/hillrush
install -Dm644 %{hr_linux}/io.github.hillrush.HillRush.desktop %{buildroot}%{_datadir}/applications/io.github.hillrush.HillRush.desktop
install -Dm644 %{hr_linux}/io.github.hillrush.HillRush.metainfo.xml %{buildroot}%{_datadir}/metainfo/io.github.hillrush.HillRush.metainfo.xml
for size in 32 48 64 128 256 512; do
    install -Dm644 %{hr_stage}/icons/$size.png %{buildroot}%{_datadir}/icons/hicolor/${size}x${size}/apps/io.github.hillrush.HillRush.png
done
install -Dm644 %{hr_stage}/COPYING %{buildroot}%{_datadir}/licenses/hillrush/COPYING
install -Dm644 %{hr_stage}/THIRD-PARTY-LICENSES.txt %{buildroot}%{_datadir}/licenses/hillrush/THIRD-PARTY-LICENSES.txt
install -d %{buildroot}%{_datadir}/licenses/hillrush/LICENSES
install -m644 %{hr_stage}/LICENSES/*.txt %{buildroot}%{_datadir}/licenses/hillrush/LICENSES/

%files
%{_bindir}/hillrush
%{_datadir}/applications/io.github.hillrush.HillRush.desktop
%{_datadir}/metainfo/io.github.hillrush.HillRush.metainfo.xml
%{_datadir}/icons/hicolor/*/apps/io.github.hillrush.HillRush.png
%{_datadir}/licenses/hillrush/
