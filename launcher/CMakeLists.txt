# ps3-native desktop launcher: Qt 6 Quick (LGPL-3.0 modules, linked dynamically).
# A PC management front end over src/ps3native/cli.py. It links no runtime or AOT code,
# so it builds from the project root (skipped quietly without Qt unless
# -DPS3_NATIVE_LAUNCHER=ON) or on its own:
#   cmake -S launcher -B .local/build-launcher -G Ninja -DCMAKE_PREFIX_PATH=<QT_PREFIX from scripts/bootstrap_qt.py>
# Qt modules: Core, Gui, Qml, Quick, QuickControls2 (Basic style), Svg.
cmake_minimum_required(VERSION 3.24)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  include(../cmake/WindowsCompiler.cmake)
  ps3_select_compiler(CXX)
  project(ps3-native-launcher LANGUAGES CXX)
  ps3_verify_compiler(CXX)
  find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
  execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/compute_version.py" --current
    OUTPUT_VARIABLE PS3_NATIVE_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  set(PS3_NATIVE_LAUNCHER ON)
  enable_testing()
endif()
# Qt's universal frameworks require macOS 14.4. Keep this local to the launcher.
if(APPLE AND (NOT CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "14.4"))
  set(CMAKE_OSX_DEPLOYMENT_TARGET "14.4")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(qt_lock "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/qt.lock.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${qt_lock}")
file(READ "${qt_lock}" qt_pins)
string(JSON launcher_qt_version GET "${qt_pins}" version)
set(LAUNCHER_QT_COMPONENTS Core Gui Qml Quick QuickControls2 Svg)
if(PS3_NATIVE_LAUNCHER)
  find_package(Qt6 ${launcher_qt_version} EXACT REQUIRED COMPONENTS ${LAUNCHER_QT_COMPONENTS})
else()
  find_package(Qt6 ${launcher_qt_version} EXACT QUIET COMPONENTS ${LAUNCHER_QT_COMPONENTS})
  if(NOT Qt6_FOUND)
    message(STATUS "ps3-native launcher: Qt ${launcher_qt_version} not found, skipped. Set CMAKE_PREFIX_PATH to a Qt 6 "
                   "installation, or -DPS3_NATIVE_LAUNCHER=ON to require it.")
    return()
  endif()
