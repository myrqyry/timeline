#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
pin="$(python - "$root/.github/workflows/shared-ci.yml" <<'PIN'
import re,sys
from pathlib import Path
text=Path(sys.argv[1]).read_text()
uses=re.findall(r'^\s+uses: myrqyry/obs-plugin-ci/\.github/workflows/build\.yml@([0-9a-f]{40})\s*$',text,re.M)
engine=re.findall(r'^\s+engine-revision: ([0-9a-f]{40})\s*$',text,re.M)
if len(uses)!=1 or uses!=engine:raise SystemExit('Shared engine pins disagree')
print(engine[0])
PIN
)"
[[ "${ENGINE_REVISION:-}" == "$pin" ]]
engine="${OBS_CI_ENGINE_ROOT:?Missing verified shared engine}"
[[ "$(git -C "$engine" rev-parse HEAD)" == "$pin" ]]
export OBS_CI_SCRIPTS="$engine/scripts" PYTHONDONTWRITEBYTECODE=1
python "$root/.github/scripts/test-native-caller.py"
python "$root/.github/scripts/test-source-export.py"
if [[ "$TARGET" == linux-x86_64 ]]; then
  bash "$engine/scripts/run-linux-caller.sh" "$root"
  if [[ "$OBS_VERSION" == 32.2.0 ]]; then
    PYTHONPATH="$engine/scripts" python - "$root" "$RUNNER_TEMP" "$engine" "$PUBLIC_NAME" "$ARCHIVE" <<'SOURCE'
from pathlib import Path
import sys
from standard_linux import source_package
root, work, engine = map(Path,sys.argv[1:4])
source_package(root, work/"plugin-ci-source",sys.argv[4],
               work/"plugin-ci"/sys.argv[5],engine/"target/release/obs-ci")
SOURCE
  fi
  exit 0
fi
exec python "$engine/scripts/native_caller.py" "$root"
