#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
cd "$root"
: "${MINGW_PREFIX:?Use the MSYS2 UCRT64 shell}"
if [[ ${MSYSTEM:-} != UCRT64 ]]; then
    echo "Use the MSYS2 UCRT64 shell." >&2
    exit 1
fi

version=$(sed -nE 's/^project\(LiveForge VERSION ([0-9.]+) .*/\1/p' CMakeLists.txt)
test -n "$version"
mkdir -p dist
stage=$(mktemp -d "$root/build/windows-package.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT

cp "${LIVEFORGE_BUILD_DIR:-build}/liveforge.exe" "$stage/"
mkdir -p "$stage/graphics"
cp assets/{lower-third,ticker,clock,scoreboard}.html "$stage/graphics/"
echo "Deploying Qt runtime and QML modules"
windeployqt --release --no-translations --qmldir apps/desktop "$stage/liveforge.exe"
test -f "$stage/qml/QtQuick/Controls/qtquickcontrols2plugin.dll"
test -f "$stage/Qt6WebSockets.dll"
cat > "$stage/qt.conf" <<'EOF'
[Paths]
Prefix = .
Plugins = .
QmlImports = qml
EOF

plugins=(
    coreelements alpha app aiff audiobuffersplit audioconvert audiomixer audioparsers audioresample audiotestsrc
    autodetect avi compositor d3d11 deinterlace flv flac hls imagefreeze inter isomp4 jpeg level libav
    matroska mediafoundation mpg123 mpegpsdemux mpegtsdemux mpegtsmux multifile ogg opus opusparse playback png rawparse rtmp2 rtp
    rtpmanager rtsp soup srt typefindfunctions udp videobox videoconvertscale videocrop videofilter
    videoparsersbad videorate videotestsrc volume vorbis wasapi2 wavparse x264
)
mkdir -p "$stage/gstreamer-1.0" "$stage/gio-modules"
for plugin in "${plugins[@]}"; do
    cp "$MINGW_PREFIX/lib/gstreamer-1.0/libgst$plugin.dll" "$stage/gstreamer-1.0/"
done
if [[ -f "$MINGW_PREFIX/lib/gstreamer-1.0/libgstdecklink.dll" ]]; then
    cp "$MINGW_PREFIX/lib/gstreamer-1.0/libgstdecklink.dll" "$stage/gstreamer-1.0/"
fi
cp "$MINGW_PREFIX/libexec/gstreamer-1.0/gst-plugin-scanner.exe" "$stage/"
cp "$MINGW_PREFIX/lib/gio/modules/libgioopenssl.dll" "$stage/gio-modules/"
cp -L "$MINGW_PREFIX/etc/ssl/certs/ca-bundle.crt" "$stage/ca-bundle.crt"

# Browser sources use the installed Edge/Chrome with an isolated profile.
# Bundle the worker runtime so users do not need to install Python themselves.
cp "$MINGW_PREFIX/bin/python.exe" "$stage/"
python - "$MINGW_PREFIX" "$stage" <<'PY'
import pathlib, shutil, sys, zipfile
prefix, stage = map(pathlib.Path, sys.argv[1:])
version = f"python{sys.version_info.major}.{sys.version_info.minor}"
stdlib = prefix / "lib" / version
destination = stage / "lib"
destination.mkdir(exist_ok=True)
with zipfile.ZipFile(destination / f"python{sys.version_info.major}{sys.version_info.minor}.zip", "w", zipfile.ZIP_DEFLATED) as archive:
    for source in stdlib.rglob("*.py"):
        relative = source.relative_to(stdlib)
        if not set(relative.parts) & {"site-packages", "test", "tests", "tkinter", "idlelib", "ensurepip", "__pycache__"}:
            archive.write(source, relative.as_posix())
shutil.copytree(stdlib / "lib-dynload", destination / version / "lib-dynload")
shutil.copy2(stdlib / "os.py", destination / version / "os.py")
PY

declare -A examined=()
queue=()
installed_files=()
while IFS= read -r -d '' file; do
    queue+=("$file")
done < <(find "$stage" -type f \( -iname '*.dll' -o -iname '*.exe' -o -iname '*.pyd' \) -print0)

for (( index=0; index<${#queue[@]}; )); do
    batch=("${queue[@]:index:32}")
    index=$((index + ${#batch[@]}))
    for file in "${batch[@]}"; do
        basename=${file##*/}
        case "${file#"$stage/"}" in
            gstreamer-1.0/*) installed="$MINGW_PREFIX/lib/gstreamer-1.0/$basename" ;;
            gio-modules/*) installed="$MINGW_PREFIX/lib/gio/modules/$basename" ;;
            gst-plugin-scanner.exe) installed="$MINGW_PREFIX/libexec/gstreamer-1.0/$basename" ;;
            lib/python*) installed="$MINGW_PREFIX/${file#"$stage/"}" ;;
            qml/*) installed="$MINGW_PREFIX/share/qt6/${file#"$stage/"}" ;;
            */*) installed="$MINGW_PREFIX/share/qt6/plugins/${file#"$stage/"}" ;;
            *) installed="$MINGW_PREFIX/bin/$basename" ;;
        esac
        if [[ -f "$installed" ]]; then
            installed_files+=("$installed")
        fi
    done
    imports=$(objdump -p "${batch[@]}" | awk '/DLL Name:/ {print $3}' | sort -u)
    for dll in $imports; do
        key=${dll,,}
        if [[ ${examined[$key]+present} ]]; then
            continue
        fi
        examined[$key]=1
        if [[ -f "$MINGW_PREFIX/bin/$dll" && ! -f "$stage/$dll" ]]; then
            cp "$MINGW_PREFIX/bin/$dll" "$stage/$dll"
            queue+=("$stage/$dll")
        fi
    done
done

echo "Recording the bundled runtime versions and notices"
installed_files+=("$MINGW_PREFIX/etc/ssl/certs/ca-bundle.crt")
mapfile -t packages < <(
    {
        pacman -Qoq -- "${installed_files[@]}"
        pacman -Qq mingw-w64-ucrt-x86_64-nsis
        pacman -Qq mingw-w64-ucrt-x86_64-python
    } | sort -u
)
mkdir -p "$stage/third-party"
install -m644 assets/THIRD_PARTY_NOTICES.txt "$stage/third-party/THIRD_PARTY_NOTICES.txt"
for package in "${packages[@]}"; do
    pacman -Q "$package"
    while IFS= read -r file; do
        if [[ $file == */share/licenses/* && -f "$file" ]]; then
            install -Dm644 "$file" "$stage/third-party/$package/${file##*/}"
        fi
    done < <(pacman -Qlq "$package")
done | sort > "$stage/third-party/MSYS2-packages.txt"
pacman -Qi "${packages[@]}" > "$stage/third-party/MSYS2-package-details.txt"

output="$root/dist/LiveForge-$version-windows-x64-setup.exe"
echo "Compiling the setup executable"
MSYS2_ARG_CONV_EXCL='-D' makensis \
    "-DAPP_VERSION=$version" "-DSTAGE_DIR=$(cygpath -w "$stage")" \
    "-DOUTPUT_FILE=$(cygpath -w "$output")" packaging/windows/installer.nsi
test -s "$output"
python packaging/installer_sbom.py "$output" dist/windows-x64.spdx.json \
    --windows-packages "$stage/third-party/MSYS2-packages.txt" --version "$version"
if [[ ${LIVEFORGE_PORTABLE:-0} == 1 ]]; then
    mkdir -p "$root/dist/LiveForge-$version-windows-x64"
    cp -R "$stage/." "$root/dist/LiveForge-$version-windows-x64/"
fi
