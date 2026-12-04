#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
root=$(mktemp -d /tmp/timeline-chat-trigger.XXXXXX)
echo "Evidence: $root"
source "$repo/tests/native/automation-runtime.sh"
automation_runtime_setup "$root" chat-trigger-probe
g++ -std=c++17 -fPIC -shared "$repo/tests/native/chat-trigger-probe.cpp" -o "$root/probe.so" $(pkg-config --cflags --libs Qt6Widgets) -I/usr/include/obs -lobs -lobs-frontend-api
home="$root/home";cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/timeline/data" "$cfg/plugins/chat-trigger-probe/bin/64bit"
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
cp "$root/probe.so" "$cfg/plugins/chat-trigger-probe/bin/64bit/chat-trigger-probe.so"
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
mkdir -p "$cfg/basic/profiles/Untitled" "$home/recordings"
cat >"$cfg/basic/profiles/Untitled/basic.ini" <<EOF
[General]
Name=Untitled
[Output]
Mode=Simple
[SimpleOutput]
FilePath=$home/recordings
RecFormat2=mkv
RecQuality=Stream
StreamEncoder=x264
VBitrate=1000
Preset=ultrafast
[Video]
BaseCX=640
BaseCY=360
OutputCX=640
OutputCY=360
FPSCommon=30
EOF
for phase in initial restart; do
  args=(LIFECYCLE_PROBE=1)
  [[ "$phase" != restart ]] || args+=(LIFECYCLE_RESTART=1)
  expected=10
  [[ "$phase" != restart ]] || expected=6
  set +e
  timeout 24s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 "${args[@]}" "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/$phase.log" 2>&1
  rc=$?
  set -e
  automation_runtime_verify "$root/$phase.log"
  echo "$phase EXIT=$rc"
  grep CHATTRIG "$root/$phase.log" || true
  [[ "$rc" == 0 ]]
  [[ $(grep -c 'CHATTRIG .*=[1]$' "$root/$phase.log") == "$expected" ]]
  ! grep -q 'CHATTRIG .*=[0]$' "$root/$phase.log"
done
[[ $(find "$home/recordings" -type f -name '*.mkv' -size +0c | wc -l) -ge 3 ]]
echo "Three local recording files verified"
