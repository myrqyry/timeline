#!/usr/bin/env bash
# Offline native OBS 32 preview, real Qt widgets and original synthetic artwork.
set -euo pipefail
cd "$(dirname "$0")/.."
repo="$PWD"
output=$(realpath -m "${1:?New output directory required}")
[[ ! -e "$output" ]]
git diff --quiet HEAD -- src CMakeLists.txt
revision=$(git rev-parse HEAD)
mkdir -p "$output"
work=$(mktemp -d /tmp/timeline-showcase.XXXXXXXX)
mkdir -p "$work/modules" "$work/resources/timeline" "$work/resources/showcase-probe" "$work/bundled" "$work/empty" "$work/assets" "$work/home/config/obs-studio" "$work/home/runtime" "$work/shots" "$work/home/data/fonts/colorway"
chmod 700 "$work/home/runtime"
cleanup(){ rm -rf -- "$work"; }
trap cleanup EXIT
cmake --build build_x86_64 --target timeline -j2 >"$output/build.log" 2>&1
cp build_x86_64/timeline.so "$work/modules/timeline.so"
cp -a data/. "$work/resources/timeline/"
g++ -std=c++17 -fPIC -shared -I/usr/include/obs tests/native/showcase-probe.cpp $(pkg-config --cflags --libs Qt6Widgets Qt6Test) -lobs -lobs-frontend-api -o "$work/modules/showcase-probe.so"
bundled=/usr/lib/x86_64-linux-gnu/obs-plugins
for m in obs-ffmpeg obs-x264 obs-outputs rtmp-services obs-transitions image-source obs-filters text-freetype2; do cp "$bundled/$m.so" "$work/bundled/"; done
cfg="$work/home/config/obs-studio"
if [[ "${TIMELINE_SHOWCASE_STOCK:-0}" == 1 ]]; then
  theme_id=com.obsproject.Yami.Original
else
  installed="${XDG_CONFIG_HOME:-$HOME/.config}/obs-studio"
  variant="${TIMELINE_SHOWCASE_THEME:-Colorway-Neumorphic-OsakaJade-Perceptual.ovt}"
  [[ "$variant" =~ ^Colorway-Neumorphic-[A-Za-z0-9-]+\.ovt$ ]]
  mkdir -p "$cfg/themes"
  cp "$installed/themes/Colorway.obt" "$installed/themes/Colorway-Neumorphic.obt" "$installed/themes/$variant" "$cfg/themes/"
  cp -a "$installed/themes/icons" "$cfg/themes/"
  cp "${XDG_DATA_HOME:-$HOME/.local/share}/fonts/colorway/BricolageGrotesqueVariable.ttf" "$work/home/data/fonts/colorway/"
  theme_id=$(sed -n "s/^    id: '\([^']*\)';$/\1/p" "$cfg/themes/$variant")
  [[ "$theme_id" =~ ^com\.myrqyry\.Colorway\.Neumorphic\. ]]
fi
python3 tests/native/showcase-fixture.py "$cfg" "$work/assets" "$theme_id"
printf 'Source revision: %s\nTheme: %s\nModule SHA256: %s\nProbe SHA256: %s\n' "$revision" "$theme_id" "$(sha256sum "$work/modules/timeline.so"|cut -d' ' -f1)" "$(sha256sum tests/native/showcase-probe.cpp|cut -d' ' -f1)" >"$output/provenance.txt"
obs --version >>"$output/provenance.txt"
set +e
env -i PATH=/usr/bin:/bin LANG=C.UTF-8 TMPDIR="$work" HOME="$work/home" XDG_CONFIG_HOME="$work/home/config" XDG_DATA_HOME="$work/home/data" XDG_CACHE_HOME="$work/home/cache" XDG_RUNTIME_DIR="$work/home/runtime" OBS_PLUGINS_PATH="$work/modules" OBS_PLUGINS_DATA_PATH="$work/resources" TIMELINE_SHOWCASE_OUTPUT="$work/shots" TIMELINE_SHOWCASE_STOCK="${TIMELINE_SHOWCASE_STOCK:-0}" QT_QPA_PLATFORM=xcb LIBGL_ALWAYS_SOFTWARE=1 MESA_SHADER_CACHE_DISABLE=true LP_NUM_THREADS=2 DBUS_SESSION_BUS_ADDRESS="unix:path=$work/home/runtime/nonexistent" DBUS_SYSTEM_BUS_ADDRESS="unix:path=$work/home/runtime/nonexistent" PULSE_SERVER="unix:$work/home/runtime/nonexistent-pulse" CUDA_VISIBLE_DEVICES="" xvfb-run -a -s '-screen 0 1600x1000x24' timeout --kill-after=5 80 bwrap --unshare-net --die-with-parent --ro-bind / / --bind "$work" "$work" --tmpfs /home --tmpfs /run/user --dev /dev --proc /proc --ro-bind "$work/bundled" "$bundled" --ro-bind "$work/empty" /usr/local/lib/obs-plugins --ro-bind "$work/assets" /mnt --chdir "$work" /usr/bin/obs --multi --disable-shutdown-check --disable-missing-files-check >"$output/obs.log" 2>&1
rc=$?
set -e
cp -a "$work/shots/." "$output/"
grep TIMELINE_SHOWCASE "$output/obs.log" || true
echo "OBS_EXIT=$rc" >>"$output/provenance.txt"
[[ "$rc" == 0 ]] && grep -qx PASS "$output/receipt.txt"
! grep -Eq 'TIMELINE_SHOWCASE .*=[0]$' "$output/obs.log"
[[ $(git rev-parse HEAD) == "$revision" ]]
git diff --quiet HEAD -- src CMakeLists.txt
