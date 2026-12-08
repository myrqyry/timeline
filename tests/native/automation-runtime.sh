#!/usr/bin/env bash
# Run from the runner shell, not from command substitution, so its EXIT trap
# sees the probe's final status. Preserve failed runs for diagnosis.
automation_runtime_create_scratch() {
  root=$(mktemp -d -- "${TMPDIR:-/tmp}/$1.XXXXXX") || return
  trap 'automation_runtime_finish_scratch "$?" "$root"' EXIT
  echo "Evidence: $root"
}

automation_runtime_finish_scratch() {
  local status="$1" scratch="$2"
  if [[ "$status" -ne 0 || "${OBS_TEST_KEEP_EVIDENCE:-}" == 1 ]]; then
    echo "Evidence retained: $scratch" >&2
  elif ! rm -rf -- "$scratch"; then
    echo "Could not clean test scratch: $scratch" >&2
    return 1
  else
    echo "Removed successful test scratch: $scratch"
  fi
  return "$status"
}

# System OBS modules otherwise leak into even a fresh HOME, including
# third-party unload code. Follow run-macro-layout.sh's mount namespace.
automation_runtime_setup() {
  local root="$1"
  automation_probe="$2"
  automation_launcher=()
  automation_modules=(image-source obs-filters obs-ffmpeg obs-outputs obs-x264 obs-transitions text-freetype2 rtmp-services linux-pulseaudio)
  if [[ "${OBS_TEST_ALLOW_SYSTEM_PLUGINS:-}" == 1 ]]; then
    echo "WARNING: mixed-plugin integration run; not isolated qualification"
    return
  fi
  local system_dir="${OBS_TEST_SYSTEM_PLUGIN_TARGET:-/usr/lib/x86_64-linux-gnu/obs-plugins}"
  local staged="$root/system-modules" mod
  command -v bwrap >/dev/null || { echo "Bubblewrap required for isolated automation probes" >&2; return 1; }
  mkdir -p "$staged"
  # These small copies avoid symlinks back into the directory being overlaid.
  for mod in "${automation_modules[@]}"; do
    if [[ -f "$system_dir/$mod.so" ]]; then
      cp -L "$system_dir/$mod.so" "$staged/$mod.so"
    fi
  done
  [[ -f "$staged/image-source.so" && -f "$staged/obs-filters.so" && -f "$staged/rtmp-services.so" ]] || {
    echo "Required built-in OBS modules missing under $system_dir" >&2; return 1;
  }
  # Environment paths add module search directories, not replace the defaults.
  unset OBS_PLUGINS_PATH OBS_PLUGINS_DATA_PATH
  automation_launcher=(bwrap --bind / / --ro-bind "$staged" "$system_dir" --)
  echo "Runtime: allowlisted OBS system modules plus Timeline and $automation_probe"
}

automation_runtime_verify() {
  local log="$1" mod allowed found_timeline=0 found_probe=0
  [[ "${OBS_TEST_ALLOW_SYSTEM_PLUGINS:-}" != 1 ]] || return 0
  # On OBS 32.2.0, one host-owned widget destructor calls remove_event
  # after the frontend API is retired. A diagnostic backtrace confirmed
  # its caller is obs itself. Do not hide the warning; guard against any
  # extra event removals or any late save callback removal.
  local late_events
  late_events=$(grep -c 'Tried to call obs_frontend_remove_event_callback with no callbacks' "$log" || true)
  if [[ "$late_events" -gt 1 ]] || grep -q 'Tried to call obs_frontend_remove_save_callback with no callbacks' "$log"; then
    echo "Unexpected frontend callback cleanup after API teardown: $log" >&2
    return 1
  fi
  local loaded
  loaded=$(awk '
    /Loaded Modules:/{section=1;next}
    section && /^info: -+$/ {complete=1;exit}
    section && /^info:     / {sub(/^info:     /,"");print;next}
    section {exit 2}
    END {if (!complete) exit 2}
  ' "$log") || { echo "Incomplete or malformed OBS module inventory: $log" >&2; return 1; }
  [[ -n "$loaded" ]] || { echo "Missing OBS module inventory: $log" >&2; return 1; }
  while IFS= read -r mod; do
    case "$mod" in
      timeline.so) found_timeline=$((found_timeline+1));;
      "$automation_probe.so") found_probe=$((found_probe+1));;
      *)
        local known=0
        for allowed in "${automation_modules[@]}"; do
          [[ "$mod" != "$allowed.so" ]] || known=1
        done
        [[ "$known" == 1 ]] || { echo "Unexpected loaded module: $mod ($log)" >&2; return 1; };;
    esac
  done <<< "$loaded"
  [[ "$found_timeline" == 1 && "$found_probe" == 1 ]] || {
    echo "Expected exactly one Timeline and probe module: $log" >&2; return 1;
  }
  [[ $(printf '%s\n' "$loaded" | sort | uniq -d | wc -l) == 0 ]] || {
    echo "Duplicate loaded modules: $log" >&2; return 1;
  }
}
