#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/automation-runtime.sh"
root=$(mktemp -d /tmp/timeline-runtime-inventory.XXXXXX)
trap 'rm -f "$root/inventory.log"; rmdir "$root"' EXIT
unset OBS_TEST_ALLOW_SYSTEM_PLUGINS
automation_probe=chat-trigger-probe
automation_modules=(image-source obs-filters rtmp-services)
inventory() {
  {
    echo 'info:   Loaded Modules:'
    printf 'info:     %s\n' "$@"
    echo 'info: ---------------------------------'
  } >"$root/inventory.log"
}
expect_rejected() {
  if automation_runtime_verify "$root/inventory.log"; then
    echo "Unexpectedly accepted $1" >&2
    exit 1
  fi
  echo "PASS: rejected $1"
}
inventory timeline.so chat-trigger-probe.so image-source.so
automation_runtime_verify "$root/inventory.log"
echo "PASS: accepted expected modules"
inventory timeline.so chat-trigger-probe.so image-source.so vertical-canvas.so
expect_rejected "third-party module"
inventory timeline.so chat-trigger-probe.so image-source.so image-source.so
expect_rejected "duplicate module"
inventory timeline.so image-source.so
expect_rejected "missing probe"
inventory timeline.so chat-trigger-probe.so 'unexpected module.so'
expect_rejected "unexpected module with whitespace"
printf 'info:   Loaded Modules:\ninfo:     timeline.so\ninfo:     chat-trigger-probe.so\n' >"$root/inventory.log"
expect_rejected "truncated inventory"
inventory timeline.so chat-trigger-probe.so image-source.so
echo 'error: Tried to call obs_frontend_remove_event_callback with no callbacks!' >>"$root/inventory.log"
automation_runtime_verify "$root/inventory.log"
echo "PASS: known single host warning allowed"
echo 'error: Tried to call obs_frontend_remove_event_callback with no callbacks!' >>"$root/inventory.log"
expect_rejected "additional late event removal"
inventory timeline.so chat-trigger-probe.so image-source.so
echo 'error: Tried to call obs_frontend_remove_save_callback with no callbacks!' >>"$root/inventory.log"
expect_rejected "late save removal"