endif()
message(STATUS "ps3-native launcher: Qt ${Qt6_VERSION}")
find_package(Python3 3.11 COMPONENTS Interpreter)
get_filename_component(LAUNCHER_PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# The target is ps3-native-launcher because the root project's CLI wrapper owns the
# target name ps3-native; the GUI executable is still called ps3-native.
qt_add_executable(ps3-native-launcher WIN32 MACOSX_BUNDLE
  src/main.cpp
  src/launcher.cpp src/launcher.hpp
  src/console.cpp src/console.hpp
  src/entry.cpp src/entry.hpp
  src/entry_model.cpp src/entry_model.hpp
  src/log_model.hpp
  src/toolchain.cpp src/toolchain.hpp
  src/icon_provider.cpp src/icon_provider.hpp
  src/automation.cpp src/automation.hpp
  src/translation.hpp)
set_target_properties(ps3-native-launcher PROPERTIES
  AUTOMOC ON
  OUTPUT_NAME ps3-native
  MACOSX_BUNDLE_GUI_IDENTIFIER org.ps3native.launcher
  MACOSX_BUNDLE_BUNDLE_NAME ps3-native)
if(WIN32)
  set_property(SOURCE src/toolchain.cpp APPEND PROPERTY COMPILE_DEFINITIONS PS3_NATIVE_LLVM_VERSION="${llvm_version}")
endif()
target_compile_definitions(ps3-native-launcher PRIVATE
  LAUNCHER_VERSION="${PS3_NATIVE_VERSION}"
  LAUNCHER_PROJECT_ROOT="${LAUNCHER_PROJECT_ROOT}")
target_include_directories(ps3-native-launcher PRIVATE src)
target_link_libraries(ps3-native-launcher PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg)
if(MSVC)
  target_compile_options(ps3-native-launcher PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
else()
  target_compile_options(ps3-native-launcher PRIVATE -Wall -Wextra)
endif()

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(ps3-native-launcher
  URI NativeLauncher
  VERSION 1.0
  RESOURCE_PREFIX /qt/qml
  QML_FILES
    qml/Main.qml qml/Theme.qml qml/Icon.qml qml/HintToolTip.qml qml/AppButton.qml
    qml/IconButton.qml qml/Card.qml qml/Badge.qml qml/StatusBadge.qml qml/NavItem.qml
    qml/Sidebar.qml qml/PageHeader.qml qml/SectionTitle.qml qml/EmptyState.qml
    qml/SearchField.qml qml/ChipGroup.qml qml/InfoRow.qml qml/SettingRow.qml
    qml/AppSwitch.qml qml/AppComboBox.qml qml/AppScrollBar.qml qml/Spinner.qml
    qml/ProgressLine.qml qml/BrandMark.qml qml/CoverArt.qml qml/GameCard.qml
    qml/GameRow.qml qml/Toasts.qml qml/DropOverlay.qml qml/StatTile.qml
    qml/ConfirmDialog.qml qml/JobDock.qml qml/CliState.qml qml/ScrollPage.qml
    qml/HomePage.qml qml/LibraryPage.qml qml/GameDetails.qml qml/ImportPage.qml
    qml/FirmwarePage.qml qml/GraphicsPage.qml qml/AudioPage.qml qml/ControlsPage.qml
    qml/SavesPage.qml qml/TrophiesPage.qml qml/PreparedPage.qml qml/StoragePage.qml
    qml/DiagnosticsPage.qml qml/SettingsPage.qml qml/AboutPage.qml)

set_source_files_properties("${LAUNCHER_PROJECT_ROOT}/docs/assets/ps3-native-banner.png"
  PROPERTIES QT_RESOURCE_ALIAS banner.png)
set_source_files_properties(assets/app-icon.svg PROPERTIES QT_RESOURCE_ALIAS app-icon.svg)
qt_add_resources(ps3-native-launcher launcher_assets PREFIX /assets
  FILES "${LAUNCHER_PROJECT_ROOT}/docs/assets/ps3-native-banner.png" assets/app-icon.svg)
qt_add_resources(ps3-native-launcher launcher_i18n PREFIX /i18n BASE i18n FILES i18n/pt_BR.json)

# Windows: embed the executable icon and copy the Qt runtime next to the executable
# so it starts from Explorer.
if(WIN32)
  target_sources(ps3-native-launcher PRIVATE assets/app-icon.rc)
  option(PS3_NATIVE_LAUNCHER_DEPLOY "Copy the Qt runtime next to ps3-native.exe" ON)
  set(LAUNCHER_WINDEPLOYQT "${Qt6_DIR}/../../../bin/windeployqt.exe")
  if(PS3_NATIVE_LAUNCHER_DEPLOY AND EXISTS "${LAUNCHER_WINDEPLOYQT}")
    add_custom_command(TARGET ps3-native-launcher POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -DWINDEPLOYQT=${LAUNCHER_WINDEPLOYQT} -DQML_DIR=${CMAKE_CURRENT_SOURCE_DIR}/qml
              -DTARGET=$<TARGET_FILE:ps3-native-launcher> -P "${CMAKE_CURRENT_SOURCE_DIR}/deploy.cmake"
      VERBATIM)
  endif()
endif()

# Scripted runs of the real window on the offscreen platform, against synthetic
# content generated at test time (no game, firmware or key is used or shipped).
# Identification goes through the project's CLI (src/ps3native/cli.py identify).
if(Python3_FOUND)
  set(LAUNCHER_TEST_DIR "${CMAKE_CURRENT_BINARY_DIR}/launcher-test")
  add_test(NAME launcher-fixtures COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/make_fixtures.py" "${LAUNCHER_TEST_DIR}")
  add_test(NAME launcher-ui-import COMMAND ps3-native-launcher --automate --data-dir "${LAUNCHER_TEST_DIR}/data"
    --python "${Python3_EXECUTABLE}" --import "${LAUNCHER_TEST_DIR}/content" --expect-entries 3 --expect-ready 1)
  add_test(NAME launcher-ui-restore COMMAND ps3-native-launcher --automate --data-dir "${LAUNCHER_TEST_DIR}/data"
    --python "${Python3_EXECUTABLE}" --expect-entries 3 --expect-ready 1)
  set_tests_properties(launcher-fixtures PROPERTIES FIXTURES_SETUP launcher_content)
  set_tests_properties(launcher-ui-import PROPERTIES FIXTURES_REQUIRED launcher_content FIXTURES_SETUP launcher_library
    PASS_REGULAR_EXPRESSION "automation: passed" FAIL_REGULAR_EXPRESSION "automation: FAIL")
  set_tests_properties(launcher-ui-restore PROPERTIES FIXTURES_REQUIRED "launcher_content;launcher_library"
    PASS_REGULAR_EXPRESSION "automation: loaded 3 entries.*automation: passed" FAIL_REGULAR_EXPRESSION "automation: FAIL")
  # The CLI data of the UI tests stays inside the test directory.
  set(LAUNCHER_TEST_ENV "QT_QPA_PLATFORM=offscreen" "QT_QUICK_BACKEND=software" "PS3_NATIVE_DATA_DIR=${LAUNCHER_TEST_DIR}/cli")
  if(WIN32)
    get_target_property(LAUNCHER_QT_CORE Qt6::Core IMPORTED_LOCATION_RELEASE)
    if(NOT LAUNCHER_QT_CORE)
      get_target_property(LAUNCHER_QT_CORE Qt6::Core LOCATION)
    endif()
    get_filename_component(LAUNCHER_QT_BIN "${LAUNCHER_QT_CORE}" DIRECTORY)
    get_filename_component(LAUNCHER_QT_PREFIX "${LAUNCHER_QT_BIN}" DIRECTORY)
    list(APPEND LAUNCHER_TEST_ENV "QT_QPA_PLATFORM_PLUGIN_PATH=${LAUNCHER_QT_PREFIX}/plugins/platforms"
      "QT_QPA_FONTDIR=$ENV{WINDIR}/Fonts")
    set_tests_properties(launcher-ui-import launcher-ui-restore PROPERTIES
      ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${LAUNCHER_QT_BIN}")
  endif()
  set_tests_properties(launcher-ui-import launcher-ui-restore PROPERTIES ENVIRONMENT "${LAUNCHER_TEST_ENV}" TIMEOUT 180)
endif()
