#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
source "$repo/tests/native/automation-runtime.sh"
root=$(mktemp -d "${TMPDIR:-/tmp}/timeline-viewer-counter.XXXXXX")
echo "Evidence: $root"
trap 'rc=$?; if [[ "$rc" == 0 && "${OBS_TEST_KEEP_EVIDENCE:-}" != 1 ]]; then rm -rf -- "$root"; else echo "Evidence retained: $root"; fi' EXIT
automation_runtime_setup "$root" chat-trigger-probe
g++ -std=c++17 -fPIC -shared "$repo/tests/native/chat-trigger-probe.cpp" -o "$root/probe.so" $(pkg-config --cflags --libs Qt6Widgets) -I/usr/include/obs -lobs -lobs-frontend-api
home="$root/home";cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/timeline/data" "$cfg/plugins/chat-trigger-probe/bin/64bit"
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
cp "$root/probe.so" "$cfg/plugins/chat-trigger-probe/bin/64bit/chat-trigger-probe.so"
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
for phase in initial restart; do
  args=(VIEWER_COUNTER_PROBE=1)
  expected=5
  if [[ "$phase" == restart ]]; then
    args+=(VIEWER_COUNTER_RESTART=1)
    expected=3
  fi
  set +e
  timeout 28s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 "${args[@]}" "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/$phase.log" 2>&1
  rc=$?
  set -e
  automation_runtime_verify "$root/$phase.log"
  echo "$phase EXIT=$rc"
  grep CHATTRIG "$root/$phase.log" || true
  [[ "$rc" == 0 ]]
  [[ $(grep -c 'CHATTRIG .*=[1]$' "$root/$phase.log") == "$expected" ]]
  ! grep -q 'CHATTRIG .*=[0]$' "$root/$phase.log" || exit 1
done
