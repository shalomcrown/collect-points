cmake_minimum_required(VERSION 4.4)
project(point-collector VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)

include(FetchContent)
FetchContent_Declare(
        rtklib
        URL https://github.com/rtklibexplorer/RTKLIB/archive/refs/tags/b34k.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(rtklib)

set(RTKLIB_SRC "${rtklib_SOURCE_DIR}/src")
add_library(rtklib_convrnx STATIC
        "${RTKLIB_SRC}/rtkcmn.c"
        "${RTKLIB_SRC}/trace.c"
        "${RTKLIB_SRC}/rinex.c"
        "${RTKLIB_SRC}/sbas.c"
        "${RTKLIB_SRC}/preceph.c"
        "${RTKLIB_SRC}/rcvraw.c"
        "${RTKLIB_SRC}/convrnx.c"
        "${RTKLIB_SRC}/rtcm.c"
        "${RTKLIB_SRC}/rtcm2.c"
        "${RTKLIB_SRC}/rtcm3.c"
        "${RTKLIB_SRC}/rtcm3e.c"
        "${RTKLIB_SRC}/pntpos.c"
        "${RTKLIB_SRC}/ephemeris.c"
        "${RTKLIB_SRC}/ionex.c"
        "${RTKLIB_SRC}/postpos.c"
        "${RTKLIB_SRC}/rtkpos.c"
        "${RTKLIB_SRC}/lambda.c"
        "${RTKLIB_SRC}/solution.c"
        "${RTKLIB_SRC}/ppp.c"
        "${RTKLIB_SRC}/ppp_ar.c"
        "${RTKLIB_SRC}/geoid.c"
        "${RTKLIB_SRC}/tides.c"
        "${RTKLIB_SRC}/datum.c"
        "${RTKLIB_SRC}/options.c"
        "${RTKLIB_SRC}/rcv/novatel.c"
        "${RTKLIB_SRC}/rcv/ublox.c"
        "${RTKLIB_SRC}/rcv/crescent.c"
        "${RTKLIB_SRC}/rcv/skytraq.c"
        "${RTKLIB_SRC}/rcv/javad.c"
        "${RTKLIB_SRC}/rcv/nvs.c"
        "${RTKLIB_SRC}/rcv/binex.c"
        "${RTKLIB_SRC}/rcv/rt17.c"
        "${RTKLIB_SRC}/rcv/septentrio.c"
        "${RTKLIB_SRC}/rcv/swiftnav.c"
        "${RTKLIB_SRC}/rcv/unicore.c"
)
target_include_directories(rtklib_convrnx PUBLIC "${RTKLIB_SRC}")
target_compile_definitions(rtklib_convrnx PUBLIC
        ENAGLO ENAQZS ENAGAL ENACMP ENAIRN NFREQ=3 NEXOBS=3
)
if(UNIX)
    target_link_libraries(rtklib_convrnx PUBLIC m)
endif()
if(WIN32)
    target_link_libraries(rtklib_convrnx PUBLIC winmm)
endif()
set_target_properties(rtklib_convrnx PROPERTIES POSITION_INDEPENDENT_CODE ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Sql)
find_package(ZLIB REQUIRED)
if(ANDROID)
    # Without Positioning the GPS code is compiled out and the app silently gets no location.
    find_package(Qt6 REQUIRED COMPONENTS Positioning)
else()
    find_package(Qt6 QUIET COMPONENTS Positioning)
endif()

find_package(Git QUIET)
set(POINT_COLLECTOR_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
set(POINT_COLLECTOR_VERSION_HEADER "${POINT_COLLECTOR_GENERATED_DIR}/point_collector_version.h")
add_custom_target(point_collector_version
        COMMAND "${CMAKE_COMMAND}"
                "-DBASE=${PROJECT_VERSION}"
                "-DSRC=${CMAKE_SOURCE_DIR}"
                "-DOUT=${POINT_COLLECTOR_VERSION_HEADER}"
                "-DGIT=${GIT_EXECUTABLE}"
                -P "${CMAKE_SOURCE_DIR}/scripts/write-version.cmake"
        BYPRODUCTS "${POINT_COLLECTOR_VERSION_HEADER}"
        VERBATIM
)

# Firebase settings. Without the file the app builds with sign-in and sync turned off.
# Fetch it with: npx -y firebase-tools@latest apps:sdkconfig ANDROID <app-id> --out firebase/google-services.json
set(POINT_COLLECTOR_FIREBASE_FILE "${CMAKE_SOURCE_DIR}/firebase/google-services.json")
set(POINT_COLLECTOR_FIREBASE_API_KEY "")
set(POINT_COLLECTOR_FIREBASE_PROJECT_ID "")
if(EXISTS "${POINT_COLLECTOR_FIREBASE_FILE}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${POINT_COLLECTOR_FIREBASE_FILE}")
    file(READ "${POINT_COLLECTOR_FIREBASE_FILE}" firebase_json)
    string(JSON POINT_COLLECTOR_FIREBASE_PROJECT_ID GET "${firebase_json}" project_info project_id)
    string(JSON POINT_COLLECTOR_FIREBASE_API_KEY GET "${firebase_json}" client 0 api_key 0 current_key)
else()
    message(STATUS "firebase/google-services.json not found: sign-in and sync are turned off")
endif()
configure_file(src/firebase_build_config.h.in "${POINT_COLLECTOR_GENERATED_DIR}/firebase_build_config.h" @ONLY)

set(POINT_COLLECTOR_SOURCES
        src/GeoCoord.cpp
        src/TileSource.cpp
        src/TileCache.cpp
        src/LocalGpsService.cpp
        src/GnssProtocol.cpp
        src/GpsConfig.cpp
        src/SerialGpsReader.cpp
        src/AgpsUploader.cpp
        src/GpsConfigDialog.cpp
        src/MapWidget.cpp
        src/OverlayIcons.cpp
        src/TileSourceDialog.cpp
        src/MapPoint.cpp
        src/LocalPointAverager.cpp
        src/PointDatabase.cpp
        src/FirebaseAuth.cpp
        src/PointSync.cpp
        src/AccountDialog.cpp
        src/RinexConverter.cpp
        src/hatanaka/crinex_decode.c
        src/HatanakaDecoder.cpp
        src/PpkProcessor.cpp
        src/CorsDownloader.cpp
        src/CorsStationDialog.cpp
        src/PointCollectionJob.cpp
        src/MapPointDialog.cpp
        src/OpenProjectDialog.cpp
        src/PpkFinishDialog.cpp
        src/PpkProcessDialog.cpp
        src/RtkBaseDialog.cpp
        src/SavedPointsDialog.cpp
        src/MainWindow.cpp
)

qt_add_executable(point-collector
        main.cpp
        ${POINT_COLLECTOR_SOURCES}
        resources/guide.qrc
)
set_target_properties(point-collector PROPERTIES
        AUTOMOC ON
        AUTORCC ON
        AUTOUIC ON
)
if(WIN32)
    set_target_properties(point-collector PROPERTIES WIN32_EXECUTABLE TRUE)
    find_program(POINT_COLLECTOR_IMAGEMAGICK NAMES magick convert REQUIRED)
    set(POINT_COLLECTOR_WIN_ICO "${POINT_COLLECTOR_GENERATED_DIR}/point-collector.ico")
    set(POINT_COLLECTOR_WIN_RC "${POINT_COLLECTOR_GENERATED_DIR}/point-collector.rc")
    file(MAKE_DIRECTORY "${POINT_COLLECTOR_GENERATED_DIR}")
    execute_process(
            COMMAND "${POINT_COLLECTOR_IMAGEMAGICK}"
                    -background none
                    "${CMAKE_SOURCE_DIR}/resources/point-collector.svg"
                    -define icon:auto-resize=256,128,64,48,32,16
                    "${POINT_COLLECTOR_WIN_ICO}"
            RESULT_VARIABLE _ico_result
    )
    if(NOT _ico_result EQUAL 0 OR NOT EXISTS "${POINT_COLLECTOR_WIN_ICO}")
        message(FATAL_ERROR "Failed to generate Windows icon ${POINT_COLLECTOR_WIN_ICO}")
    endif()
    file(WRITE "${POINT_COLLECTOR_WIN_RC}" "IDI_ICON1 ICON \"point-collector.ico\"\n")
    target_sources(point-collector PRIVATE "${POINT_COLLECTOR_WIN_RC}")
endif()
target_include_directories(point-collector PRIVATE src "${POINT_COLLECTOR_GENERATED_DIR}")
add_dependencies(point-collector point_collector_version)
if(ANDROID)
    qt_policy(SET QTP0002 NEW)
    find_program(POINT_COLLECTOR_IMAGEMAGICK NAMES convert magick REQUIRED)
    set(POINT_COLLECTOR_ANDROID_PACKAGE_DIR "${CMAKE_BINARY_DIR}/android-package")
    set(POINT_COLLECTOR_ANDROID_ICON "${POINT_COLLECTOR_ANDROID_PACKAGE_DIR}/res/mipmap-xxxhdpi/ic_launcher.png")
    add_custom_command(
            OUTPUT "${POINT_COLLECTOR_ANDROID_ICON}"
            COMMAND "${CMAKE_COMMAND}"
                    "-DIM=${POINT_COLLECTOR_IMAGEMAGICK}"
                    "-DSVG=${CMAKE_SOURCE_DIR}/resources/point-collector.svg"
                    "-DSRC=${CMAKE_SOURCE_DIR}/android"
                    "-DOUT=${POINT_COLLECTOR_ANDROID_PACKAGE_DIR}"
                    -P "${CMAKE_SOURCE_DIR}/scripts/render-android-icons.cmake"
            DEPENDS
                    "${CMAKE_SOURCE_DIR}/scripts/render-android-icons.cmake"
                    "${CMAKE_SOURCE_DIR}/resources/point-collector.svg"
                    "${CMAKE_SOURCE_DIR}/android/AndroidManifest.xml"
                    "${CMAKE_SOURCE_DIR}/android/src/com/kirayim/pointcollector/UsbSerialHelper.java"
                    "${CMAKE_SOURCE_DIR}/android/src/com/kirayim/pointcollector/ShareHelper.java"
                    "${CMAKE_SOURCE_DIR}/android/res/drawable/ic_launcher_foreground.xml"
                    "${CMAKE_SOURCE_DIR}/android/res/mipmap-anydpi-v26/ic_launcher.xml"
                    "${CMAKE_SOURCE_DIR}/android/res/mipmap-anydpi-v26/ic_launcher_round.xml"
                    "${CMAKE_SOURCE_DIR}/android/res/values/colors.xml"
            VERBATIM
    )
    add_custom_target(android_icons DEPENDS "${POINT_COLLECTOR_ANDROID_ICON}")
    set_target_properties(point-collector PROPERTIES
            QT_ANDROID_PACKAGE_SOURCE_DIR "${POINT_COLLECTOR_ANDROID_PACKAGE_DIR}"
            QT_ANDROID_PACKAGE_NAME "com.kirayim.pointcollector"
            QT_ANDROID_TARGET_SDK_VERSION 36
            QT_ANDROID_MIN_SDK_VERSION 28
    )
    # NDK r27 aligns to 4 KB unless the link asks for 16 KB pages.
    # https://doc.qt.io/qt-6.11/android.html
    target_link_options(point-collector PRIVATE "-Wl,-z,max-page-size=16384")

    # Qt's TLS plugin dlopens libssl/libcrypto; the Android kit does not bundle them.
    # Without them every HTTPS tile request fails. Built by scripts/build-android-openssl.sh.
    if(NOT POINT_COLLECTOR_ANDROID_OPENSSL_DIR OR NOT EXISTS "${POINT_COLLECTOR_ANDROID_OPENSSL_DIR}/libssl_3.so"
            OR NOT EXISTS "${POINT_COLLECTOR_ANDROID_OPENSSL_DIR}/libcrypto_3.so")
        message(FATAL_ERROR
                "Android OpenSSL not found in '${POINT_COLLECTOR_ANDROID_OPENSSL_DIR}'. "
                "Run ./install-prereqs.sh --mode android")
    endif()
    set_target_properties(point-collector PROPERTIES
            QT_ANDROID_EXTRA_LIBS
                "${POINT_COLLECTOR_ANDROID_OPENSSL_DIR}/libcrypto_3.so;${POINT_COLLECTOR_ANDROID_OPENSSL_DIR}/libssl_3.so"
    )
    cmake_language(DEFER CALL add_dependencies point-collector_make_apk android_icons)
    cmake_language(DEFER CALL add_dependencies point-collector_make_aab android_icons)
endif()
target_link_libraries(point-collector PRIVATE
        rtklib_convrnx
        ZLIB::ZLIB
        Qt::Core
        Qt::Gui
        Qt::Widgets
        Qt::Network
        Qt::Sql
)
if(TARGET Qt6::Positioning)
    target_link_libraries(point-collector PRIVATE Qt6::Positioning)
    target_compile_definitions(point-collector PRIVATE POINT_COLLECTOR_HAS_POSITIONING=1)
endif()

if(NOT CMAKE_CROSSCOMPILING)
    include(FetchContent)
    FetchContent_Declare(
            googletest
            URL https://github.com/google/googletest/archive/refs/tags/v1.18.0.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    enable_testing()
    add_executable(point_collector_tests
            tests/main.cpp
            tests/version_test.cpp
            tests/geo_coord_test.cpp
            tests/tile_source_test.cpp
            tests/overlay_icons_test.cpp
            tests/map_widget_test.cpp
            tests/gnss_protocol_test.cpp
            tests/gps_config_test.cpp
            tests/serial_gps_test.cpp
            tests/map_point_test.cpp
            tests/rtk_base_test.cpp
            tests/point_database_test.cpp
            tests/averaging_ppk_test.cpp
            tests/ppk_processor_test.cpp
            tests/firebase_test.cpp
            ${POINT_COLLECTOR_SOURCES}
    )
    target_include_directories(point_collector_tests PRIVATE src "${POINT_COLLECTOR_GENERATED_DIR}")
    add_dependencies(point_collector_tests point_collector_version point-collector)
    set_target_properties(point_collector_tests PROPERTIES AUTOMOC ON AUTORCC ON)
    target_link_libraries(point_collector_tests PRIVATE
            GTest::gtest
            rtklib_convrnx
            ZLIB::ZLIB
            Qt::Core
            Qt::Gui
            Qt::Widgets
            Qt::Network
            Qt::Sql
    )
    if(TARGET Qt6::Positioning)
        target_link_libraries(point_collector_tests PRIVATE Qt6::Positioning)
        target_compile_definitions(point_collector_tests PRIVATE POINT_COLLECTOR_HAS_POSITIONING=1)
    endif()
    include(GoogleTest)
    gtest_discover_tests(point_collector_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

if(ANDROID)
    return()
endif()

include(GNUInstallDirs)

set(APP_ID "point-collector")
set(APP_DISPLAY_NAME "Point Collector")
set(APP_EXE_NAME "point-collector")

install(TARGETS point-collector
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES "${CMAKE_SOURCE_DIR}/LICENSE.md"
        DESTINATION ${CMAKE_INSTALL_DOCDIR}
)

if(WIN32)
    if(NOT QT_TARGET_PREFIX AND Qt6_DIR)
        get_filename_component(_qt6_dir "${Qt6_DIR}" DIRECTORY)
        get_filename_component(_qt6_dir "${_qt6_dir}" DIRECTORY)
        get_filename_component(QT_TARGET_PREFIX "${_qt6_dir}" DIRECTORY)
    endif()
    if(NOT EXISTS "${QT_TARGET_PREFIX}/bin/Qt6Core.dll")
        message(FATAL_ERROR
                "Qt Windows DLLs not found under '${QT_TARGET_PREFIX}'. "
                "Run ./install-prereqs.sh --mode windows")
    endif()

    file(GLOB _qt_dlls "${QT_TARGET_PREFIX}/bin/*.dll")
    install(FILES ${_qt_dlls} DESTINATION ${CMAKE_INSTALL_BINDIR})
    foreach(_plugin platforms styles imageformats iconengines tls position sqldrivers)
        if(EXISTS "${QT_TARGET_PREFIX}/plugins/${_plugin}")
            install(DIRECTORY "${QT_TARGET_PREFIX}/plugins/${_plugin}"
                    DESTINATION ${CMAKE_INSTALL_BINDIR})
        endif()
    endforeach()

    foreach(_dll_name libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll zlib1.dll)
        execute_process(
                COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=${_dll_name}
                OUTPUT_VARIABLE _dll_path
                OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if(EXISTS "${_dll_path}")
            install(FILES "${_dll_path}" DESTINATION ${CMAKE_INSTALL_BINDIR})
        else()
            message(FATAL_ERROR
                    "MinGW runtime DLL not found: ${_dll_name}. Install mingw-w64.")
        endif()
    endforeach()
endif()

if(UNIX AND NOT APPLE)
    configure_file(
            "${CMAKE_SOURCE_DIR}/resources/point-collector.desktop.in"
            "${CMAKE_BINARY_DIR}/${APP_ID}.desktop"
            @ONLY
    )
    install(FILES "${CMAKE_BINARY_DIR}/${APP_ID}.desktop"
            DESTINATION share/applications
    )
    install(FILES "${CMAKE_SOURCE_DIR}/resources/point-collector.svg"
            DESTINATION share/icons/hicolor/scalable/apps
            RENAME point-collector.svg
    )
    file(WRITE "${CMAKE_BINARY_DIR}/postinst"
"#!/bin/sh
set -e
update-desktop-database -q || true
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q /usr/share/icons/hicolor || true
fi
exit 0
")
    file(WRITE "${CMAKE_BINARY_DIR}/postrm"
"#!/bin/sh
set -e
update-desktop-database -q || true
exit 0
")
    execute_process(COMMAND chmod +755 "${CMAKE_BINARY_DIR}/postinst" "${CMAKE_BINARY_DIR}/postrm")
endif()

set(CPACK_PACKAGE_NAME "${APP_ID}")
if(DEFINED POINT_COLLECTOR_RELEASE_VERSION AND NOT POINT_COLLECTOR_RELEASE_VERSION STREQUAL "")
    set(CPACK_PACKAGE_VERSION "${POINT_COLLECTOR_RELEASE_VERSION}")
else()
    string(TIMESTAMP _cpack_stamp "%Y.%m%d.%H%M" UTC)
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}-${_cpack_stamp}")
endif()
set(CPACK_PACKAGE_VENDOR "point-collector")
set(CPACK_PACKAGE_CONTACT "point-collector@localhost")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Point Collector")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "${APP_DISPLAY_NAME}")

if(WIN32)
    set(CPACK_GENERATOR "NSIS")
    set(CPACK_MONOLITHIC_INSTALL ON)
    set(CPACK_NSIS_DISPLAY_NAME "${APP_DISPLAY_NAME}")
    set(CPACK_NSIS_PACKAGE_NAME "${APP_DISPLAY_NAME}")
    set(CPACK_NSIS_CONTACT "point-collector@localhost")
    set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")
    set(CPACK_NSIS_INSTALL_ALL_USERS ON)
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_NSIS_DEFINES "RequestExecutionLevel admin")
    set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\${APP_EXE_NAME}.exe")
    set(CPACK_NSIS_MUI_ICON "${POINT_COLLECTOR_WIN_ICO}")
    set(CPACK_NSIS_MUI_UNIICON "${POINT_COLLECTOR_WIN_ICO}")
    set(CPACK_NSIS_EXTRA_PREINSTALL_COMMANDS
"DetailPrint 'Stopping running ${APP_DISPLAY_NAME} instances (if any)...'
nsExec::ExecToLog 'taskkill /F /IM ${APP_EXE_NAME}.exe'
Sleep 500"
    )
    set(CPACK_NSIS_CREATE_ICONS_EXTRA
"CreateDirectory '\$SMPROGRAMS\\\\${APP_DISPLAY_NAME}'
CreateShortCut '\$SMPROGRAMS\\\\${APP_DISPLAY_NAME}\\\\${APP_DISPLAY_NAME}.lnk' '\$INSTDIR\\\\bin\\\\${APP_EXE_NAME}.exe'
CreateShortCut '\$DESKTOP\\\\${APP_DISPLAY_NAME}.lnk' '\$INSTDIR\\\\bin\\\\${APP_EXE_NAME}.exe'"
    )
    set(CPACK_NSIS_DELETE_ICONS_EXTRA
"Delete '\$SMPROGRAMS\\\\${APP_DISPLAY_NAME}\\\\${APP_DISPLAY_NAME}.lnk'
RMDir '\$SMPROGRAMS\\\\${APP_DISPLAY_NAME}'
Delete '\$DESKTOP\\\\${APP_DISPLAY_NAME}.lnk'"
    )
elseif(UNIX AND NOT APPLE)
    set(CPACK_GENERATOR "DEB")
    set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Point Collector Maintainers <point-collector@localhost>")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
    set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
    set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
            "${CMAKE_BINARY_DIR}/postinst;${CMAKE_BINARY_DIR}/postrm"
    )
endif()

include(CPack)
