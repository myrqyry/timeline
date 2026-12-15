# Shared CI qualification

The additive full matrix pins obs-plugin-ci
`d03a43aa4a574b2ddd35f0e57e7946f7794780c9` for Linux, Windows x64,
macOS ARM64 and macOS Intel on OBS 32.2.0/33.0.3. The independent
OBS31/32/33 workflows remain configured. Linux uses the caller's strict
Qt XML gate: at least 105 test functions, every incident passing and
no skips. The floor is not the complete current suite. Native
Windows/macOS packaging legs configure TIMELINE_BUILD_TESTS=OFF.
The caller verifies the pinned real websocket vendor header, matching
module/locale/license bytes and corresponding source. Test artifact
uploads are enabled; this does not publish a release.

## December 15, 2026 hosted checkpoint

At 33ed10d, [shared run 49516019208](https://github.com/myrqyry/timeline/actions/runs/49516019208)
passed all four shared-engine builds and both Linux and Windows SDK
legs. All four macOS legs failed compilation on the QJsonArray range
loop in macro-serialization.cpp. Collection was skipped.
[Legacy run 49516021140](https://github.com/myrqyry/timeline/actions/runs/49516021140)
passed three Linux and three Windows builds, failed both macOS builds
on the same warning, and failed gersemi.
[Linux run 49516018563](https://github.com/myrqyry/timeline/actions/runs/49516018563)
built but could not open the untracked API checker on all three targets.
[Sanitizer run 49516018310](https://github.com/myrqyry/timeline/actions/runs/49516018310)
failed to find libobs in its separate configuration, before tests.

The local correction includes the exact API checker in tracked source,
uses a value for the JSON array iteration, passes the pinned SDK prefix
to the sanitizer configure, and formats the two CMake files. Local
Clang strict syntax and gersemi 0.21.0 checks pass. The API checker
passes against local headers. None of this establishes fresh hosted
qualification or sanitizer runtime success.

After the local correction, the existing Linux RelWithDebInfo build
passed six strict CTest groups, including 171 Qt passes, zero failures
or skips (43.40 seconds). Local libobs CMake package metadata says
32.0.1 while the compile-time API checks require 32.2; this is not a
fresh independent pinned SDK qualification. The actual three-file
caller stage passed exact locale/license bytes, dependency resolution
and archive readback. The native caller fixture and OBS33 readiness
checks passed, as did 32 Markdown relative-link regression checks.
The API checker rejected an unknown-call canary. No installed module
or live OBS profile changed.


## Historical evidence

The original 238f06a shared Linux pilot and e9eb704 matrix extension
used a 105-function gate. The earlier local OBS32.2.0 build passed 105
Qt cases and a three-file archive check. The all-eight-target package
run 46099089314 qualifies 9d657eb, not the current source revision.
