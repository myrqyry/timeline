#!/usr/bin/env bash
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
module="$(realpath "$1")"
provider="$(realpath "$2")"
providerData="$(realpath "$3")"
root=$(mktemp -d /tmp/timeline-source-native.XXXXXX)
echo "Evidence: $root"
g++ -std=c++17 -fPIC -shared "$repo/tests/native/source-action-probe.cpp" -o "$root/probe.so" $(pkg-config --cflags --libs Qt6Widgets) -I/usr/include/obs -lobs -lobs-frontend-api
python3 - "$root" <<'PY' &
import http.server,pathlib,sys
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200);self.send_header("Content-Type","application/json");self.end_headers();self.wfile.write(b'{"value":0.75}')
server=http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler)
pathlib.Path(sys.argv[1],"port").write_text(str(server.server_port))
server.serve_forever()
PY
server=$!
trap 'kill "$server" 2>/dev/null || true' EXIT
for i in $(seq 1 30); do [[ -s "$root/port" ]] && break; sleep .1; done
home="$root/home";cfg="$home/.config/obs-studio"
mkdir -p "$cfg/plugins/timeline/bin/64bit" "$cfg/plugins/timeline/data" "$cfg/plugins/source-action-probe/bin/64bit" "$cfg/plugin_config/timeline" "$cfg/plugins/obs-urlsource/bin/64bit" "$cfg/plugins/obs-urlsource/data"
cp "$module" "$cfg/plugins/timeline/bin/64bit/timeline.so"
cp -a "$repo/data/." "$cfg/plugins/timeline/data/"
cp "$root/probe.so" "$cfg/plugins/source-action-probe/bin/64bit/source-action-probe.so"
cp "$provider" "$cfg/plugins/obs-urlsource/bin/64bit/obs-urlsource.so"
cp -a "$providerData/." "$cfg/plugins/obs-urlsource/data/"
printf '[General]\nFirstRun=true\n' >"$cfg/user.ini"
python3 - "$cfg/plugin_config/timeline/timeline.json" <<'PY'
import json,sys
events=[]
for t,label in [(500,"Refresh data now"),(2200,"Unexpected action label"),(3500,"Refresh data now")]:
    events.append(dict(time=t,type=17,source="Action provider",data=json.dumps(dict(uuid="aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa",type="url_source",id="refresh",label=label))))
with open(sys.argv[1],"w") as f:json.dump(dict(events=events,settings=dict(endTime=4.2)),f)
PY
set +e
timeout 24s xvfb-run -a -s '-screen 0 1600x1000x24' env HOME="$home" XDG_CONFIG_HOME="$home/.config" XDG_CACHE_HOME="$home/.cache" XDG_DATA_HOME="$home/.local/share" SOURCECUE_ROOT="$root" LIBGL_ALWAYS_SOFTWARE=1 NO_PROXY=127.0.0.1 obs --multi --disable-shutdown-check --no-updater >"$root/obs.log" 2>&1
rc=$?
set -e
echo "OBS_EXIT=$rc"
grep SOURCECUE "$root/obs.log" || true
[[ "$rc" == 0 ]]
[[ $(grep -c 'SOURCECUE .*=[1]$' "$root/obs.log") == 6 ]]
! grep -q 'SOURCECUE .*=[0]$' "$root/obs.log"
