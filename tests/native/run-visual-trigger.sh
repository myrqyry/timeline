#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"; soma="$(realpath "$2")"; soma_data="$(realpath "$3")"
source "$repo/tests/native/automation-runtime.sh"
automation_runtime_create_scratch timeline-visual
automation_runtime_setup "$root" visual-trigger-probe
home="$root/home";cfg="$home/.config/obs-studio"
for id in timeline live-latent-lab-soma visual-trigger-probe; do
  mkdir -p "$cfg/plugins/$id/bin/64bit" "$cfg/plugins/$id/data"
done
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp "$soma" "$cfg/plugins/live-latent-lab-soma/bin/64bit/live-latent-lab-soma.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
cp -a "$soma_data/." "$cfg/plugins/live-latent-lab-soma/data/"
g++ -std=c++17 -fPIC -shared "$repo/tests/native/visual-trigger-probe.cpp" -o "$cfg/plugins/visual-trigger-probe/bin/64bit/visual-trigger-probe.so" $(pkg-config --cflags --libs Qt6Widgets Qt6Test) -I/usr/include/obs -lobs -lobs-frontend-api
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
# The standard helper checks the explicit loaded inventory. Add only Soma.
automation_modules+=(live-latent-lab-soma)
for phase in initial restart; do
  args=(); expected=14
  if [[ "${VIS_TEMPLATE:-}" == 1 ]]; then args+=(VIS_TEMPLATE=1); expected=15; fi
  if [[ "${VIS_SEARCH:-}" == 1 ]]; then args+=(VIS_SEARCH=1); expected=15; fi
  if [[ "${VIS_HSV:-}" == 1 ]]; then args+=(VIS_HSV=1); expected=15; fi
  if [[ "${VIS_SHAPE:-}" == 1 ]]; then args+=(VIS_SHAPE=1); fi
  if [[ "${VIS_FEATURE:-}" == 1 ]]; then args+=(VIS_FEATURE=1); expected=15; fi
  if [[ "$phase" == restart ]]; then args+=(VIS_RESTART=1); expected=13; fi
  if [[ "${VIS_EDIT:-}" == 1 ]]; then args+=(VIS_EDIT=1); expected=$((expected+1)); fi
  if [[ "${VIS_FLOW:-}" == 1 ]]; then args+=(VIS_FLOW=1); expected=$((expected+1)); fi
  set +e
  timeout 45s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 "${args[@]}" "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/$phase.log" 2>&1
  rc=$?
  set -e
  grep VISPROBE "$root/$phase.log" || true
  echo "$phase EXIT=$rc"
  [[ "$rc" == 0 ]]
  automation_runtime_verify "$root/$phase.log"
  grep -q 'live-latent-lab-soma.so' "$root/$phase.log"
  [[ $(grep -c 'VISPROBE .*=[1]$' "$root/$phase.log") == "$expected" ]]
  ! grep -q 'VISPROBE .*=[0]$' "$root/$phase.log"
done
