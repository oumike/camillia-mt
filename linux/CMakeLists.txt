# Camillia-MT for the M5Stack CardputerZero (Linux, aarch64): the firmware
# from ../src built as a launcher app; see docs/BUILD.md ("CardputerZero") and
# linux/build.sh.
cmake_minimum_required(VERSION 3.20)
if(POLICY CMP0169)
  cmake_policy(SET CMP0169 OLD)  # FetchContent_Populate: sources only, no add_subdirectory
endif()
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
project(camillia-czero CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)
# Same versions platformio.ini pins for the ESP32 builds.
FetchContent_Declare(radiolib
  URL https://github.com/jgromes/RadioLib/archive/refs/tags/7.8.1.tar.gz)
FetchContent_Declare(mtcrypto
  URL https://github.com/meshtastic/Crypto/archive/1c817c2f27aa4593e07d0f7e13b3dbf8d980bcae.tar.gz)
FetchContent_GetProperties(radiolib)
if(NOT radiolib_POPULATED)
  FetchContent_Populate(radiolib)
endif()
FetchContent_GetProperties(mtcrypto)
if(NOT mtcrypto_POPULATED)
  FetchContent_Populate(mtcrypto)
endif()

file(GLOB RADIOLIB_SRC
  ${radiolib_SOURCE_DIR}/src/*.cpp
  ${radiolib_SOURCE_DIR}/src/utils/*.cpp
  ${radiolib_SOURCE_DIR}/src/protocols/PhysicalLayer/*.cpp
  ${radiolib_SOURCE_DIR}/src/modules/SX126x/*.cpp)
add_library(radiolib STATIC ${RADIOLIB_SRC})
target_include_directories(radiolib PUBLIC ${radiolib_SOURCE_DIR}/src)

set(CRYPTO_DIR ${mtcrypto_SOURCE_DIR})
add_library(mtcrypto STATIC
  ${CRYPTO_DIR}/Crypto.cpp ${CRYPTO_DIR}/BigNumberUtil.cpp ${CRYPTO_DIR}/Hash.cpp
  ${CRYPTO_DIR}/SHA512.cpp ${CRYPTO_DIR}/Curve25519.cpp ${CRYPTO_DIR}/Ed25519.cpp
  ${CRYPTO_DIR}/XEdDSA.cpp)
target_include_directories(mtcrypto PUBLIC ${CRYPTO_DIR})
target_compile_definitions(mtcrypto PUBLIC HOST_BUILD=1)

set(FW ${CMAKE_CURRENT_SOURCE_DIR}/../src)
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/../VERSION APP_VERSION LIMIT_COUNT 1)
target_include_directories(mtcrypto PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/app/shim)

find_library(MBEDCRYPTO_STATIC NAMES libmbedcrypto.a)
if(MBEDCRYPTO_STATIC)
  set(MBEDCRYPTO ${MBEDCRYPTO_STATIC})
else()
  find_library(MBEDCRYPTO NAMES mbedcrypto REQUIRED)
endif()
find_package(Threads REQUIRED)

# LVGL at the firmware's version (platformio.ini lvgl/lvgl@9.5.0), compiled
# from its sources rather than through its own CMake.
FetchContent_Declare(lvgl
  URL https://github.com/lvgl/lvgl/archive/refs/tags/v9.5.0.tar.gz)
FetchContent_GetProperties(lvgl)
if(NOT lvgl_POPULATED)
  FetchContent_Populate(lvgl)
endif()
file(GLOB_RECURSE LVGL_SRC ${lvgl_SOURCE_DIR}/src/*.c)

# ── camillia: the firmware itself (src/main_lvgl.cpp) as a launcher app ──────
# The same sources the T-Deck environment builds, compiled for Linux against
# app/shim (Arduino/ESP-IDF stand-ins) and drawn through LovyanGFX's Linux
# framebuffer panel. Board specifics stay behind DEVICE_CARDPUTER_ZERO.
FetchContent_Declare(lovyangfx
  URL https://github.com/lovyan03/LovyanGFX/archive/d941fbf571200521875d94430e66dfa9e17284b1.tar.gz)  # tag 1.2.34
# TinyGPSPlus 1.1.0 (library.json "1.1.0"; upstream has no tag for it).
FetchContent_Declare(tinygps
  URL https://github.com/mikalhart/TinyGPSPlus/archive/c093432911f5e1a2f54844976d3a14ec212f2403.tar.gz)
# PubSubClient 2.8 (platformio.ini knolleary/PubSubClient@2.8.0).
FetchContent_Declare(pubsubclient
  URL https://github.com/knolleary/pubsubclient/archive/refs/tags/v2.8.tar.gz)
foreach(dep lovyangfx tinygps pubsubclient)
  FetchContent_GetProperties(${dep})
  if(NOT ${dep}_POPULATED)
    FetchContent_Populate(${dep})
  endif()
endforeach()

# The ESP32 builds' PubSubClient topic-length fix, applied from the same
# OLD_*/NEW_* strings in tools/patch_pubsubclient_topiclen.py.
file(READ ${FW}/../tools/patch_pubsubclient_topiclen.py PUBSUB_PATCH)
file(READ ${pubsubclient_SOURCE_DIR}/src/PubSubClient.cpp PUBSUB_CPP)
function(pubsub_patch_string name out)
  string(FIND "${PUBSUB_PATCH}" "${name} = \"\"\"" at)
  if(at LESS 0)
    message(FATAL_ERROR "PubSubClient patch: ${name} missing")
  endif()
  string(LENGTH "${name} = \"\"\"" skip)
  math(EXPR at "${at} + ${skip}")
  string(SUBSTRING "${PUBSUB_PATCH}" ${at} -1 rest)
  string(FIND "${rest}" "\"\"\"" end)
  string(SUBSTRING "${rest}" 0 ${end} value)
  set(${out} "${value}" PARENT_SCOPE)
endfunction()
foreach(hunk READ LOOP)
  pubsub_patch_string(OLD_${hunk} old)
  pubsub_patch_string(NEW_${hunk} new)
  string(FIND "${PUBSUB_CPP}" "${old}" first)
  string(FIND "${PUBSUB_CPP}" "${old}" last REVERSE)
  if(first LESS 0 OR NOT first EQUAL last)
    message(FATAL_ERROR "PubSubClient patch: ${hunk} hunk does not match exactly once")
  endif()
  string(REPLACE "${old}" "${new}" PUBSUB_CPP "${PUBSUB_CPP}")
endforeach()
set(PUBSUB_SRC ${CMAKE_BINARY_DIR}/pubsubclient/PubSubClient.cpp)
file(CONFIGURE OUTPUT ${PUBSUB_SRC} CONTENT "${PUBSUB_CPP}" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${FW}/../tools/patch_pubsubclient_topiclen.py)

# TLS for WiFiClientSecure, static like mbedcrypto so the device needs no
# extra packages.
foreach(lib mbedtls mbedx509)
  string(TOUPPER ${lib} var)
  find_library(${var}_STATIC NAMES lib${lib}.a)
  if(${var}_STATIC)
    set(${var} ${${var}_STATIC})
  else()
    find_library(${var} NAMES ${lib} REQUIRED)
  endif()
endforeach()

# String/Print/Stream from the arduino-esp32 core the ESP32 builds use
# (espressif32@7.0.1 = arduino-esp32 2.0.17), so they behave identically.
set(ACORE_DIR ${CMAKE_BINARY_DIR}/arduino-core)
set(ACORE_URL https://raw.githubusercontent.com/espressif/arduino-esp32/2.0.17/cores/esp32)
foreach(f WString.h WString.cpp Print.h Print.cpp Printable.h Stream.h Stream.cpp
          StreamString.h StreamString.cpp stdlib_noniso.h stdlib_noniso.c WCharacter.h)
  if(NOT EXISTS ${ACORE_DIR}/${f})
    file(DOWNLOAD ${ACORE_URL}/${f} ${ACORE_DIR}/${f} STATUS st)
    list(GET st 0 rc)
    if(NOT rc EQUAL 0)
      file(REMOVE ${ACORE_DIR}/${f})
      message(FATAL_ERROR "download ${f}: ${st}")
    endif()
  endif()
endforeach()

set(APP_FW_SRC
  main_lvgl.cpp i18n.cpp spell.cpp spell_en.cpp mqtt_bridge.cpp keyboard.cpp
  battery_util.cpp power_mgr.cpp emoji_font.cpp cjk_font.cpp env_sensor.cpp gps.cpp
  los.cpp
  weather.cpp config_io.cpp mesh_channel_plan.cpp admin_proto.cpp admin_client.cpp
  admin_peers.cpp storage.cpp about_qr.cpp base64_util.cpp web_config.cpp web_theme.cpp
  community_presets.cpp ota_update.cpp mesh_radio.cpp mesh_proto.cpp mesh_beacon.cpp
  licensed_mode.cpp cs_proto.cpp cs_client.cpp cs_known.cpp sha256_portable.cpp xeddsa_sig.cpp global_channel.cpp conv_list.cpp quick_toggles.cpp
  ack_proof.cpp channel_mgr.cpp dm_mgr.cpp node_db.cpp key_pin.cpp node_name_cache.cpp
  core/announce.cpp core/beacon_broadcast.cpp core/beacon_offers.cpp core/config_store.cpp
  core/core.cpp core/core_events.cpp core/core_state.cpp core/identity.cpp core/mesh_rx.cpp
  core/temp_tune.cpp
  wardrive_log.cpp live_util.cpp live_feed.cpp debug_flags.cpp ignore_list.cpp mecp.cpp
  fonts/lv_font_montserrat_bold_12.c
  fonts/lv_font_quick_icons_24.c)
list(TRANSFORM APP_FW_SRC PREPEND ${FW}/)
file(GLOB APP_FONT_SRC ${FW}/fonts/latin/*.c)
file(GLOB APP_SHIM_SRC app/*.cpp)
file(GLOB_RECURSE LGFX_SRC
  ${lovyangfx_SOURCE_DIR}/src/lgfx/v1/*.cpp ${lovyangfx_SOURCE_DIR}/src/lgfx/v1/*.c
  ${lovyangfx_SOURCE_DIR}/src/lgfx/utility/*.c ${lovyangfx_SOURCE_DIR}/src/lgfx/Fonts/efont/*.c
  ${lovyangfx_SOURCE_DIR}/src/lgfx/Fonts/IPA/*.c)
list(FILTER LGFX_SRC EXCLUDE REGEX "/platforms/(esp|rp2040|samd|stm32|spresense|arduino|sdl|opencv)")

add_library(lgfx_fb STATIC ${LGFX_SRC})
target_include_directories(lgfx_fb PUBLIC ${lovyangfx_SOURCE_DIR}/src)
target_compile_definitions(lgfx_fb PUBLIC LGFX_LINUX_FB=1)

# Two builds of the app, from the same sources:
#   camillia          on the LCD, started from the launcher (APPLaunch);
#   camillia-desktop  in an SDL window on the Raspberry Pi desktop, drawn at
#                     twice the LCD's resolution (CZERO_DESKTOP, hal/board.h).
#                     Not packaged: camillia-gtk, below, is the desktop app.
# Each has its own LVGL: the desktop one's lv_conf.h pool is larger.
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
function(add_camillia name desktop)
  # LVGL with the firmware's own lv_conf.h.
  add_library(lvgl_${name} STATIC ${LVGL_SRC} ${APP_FONT_SRC})
  target_include_directories(lvgl_${name} PUBLIC ${FW} ${lvgl_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/app/shim)
  target_compile_definitions(lvgl_${name} PUBLIC LV_CONF_INCLUDE_SIMPLE=1 DEVICE_CARDPUTER_ZERO=1
    UI_LVGL_POC=1 I18N_ENABLED=1 CZERO_DESKTOP=${desktop})

  add_executable(${name} ${APP_FW_SRC} ${APP_SHIM_SRC}
    ${ACORE_DIR}/WString.cpp ${ACORE_DIR}/Print.cpp ${ACORE_DIR}/Stream.cpp
    ${ACORE_DIR}/StreamString.cpp ${ACORE_DIR}/stdlib_noniso.c
    ${tinygps_SOURCE_DIR}/src/TinyGPS++.cpp
    ${PUBSUB_SRC}
    ui/keyboard.cpp hal/linux_hal.cpp hal/linux_board.cpp)
  # TinyGPS++ brings its own millis() unless ARDUINO is set; the shim has one.
  set_source_files_properties(${tinygps_SOURCE_DIR}/src/TinyGPS++.cpp
    TARGET_DIRECTORY ${name} PROPERTIES COMPILE_DEFINITIONS ARDUINO=10819)
  target_compile_definitions(${name} PRIVATE APP_VERSION="${APP_VERSION}"
    RADIOLIB_EXCLUDE_APRS=1)
  # app/shim first so its Arduino.h and ESP-IDF stand-ins win; ACORE_DIR for the
  # String/Print/Stream headers they include.
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/app/shim
    ${ACORE_DIR} ${CMAKE_CURRENT_SOURCE_DIR} ${FW} ${FW}/hal ${tinygps_SOURCE_DIR}/src
    ${pubsubclient_SOURCE_DIR}/src)
  target_compile_options(${name} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>)
  target_link_libraries(${name} PRIVATE lvgl_${name} lgfx_fb radiolib mtcrypto
    ${MBEDTLS} ${MBEDX509} ${MBEDCRYPTO} Threads::Threads m)
  if(desktop)
    target_link_libraries(${name} PRIVATE PkgConfig::SDL2)
  endif()
endfunction()
add_camillia(camillia 0)
add_camillia(camillia-desktop 1)

# ── camillia-gtk: Camillia as a GTK desktop app (issue #180) ─────────────────
# The mesh core (src/core) and the firmware sources it runs on, without the
# LVGL UI and what only it uses, behind a GTK window. The core runs on a thread
# of its own (gtk/core_host.cpp); the GTK sources compile apart from it,
# without app/shim on their include path, and share only gtk/core_host.h with
# it. The .deb installs it as the desktop app, in place of camillia-desktop,
# which still builds.
#
# camillia-gtk links every file it is given, so a source added to APP_FW_SRC
# that only the LVGL UI uses belongs in APP_UI_SRC too.
set(APP_UI_SRC
  main_lvgl.cpp spell.cpp spell_en.cpp keyboard.cpp power_mgr.cpp emoji_font.cpp
  cjk_font.cpp env_sensor.cpp fonts/lv_font_montserrat_bold_12.c
  fonts/lv_font_quick_icons_24.c)
list(TRANSFORM APP_UI_SRC PREPEND ${FW}/)
set(APP_CORE_SRC ${APP_FW_SRC})
list(REMOVE_ITEM APP_CORE_SRC ${APP_UI_SRC})
set(APP_CORE_SHIM_SRC
  arduino_app.cpp czero_process.cpp esp_linux.cpp freertos_linux.cpp fs_linux.cpp
  http_client_linux.cpp net_linux.cpp nvs_linux.cpp preferences_linux.cpp serial_tty.cpp
  system_linux.cpp web_server_linux.cpp)
list(TRANSFORM APP_CORE_SHIM_SRC PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/app/)

pkg_check_modules(GTKMM REQUIRED IMPORTED_TARGET gtkmm-3.0)
add_library(camillia_gtk_core OBJECT ${APP_CORE_SRC} ${APP_CORE_SHIM_SRC}
  ${ACORE_DIR}/WString.cpp ${ACORE_DIR}/Print.cpp ${ACORE_DIR}/Stream.cpp
  ${ACORE_DIR}/StreamString.cpp ${ACORE_DIR}/stdlib_noniso.c
  ${tinygps_SOURCE_DIR}/src/TinyGPS++.cpp
  ${PUBSUB_SRC}
  hal/linux_hal.cpp hal/linux_board.cpp gtk/core_host.cpp gtk/chat_store.cpp
  gtk/node_store.cpp gtk/route_discovery.cpp gtk/settings_store.cpp gtk/beacon_store.cpp
  gtk/weather_store.cpp gtk/los_store.cpp gtk/mqtt_monitor_store.cpp gtk/live_feed_store.cpp
  gtk/live_line.cpp gtk/chart_store.cpp gtk/discovery_store.cpp gtk/mecp_store.cpp
  gtk/community_store.cpp gtk/admin_store.cpp gtk/map_store.cpp gtk/home_store.cpp gtk/theme_store.cpp
  gtk/web_host.cpp)
set_source_files_properties(${tinygps_SOURCE_DIR}/src/TinyGPS++.cpp
  TARGET_DIRECTORY camillia_gtk_core PROPERTIES COMPILE_DEFINITIONS ARDUINO=10819)
# The core as the LCD app builds it (CZERO_DESKTOP unset), with web config.
# LovyanGFX for its headers only: hal/display.h names its colours.
target_compile_definitions(camillia_gtk_core PRIVATE DEVICE_CARDPUTER_ZERO=1 I18N_ENABLED=1
  APP_VERSION="${APP_VERSION}" RADIOLIB_EXCLUDE_APRS=1 LGFX_LINUX_FB=1)
target_include_directories(camillia_gtk_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/app/shim
  ${ACORE_DIR} ${CMAKE_CURRENT_SOURCE_DIR} ${FW} ${FW}/hal ${tinygps_SOURCE_DIR}/src
  ${pubsubclient_SOURCE_DIR}/src ${lovyangfx_SOURCE_DIR}/src)
target_compile_options(camillia_gtk_core PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>)
target_link_libraries(camillia_gtk_core PRIVATE radiolib mtcrypto
  ${MBEDTLS} ${MBEDX509} ${MBEDCRYPTO} Threads::Threads m)

add_executable(camillia-gtk gtk/main_gtk.cpp gtk/main_window.cpp gtk/chat_view.cpp
  gtk/node_view.cpp gtk/node_picker.cpp gtk/prefs_window.cpp gtk/channel_dialog.cpp gtk/beacons_window.cpp
  gtk/weather_window.cpp gtk/los_window.cpp gtk/mqtt_monitor_window.cpp gtk/live_feed_window.cpp
  gtk/chart_window.cpp gtk/discovery_window.cpp gtk/mecp_dialog.cpp gtk/admin_window.cpp
  gtk/map_window.cpp gtk/home_view.cpp gtk/setup_dialog.cpp gtk/notifier.cpp gtk/ui_util.cpp)
target_link_libraries(camillia-gtk PRIVATE camillia_gtk_core PkgConfig::GTKMM)

# The .deb (linux/build.sh --deb, `cpack -G DEB` in build/): what install/install.sh
# puts on the device, under /usr/share/APPLaunch, for the CardputerZero App Store
# (linux/packaging/app-builder.json) and the GitHub release.
string(REGEX REPLACE "^v" "" APP_DEB_VERSION "${APP_VERSION}")
set(ICON share/images/camillia.png)   # relative to /usr/share/APPLaunch, as the stock entries
configure_file(install/camillia.desktop ${CMAKE_CURRENT_BINARY_DIR}/camillia.desktop @ONLY)
install(TARGETS camillia camillia-gtk RUNTIME DESTINATION share/APPLaunch/bin)
# camillia-gtk replaced camillia-desktop as the desktop app. A menu entry copied
# by an earlier version names camillia-desktop until Camillia next starts and
# replaces it; the link keeps that entry working until then.
file(CREATE_LINK camillia-gtk ${CMAKE_CURRENT_BINARY_DIR}/camillia-desktop.link SYMBOLIC)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/camillia-desktop.link DESTINATION share/APPLaunch/bin
  RENAME camillia-desktop)
install(PROGRAMS install/camillia-launch DESTINATION share/APPLaunch/bin)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/camillia.desktop DESTINATION share/APPLaunch/applications)
install(FILES install/camillia.png DESTINATION share/APPLaunch/share/images)
# The desktop menu entry, its icon and the Radio submenu that holds it. The
# store allows no files in usr/share/applications, so the app copies them into
# ~/.local/share and ~/.config/menus at each start (app/czero_process.cpp).
install(FILES install/camillia-desktop.desktop DESTINATION share/camillia RENAME camillia.desktop)
install(FILES install/camillia-radio.menu install/camillia-radio.directory DESTINATION share/camillia)
install(FILES install/camillia.png DESTINATION share/camillia)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE DESTINATION share/doc/camillia RENAME copyright)
set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME camillia)
set(CPACK_PACKAGE_VERSION "${APP_DEB_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "camillia-cardputer-zero-${APP_VERSION}_arm64")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_PACKAGE_CONTACT "oumike <michael.cojocari@gmail.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Camillia for Meshtastic: LoRa mesh messaging on the Cap LoRa-1262")
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION
  "Meshtastic-compatible chat, direct messages, nodes, channels and GPS for the M5Stack\n CardputerZero with the Cap LoRa-1262, from the Camillia-MT firmware.")
set(CPACK_DEBIAN_PACKAGE_SECTION APPLaunch)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE arm64)
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/oumike/camillia-mt")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
# Wi-Fi status comes from NetworkManager, keyboards from BlueZ; both ship on the device.
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "network-manager, bluez")
set(CPACK_STRIP_FILES ON)
include(CPack)
