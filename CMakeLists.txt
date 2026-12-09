cmake_minimum_required(VERSION 3.21)

project(codec_cipher VERSION 0.1.0 LANGUAGES CXX)
if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CODEC_CIPHER_BUILD_DESKTOP "Build the Qt desktop application" OFF)
option(CODEC_CIPHER_BUILD_FUZZER "Build the Clang file-format fuzz target" OFF)

find_package(unofficial-argon2 CONFIG QUIET)
if(TARGET unofficial::argon2::libargon2)
    set(CODEC_ARGON2_TARGET unofficial::argon2::libargon2)
else()
    find_path(ARGON2_INCLUDE_DIR argon2.h REQUIRED)
    find_library(ARGON2_LIBRARY NAMES argon2 REQUIRED)
    add_library(codec_argon2 UNKNOWN IMPORTED)
    set_target_properties(codec_argon2 PROPERTIES
        IMPORTED_LOCATION "${ARGON2_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${ARGON2_INCLUDE_DIR}")
    set(CODEC_ARGON2_TARGET codec_argon2)
endif()

add_executable(codec_cipher
    app/main.cpp
    src/ComplexityMetrics.cpp
    src/Cube.cpp
    src/DimensionalObject.cpp
    src/DimensionalTransform.cpp
    src/Edge.cpp
    src/Experiment.cpp
    src/FileCipher.cpp
    src/Laboratory.cpp
    src/Network.cpp
    src/NetworkEdge.cpp
    src/NetworkNode.cpp
    src/NetworkPersistence.cpp
    src/NestedCube.cpp
    src/Node.cpp
    src/Persistence.cpp
    src/Refinement.cpp
    src/RunEngine.cpp
    src/TerminalView.cpp
    src/Visualization.cpp
)

target_include_directories(codec_cipher PRIVATE include)
target_link_libraries(codec_cipher PRIVATE ${CODEC_ARGON2_TARGET})
if(WIN32)
    target_link_libraries(codec_cipher PRIVATE bcrypt advapi32)
else()
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    target_link_libraries(codec_cipher PRIVATE OpenSSL::Crypto)
endif()

enable_testing()

