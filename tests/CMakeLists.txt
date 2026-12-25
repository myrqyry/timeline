cmake_minimum_required(VERSION 3.28...3.30)

project(obs-timeline-plugin-tests)

find_package(
  Qt6
  REQUIRED
  COMPONENTS Core Test Gui Widgets Svg
)

set(CMAKE_AUTOMOC ON)

set(
  TEST_SOURCES
  main_test.cpp
  mock_frontend.cpp
  mock_obs_websocket.cpp
  ../src/obs-executor.cpp
  ../src/headless-timeline.cpp
  ../src/timeline-scheduler.cpp
  ../src/timeline-model.cpp
  ../src/timeline-dock.cpp
  ../src/timeline-bank.cpp
  ../src/timecode-display.cpp
  ../src/timeline-event-item.cpp
  ../src/timeline-serialization.cpp
  ../src/macro-button-model.cpp
  ../src/macro-parameter.cpp
  ../src/macro-automation-recorder.cpp
  ../src/macro-parameter-widget.cpp
  ../src/macro-button-widget.cpp
  ../src/macro-serialization.cpp
  ../src/macro-strip-dock.cpp
  ../src/event-editor.cpp
  ../src/plugin-integrations.cpp
  ../src/hotkey-catalog.cpp
  # Exclude plugin-main.cpp because it defines obs_module_load/unload which conflicts or isn't needed
)

# Include directories from src
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../src ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_executable(run_tests ${TEST_SOURCES})

target_compile_definitions(
  run_tests
  PRIVATE
    TIMELINE_EXPECTED_OBS_MAJOR=${TIMELINE_EXPECTED_OBS_MAJOR}
    TIMELINE_EXPECTED_OBS_MINOR=${TIMELINE_EXPECTED_OBS_MINOR}
    OBS_TIMELINE_HAS_WEBSOCKET=1
    SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/.."
)

target_link_libraries(
  run_tests
  PRIVATE Qt6::Core Qt6::Test Qt6::Gui Qt6::Widgets Qt6::Svg OBS::libobs
)

add_test(NAME timeline_tests COMMAND run_tests)

add_executable(rhythm-trigger-test rhythm-trigger-test.cpp)
target_include_directories(rhythm-trigger-test PRIVATE ../src)
add_test(NAME rhythm-trigger COMMAND rhythm-trigger-test)

add_executable(automation-variables-test automation-variables-test.cpp)
target_link_libraries(automation-variables-test PRIVATE Qt6::Core)
add_test(NAME automation-variables COMMAND automation-variables-test)

add_executable(crowd-activity-test crowd-activity-test.cpp)
target_link_libraries(crowd-activity-test PRIVATE Qt6::Core)
add_test(NAME crowd-activity COMMAND crowd-activity-test)

add_executable(music-intent-test music-intent.cpp)
target_link_libraries(music-intent-test PRIVATE Qt6::Core)
add_test(NAME music-intent COMMAND music-intent-test)

add_executable(automation-rule-test automation-rule-test.cpp ../src/automation-rule.cpp)
target_link_libraries(automation-rule-test PRIVATE Qt6::Core)
add_test(NAME automation-rule COMMAND automation-rule-test)

add_executable(browser-signal-test browser-signal-test.cpp)
target_include_directories(browser-signal-test PRIVATE ../src)
target_link_libraries(browser-signal-test PRIVATE Qt6::Core OBS::libobs)
add_test(NAME browser-signal COMMAND browser-signal-test)
