# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.16)

project(linuxpods VERSION 1.0.4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Fedora packaging: no RPATH in installed binaries — system libs resolve via ld.so.
set(CMAKE_SKIP_INSTALL_RPATH ON)
set(CMAKE_SKIP_BUILD_RPATH ON)
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH OFF)
set(QT_DISABLE_RPATH ON)

# Build the standalone Qt6 + QML GUI (deprecated; prefer the Plasma 6 widget
# in plasmoid/ together with linuxpods-daemon). Distribution packagers should
# pass -DLINUXPODS_BUILD_GUI=OFF.
option(LINUXPODS_BUILD_GUI "Build standalone Qt6 GUI front-end" ON)

# Network is required by the CLI (QLocalSocket). Core/Bluetooth/DBus are
# required by the daemon. Extra Qt modules are pulled in only for the GUI.
find_package(Qt6 REQUIRED COMPONENTS Core Bluetooth DBus Network)
if(LINUXPODS_BUILD_GUI)
    find_package(Qt6 REQUIRED COMPONENTS Quick Widgets LinguistTools)
    find_package(KF6StatusNotifierItem REQUIRED)
endif()
find_package(OpenSSL REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PULSEAUDIO REQUIRED libpulse)

qt_standard_project_setup()

include(GNUInstallDirs)

