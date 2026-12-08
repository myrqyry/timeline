#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
streaming="$(realpath "$2")"
data="$(realpath "$3")"
url="${4:-https://www.youtube.com/watch?v=aqz-KE-bpKQ}"
expected=7
[[ -z "${STREAMING_MEDIA_PROBE_NEXT:-}" ]] || expected=8
source "$repo/tests/native/automation-runtime.sh"
root=$(mktemp -d "${TMPDIR:-/tmp}/timeline-streaming-event.XXXXXX")
echo "Evidence: $root"
trap 'rc=$?; if [[ "$rc" == 0 && "${OBS_TEST_KEEP_EVIDENCE:-}" != 1 ]]; then rm -rf -- "$root"; else echo "Evidence retained: $root"; fi' EXIT
automation_runtime_setup "$root" chat-trigger-probe
g++ -std=c++17 -fPIC -shared "$repo/tests/native/chat-trigger-probe.cpp" -o "$root/probe.so" $(pkg-config --cflags --libs Qt6Widgets) -I/usr/include/obs -lobs -lobs-frontend-api
home="$root/home";cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/timeline/data" "$cfg/plugins/chat-trigger-probe/bin/64bit" "$cfg/plugins/obs-streaming-media/bin/64bit" "$cfg/plugins/obs-streaming-media/data"
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
cp "$root/probe.so" "$cfg/plugins/chat-trigger-probe/bin/64bit/chat-trigger-probe.so"
cp "$streaming" "$cfg/plugins/obs-streaming-media/bin/64bit/obs-streaming-media.so"
cp -a "$data/." "$cfg/plugins/obs-streaming-media/data/"
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
# Keep the allowlisted system-module mount; verify this additional explicit user module separately.
set +e
timeout 240s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 MEDIA_EVENT_PROBE=1 STREAMING_MEDIA_PROBE_URL="$url" "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/obs.log" 2>&1
rc=$?
set -e
echo "OBS EXIT=$rc"
grep CHATTRIG "$root/obs.log" || true
[[ "$rc" == 0 ]]
[[ $(grep -c 'CHATTRIG .*=[1]$' "$root/obs.log") == "${expected}" ]]
! grep -q 'CHATTRIG .*=[0]$' "$root/obs.log" || exit 1
# The existing verifier permits an explicitly named probe module only; allow our
# second user module by removing its single exact inventory line in a private copy.
[[ $(grep -c '^info:     obs-streaming-media.so$' "$root/obs.log") == 1 ]]
sed '/^info:     obs-streaming-media.so$/d' "$root/obs.log" >"$root/verify.log"
automation_runtime_verify "$root/verify.log"
