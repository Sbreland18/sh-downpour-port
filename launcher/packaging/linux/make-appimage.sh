#!/bin/sh
# Builds dist/DownpourLauncher-x86_64.AppImage from a Linux release build of the launcher.
#
# Needs appimagetool (https://github.com/AppImage/appimagetool), which this script does not
# download: put it on PATH or point APPIMAGETOOL at it. Run from launcher/:
#     cargo build --release --locked
#     APPIMAGETOOL=/path/to/appimagetool-x86_64.AppImage sh packaging/linux/make-appimage.sh
# The runtime that starts the AppImage is the one inside the pinned appimagetool: without
# --runtime-file the tool would download an unpinned "continuous" build of it.
# Inside the AppImage the launcher uses $APPIMAGE as its own file (setup::launcher_exe), so
# Install copies the AppImage and Run Portable keeps its data beside it.
# Run-time requirement: libxkbcommon-x11 (Debian/Ubuntu: libxkbcommon-x11-0), loaded by Slint's
# window layer; desktop distributions and SteamOS normally have it (a minimal Ubuntu does not).
# The licence list of the crates goes inside it (usr/share/doc/downpour-launcher; needs python3 and cargo).
# Use the pinned appimagetool 1.9.1 (docs/third-party-licenses.md).
# The launcher links against the system's fontconfig, X11/xkbcommon and (at run time, through
# the loader) libvulkan.so.1; those come from the user's distribution, not the AppImage.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
launcher=$(cd "$here/../.." && pwd)
bin="${CARGO_TARGET_DIR:-$launcher/target}/release/DownpourLauncher"
tool=${APPIMAGETOOL:-$(command -v appimagetool || command -v appimagetool-x86_64.AppImage || true)}

[ -x "$bin" ] || { echo "no $bin: run 'cargo build --release --locked' first" >&2; exit 1; }
[ -n "$tool" ] && [ -x "$tool" ] || { echo "appimagetool not found: put it on PATH or set APPIMAGETOOL" >&2; exit 1; }

want=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0 # as in tools/fetch_sdks.py
have=$(sha256sum "$tool" | cut -d' ' -f1)
[ "$have" = "$want" ] || { echo "$tool is not the pinned appimagetool 1.9.1 (SHA-256 $have)" >&2; exit 1; }

app="$launcher/dist/AppDir"
rm -rf "$app"
mkdir -p "$app/usr/bin" "$app/usr/share/icons/hicolor/256x256/apps"
cp "$bin" "$app/usr/bin/DownpourLauncher"
cp "$launcher/../tools/icon/downpour-256.png" "$app/usr/share/icons/hicolor/256x256/apps/downpour-launcher.png"
cp "$launcher/../tools/icon/downpour-256.png" "$app/downpour-launcher.png"
mkdir -p "$app/usr/share/doc/downpour-launcher"
python3 -I "$launcher/tools/package.py" --licences "$app/usr/share/doc/downpour-launcher/THIRD-PARTY-LICENSES.txt"
cat > "$app/downpour-launcher.desktop" <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=Silent Hill Downpour Launcher
Comment=Silent Hill: Downpour PC port: launcher and builder
Exec=DownpourLauncher
Icon=downpour-launcher
Terminal=false
Categories=Game;
StartupWMClass=DownpourLauncher
DESKTOP
cat > "$app/AppRun" <<'APPRUN'
#!/bin/sh
here=$(dirname "$(readlink -f "$0")")
exec "$here/usr/bin/DownpourLauncher" "$@"
APPRUN
chmod +x "$app/AppRun"

out="$launcher/dist/DownpourLauncher-x86_64.AppImage"
runtime="$launcher/dist/runtime-x86_64"
head -c "$("$tool" --appimage-offset)" "$tool" > "$runtime"
ARCH=x86_64 "$tool" --runtime-file "$runtime" "$app" "$out"
rm -f "$runtime"
( cd "$launcher/dist" && sha256sum "$(basename "$out")" > "$(basename "$out").sha256" )
echo "built $out"
