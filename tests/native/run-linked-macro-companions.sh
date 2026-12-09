#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
plugins="$(realpath "${1:-$HOME/.config/obs-studio/plugins}")"
root="$(mktemp -d "${TMPDIR:-/tmp}/timeline-companion-native.XXXXXX")"
echo "Evidence: $root"
home="$root/home"
cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins" "$cfg/plugin_config/timeline"
for name in timeline hyperdsp hypershader framerot; do
  module="$plugins/$name/bin/64bit/$name.so"
  if [[ "$name" == timeline && -n "${2:-}" ]]; then module="$(realpath "$2")"; fi
  test -f "$module"
  sha256sum "$module"
  mkdir -p "$cfg/plugins/$name/bin/64bit"
  ln -s "$module" "$cfg/plugins/$name/bin/64bit/$name.so"
  for assets in data tools; do
    if [[ -d "$plugins/$name/$assets" ]]; then
      cp -a "$plugins/$name/$assets" "$cfg/plugins/$name/$assets"
    fi
  done
done
shader="$cfg/plugins/hypershader/data/shaders/root/filter.ripple_glass.effect"
test -f "$shader"
mkdir -p "$cfg/plugins/linked-macro-companions-probe/bin/64bit"
g++ -std=c++17 -fPIC -shared "$repo/tests/native/linked-macro-companions-probe.cpp" -o "$cfg/plugins/linked-macro-companions-probe/bin/64bit/linked-macro-companions-probe.so" $(pkg-config --cflags --libs Qt6Widgets Qt6Test) -I/usr/include/obs -lobs -lobs-frontend-api
expected=50
if [[ -n "${3:-}" ]]; then
    template="$(realpath "$3")"
    export MORPH_BROWSER_FIXTURE="$root/morph-overlay.html"
    python3 - "$template" "$MORPH_BROWSER_FIXTURE" <<'PYHTML'
from pathlib import Path
import sys
html=Path(sys.argv[1]).read_text()
marker='data-view="__OVERLAY_VIEW__" data-portable-query="__OVERLAY_QUERY__"'
assert html.count(marker)==1
html=html.replace(marker,'data-view="wall" data-portable-query="live=0"')
html=html.replace('</body>','<script>setTimeout(()=>{const el=document.createElement("div");el.style.cssText="position:absolute;inset:0;background:red;z-index:10000";document.querySelector("#overlay-root").append(el);},300);</script></body>')
Path(sys.argv[2]).write_text(html)
PYHTML
    expected=56
fi
printf '[General]\nFirstRun=true\nBrowserHWAccel=false\n' >"$cfg/user.ini"
printf '[General]\nFirstRun=true\nBrowserHWAccel=false\n' >"$cfg/global.ini"
python3 - "$cfg/plugin_config/timeline/macro_buttons.json" <<'PYJSON'
import json,sys,os
def binding(parent,child,key,kind):
    return dict(sourceUuid=parent*8+"-"+parent*4+"-"+parent*4+"-"+parent*4+"-"+parent*12,filterUuid=child*8+"-"+child*4+"-"+child*4+"-"+child*4+"-"+child*12,key=key,type=kind)
record=dict(id="instrument",label="AV instrument",type=-1,control="linked-knob",binding=binding("a","c","width","float"),links=[
    dict(binding=binding("b","d","compose_effect_opacity","float"),**{"from":20,"to":80,"curve":"linear"}),
    dict(binding=binding("b","e","wet_mix","int"),**{"from":40,"to":0,"curve":"ease-in"})])
placement="ffffffff-ffff-ffff-ffff-ffffffffffff" if os.getenv("MORPH_BROWSER_FIXTURE") else "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb"
record["links"].append(dict(binding=dict(sourceUuid="scene-item:v1:77777777-7777-7777-7777-777777777777:10:"+placement,filterUuid="",key="position-x",type="float",domain="transform"),**{"from":50,"to":51,"curve":"linear"}))
morph=dict(id="direct-morph",label="Looks",type=-1,control="morph-ab",target="instrument",duration=600,easing="ease-in-out")
hold=dict(id="held-filter",label="Hold",type=-1,control="hold-action",actionType=7,data="filter:v1:aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa:cccccccc-cccc-cccc-cccc-cccccccccccc")
latch=dict(hold,id="latched-filter",label="Latch",control="latch-action")
with open(sys.argv[1],"w") as f: json.dump(dict(version=1,buttons=[record,morph,hold,latch]),f)
PYJSON
set +e
timeout 70s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" COMPANION_SHADER="$shader" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 obs --multi --disable-shutdown-check --no-updater --disable-missing-files-check >"$root/obs.log" 2>&1
rc=$?
set -e
grep COMPANIONMACRO "$root/obs.log" || true
[[ "$rc" == 0 ]]
grep -q 'COMPANIONMACRO failures=0' "$root/obs.log"
[[ $(grep -c 'COMPANIONMACRO .*=[1]$' "$root/obs.log") == "$expected" ]]
# Verify that the real codec worker was active, not merely accepting settings.
python3 - "$root/obs.log" <<'PYJSON'
import re, sys
from pathlib import Path
log = Path(sys.argv[1]).read_text(errors="replace")
stats = re.findall(r"\[framerot\] codec \d+x\d+ submitted=(\d+) completed=(\d+) dropped=(\d+) errors=(\d+)", log)
assert stats, "Framerot did not publish codec worker statistics"
assert any(int(done) > 0 for _, done, _, _ in stats), "No codec frames completed"
assert all(int(errors) == 0 for _, _, _, errors in stats), stats
print("Framerot codec worker verified:", stats)
PYJSON
