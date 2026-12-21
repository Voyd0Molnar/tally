# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0

cmake_minimum_required(VERSION 3.21)
project(tally VERSION 0.5.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
    # The sources are UTF-8 ("…", "◀" in tr() strings). Without /utf-8 MSVC
    # reads them in the local code page and no translation ever matches.
    add_compile_options(/utf-8)
endif()
if(WIN32)
    # windows.h (for the hidden tags files) without min()/max() macros.
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

option(TALLY_BUILD_APP "Build the program (needs ONNX Runtime)" ON)
option(TALLY_BUILD_TESTS "Build the tests" ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Sql Concurrent)

# --- the part without ONNX Runtime: sources, tags files, cache, guessing ---
add_library(tally_core STATIC
    src/core/BlairqtLibrary.cpp src/core/BlairqtLibrary.h
    src/core/Mover.cpp src/core/Mover.h
    src/core/Paths.cpp src/core/Paths.h
    src/core/Preprocess.cpp src/core/Preprocess.h
    src/core/Sidecar.cpp src/core/Sidecar.h
    src/core/Support.cpp src/core/Support.h
    src/core/Sources.cpp src/core/Sources.h
    src/core/TagClassifier.cpp src/core/TagClassifier.h
    src/core/TagFilter.cpp src/core/TagFilter.h
    src/core/TagModel.cpp src/core/TagModel.h
    src/core/TallyDb.cpp src/core/TallyDb.h
    src/core/Wd14Labels.cpp src/core/Wd14Labels.h
)
target_include_directories(tally_core PUBLIC src/core)
target_link_libraries(tally_core PUBLIC Qt6::Core Qt6::Gui Qt6::Sql)

if(TALLY_BUILD_APP)
    find_package(Qt6 REQUIRED COMPONENTS Widgets Network LinguistTools)

    # ONNX Runtime: the system's (its CMake package where there is one, else
    # the plain header and library), or - where the system has none, as on
    # Ubuntu 24.04 - a build of it shipped with TALLY in <prefix>/lib/tally:
    # TALLY_ONNXRUNTIME_DIR names a folder with include/ and lib/.
    set(TALLY_ONNXRUNTIME_DIR "" CACHE PATH "An ONNX Runtime build to ship with TALLY")
    if(TALLY_ONNXRUNTIME_DIR)
        find_path(ORT_INCLUDE_DIR onnxruntime_cxx_api.h PATHS ${TALLY_ONNXRUNTIME_DIR}/include NO_DEFAULT_PATH REQUIRED)
        find_library(ORT_LIBRARY onnxruntime PATHS ${TALLY_ONNXRUNTIME_DIR}/lib NO_DEFAULT_PATH REQUIRED)
        add_library(tally_ort INTERFACE)
        target_include_directories(tally_ort INTERFACE ${ORT_INCLUDE_DIR})
        target_link_libraries(tally_ort INTERFACE ${ORT_LIBRARY})
        set(TALLY_ORT tally_ort)
    else()
        find_package(onnxruntime CONFIG QUIET)
        if(TARGET onnxruntime::onnxruntime)
            set(TALLY_ORT onnxruntime::onnxruntime)
        else()
            find_path(ORT_INCLUDE_DIR onnxruntime_cxx_api.h
                      PATH_SUFFIXES onnxruntime onnxruntime/core/session REQUIRED)
            find_library(ORT_LIBRARY onnxruntime REQUIRED)
            add_library(tally_ort INTERFACE)
            target_include_directories(tally_ort INTERFACE ${ORT_INCLUDE_DIR})
            target_link_libraries(tally_ort INTERFACE ${ORT_LIBRARY})
            set(TALLY_ORT tally_ort)
        endif()
    endif()

    add_library(tally_engine STATIC
        src/core/ClipEncoder.cpp src/core/ClipEncoder.h
        src/core/Engine.cpp src/core/Engine.h
        src/core/Wd14Tagger.cpp src/core/Wd14Tagger.h
    )
    target_link_libraries(tally_engine PUBLIC tally_core Qt6::Concurrent PRIVATE ${TALLY_ORT})

    qt_add_executable(tally
        src/app/main.cpp
        src/app/Appearance.cpp src/app/Appearance.h
        src/app/Download.cpp src/app/Download.h
        src/app/MainWindow.cpp src/app/MainWindow.h
        src/app/ReviewModel.cpp src/app/ReviewModel.h
        src/app/SettingsDialog.cpp src/app/SettingsDialog.h
        src/app/TagQualityDialog.cpp src/app/TagQualityDialog.h
        data/tally.qrc
    )
    target_link_libraries(tally PRIVATE tally_engine Qt6::Widgets Qt6::Network)
    target_compile_definitions(tally PRIVATE TALLY_VERSION="${PROJECT_VERSION}")

    qt_add_translations(tally TS_FILES translations/tally_pl.ts translations/tally_de.ts
                        translations/tally_da.ts translations/tally_ru.ts
                        translations/tally_zh_CN.ts translations/tally_ja.ts LUPDATE_OPTIONS -no-obsolete
                        QM_FILES_OUTPUT_VARIABLE TALLY_QM)
    if(WIN32)
        # A portable folder: tally.exe with everything it reads next to it
        # (the Windows zip; windeployqt adds Qt). No console window.
        if(NOT TALLY_ONNXRUNTIME_DIR)
            message(FATAL_ERROR "On Windows, TALLY_ONNXRUNTIME_DIR names Microsoft's ONNX Runtime: "
                                "pwsh packaging/fetch-onnxruntime.ps1 <dir>")
        endif()
        set_target_properties(tally PROPERTIES WIN32_EXECUTABLE ON)
        enable_language(RC)
        configure_file(packaging/windows/tally.rc.in "${CMAKE_CURRENT_BINARY_DIR}/tally.rc" @ONLY)
        target_sources(tally PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/tally.rc")
        install(TARGETS tally RUNTIME DESTINATION .)
        install(FILES ${TALLY_QM} DESTINATION translations)
        install(FILES ${TALLY_ONNXRUNTIME_DIR}/lib/onnxruntime.dll
                      ${TALLY_ONNXRUNTIME_DIR}/lib/onnxruntime_providers_shared.dll DESTINATION .)

        # The zip carries Qt and ONNX Runtime, so their licenses too.
        set(TALLY_QT_VERSION "${Qt6_VERSION}")
        set(TALLY_QT_MAJOR "${Qt6_VERSION_MAJOR}")
        set(TALLY_QT_MINOR "${Qt6_VERSION_MINOR}")
        file(STRINGS packaging/fetch-onnxruntime.ps1 TALLY_ORT_LINE REGEX "^\\$version = ")
        string(REGEX REPLACE ".*'([0-9.]+)'.*" "\\1" TALLY_ORT_VERSION "${TALLY_ORT_LINE}")
        configure_file(packaging/windows/NOTICE-windows.txt.in "${CMAKE_CURRENT_BINARY_DIR}/licenses/NOTICE.txt" @ONLY)
        install(FILES LICENSE DESTINATION licenses RENAME MPL-2.0.txt)
        install(FILES NOTICE.md "${CMAKE_CURRENT_BINARY_DIR}/licenses/NOTICE.txt"
                      packaging/windows/LGPL-3.0.txt packaging/windows/GPL-3.0.txt DESTINATION licenses)
        install(DIRECTORY LICENSES/ DESTINATION licenses)
        install(FILES ${TALLY_ONNXRUNTIME_DIR}/LICENSE DESTINATION licenses RENAME LICENSE-onnxruntime.txt)
        install(FILES ${TALLY_ONNXRUNTIME_DIR}/ThirdPartyNotices.txt
                DESTINATION licenses RENAME ThirdPartyNotices-onnxruntime.txt)
    else()
        # Installed as GNOME expects it, under the app ID.
        include(GNUInstallDirs)
        set(TALLY_APP_ID io.github.re_v0.Tally)
        install(TARGETS tally RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        install(FILES ${TALLY_QM} DESTINATION ${CMAKE_INSTALL_DATADIR}/tally/translations)
        install(FILES data/${TALLY_APP_ID}.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
        install(FILES data/${TALLY_APP_ID}.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
        install(FILES data/icons/hicolor/scalable/apps/${TALLY_APP_ID}.svg
                DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
        install(FILES data/icons/hicolor/symbolic/apps/${TALLY_APP_ID}-symbolic.svg
                DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/symbolic/apps)
        install(PROGRAMS tools/export_clip_onnx.py DESTINATION ${CMAKE_INSTALL_DATADIR}/tally/tools)
        install(FILES LICENSE NOTICE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/tally)
        install(DIRECTORY LICENSES DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/tally)
        if(TALLY_ONNXRUNTIME_DIR)
            # The shipped ONNX Runtime, found by the program through its RUNPATH.
            install(DIRECTORY ${TALLY_ONNXRUNTIME_DIR}/lib/ DESTINATION lib/tally
                    FILES_MATCHING PATTERN "libonnxruntime.so*")
            install(FILES ${TALLY_ONNXRUNTIME_DIR}/LICENSE
                    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/tally RENAME LICENSE-onnxruntime OPTIONAL)
            install(FILES ${TALLY_ONNXRUNTIME_DIR}/ThirdPartyNotices.txt
                    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/tally RENAME ThirdPartyNotices-onnxruntime.txt OPTIONAL)
            set_target_properties(tally PROPERTIES INSTALL_RPATH "\$ORIGIN/../lib/tally")
        endif()
    endif()

    # Debian and Ubuntu: `cpack -G DEB` in the build folder, after building
    # with -DCMAKE_INSTALL_PREFIX=/usr. Library dependencies come from
    # dpkg-shlibdeps; Qt's plugins (SQLite, SVG) it cannot see.
    set(CPACK_PACKAGE_NAME "tally")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_VENDOR "re-v0")
    set(CPACK_PACKAGE_CONTACT "re-v0 <bird_of_hermes77@disroot.org>")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Suggests tags for your pictures from your own library")
    set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/Voyd0Molnar/tally")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    set(CPACK_STRIP_FILES ON)
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_SECTION "graphics")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    if(TALLY_ONNXRUNTIME_DIR)
        set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS ${TALLY_ONNXRUNTIME_DIR}/lib)
    endif()
    # The icon is SVG; since Qt 6.8 its plugin is in a package of its own.
    if(Qt6_VERSION VERSION_LESS 6.8)
        set(TALLY_DEB_SVG libqt6svg6)
    else()
        set(TALLY_DEB_SVG qt6-svg-plugins)
    endif()
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "libqt6sql6-sqlite, ${TALLY_DEB_SVG}")
    set(CPACK_DEBIAN_PACKAGE_SUGGESTS "blairqt")

    # Fedora: `cpack -G RPM` likewise.
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
    set(CPACK_RPM_PACKAGE_RELEASE 1)
    set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
    set(CPACK_RPM_PACKAGE_LICENSE "MPL-2.0 AND MIT")
    set(CPACK_RPM_PACKAGE_DESCRIPTION
        "Learns from the tags of the pictures in your B.LAIR_QT library which tags fit new pictures, lets you accept them, and writes them for B.LAIR_QT's import. Everything runs on your computer.")
    set(CPACK_RPM_PACKAGE_REQUIRES "qt6-qtbase, qt6-qtsvg, onnxruntime")
    # Directories other packages own.
    set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
        /usr/share/applications
        /usr/share/metainfo
        /usr/share/licenses
        /usr/share/icons
        /usr/share/icons/hicolor
        /usr/share/icons/hicolor/scalable
        /usr/share/icons/hicolor/scalable/apps
        /usr/share/icons/hicolor/symbolic
        /usr/share/icons/hicolor/symbolic/apps)
    include(CPack)
endif()

if(TALLY_BUILD_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
    add_executable(test_core tests/test_core.cpp)
    target_link_libraries(test_core PRIVATE tally_core Qt6::Test)
    add_test(NAME core COMMAND test_core)
    if(TALLY_BUILD_APP)
        # The review's model: a widget class, so a window system, offscreen.
        add_executable(test_review tests/test_review.cpp src/app/ReviewModel.cpp src/app/ReviewModel.h
            src/app/TagQualityDialog.cpp src/app/TagQualityDialog.h)
        target_include_directories(test_review PRIVATE src/app)
        set_target_properties(test_review PROPERTIES AUTOMOC ON)
        target_link_libraries(test_review PRIVATE tally_core Qt6::Concurrent Qt6::Widgets Qt6::Test)
        add_test(NAME review COMMAND test_review)
        set_tests_properties(review PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()
