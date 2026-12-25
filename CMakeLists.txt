cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

# OBS expects plugin .so without 'lib' prefix
set(CMAKE_SHARED_LIBRARY_PREFIX "")

option(ENABLE_OBS_WEBSOCKET_VENDOR "Enable obs-websocket vendor integration" ON)
option(TIMELINE_BUILD_OBS_FROM_SOURCE "Build the selected OBS compatibility target from source" OFF)
option(TIMELINE_EXTERNAL_SDK "Use an explicitly provisioned OBS SDK" OFF)
if(TIMELINE_EXTERNAL_SDK AND (TIMELINE_BUILD_OBS_FROM_SOURCE OR NOT EXISTS "${libobs_DIR}/libobsConfig.cmake"))
  message(FATAL_ERROR "External Timeline SDK requires libobs_DIR and no source bootstrap")
endif()

if(TIMELINE_OBS_COMPATIBILITY STREQUAL "obs31")
  set(TIMELINE_EXPECTED_OBS_MAJOR 31)
  set(TIMELINE_EXPECTED_OBS_MINOR 1)
elseif(TIMELINE_OBS_COMPATIBILITY STREQUAL "obs32")
  set(TIMELINE_EXPECTED_OBS_MAJOR 32)
  set(TIMELINE_EXPECTED_OBS_MINOR 2)
else()
  set(TIMELINE_EXPECTED_OBS_MAJOR 33)
  set(TIMELINE_EXPECTED_OBS_MINOR 0)
endif()

# C++ Standard
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Match the official OBS plugin template's platform setup and imported targets.
include(compilerconfig)
include(defaults)
include(helpers)

find_package(libobs REQUIRED)
find_package(obs-frontend-api REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg)

# Auto-generate Qt MOC files
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

option(TIMELINE_BUILD_TESTS "Build Qt Test regression suite" ON)

if(TIMELINE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# Plugin source files
set(
  PLUGIN_SOURCES
  src/plugin-main.cpp
  src/native-action-api.cpp
  src/chat-triggers.cpp
  src/automation-rule.cpp
  src/streamerbot-input.cpp
  src/crowd-conductor.cpp
  src/production-morph.cpp
  src/browser-link.cpp
  src/automation-sequence-queue.cpp
  src/timeline-dock.cpp
  src/timeline-bank.cpp
  src/timeline-model.cpp
  src/timeline-scheduler.cpp
  src/obs-executor.cpp
  src/timeline-event-item.cpp
  src/headless-timeline.cpp
  src/event-editor.cpp
  src/plugin-integrations.cpp
  src/hotkey-catalog.cpp
  src/timeline-serialization.cpp
  src/timecode-display.cpp
  src/macro-button-model.cpp
  src/macro-parameter.cpp
  src/macro-automation-recorder.cpp
  src/macro-parameter-widget.cpp
  src/macro-button-widget.cpp
  src/macro-serialization.cpp
  src/macro-strip-dock.cpp
)

set(
  PLUGIN_HEADERS
  src/timeline-dock.h
  src/timeline-model.h
  src/timeline-scheduler.h
  src/obs-executor.h
  src/obs-compatibility.h
  src/plugin-integrations.h
  src/hotkey-catalog.h
  src/event-types.h
  src/timeline-event-item.h
  src/theme-helpers.h
  src/headless-timeline.h
  src/timeline-serialization.h
  src/timecode-display.h
  src/macro-button.h
  src/macro-button-model.h
  src/macro-button-widget.h
  src/macro-serialization.h
  src/macro-automation-recorder.h
  src/macro-strip-dock.h
)

# Create library
add_library(${PROJECT_NAME} MODULE ${PLUGIN_SOURCES} ${PLUGIN_HEADERS})
set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "")

# Link libraries
target_link_libraries(
  ${PROJECT_NAME}
  PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Svg
)

# Include directories
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(
  ${PROJECT_NAME}
  PRIVATE
    TIMELINE_EXPECTED_OBS_MAJOR=${TIMELINE_EXPECTED_OBS_MAJOR}
    TIMELINE_EXPECTED_OBS_MINOR=${TIMELINE_EXPECTED_OBS_MINOR}
)

# Optional obs-websocket vendor integration
if(ENABLE_OBS_WEBSOCKET_VENDOR)
  find_path(
    OBS_WEBSOCKET_INCLUDE_DIR
    NAMES obs-websocket-api.h
    PATHS ${OBS_INCLUDE_DIRS} /usr/include/obs /usr/local/include/obs
  )

  if(OBS_WEBSOCKET_INCLUDE_DIR)
    target_compile_definitions(${PROJECT_NAME} PRIVATE OBS_TIMELINE_HAS_WEBSOCKET=1)
    target_include_directories(${PROJECT_NAME} PRIVATE ${OBS_WEBSOCKET_INCLUDE_DIR})
    message(STATUS "obs-websocket vendor API enabled")
  else()
    target_compile_definitions(${PROJECT_NAME} PRIVATE OBS_TIMELINE_HAS_WEBSOCKET=0)
    message(WARNING "obs-websocket-api.h not found; websocket vendor integration disabled")
  endif()
