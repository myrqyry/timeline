#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
source "$repo/tests/native/automation-runtime.sh"
automation_runtime_create_scratch timeline-cue-repair
automation_runtime_setup "$root" cue-repair-probe
g++ -std=c++17 -fPIC -shared "$repo/tests/native/cue-repair-probe.cpp" -o "$root/probe.so" $(pkg-config --cflags --libs Qt6Widgets) -I/usr/include/obs -lobs -lobs-frontend-api
home="$root/home";cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/timeline/data" "$cfg/plugins/cue-repair-probe/bin/64bit" "$cfg/plugin_config/timeline"
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
cp "$root/probe.so" "$cfg/plugins/cue-repair-probe/bin/64bit/cue-repair-probe.so"
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
cat >"$cfg/plugin_config/timeline/timeline.json" <<'JSON'
{"events":[{"id":"first","time":200,"type":7,"source":"Repair source","filter":"Missing filter","data":"filter:v1:aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa:bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb"},{"id":"visible","time":600,"type":5,"source":"Missing item","data":"scene-item:v1:aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa:1:bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb"},{"id":"last","time":1200,"type":6,"source":"Repair source","filter":"Missing filter","data":"filter:v1:aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa:bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb"},{"id":"scene","time":1700,"type":0,"source":"Missing scene"}],"settings":{"endTime":2.2}}
JSON
for phase in initial restart; do
  args=(); expected=10
  if [[ "$phase" == restart ]]; then args+=(REPAIR_RESTART=1); expected=5; fi
  set +e
  timeout 30s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 "${args[@]}" "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/$phase.log" 2>&1
  rc=$?
  set -e
  automation_runtime_verify "$root/$phase.log"
  echo "$phase EXIT=$rc"
  grep 'REPAIR ' "$root/$phase.log" || true
  [[ "$rc" == 0 ]]
  [[ $(grep -c 'REPAIR .*=[1]$' "$root/$phase.log") == "$expected" ]]
  ! grep -q 'REPAIR .*=[0]$' "$root/$phase.log"
  python3 - "$cfg/basic/scenes" <<'PY2'
import json,pathlib,sys
docs=[json.loads(p.read_text()) for p in pathlib.Path(sys.argv[1]).glob("*.json")]
bank=json.loads(docs[0]["modules"]["timeline_bank_v1"])
cues=bank["timelines"][0]["document"]["events"]
assert [c["id"] for c in cues]==["first","visible","last","scene"]
assert cues[0]["data"]==cues[2]["data"] and cues[0]["filter"]=="Repair destination"
assert cues[1]["source"]=="Repair source" and cues[1]["data"].startswith("scene-item:v1:")
assert cues[3]["source"]=="Repair destination scene"
assert "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa" not in str(cues)
print("repaired identities persisted")
PY2
done
