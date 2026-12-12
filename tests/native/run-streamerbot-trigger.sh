#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
if [[ "${2:-}" != --native ]]; then
  chatbus="$(realpath "${CHATBUS_REPO:-$repo/../chatbus}")"
  exec node "$repo/tests/native/streamerbot-fixture.mjs" "$0" "$module" "$chatbus"
fi
source "$repo/tests/native/automation-runtime.sh"
automation_runtime_create_scratch timeline-streamerbot-trigger
automation_runtime_setup "$root" chat-trigger-probe
g++ -std=c++17 -fPIC -shared "$repo/tests/native/chat-trigger-probe.cpp" -o "$root/probe.so" $(pkg-config --cflags --libs Qt6Widgets) -I/usr/include/obs -lobs -lobs-frontend-api
home="$root/home";cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/timeline/data" "$cfg/plugins/chat-trigger-probe/bin/64bit"
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
cp "$root/probe.so" "$cfg/plugins/chat-trigger-probe/bin/64bit/chat-trigger-probe.so"
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
set +e
timeout 32s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 STREAMERBOT_PROBE=1 "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/obs.log" 2>&1
rc=$?
set -e
automation_runtime_verify "$root/obs.log"
echo "OBS_EXIT=$rc"
grep CHATTRIG "$root/obs.log" || true
[[ "$rc" == 0 ]]
[[ $(grep -c 'CHATTRIG .*=[1]$' "$root/obs.log") == 9 ]]
! grep -q 'CHATTRIG .*=[0]$' "$root/obs.log"
