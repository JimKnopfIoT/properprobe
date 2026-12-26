# SPDX-FileCopyrightText: 2026 JimKnopfIoT
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.21)
project(properprobe VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(PROPERPROBE_SANITIZE "Build with ASan and UBSan" OFF)

add_compile_options(-Wall -Wextra -Wpedantic)
if(PROPERPROBE_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

add_library(properprobe_core STATIC
  src/core/bsdl.cpp
  src/core/tap.cpp
  src/core/chain.cpp
  src/core/match.cpp src/core/trace.cpp src/core/line.cpp src/core/survey.cpp src/core/armdebug.cpp src/core/pinuse.cpp
  src/core/ramimage.cpp src/core/corecontrol.cpp
  src/core/pins.cpp
  src/core/pinnames.cpp
  src/core/package.cpp
  src/core/simchain.cpp
  src/core/capture.cpp
  src/core/trigger.cpp
  src/core/bus.cpp
  src/core/demoboard.cpp)
target_include_directories(properprobe_core PUBLIC src/core)

find_package(PkgConfig REQUIRED)
pkg_check_modules(FTDI REQUIRED IMPORTED_TARGET libftdi1)
pkg_check_modules(JAYLINK REQUIRED IMPORTED_TARGET libjaylink)
add_library(properprobe_adapters STATIC
  src/adapters/mpsse.cpp
  src/adapters/ftdi_adapter.cpp src/adapters/husky.cpp
  src/adapters/jlink_adapter.cpp
  src/adapters/serialport.cpp src/adapters/jtagulator.cpp src/adapters/bluetag.cpp src/adapters/firmware.cpp
  src/adapters/adapters.cpp)
target_include_directories(properprobe_adapters PUBLIC src/adapters)
target_link_libraries(properprobe_adapters PUBLIC properprobe_core PRIVATE PkgConfig::FTDI PkgConfig::JAYLINK)

add_executable(properprobe-cli src/cli/main.cpp)
target_link_libraries(properprobe-cli PRIVATE properprobe_adapters)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Test LinguistTools)
qt_standard_project_setup(REQUIRES 6.8)
add_library(properprobe_gui STATIC
  src/gui/worker.cpp src/gui/compat.h
  src/gui/traffic.cpp
  src/gui/queries.cpp
  src/gui/danger.cpp src/gui/pinsearch.cpp src/gui/firmwareupdate.cpp src/gui/pinroles.cpp
  src/gui/buslog.cpp
  src/gui/models.cpp src/gui/models.h
  src/gui/session.cpp src/gui/session.h
  src/gui/language.cpp src/gui/language.h
  src/gui/items.cpp src/gui/items.h
  src/gui/packageview.cpp src/gui/packageview.h)
target_include_directories(properprobe_gui PUBLIC src/gui)
target_link_libraries(properprobe_gui PUBLIC properprobe_adapters Qt6::Core Qt6::Gui Qt6::Quick)

qt_add_executable(properprobe src/gui/main.cpp)
target_compile_definitions(properprobe PRIVATE APP_VERSION="${PROJECT_VERSION}")
target_link_libraries(properprobe PRIVATE properprobe_gui Qt6::Qml Qt6::QuickControls2)
set_source_files_properties(src/gui/qml/Pm5.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set(qml_files Main Pm5 Card PmButton PmMenu Tile Orb Field ValueChip StartPage Header ChainPanel PinPanel WatchPanel WavePanel PackagePanel LineWindow JtagWindow QueryWindow BusWindow DeviceDialog DangerWindow PinSearchPage FirmwarePage WiringPicture PicoPicture HazardStripe RiskCheck)
foreach(name IN LISTS qml_files)
  list(APPEND qml_paths src/gui/qml/${name}.qml)
  set_source_files_properties(src/gui/qml/${name}.qml PROPERTIES QT_RESOURCE_ALIAS ${name}.qml)
endforeach()
qt_add_qml_module(properprobe URI ProperProbe VERSION 1.0 QML_FILES ${qml_paths})

# To update the file after changing texts: cmake --build build --target update_translations
qt_add_translations(TARGETS properprobe TS_FILES src/i18n/properprobe_en.ts
  SOURCE_TARGETS properprobe properprobe_gui RESOURCE_PREFIX /i18n
  LUPDATE_OPTIONS -no-obsolete -locations none)

include(CTest)
if(BUILD_TESTING)
  find_package(GTest REQUIRED)
  include(GoogleTest)
  add_executable(core_tests tests/test_bsdl.cpp tests/test_chain.cpp tests/test_match.cpp tests/test_trace.cpp tests/test_line.cpp tests/test_survey.cpp tests/test_armdebug.cpp tests/test_pinuse.cpp tests/test_corecontrol.cpp tests/test_mpsse.cpp tests/test_jlink.cpp tests/test_jtagulator.cpp tests/test_bluetag.cpp tests/test_firmware.cpp tests/test_husky.cpp tests/test_capture.cpp tests/test_pinnames.cpp tests/test_package.cpp)
  target_link_libraries(core_tests PRIVATE properprobe_adapters GTest::gtest_main)
  target_compile_definitions(core_tests PRIVATE TEST_DATA="${CMAKE_SOURCE_DIR}/tests/data")
  gtest_discover_tests(core_tests)

  qt_add_executable(gui_tests tests/test_gui.cpp)
  target_link_libraries(gui_tests PRIVATE properprobe_gui Qt6::Test)
  target_compile_definitions(gui_tests PRIVATE TEST_DATA="${CMAKE_SOURCE_DIR}/tests/data" QML_DIR="${CMAKE_SOURCE_DIR}/src/gui/qml")
  # One test per function, so they can run side by side.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS tests/test_gui.cpp)
  file(STRINGS tests/test_gui.cpp gui_functions REGEX "^    void [A-Za-z]+\\(\\)$")
  foreach(line IN LISTS gui_functions)
    string(REGEX REPLACE "^    void ([A-Za-z]+).*" "\\1" name "${line}")
    if(NOT name STREQUAL "initTestCase")
      add_test(NAME gui.${name} COMMAND gui_tests ${name})
      list(APPEND gui_names gui.${name})
    endif()
  endforeach()
  # Loads the real interface; any message from QML is an error.
  add_test(NAME gui.english COMMAND properprobe --demo --language en --delay 1 --screenshot ${CMAKE_BINARY_DIR}/english.png)
  add_test(NAME gui.interface COMMAND properprobe --demo --language de --delay 1 --screenshot ${CMAKE_BINARY_DIR}/interface.png)
  add_test(NAME gui.package COMMAND properprobe --demo --chip 1 --delay 1 --screenshot ${CMAKE_BINARY_DIR}/package.png)
  add_test(NAME gui.jtag COMMAND properprobe --demo --open jtag --delay 2 --screenshot ${CMAKE_BINARY_DIR}/jtag.png)
  add_test(NAME gui.query COMMAND properprobe --demo --open query --delay 2 --screenshot ${CMAKE_BINARY_DIR}/query.png)
  add_test(NAME gui.i2c COMMAND properprobe --demo --open i2c --delay 2 --screenshot ${CMAKE_BINARY_DIR}/i2c.png)
  add_test(NAME gui.line COMMAND properprobe --demo --open FAN_TACH --delay 2 --screenshot ${CMAKE_BINARY_DIR}/line.png)
  add_test(NAME gui.device COMMAND properprobe --demo --open device --delay 2 --screenshot ${CMAKE_BINARY_DIR}/device.png)
  add_test(NAME gui.extest COMMAND properprobe --demo --language en --open extest --delay 2 --screenshot ${CMAKE_BINARY_DIR}/extest.png)
  add_test(NAME gui.chips COMMAND properprobe --demo --open chips --delay 2 --screenshot ${CMAKE_BINARY_DIR}/chips.png)
  add_test(NAME gui.danger COMMAND properprobe --demo --open danger --delay 2 --screenshot ${CMAKE_BINARY_DIR}/danger.png)
  add_test(NAME gui.pins COMMAND properprobe --open pins --delay 4 --screenshot ${CMAKE_BINARY_DIR}/pins.png)
  add_test(NAME gui.firmware COMMAND properprobe --open firmware --delay 4 --screenshot ${CMAKE_BINARY_DIR}/firmware.png)
  foreach(kind swd bypass uart terminal)
    add_test(NAME gui.pins_${kind} COMMAND properprobe --open pins-${kind} --delay 9 --screenshot ${CMAKE_BINARY_DIR}/pins_${kind}.png)
  endforeach()
  set(gui_shots gui.firmware gui.pins gui.pins_swd gui.pins_bypass gui.pins_uart gui.pins_terminal gui.interface gui.english gui.package gui.jtag gui.query gui.i2c gui.line gui.device gui.extest gui.chips gui.danger)
  set_tests_properties(${gui_shots} PROPERTIES FAIL_REGULAR_EXPRESSION "qml|QML|rror")
  set_tests_properties(${gui_names} ${gui_shots} PROPERTIES TIMEOUT 60
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;ASAN_OPTIONS=detect_leaks=0")
  add_test(NAME translation COMMAND ${CMAKE_COMMAND} -DLUPDATE=$<TARGET_FILE:Qt6::lupdate>
    -DSOURCES=${CMAKE_SOURCE_DIR}/src/gui -DTS=${CMAKE_SOURCE_DIR}/src/i18n/properprobe_en.ts
    -DWORK=${CMAKE_BINARY_DIR}/translation -P ${CMAKE_SOURCE_DIR}/tests/check_translation.cmake)
endif()