else()
  target_compile_definitions(${PROJECT_NAME} PRIVATE OBS_TIMELINE_HAS_WEBSOCKET=0)
endif()

if(APPLE)
  # macOS requires a .plugin bundle with its data inside Resources.
  set_target_properties_plugin(${PROJECT_NAME})
else()
  # OBS33 discovers modern Linux user modules below XDG_DATA_HOME,
  # with the binary next to data/. OBS31/32 retain their legacy layout.
  if(WIN32 AND TIMELINE_EXPECTED_OBS_MAJOR GREATER_EQUAL 33)
    set(_timeline_user_plugin_root "$ENV{ALLUSERSPROFILE}/obs-studio/plugins/timeline")
  elseif(WIN32)
    set(_timeline_user_plugin_root "$ENV{APPDATA}/obs-studio/plugins/timeline")
  elseif(TIMELINE_EXPECTED_OBS_MAJOR GREATER_EQUAL 33 AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(_timeline_data_home "$ENV{XDG_DATA_HOME}")
    if(NOT IS_ABSOLUTE "${_timeline_data_home}")
      set(_timeline_data_home "$ENV{HOME}/.local/share")
    endif()
    set(_timeline_user_plugin_root "${_timeline_data_home}/obs-studio/plugins/timeline")
  else()
    set(_timeline_user_plugin_root "$ENV{HOME}/.config/obs-studio/plugins/timeline")
  endif()

  set(TIMELINE_PLUGIN_ROOT "${_timeline_user_plugin_root}" CACHE PATH "Timeline for OBS plugin install root")
  option(TIMELINE_SYSTEM_INSTALL "Install into the matching Linux OBS system plugin directories" OFF)

  set(_timeline_default_binary "${TIMELINE_PLUGIN_ROOT}/bin/64bit")
  set(_timeline_default_data "${TIMELINE_PLUGIN_ROOT}/data")
  if(WIN32 AND TIMELINE_EXPECTED_OBS_MAJOR GREATER_EQUAL 33)
    set(_timeline_default_binary "${TIMELINE_PLUGIN_ROOT}")
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(TIMELINE_EXPECTED_OBS_MAJOR GREATER_EQUAL 33)
      set(_timeline_default_binary "${TIMELINE_PLUGIN_ROOT}")
      if(TIMELINE_SYSTEM_INSTALL)
        set(_timeline_default_binary "${CMAKE_INSTALL_LIBDIR}/obs-modules/plugins")
        set(_timeline_default_data "${CMAKE_INSTALL_DATAROOTDIR}/obs/obs-modules/plugins/timeline")
      endif()
    elseif(TIMELINE_SYSTEM_INSTALL)
      set(_timeline_default_binary "lib/obs-plugins")
      set(_timeline_default_data "share/obs/obs-plugins/timeline")
    endif()
  endif()

  # STRING permits relative CI staging paths without making them absolute.
  set(OBS_PLUGIN_DESTINATION "${_timeline_default_binary}" CACHE STRING "OBS plugin binary destination")
  set(OBS_DATA_DESTINATION "${_timeline_default_data}" CACHE STRING "OBS plugin data destination")

  install(
    TARGETS ${PROJECT_NAME}
    LIBRARY DESTINATION "${OBS_PLUGIN_DESTINATION}"
    RUNTIME DESTINATION "${OBS_PLUGIN_DESTINATION}"
  )

  # OBS 33+ third-party layout puts the module at the plugin root. Preserve
  # bin/64bit for OBS 32 and older, but only add the modern copy when the
  # configured destination is actually a legacy per-user/plugin tree.
  if(OBS_PLUGIN_DESTINATION MATCHES "bin[/\\]64bit$")
    set(_timeline_modern_plugin_destination "${OBS_PLUGIN_DESTINATION}")
    cmake_path(GET _timeline_modern_plugin_destination PARENT_PATH _timeline_modern_plugin_destination)
    cmake_path(GET _timeline_modern_plugin_destination PARENT_PATH _timeline_modern_plugin_destination)
    if(_timeline_modern_plugin_destination STREQUAL "")
      set(_timeline_modern_plugin_destination ".")
    endif()
    install(
      TARGETS ${PROJECT_NAME}
      LIBRARY DESTINATION "${_timeline_modern_plugin_destination}"
      RUNTIME DESTINATION "${_timeline_modern_plugin_destination}"
    )
  endif()

  # Agent guidance belongs in source control, not in users' OBS plugin data.
  install(DIRECTORY data/ DESTINATION "${OBS_DATA_DESTINATION}" PATTERN "AGENTS.md" EXCLUDE)
endif()
