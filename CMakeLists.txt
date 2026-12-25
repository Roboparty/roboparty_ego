cmake_minimum_required(VERSION 3.16)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/debian/changelog" ego_release LIMIT_COUNT 1)
if(NOT ego_release MATCHES "^roboparty-ego [(]([0-9]+[.][0-9]+[.][0-9]+)-([0-9]+)[)] ")
    message(FATAL_ERROR "Expected roboparty-ego (x.y.z-revision) in debian/changelog")
endif()
set(ROBOPARTY_EGO_UPSTREAM_SDK_VERSION "${CMAKE_MATCH_1}")
set(ROBOPARTY_EGO_PACKAGE_REVISION "${CMAKE_MATCH_2}")
project(roboparty_ego
    VERSION ${ROBOPARTY_EGO_UPSTREAM_SDK_VERSION}
    DESCRIPTION "RoboParty EGO Data Acquisition Head (RPE1-2 / RP1.3) Host SDK Wrapper and CLI"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(GNUInstallDirs)
include(CTest)

# Packaging/version metadata (RL-25: DEB version = upstream SDK version + revision, e.g. 2.9.0-1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/debian/changelog")
set(ROBOPARTY_EGO_SDK_PACKAGE_VERSION "${PROJECT_VERSION}-${ROBOPARTY_EGO_PACKAGE_REVISION}")
set(ROBOPARTY_EGO_CLI_VERSION "${ROBOPARTY_EGO_SDK_PACKAGE_VERSION}")
set(ROBOPARTY_EGO_SDK_INSTALL_ROOT "/usr/lib/ego" CACHE STRING "Target runtime EGO_SDK_ROOT")

option(ROBOPARTY_EGO_BUILD_TESTS "Build automated C++ unit tests" ON)
option(ROBOPARTY_EGO_WITH_ORBBEC_SDK "Link against vendored OrbbecSDK headers and shared library" OFF)
set(ROBOPARTY_EGO_ORBBEC_SDK_DIR "" CACHE PATH "Path to extracted OrbbecSDK directory (include/ and lib/)")

# Strict compliance with RL-09: never statically embed libusb
if(ROBOPARTY_EGO_WITH_ORBBEC_SDK)
    if(NOT ROBOPARTY_EGO_ORBBEC_SDK_DIR)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/ego-sdk/extracted")
            set(ROBOPARTY_EGO_ORBBEC_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/ego-sdk/extracted")
        elseif(DEFINED ENV{EGO_SDK_ROOT} AND EXISTS "$ENV{EGO_SDK_ROOT}")
            set(ROBOPARTY_EGO_ORBBEC_SDK_DIR "$ENV{EGO_SDK_ROOT}")
        endif()
    endif()
    if(NOT EXISTS "${ROBOPARTY_EGO_ORBBEC_SDK_DIR}/include")
        message(FATAL_ERROR "ROBOPARTY_EGO_WITH_ORBBEC_SDK=ON requires ROBOPARTY_EGO_ORBBEC_SDK_DIR containing include/ and lib/")
    endif()
    find_library(ORBBEC_SDK_LIBRARY
        NAMES OrbbecSDK
        PATHS "${ROBOPARTY_EGO_ORBBEC_SDK_DIR}/lib"
        NO_DEFAULT_PATH
        REQUIRED
    )
endif()

# Core SDK wrapper library (shared on Linux for dynamic linkage & RL-09, static on Windows for local unit tests)
if(WIN32)
    set(ROBOPARTY_EGO_LIB_TYPE STATIC)
else()
    set(ROBOPARTY_EGO_LIB_TYPE SHARED)
endif()

add_library(roboparty_ego_sdk ${ROBOPARTY_EGO_LIB_TYPE}
    src/sdk/ego_sdk.cpp
    src/sdk/orbbec_backend.cpp
    src/sdk/mock_backend.cpp
    src/sdk/ota_manager.cpp
    src/sdk/mcap_meta.cpp
)

add_library(roboparty::ego_sdk ALIAS roboparty_ego_sdk)

target_include_directories(roboparty_ego_sdk
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

target_compile_definitions(roboparty_ego_sdk
    PUBLIC
        ROBOPARTY_EGO_SDK_PACKAGE_VERSION="${ROBOPARTY_EGO_SDK_PACKAGE_VERSION}"
        ROBOPARTY_EGO_UPSTREAM_SDK_VERSION="${ROBOPARTY_EGO_UPSTREAM_SDK_VERSION}"
        ROBOPARTY_EGO_CLI_VERSION="${ROBOPARTY_EGO_CLI_VERSION}"
        ROBOPARTY_EGO_DEFAULT_SDK_ROOT="${ROBOPARTY_EGO_SDK_INSTALL_ROOT}"
        ROBOPARTY_EGO_ORBBEC_CONFIG_PATH="/etc/ego/ego.xml"
)

if(ROBOPARTY_EGO_WITH_ORBBEC_SDK)
    target_compile_definitions(roboparty_ego_sdk PUBLIC ROBOPARTY_EGO_WITH_ORBBEC_SDK=1)
    target_include_directories(roboparty_ego_sdk PRIVATE "${ROBOPARTY_EGO_ORBBEC_SDK_DIR}/include")
    target_link_libraries(roboparty_ego_sdk PUBLIC "${ORBBEC_SDK_LIBRARY}")
    if(EXISTS "${ROBOPARTY_EGO_ORBBEC_SDK_DIR}/include/libobsensor/hpp/DataAcquisitionDevice.hpp")
        target_compile_definitions(roboparty_ego_sdk PRIVATE ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API=1)
    endif()
endif()

if(MSVC)
    target_compile_options(roboparty_ego_sdk PRIVATE /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(roboparty_ego_sdk PRIVATE -Wall -Wextra -Wpedantic)
    find_package(Threads REQUIRED)
    target_link_libraries(roboparty_ego_sdk PUBLIC Threads::Threads)
endif()

set_target_properties(roboparty_ego_sdk PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION 1
)

# Unified CLI: ego-cli <sn|version|ota|diag> [--json] [--quiet]
add_executable(ego-cli
    src/cli/main.cpp
)
target_link_libraries(ego-cli PRIVATE roboparty_ego_sdk)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(ego-cli PROPERTIES INSTALL_RPATH "$ORIGIN/../lib/ego/lib")
    set_target_properties(roboparty_ego_sdk PROPERTIES INSTALL_RPATH "$ORIGIN")
endif()
if(MSVC)
    target_compile_options(ego-cli PRIVATE /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(ego-cli PRIVATE -Wall -Wextra -Wpedantic)
endif()

# pkg-config file generation (REQ-EGO-SW-ENUM-05 / RL-24)
set(EGO_SDK_ROOT "${ROBOPARTY_EGO_SDK_INSTALL_ROOT}")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/roboparty-ego.pc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/roboparty-ego.pc"
    @ONLY
)

# Automated C++ unit tests (RL-03 amd64/arm64 build + CLI & core contract tests)
if(ROBOPARTY_EGO_BUILD_TESTS AND BUILD_TESTING)
    add_executable(test_ego_core tests/test_ego_core.cpp)
    target_link_libraries(test_ego_core PRIVATE roboparty_ego_sdk)
    target_compile_definitions(test_ego_core PRIVATE
        ROBOPARTY_EGO_CLI_BIN="$<TARGET_FILE:ego-cli>"
        ROBOPARTY_EGO_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    if(MSVC)
        target_compile_options(test_ego_core PRIVATE /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(test_ego_core PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME test_ego_core COMMAND test_ego_core)
endif()

# Install rules matching the Debian package layout
install(TARGETS roboparty_ego_sdk
    LIBRARY DESTINATION "${ROBOPARTY_EGO_SDK_INSTALL_ROOT}/lib"
    ARCHIVE DESTINATION "${ROBOPARTY_EGO_SDK_INSTALL_ROOT}/lib"
    RUNTIME DESTINATION "${ROBOPARTY_EGO_SDK_INSTALL_ROOT}/bin"
)
install(DIRECTORY include/
    DESTINATION "${ROBOPARTY_EGO_SDK_INSTALL_ROOT}/include"
)
install(FILES etc/ego/ego.xml DESTINATION /etc/ego)
install(FILES etc/udev/rules.d/90-ego.rules DESTINATION /etc/udev/rules.d)
install(TARGETS ego-cli
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/roboparty-ego.pc"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
)
