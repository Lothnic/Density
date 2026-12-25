#!/bin/bash
# Package an already built Density bridge. See README.md for the build and test steps.
set -euo pipefail
umask 022
cd "$(dirname "$0")/.."
root=$PWD
godot=${GODOT:-godot}
version=$(sed -n 's/^config\/version="\([0-9.]*\)"$/\1/p' godot/project.godot)
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && $(dpkg --print-architecture) == amd64 ]]
out=${OUT:-"$root/build/releases"}
mkdir -p "$out"
out=$(realpath "$out")
stage=$(mktemp -d "$out/.density.XXXXXXXX")
trap 'rm -rf "$stage"' EXIT
name="Density-$version-linux-x86_64"
app="$stage/$name"
mkdir "$app"
"$godot" --headless --path godot --import
"$godot" --headless --path godot --export-release Linux "$app/density"
test -x "$app/density" && test -s "$app/libdensity.so" || exit 1
cmp godot/bin/libdensity.so "$app/libdensity.so"
cmp godot/bin/density-engine "$app/density-engine"
chmod 755 "$app/density-engine"
"$app/density-engine" films
"$godot" --headless --path godot --script "$root/scripts/godot_notices.gd" -- "$app/NOTICES.txt"
test -s "$app/NOTICES.txt"
cat "${GODOT_CPP_LICENSE:-build/density/_deps/godot-cpp-src/LICENSE.md}" godot/fonts/OFL.txt >> "$app/NOTICES.txt"

# Keep the export, GDExtension and renderer together. The Vulkan driver comes from the host.
cd "$stage"
pkg=density-darkroom
deb="${pkg}_${version}_amd64.deb"
mkdir -p debian
mkdir -p pkg/{DEBIAN,usr/bin,usr/lib/density,usr/share/applications}
cat > debian/control <<META
Source: $pkg
Section: graphics
Priority: optional
Maintainer: Lothnic <Lothnic@users.noreply.github.com>

Package: $pkg
Architecture: amd64
Description: Desktop darkroom for RAW photographs
META
install -m755 "$app/density" "$app/density-engine" pkg/usr/lib/density/
install -m644 "$app/libdensity.so" pkg/usr/lib/density/
deps=$(dpkg-shlibdeps -O -epkg/usr/lib/density/density -epkg/usr/lib/density/libdensity.so -epkg/usr/lib/density/density-engine)
[[ $deps == shlibs:Depends=?* ]]
cat > pkg/DEBIAN/control <<META
Package: $pkg
Version: $version
Architecture: amd64
Section: graphics
Priority: optional
Maintainer: Lothnic <Lothnic@users.noreply.github.com>
Depends: ${deps#shlibs:Depends=}
Description: Density desktop darkroom
 Develop photographs on virtual film and save prints as JPEG or TIFF.
 Requires an x86-64-v3 CPU and Vulkan with 64-bit shader support.
META
install -Dm644 "$app/NOTICES.txt" "pkg/usr/share/doc/$pkg/copyright"
install -Dm644 "$root/godot/icon.svg" "pkg/usr/share/icons/hicolor/scalable/apps/$pkg.svg"
ln -s ../lib/density/density pkg/usr/bin/density
cat > "pkg/usr/share/applications/$pkg.desktop" <<META
[Desktop Entry]
Type=Application
Name=Density
Comment=Develop photographs and make prints
Exec=density
Icon=$pkg
Categories=Graphics;Photography;
Terminal=false
META
desktop-file-validate "pkg/usr/share/applications/$pkg.desktop"
dpkg-deb --root-owner-group --build pkg "$out/$deb"
printf 'Density %s for Linux x86-64-v3\nKeep density, density-engine and libdensity.so together. Run ./density from this directory.\nTested on Ubuntu 26.04. Requires Vulkan and these system packages:\n%s\n' "$version" "${deps#shlibs:Depends=}" > "$app/README.txt"
tar --owner=0 --group=0 -czf "$out/$name.tar.gz" "$name"
cd "$out"
sha256sum "$deb" "$name.tar.gz" > SHA256SUMS
sha256sum -c SHA256SUMS
