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

cp build/liveforge.exe "$stage/"
echo "Deploying Qt runtime and QML modules"
windeployqt --release --no-translations --qmldir apps/desktop "$stage/liveforge.exe"
test -f "$stage/qml/QtQuick/Controls/qtquickcontrols2plugin.dll"
cat > "$stage/qt.conf" <<'EOF'
[Paths]
Prefix = .
Plugins = .
QmlImports = qml
EOF

plugins=(
    coreelements alpha app audioconvert audiomixer audioparsers audioresample audiotestsrc
    autodetect avi compositor d3d11 flv flac imagefreeze inter isomp4 jpeg level libav
    matroska mediafoundation mpegtsdemux mpegtsmux multifile playback png rawparse rtmp2 rtp
    rtpmanager rtsp srt typefindfunctions udp videoconvertscale videocrop videofilter
    videoparsersbad videorate videotestsrc volume wasapi2 wavparse x264
)
mkdir -p "$stage/gstreamer-1.0" "$stage/gio-modules"
for plugin in "${plugins[@]}"; do
    cp "$MINGW_PREFIX/lib/gstreamer-1.0/libgst$plugin.dll" "$stage/gstreamer-1.0/"
done
cp "$MINGW_PREFIX/libexec/gstreamer-1.0/gst-plugin-scanner.exe" "$stage/"
cp "$MINGW_PREFIX/lib/gio/modules/libgioopenssl.dll" "$stage/gio-modules/"
cp -L "$MINGW_PREFIX/etc/ssl/certs/ca-bundle.crt" "$stage/ca-bundle.crt"

declare -A examined=()
queue=()
installed_files=()
while IFS= read -r -d '' file; do
    queue+=("$file")
done < <(find "$stage" -type f \( -iname '*.dll' -o -iname '*.exe' \) -print0)

for (( index=0; index<${#queue[@]}; )); do
    batch=("${queue[@]:index:32}")
    index=$((index + ${#batch[@]}))
    for file in "${batch[@]}"; do
        basename=${file##*/}
        case "${file#"$stage/"}" in
            gstreamer-1.0/*) installed="$MINGW_PREFIX/lib/gstreamer-1.0/$basename" ;;
            gio-modules/*) installed="$MINGW_PREFIX/lib/gio/modules/$basename" ;;
            gst-plugin-scanner.exe) installed="$MINGW_PREFIX/libexec/gstreamer-1.0/$basename" ;;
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
    } | sort -u
)
mkdir -p "$stage/third-party"
for package in "${packages[@]}"; do
    pacman -Q "$package"
    while IFS= read -r file; do
        if [[ $file == */share/licenses/* && -f "$file" ]]; then
            install -Dm644 "$file" "$stage/third-party/$package/${file##*/}"
        fi
    done < <(pacman -Qlq "$package")
done | sort > "$stage/third-party/MSYS2-packages.txt"

output="$root/dist/LiveForge-$version-windows-x64-setup.exe"
echo "Compiling the setup executable"
MSYS2_ARG_CONV_EXCL='-D' makensis \
    "-DAPP_VERSION=$version" "-DSTAGE_DIR=$(cygpath -w "$stage")" \
    "-DOUTPUT_FILE=$(cygpath -w "$output")" packaging/windows/installer.nsi
test -s "$output"
python packaging/installer_sbom.py "$output" dist/windows-x64.spdx.json \
    --windows-packages "$stage/third-party/MSYS2-packages.txt" --version "$version"
