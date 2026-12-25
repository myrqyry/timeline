#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
mode=proc
if [[ $# == 3 ]]; then
  mode=cef
  overlay="$(realpath "$2")"
  hitumote="$(realpath "$3")"
elif [[ $# != 1 ]]; then
  echo "Usage: $0 timeline.so [overlay dist-demo hitumote dist]" >&2; exit 2
fi
source "$repo/tests/native/automation-runtime.sh"
automation_runtime_create_scratch timeline-browser-link
automation_runtime_setup "$root" browser-link-probe
system_dir="${OBS_TEST_SYSTEM_PLUGIN_TARGET:-/usr/lib/x86_64-linux-gnu/obs-plugins}"
# Keep the original CEF subprocess and libraries at their installed paths.
# Mask only unrelated OBS plugins in this disposable mount namespace.
if [[ "$mode" == cef ]]; then
automation_modules+=(obs-browser)
if [[ "${OBS_TEST_ALLOW_SYSTEM_PLUGINS:-}" != 1 ]]; then
  automation_launcher=(bwrap --bind / /)
  for module_path in "$system_dir"/*.so; do
    name="$(basename "$module_path" .so)"
    [[ "$name" != libcef && "$name" != libEGL && "$name" != libGLESv2 && "$name" != libvk_swiftshader ]] || continue
    allowed=0
    for module_name in "${automation_modules[@]}"; do [[ "$name" != "$module_name" ]] || allowed=1; done
    if [[ "$allowed" == 0 ]]; then automation_launcher+=(--ro-bind /dev/null "$module_path"); fi
  done
  automation_launcher+=(--)
fi
fi
home="$root/home";cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/timeline/data" "$cfg/plugins/browser-link-probe/bin/64bit" "$cfg/plugin_config/timeline"
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
g++ -std=c++17 -fPIC -shared "$repo/tests/native/browser-link-probe.cpp" -o "$cfg/plugins/browser-link-probe/bin/64bit/browser-link-probe.so" $(pkg-config --cflags --libs Qt6Widgets Qt6Test Qt6Network) -I/usr/include/obs -lobs -lobs-frontend-api
printf '[General]\nFirstRun=true\nBrowserHWAccel=false\nLastVersion=537001984\n[BasicWindow]\nPreviewEnabled=true\n' >"$cfg/user.ini"
printf '[General]\nFirstRun=true\nBrowserHWAccel=false\n[Video]\nRenderer=OpenGL\n' >"$cfg/global.ini"
cat > "$cfg/plugin_config/timeline/macro_buttons.json" <<'JSON'
{"version":1,"buttons":[{"id":"instrument","label":"Instrument","type":-1,"control":"linked-knob","binding":{"sourceUuid":"aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa","key":"width","type":"int"},"links":[{"binding":{"sourceUuid":"aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa","key":"height","type":"int"},"from":100,"to":0,"curve":"linear"},{"binding":{"sourceUuid":"bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb","key":"width","type":"int"},"from":0,"to":100,"curve":"ease-in"}]}]}
JSON
touch "$root/receipt"
extra=()
if [[ "$mode" == cef ]]; then
  python3 "$repo/tests/native/browser-link-fixture.py" "$overlay" "$hitumote" "$root/receipt" "$root/ports" &
  server=$!
  trap 'rc=$?; kill "$server" 2>/dev/null || true; wait "$server" 2>/dev/null || true; automation_runtime_finish_scratch "$rc" "$root"' EXIT
  for i in {1..40}; do [[ -s "$root/ports" ]] && break; sleep .1; done
  read -r a b < <(python3 -c 'import json,sys;print(*json.load(open(sys.argv[1])))' "$root/ports")
else
  echo "Synthetic browser procedure fixture; real Timeline and native setup UI"
  a=1
  b=2
  extra+=(SYNAPSE_PROC_FIXTURE=1)
fi
set +e
timeout 60s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 "${extra[@]}" SYNAPSE_PROBE_RECEIPT="$root/receipt" SYNAPSE_OVERLAY_URL="http://127.0.0.1:$a/wall.html?live=0&probe=overlay" SYNAPSE_HITUMOTE_URL="http://127.0.0.1:$b/index.html?probe=hitumote" SYNAPSE_DECOY_URL="http://127.0.0.1:$a/wall.html?live=0&probe=decoy" SYNAPSE_REPLACEMENT_URL="http://127.0.0.1:$a/wall.html?live=0&probe=replacement" "${automation_launcher[@]}" obs --multi --disable-shutdown-check --no-updater --disable-missing-files-check >"$root/obs.log" 2>&1
rc=$?
set -e
grep BROWSERLINK "$root/obs.log" || true
sort -u "$root/receipt"
[[ "$rc" == 0 ]] && grep -q 'BROWSERLINK failures=0' "$root/obs.log"
automation_runtime_verify "$root/obs.log"

python3 - "$cfg/basic/scenes" <<'PYJSON'
import json,sys
from pathlib import Path
sources = {}
for p in Path(sys.argv[1]).glob("*.json"):
    for source in json.loads(p.read_text()).get("sources", []):
        sources[source.get("name")] = source
key = "timeline_synapse_browser_link_v1"
assert len(sources["Hitumote native"].get("private_settings", {}).get(key, "")) == 64
assert not sources["Decoy"].get("private_settings", {}).get(key)
print("Saved source-local link and unlinked decoy verified")
PYJSON
