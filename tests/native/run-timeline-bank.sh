#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
source "$repo/tests/native/automation-runtime.sh"
automation_runtime_create_scratch timeline-bank
automation_runtime_setup "$root" timeline-bank-probe
g++ -std=c++17 -fPIC -shared "$repo/tests/native/timeline-bank-probe.cpp" -o "$root/probe.so" $(pkg-config --cflags --libs Qt6Widgets) -I/usr/include/obs -lobs -lobs-frontend-api
home="$root/home";cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/timeline/data" "$cfg/plugins/timeline-bank-probe/bin/64bit" "$cfg/plugin_config/timeline"
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
cp "$root/probe.so" "$cfg/plugins/timeline-bank-probe/bin/64bit/timeline-bank-probe.so"
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
printf '%s\n' '{"events":[{"id":"legacy-cue","time":9000,"type":15,"data":100}],"settings":{"loop":true,"endTime":10}}' >"$cfg/plugin_config/timeline/timeline.json"
cp "$cfg/plugin_config/timeline/timeline.json" "$root/original.json"
for phase in initial restart corrupt; do
  args=(); expected=11
  if [[ "$phase" == restart ]]; then args+=(BANK_RESTART=1); expected=4; fi
  if [[ "$phase" == corrupt ]]; then args+=(BANK_CORRUPT=1); expected=2; fi
  set +e
  timeout 30s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 "${args[@]}" "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/$phase.log" 2>&1
  rc=$?
  set -e
  automation_runtime_verify "$root/$phase.log"
  echo "$phase EXIT=$rc"
  grep 'BANK ' "$root/$phase.log" || true
  [[ "$rc" == 0 ]]
  [[ $(grep -c 'BANK .*=[1]$' "$root/$phase.log") == "$expected" ]]
  ! grep -q 'BANK .*=[0]$' "$root/$phase.log"
  cmp "$root/original.json" "$cfg/plugin_config/timeline/timeline.json"
  python3 - "$cfg/basic/scenes" "$phase" "$root/invalid.txt" <<'PY2'
import json,pathlib,sys
folder,phase,invalid=sys.argv[1:]
docs=[(p,json.loads(p.read_text())) for p in pathlib.Path(folder).glob("*.json")]
assert len(docs)==2,docs
bp,bd=next((p,d) for p,d in docs if d["name"]=="Timeline bank B")
ap,ad=next((p,d) for p,d in docs if d["name"]!="Timeline bank B")
a=json.loads(ad["modules"]["timeline_bank_v1"])
assert len(a["timelines"])==2 and a["timelines"][1]["name"]=="Second renamed"
assert a["timelines"][0]["document"]["events"][0]["id"]=="legacy-cue"
assert a["timelines"][1]["document"]["events"]==[]
if phase=="corrupt":
    assert bd["modules"]["timeline_bank_v1"]==pathlib.Path(invalid).read_text()
else:
    b=json.loads(bd["modules"]["timeline_bank_v1"])
    assert len(b["timelines"])==1 and b["timelines"][0]["document"]["events"]==[]
    assert b["timelines"][0]["document"]["settings"]["snap"] is True
    if phase=="restart":
        b["version"]=99
        raw=json.dumps(b,indent=2)+chr(10)
        pathlib.Path(invalid).write_text(raw)
        bd["modules"]["timeline_bank_v1"]=raw
        bp.write_text(json.dumps(bd))
print("bank payload and legacy file verified")
PY2
done