if(CODEC_CIPHER_BUILD_DESKTOP)
    include(GNUInstallDirs)
    find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent)
    add_library(codec_cipher_desktop_core STATIC
        app/DesktopWindow.cpp
        src/DimensionalTransform.cpp
        src/FileCipher.cpp
    )
    target_include_directories(codec_cipher_desktop_core PUBLIC app include)
    target_link_libraries(codec_cipher_desktop_core PUBLIC Qt6::Widgets Qt6::Concurrent ${CODEC_ARGON2_TARGET})
    add_executable(codec_cipher_desktop app/desktop_main.cpp)
    target_link_libraries(codec_cipher_desktop PRIVATE codec_cipher_desktop_core)
    if(WIN32)
        target_link_libraries(codec_cipher_desktop_core PUBLIC bcrypt advapi32)
        if(TARGET Qt6::QWindowsIntegrationPlugin)
            add_custom_command(TARGET codec_cipher_desktop POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:codec_cipher_desktop>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
                    "$<TARGET_FILE_DIR:codec_cipher_desktop>/platforms"
            )
        endif()
    else()
        target_link_libraries(codec_cipher_desktop_core PUBLIC OpenSSL::Crypto)
    endif()
    set_target_properties(codec_cipher_desktop PROPERTIES
        WIN32_EXECUTABLE ON
        MACOSX_BUNDLE ON
    )
    add_test(NAME desktop_smoke COMMAND codec_cipher_desktop --smoke-test)
    add_test(NAME desktop_installed_self_test COMMAND codec_cipher_desktop --self-test)
    add_executable(desktop_ui_tests tests/DesktopUiTests.cpp)
    target_link_libraries(desktop_ui_tests PRIVATE codec_cipher_desktop_core)
    add_test(NAME desktop_ui_round_trip COMMAND desktop_ui_tests)
    if(WIN32)
        set_tests_properties(desktop_ui_round_trip PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    else()
        set_tests_properties(desktop_ui_round_trip PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    if(NOT WIN32)
        set_tests_properties(desktop_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        set_tests_properties(desktop_installed_self_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()

    if((WIN32 OR APPLE) AND Qt6_VERSION VERSION_EQUAL "6.8.3")
        set(qtbase_notice_dir "${CMAKE_INSTALL_DATADIR}/doc/codec_cipher/licenses/qtbase-6.8.3")
        install(DIRECTORY third_party/qtbase-6.8.3/LICENSES
            DESTINATION "${qtbase_notice_dir}")
        install(FILES third_party/qtbase-6.8.3/README.md
            DESTINATION "${qtbase_notice_dir}")
        file(TO_CMAKE_PATH "$ENV{QT_ROOT_DIR}/sbom/qtbase-6.8.3.spdx.json" qtbase_sdk_sbom)
        if(EXISTS "${qtbase_sdk_sbom}")
            install(FILES "${qtbase_sdk_sbom}"
                DESTINATION "${qtbase_notice_dir}")
        endif()
    endif()

    if(WIN32)
        install(TARGETS codec_cipher_desktop
            RUNTIME_DEPENDENCY_SET desktop_runtime_deps
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        install(FILES "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
            DESTINATION ${CMAKE_INSTALL_BINDIR}/platforms)
        install(RUNTIME_DEPENDENCY_SET desktop_runtime_deps
            DIRECTORIES "$<TARGET_FILE_DIR:Qt6::Widgets>"
            PRE_EXCLUDE_REGEXES "api-ms-.*" "ext-ms-.*"
            POST_EXCLUDE_REGEXES "[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\]"
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    elseif(APPLE)
        install(FILES third_party/argon2-20190702/LICENSE
            third_party/argon2-20190702/README.md
            DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/codec_cipher/licenses/argon2-20190702")
        install(FILES third_party/openssl-3/LICENSE.txt
            third_party/openssl-3/README.md
            DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/codec_cipher/licenses/openssl-3")
        install(TARGETS codec_cipher_desktop
            BUNDLE DESTINATION .
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        qt_generate_deploy_app_script(
            TARGET codec_cipher_desktop
            OUTPUT_SCRIPT mac_qt_deploy_script
            NO_TRANSLATIONS
            DEPLOY_TOOL_OPTIONS -no-plugins)
        install(SCRIPT "${mac_qt_deploy_script}")
        foreach(plugin IN ITEMS QCocoaIntegrationPlugin QOffscreenIntegrationPlugin)
            if(NOT TARGET Qt6::${plugin})
                message(FATAL_ERROR "Required macOS platform plugin target is missing: Qt6::${plugin}")
            endif()
        endforeach()
        file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/CopyMacPlugins.cmake" CONTENT [[
file(MAKE_DIRECTORY "${CMAKE_INSTALL_PREFIX}/codec_cipher_desktop.app/Contents/PlugIns/platforms")
file(COPY_FILE "$<TARGET_FILE:Qt6::QCocoaIntegrationPlugin>"
    "${CMAKE_INSTALL_PREFIX}/codec_cipher_desktop.app/Contents/PlugIns/platforms/libqcocoa.dylib")
file(COPY_FILE "$<TARGET_FILE:Qt6::QOffscreenIntegrationPlugin>"
    "${CMAKE_INSTALL_PREFIX}/codec_cipher_desktop.app/Contents/PlugIns/platforms/libqoffscreen.dylib")
]])
        install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/CopyMacPlugins.cmake")
        install(FILES cmake/mac-qt.conf
            DESTINATION codec_cipher_desktop.app/Contents/Resources
            RENAME qt.conf)
        get_filename_component(CODEC_ARGON2_LIB_DIR "${ARGON2_LIBRARY}" DIRECTORY)
        get_filename_component(CODEC_OPENSSL_LIB_DIR "${OPENSSL_CRYPTO_LIBRARY}" DIRECTORY)
        get_filename_component(CODEC_QT_LIB_DIR "${Qt6_DIR}/../.." ABSOLUTE)
        configure_file(cmake/FixMacBundle.cmake.in
            "${CMAKE_CURRENT_BINARY_DIR}/FixMacBundle.cmake" @ONLY)
        install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/FixMacBundle.cmake")
    else()
        # Distro Qt plugins may not have an editable RPATH. This preview archive
        # relies on the distribution's Qt runtime until a portable bundle exists.
        install(TARGETS codec_cipher_desktop
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        install(FILES debian/copyright
            DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/project-codec-cipher)
    endif()
    install(FILES LICENSE README.md SECURITY.md
        docs/file_cipher_v1.md docs/file_cipher_v2.md docs/threat_model.md
        docs/security_evidence.md docs/product_roadmap.md docs/independent_review_brief.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/codec_cipher)
    if(VCPKG_INSTALLED_DIR AND VCPKG_TARGET_TRIPLET)
        foreach(dependency IN ITEMS qtbase double-conversion zlib md4c pcre2 argon2)
            set(notice "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${dependency}/copyright")
            if(EXISTS "${notice}")
                install(FILES "${notice}"
                    DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/codec_cipher/licenses
                    RENAME "${dependency}.txt")
            endif()
        endforeach()
    endif()

    set(CPACK_PACKAGE_NAME "ProjectCodecCipher")
    set(CPACK_PACKAGE_VENDOR "Project Codec Cipher")
    set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
    if(WIN32)
        set(CPACK_GENERATOR "ZIP")
    elseif(APPLE)
        set(CPACK_GENERATOR "TGZ")
    else()
        set(CPACK_GENERATOR "TGZ;DEB")
        set(CPACK_DEBIAN_PACKAGE_NAME "project-codec-cipher")
        set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Project Codec Cipher maintainers")
        set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/superflyad/codec_cipher")
        set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
        set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
        set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    endif()
    include(CPack)
endif()

add_executable(network_core_tests
    tests/NetworkCoreTests.cpp
    src/Network.cpp
    src/NetworkEdge.cpp
    src/NetworkNode.cpp
)

target_include_directories(network_core_tests PRIVATE include)

add_test(NAME network_core_tests COMMAND network_core_tests)

add_executable(cube_tests
    tests/CubeTests.cpp
    src/Cube.cpp
)

target_include_directories(cube_tests PRIVATE include)

add_test(NAME cube_tests COMMAND cube_tests)

add_executable(nested_cube_tests
    tests/NestedCubeTests.cpp
    src/Cube.cpp
    src/NestedCube.cpp
)

target_include_directories(nested_cube_tests PRIVATE include)

add_test(NAME nested_cube_tests COMMAND nested_cube_tests)

add_executable(run_engine_tests
    tests/RunEngineTests.cpp
    src/Cube.cpp
    src/NestedCube.cpp
    src/Network.cpp
    src/NetworkEdge.cpp
    src/NetworkNode.cpp
    src/RunEngine.cpp
)

target_include_directories(run_engine_tests PRIVATE include)

add_test(NAME run_engine_tests COMMAND run_engine_tests)

add_executable(refinement_tests
    tests/RefinementTests.cpp
    src/Cube.cpp
    src/NestedCube.cpp
    src/Network.cpp
    src/NetworkEdge.cpp
    src/NetworkNode.cpp
    src/Refinement.cpp
)

target_include_directories(refinement_tests PRIVATE include)

add_test(NAME refinement_tests COMMAND refinement_tests)

add_executable(visualization_tests
    tests/VisualizationTests.cpp
    src/Cube.cpp
    src/NestedCube.cpp
    src/Network.cpp
    src/NetworkEdge.cpp
    src/NetworkNode.cpp
    src/Refinement.cpp
    src/RunEngine.cpp
    src/Visualization.cpp
)

target_include_directories(visualization_tests PRIVATE include)

add_test(NAME visualization_tests COMMAND visualization_tests)

add_executable(network_persistence_tests
    tests/NetworkPersistenceTests.cpp
    src/Cube.cpp
    src/NestedCube.cpp
    src/Network.cpp
    src/NetworkEdge.cpp
    src/NetworkNode.cpp
    src/NetworkPersistence.cpp
    src/RunEngine.cpp
)

target_include_directories(network_persistence_tests PRIVATE include)

add_test(NAME network_persistence_tests COMMAND network_persistence_tests)

add_executable(complexity_metrics_tests
    tests/ComplexityMetricsTests.cpp
    src/ComplexityMetrics.cpp
    src/Cube.cpp
    src/NestedCube.cpp
    src/Network.cpp
    src/NetworkEdge.cpp
    src/NetworkNode.cpp
    src/RunEngine.cpp
)

target_include_directories(complexity_metrics_tests PRIVATE include)

add_test(NAME complexity_metrics_tests COMMAND complexity_metrics_tests)

add_executable(experiment_tests
    tests/ExperimentTests.cpp
    src/ComplexityMetrics.cpp
    src/Cube.cpp
    src/Experiment.cpp
    src/NestedCube.cpp
    src/Network.cpp
    src/NetworkEdge.cpp
    src/NetworkNode.cpp
    src/Refinement.cpp
    src/RunEngine.cpp
)

target_include_directories(experiment_tests PRIVATE include)

add_test(NAME experiment_tests COMMAND experiment_tests)

add_executable(v01_workflow_tests
    tests/V01WorkflowTests.cpp
    src/ComplexityMetrics.cpp
    src/Cube.cpp
    src/Experiment.cpp
    src/NestedCube.cpp
    src/Network.cpp
    src/NetworkEdge.cpp
    src/NetworkNode.cpp
    src/NetworkPersistence.cpp
    src/Refinement.cpp
    src/RunEngine.cpp
    src/Visualization.cpp
)

target_include_directories(v01_workflow_tests PRIVATE include)

add_test(NAME v01_workflow_tests COMMAND v01_workflow_tests)

add_executable(file_cipher_tests
    tests/FileCipherTests.cpp
    src/DimensionalTransform.cpp
    src/FileCipher.cpp
)
target_include_directories(file_cipher_tests PRIVATE include)
target_link_libraries(file_cipher_tests PRIVATE ${CODEC_ARGON2_TARGET})
target_compile_definitions(file_cipher_tests PRIVATE CODEC_CIPHER_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(WIN32)
    target_link_libraries(file_cipher_tests PRIVATE bcrypt advapi32)
else()
    target_link_libraries(file_cipher_tests PRIVATE OpenSSL::Crypto)
endif()
add_test(NAME file_cipher_tests COMMAND file_cipher_tests)

add_executable(large_file_tests
    tests/LargeFileTests.cpp
    src/DimensionalTransform.cpp
    src/FileCipher.cpp
)
target_include_directories(large_file_tests PRIVATE include)
target_link_libraries(large_file_tests PRIVATE ${CODEC_ARGON2_TARGET})
if(WIN32)
    target_link_libraries(large_file_tests PRIVATE bcrypt advapi32)
else()
    target_link_libraries(large_file_tests PRIVATE OpenSSL::Crypto)
endif()
add_test(NAME large_file_tests COMMAND large_file_tests)

if(CODEC_CIPHER_BUILD_FUZZER)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "The file-format fuzzer requires Clang/libFuzzer")
    endif()
    add_executable(file_format_fuzzer
        fuzz/FormatFuzzer.cpp
        src/DimensionalTransform.cpp
        src/FileCipher.cpp)
    add_executable(file_decrypt_fuzzer
        fuzz/DecryptFuzzer.cpp
        src/DimensionalTransform.cpp
        src/FileCipher.cpp)
    foreach(fuzzer IN ITEMS file_format_fuzzer file_decrypt_fuzzer)
        target_include_directories(${fuzzer} PRIVATE include)
        target_compile_options(${fuzzer} PRIVATE -fsanitize=fuzzer)
        target_link_options(${fuzzer} PRIVATE -fsanitize=fuzzer)
        target_link_libraries(${fuzzer} PRIVATE ${CODEC_ARGON2_TARGET})
        if(WIN32)
            target_link_libraries(${fuzzer} PRIVATE bcrypt advapi32)
        else()
            target_link_libraries(${fuzzer} PRIVATE OpenSSL::Crypto)
        endif()
    endforeach()
endif()
