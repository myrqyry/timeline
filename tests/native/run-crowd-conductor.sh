#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
root="$(mktemp -d /tmp/timeline-crowd-native.XXXXXX)"
echo "Evidence: $root"
home="$root/home"
cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/crowd-conductor-probe/bin/64bit" "$cfg/plugin_config/timeline"
ln -s "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
ln -s "$repo/data" "$cfg/plugins/timeline/data"
g++ -std=c++17 -fPIC -shared "$repo/tests/native/crowd-conductor-probe.cpp" -o "$cfg/plugins/crowd-conductor-probe/bin/64bit/crowd-conductor-probe.so" $(pkg-config --cflags --libs Qt6Widgets Qt6Test) -I/usr/include/obs -lobs -lobs-frontend-api
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
python3 - "$cfg/plugin_config/timeline/macro_buttons.json" <<'PYJSON'
import json, sys
def binding(uuid,key):
    return dict(sourceUuid=uuid,key=key,type="int")
a="aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"
b="bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb"
record=dict(id="instrument",label="Instrument",type=-1,control="linked-knob",binding=binding(a,"width"),links=[
    dict(binding=binding(a,"height"),**{"from":100,"to":0,"curve":"linear"}),
    dict(binding=binding(b,"width"),**{"from":0,"to":100,"curve":"ease-in"})])
with open(sys.argv[1],"w") as f:
    json.dump(dict(version=1,buttons=[record]),f)
PYJSON
set +e
timeout 35s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 obs --multi --disable-shutdown-check --no-updater --disable-missing-files-check >"$root/obs.log" 2>&1
rc=$?
set -e
grep CROWDMACRO "$root/obs.log" || true
[[ "$rc" == 0 ]]
grep -q 'CROWDMACRO failures=0' "$root/obs.log"
[[ $(grep -c 'CROWDMACRO .*=[1]$' "$root/obs.log") == 20 ]]
