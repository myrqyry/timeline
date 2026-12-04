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
scene="$cfg/basic/scenes/Untitled.json"
for phase in seed malformed oversized future invalid-rule cancel replace valid missing; do
  args=(RHYTHM_PERSISTENCE_PROBE=1)
  case "$phase" in
    cancel) args+=(RHYTHM_EDIT=1);;
    replace) args+=(RHYTHM_EDIT=1 RHYTHM_REPLACE=1);;
  esac
  if [[ "$phase" != seed ]]; then
    python3 - "$scene" "$phase" "$root/expected.txt" <<'PY2'
import json, pathlib, sys
scene,phase,expected=sys.argv[1:]
p=pathlib.Path(scene)
d=json.loads(p.read_text())
raw={
 'malformed':'{ broken',
 'oversized':'x'*65537,
 'future':'{"version":42,"enabled":true,"rules":{"3:-1":"start"}}',
 'invalid-rule':'{"version":1,"enabled":true,"rules":{"3:-1":"start","3:0":123}}',
 'cancel':'{ broken cancel',
 'replace':'{ broken replace',
 'missing':'',
 'valid':'{"version":1,"enabled":true,"rules":{"3:-1":"start"}}'
}[phase]
if phase=='missing':
    d.setdefault('modules',{}).pop('timeline_rhythm_triggers_v1',None)
else:
    d.setdefault('modules',{})['timeline_rhythm_triggers_v1']=raw
p.write_text(json.dumps(d))
pathlib.Path(expected).write_text(raw)
PY2
  fi
  set +e
  timeout 24s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 "${args[@]}" "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/$phase.log" 2>&1
  rc=$?
  set -e
  automation_runtime_verify "$root/$phase.log"
  [[ "$rc" == 0 ]]
  grep CHATTRIG "$root/$phase.log"
  ! grep -q 'CHATTRIG .*=[0]$' "$root/$phase.log"
  if [[ "$phase" != seed ]]; then
    python3 - "$scene" "$phase" "$root/expected.txt" <<'PY2'
import json,pathlib,sys
scene,phase,expected=sys.argv[1:]
raw=json.loads(pathlib.Path(scene).read_text())['modules']['timeline_rhythm_triggers_v1']
before=pathlib.Path(expected).read_text()
if phase in ('replace','missing'):
    ok=json.loads(raw)=={"version":1,"enabled":False,"rules":{}}
elif phase=='valid':
    ok=json.loads(raw)==json.loads(before)
else:
    ok=raw==before
print(f"rhythm_{phase}={int(ok)}")
if not ok: sys.exit(1)
PY2
  fi
done
