#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
source "$repo/tests/native/automation-runtime.sh"
automation_runtime_create_scratch timeline-chat-trigger
automation_runtime_setup "$root" chat-trigger-probe
g++ -std=c++17 -fPIC -shared "$repo/tests/native/chat-trigger-probe.cpp" -o "$root/probe.so" $(pkg-config --cflags --libs Qt6Widgets) -I/usr/include/obs -lobs -lobs-frontend-api
home="$root/home";cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/timeline/data" "$cfg/plugins/chat-trigger-probe/bin/64bit"
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
cp "$root/probe.so" "$cfg/plugins/chat-trigger-probe/bin/64bit/chat-trigger-probe.so"
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
set +e
timeout 24s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/obs.log" 2>&1
rc=$?
set -e
automation_runtime_verify "$root/obs.log"
echo "OBS_EXIT=$rc"
grep CHATTRIG "$root/obs.log" || true
[[ "$rc" == 0 ]]
[[ $(grep -c 'CHATTRIG .*=[1]$' "$root/obs.log") == 53 ]]
! grep -q 'CHATTRIG .*=[0]$' "$root/obs.log" || exit 1

# Verify the exact saved binding is loaded by a second actual OBS process.
set +e
timeout 24s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 CHAT_TRIGGER_RESTART=1 "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/restart.log" 2>&1
rc=$?
set -e
automation_runtime_verify "$root/restart.log"
echo "RESTART_EXIT=$rc"
grep CHATTRIG "$root/restart.log" || true
[[ "$rc" == 0 ]]
[[ $(grep -c 'CHATTRIG .*=[1]$' "$root/restart.log") == 14 ]]
! grep -q 'CHATTRIG .*=[0]$' "$root/restart.log" || exit 1

# Simulate the previous released storage shape using the original rule's data.
# This edits only the disposable test collection, never a user collection.
python3 - "$cfg/basic/scenes" <<'PY2'
import json, pathlib, sys
paths=list(pathlib.Path(sys.argv[1]).glob("*.json"))
matches=[]
for path in paths:
    doc=json.loads(path.read_text())
    raw=doc.get("modules",{}).get("timeline_chat_trigger_v1")
    if raw:
        matches.append((path,doc,json.loads(raw)))
assert len(matches)==1
path,doc,stored=matches[0]
assert stored["version"]==2 and len(stored["rules"])==8
rule=next(r for r in stored["rules"] if r.get("command")=="!hide")
assert rule["version"]==1
doc["modules"]["timeline_chat_trigger_v1"]=json.dumps(rule)
path.write_text(json.dumps(doc))
PY2
set +e
timeout 24s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 CHAT_TRIGGER_RESTART=1 CHAT_TRIGGER_LEGACY=1 "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater >"$root/legacy.log" 2>&1
rc=$?
set -e
automation_runtime_verify "$root/legacy.log"
echo "LEGACY_EXIT=$rc"
grep CHATTRIG "$root/legacy.log" || true
[[ "$rc" == 0 ]]
[[ $(grep -c 'CHATTRIG .*=[1]$' "$root/legacy.log") == 3 ]]
! grep -q 'CHATTRIG .*=[0]$' "$root/legacy.log" || exit 1
python3 - "$cfg/basic/scenes" <<'PY2'
import json,pathlib,sys
docs=[json.loads(p.read_text()) for p in pathlib.Path(sys.argv[1]).glob("*.json")]
stored=[json.loads(d["modules"]["timeline_chat_trigger_v1"]) for d in docs if d.get("modules",{}).get("timeline_chat_trigger_v1")]
assert len(stored)==1 and stored[0]["version"]==2 and len(stored[0]["rules"])==1
assert stored[0]["rules"][0]["command"]=="!hide"
print("Legacy migration saved with the v2 envelope")
PY2