# ── Standalone Qt6/QML GUI (linuxpods-gui) ───────────────────────────────
if(LINUXPODS_BUILD_GUI)
    set(TS_FILES translations/linuxpods-gui_tr.ts)

    qt_add_executable(linuxpods-gui
        main.cpp
        logger.h
        service/linuxpodsservice.cpp
        service/linuxpodsservice.h
        dbus/linuxpodsdbusadaptor.h
        media/mediacontroller.cpp
        media/mediacontroller.h
        media/pulseaudiocontroller.cpp
        media/pulseaudiocontroller.h
        airpods_packets.h
        trayiconmanager.cpp
        trayiconmanager.h
        enums.h
        battery.hpp
        BluetoothMonitor.cpp
        BluetoothMonitor.h
        autostartmanager.hpp
        BasicControlCommand.hpp
        deviceinfo.hpp
        ble/bleutils.cpp
        ble/bleutils.h
        ble/blemanager.cpp
        ble/blemanager.h
        thirdparty/QR-Code-generator/qrcodegen.cpp
        thirdparty/QR-Code-generator/qrcodegen.hpp
        QRCodeImageProvider.hpp
        eardetection.hpp
        media/playerstatuswatcher.cpp
        media/playerstatuswatcher.h
        systemsleepmonitor.hpp
    )

    qt_add_qml_module(linuxpods-gui
        URI linux
        VERSION 1.0
        QML_FILES
            Main.qml
            BatteryIndicator.qml
            SegmentedControl.qml
            PodColumn.qml
            Icon.qml
            KeysQRDialog.qml
            SettingsPage.qml
            HearingAidPage.qml
            SettingRow.qml
    )

    qt_add_resources(linuxpods-gui "resources"
        PREFIX "/icons"
        FILES
            assets/airpods.png
            assets/pod.png
            assets/pod_case.png
            assets/pod3.png
            assets/pod3_case.png
            assets/pod4_case.png
            assets/podpro.png
            assets/podpro_case.png
            assets/podmax.png
    )

    target_link_libraries(linuxpods-gui
        PRIVATE Qt6::Quick Qt6::Widgets Qt6::Bluetooth Qt6::DBus
                KF6::StatusNotifierItem
                OpenSSL::SSL OpenSSL::Crypto ${PULSEAUDIO_LIBRARIES}
    )
    target_include_directories(linuxpods-gui PRIVATE ${PULSEAUDIO_INCLUDE_DIRS})

    set_target_properties(linuxpods-gui PROPERTIES
        INSTALL_RPATH ""
        BUILD_WITH_INSTALL_RPATH OFF
        SKIP_BUILD_RPATH ON
    )

    install(TARGETS linuxpods-gui
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
    install(FILES assets/io.github.Explor3Universe.LinuxPods.desktop
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/applications")
    install(FILES assets/linuxpods-gui.svg
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/scalable/apps")
    install(FILES assets/io.github.Explor3Universe.LinuxPods.metainfo.xml
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/metainfo")

    qt_add_translations(linuxpods-gui
        TS_FILES ${TS_FILES}
        QM_FILES_OUTPUT_VARIABLE QM_FILES
    )
    install(FILES ${QM_FILES}
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/linuxpods-gui/translations")
endif()

# ── Command-line control tool (linuxpods) ────────────────────────
qt_add_executable(linuxpods
    linuxpods.cpp
)
target_link_libraries(linuxpods
    PRIVATE Qt6::Core Qt6::Network Qt6::DBus
)
set_target_properties(linuxpods PROPERTIES
    INSTALL_RPATH ""
    BUILD_WITH_INSTALL_RPATH OFF
    SKIP_BUILD_RPATH ON
)
install(TARGETS linuxpods
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# ── Headless daemon (linuxpods-daemon) ───────────────────────────────
# Shares backend sources with linuxpods-gui but has no QML/GUI.
# The vendored QR-Code-generator is GUI-only (Magic Cloud Keys dialog)
# and must not be linked into the daemon.
set(DAEMON_SOURCES
    daemon/main.cpp
    service/linuxpodsservice.cpp
    service/linuxpodsservice.h
    dbus/linuxpodsdbusadaptor.h
    media/mediacontroller.cpp
    media/mediacontroller.h
    media/pulseaudiocontroller.cpp
    media/pulseaudiocontroller.h
    airpods_packets.h
    enums.h
    battery.hpp
    BluetoothMonitor.cpp
    BluetoothMonitor.h
    autostartmanager.hpp
    BasicControlCommand.hpp
    deviceinfo.hpp
    ble/bleutils.cpp
    ble/bleutils.h
    ble/blemanager.cpp
    ble/blemanager.h
    eardetection.hpp
    media/playerstatuswatcher.cpp
    media/playerstatuswatcher.h
    systemsleepmonitor.hpp
)
qt_add_executable(linuxpods-daemon ${DAEMON_SOURCES})
target_include_directories(linuxpods-daemon PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PULSEAUDIO_INCLUDE_DIRS})
target_link_libraries(linuxpods-daemon
    PRIVATE Qt6::Core Qt6::Bluetooth Qt6::DBus
            OpenSSL::SSL OpenSSL::Crypto ${PULSEAUDIO_LIBRARIES}
)
set_target_properties(linuxpods-daemon PROPERTIES
    INSTALL_RPATH ""
    BUILD_WITH_INSTALL_RPATH OFF
    SKIP_BUILD_RPATH ON
)
install(TARGETS linuxpods-daemon
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# ── Locate side data and plasmoid trees ──────────────────────────────
# When building locally with `cmake -S src -B build`, they are at ../data.
# When building from RPM tarball, they are siblings: data/ and plasmoid/.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../data/io.github.Explor3Universe.LinuxPods.service")
    set(DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../data")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/data/io.github.Explor3Universe.LinuxPods.service")
    set(DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/data")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../plasmoid/metadata.json")
    set(PLASMOID_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../plasmoid")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plasmoid/metadata.json")
    set(PLASMOID_DIR "${CMAKE_CURRENT_SOURCE_DIR}/plasmoid")
endif()

# D-Bus session activation + systemd user unit
if(DATA_DIR)
    install(FILES "${DATA_DIR}/io.github.Explor3Universe.LinuxPods.service"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/dbus-1/services")
    install(FILES "${DATA_DIR}/linuxpods-daemon.service"
        DESTINATION "${CMAKE_INSTALL_PREFIX}/lib/systemd/user")
    # NOTE: user presets are NOT installed — Fedora policy reserves preset
    # files for the redhat-systemd-presets package exclusively.
endif()

# ── Plasma 6 plasmoid ────────────────────────────────────────────────
if(PLASMOID_DIR)
    install(DIRECTORY "${PLASMOID_DIR}/"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/plasma/plasmoids/io.github.Explor3Universe.LinuxPods"
        FILES_MATCHING
        PATTERN "*.json"
        PATTERN "*.qml"
    )
endif()
