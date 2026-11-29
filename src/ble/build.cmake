# BrainFlow BLE port and adapters.
#
#   src/ble/include/brainflow_ble/brainflow_ble.h   the port (C ABI every adapter implements)
#   src/ble/adapters/btleplug                       production adapter (Rust, btleplug)
#   src/ble/adapters/mock                           simulated peripherals for tests
#
# BUILD_BLE=ON builds the btleplug adapter with cargo. Set CARGO_EXECUTABLE if cargo is not on
# PATH and BRAINFLOW_BLE_RUST_TARGET to cross-compile (e.g. aarch64-linux-android).

#   src/ble/port                                    C++ side of the port used by BLELibBoard
#   src/ble/compat                                  simplecble/*.h names for upstream drivers
#
# Upstream BrainFlow build files only include this file and call the two functions at the end,
# so merges from upstream stay small.

set (BRAINFLOW_BLE_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/ble/include)
set (BRAINFLOW_BLE_INCLUDE_DIRS
    ${BRAINFLOW_BLE_INCLUDE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ble/port
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ble/compat
)
set (BRAINFLOW_BLE_PORT_SRC ${CMAKE_CURRENT_SOURCE_DIR}/src/ble/port/ble_port.cpp)
list (APPEND BOARD_CONTROLLER_SRC ${BRAINFLOW_BLE_PORT_SRC})
set (BRAINFLOW_BLE_ADAPTER_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/ble/adapters/btleplug)
set (BRAINFLOW_BLE_RUST_TARGET "" CACHE STRING "Rust target triple for the btleplug BLE adapter (empty: host)")

# Static platforms link the adapter into BoardController instead of loading it at runtime.
set (BRAINFLOW_BLE_STATIC OFF)
if (ANDROID OR (BRAINFLOW_IOS AND NOT BRAINFLOW_APPLE_DYNAMIC_FRAMEWORKS))
    set (BRAINFLOW_BLE_STATIC ON)
endif ()

if (BUILD_BLE)
    find_program (CARGO_EXECUTABLE NAMES cargo HINTS $ENV{HOME}/.cargo/bin $ENV{CARGO_HOME}/bin)
    if (NOT CARGO_EXECUTABLE)
        message (FATAL_ERROR "BUILD_BLE=ON needs Rust/cargo for the btleplug BLE adapter. Install it from https://rustup.rs or pass -DCARGO_EXECUTABLE=<path to cargo>.")
    endif ()

    if (MSVC AND NOT BRAINFLOW_BLE_RUST_TARGET)
        # Always pass --target on MSVC so RUSTFLAGS (crt-static below) skip build scripts.
        if (CMAKE_SIZEOF_VOID_P EQUAL 4)
            set (BRAINFLOW_BLE_RUST_TARGET i686-pc-windows-msvc)
        else ()
            set (BRAINFLOW_BLE_RUST_TARGET x86_64-pc-windows-msvc)
        endif ()
    endif ()

    if (ANDROID AND NOT BRAINFLOW_BLE_RUST_TARGET)
        if (ANDROID_ABI STREQUAL "arm64-v8a")
            set (BRAINFLOW_BLE_RUST_TARGET aarch64-linux-android)
        elseif (ANDROID_ABI STREQUAL "armeabi-v7a")
            set (BRAINFLOW_BLE_RUST_TARGET armv7-linux-androideabi)
        elseif (ANDROID_ABI STREQUAL "x86_64")
            set (BRAINFLOW_BLE_RUST_TARGET x86_64-linux-android)
        elseif (ANDROID_ABI STREQUAL "x86")
            set (BRAINFLOW_BLE_RUST_TARGET i686-linux-android)
        endif ()
    endif ()

    # macOS: one cargo build per CMAKE_OSX_ARCHITECTURES entry, merged with lipo when there are several.
    set (BRAINFLOW_BLE_RUST_TARGETS ${BRAINFLOW_BLE_RUST_TARGET})
    if (APPLE AND NOT BRAINFLOW_IOS AND NOT BRAINFLOW_BLE_RUST_TARGET AND CMAKE_OSX_ARCHITECTURES)
        set (BRAINFLOW_BLE_RUST_TARGETS)
        foreach (BRAINFLOW_BLE_OSX_ARCH ${CMAKE_OSX_ARCHITECTURES})
            if (BRAINFLOW_BLE_OSX_ARCH STREQUAL "arm64")
                list (APPEND BRAINFLOW_BLE_RUST_TARGETS aarch64-apple-darwin)
            elseif (BRAINFLOW_BLE_OSX_ARCH STREQUAL "x86_64")
                list (APPEND BRAINFLOW_BLE_RUST_TARGETS x86_64-apple-darwin)
            else ()
                message (FATAL_ERROR "BLE adapter: unsupported CMAKE_OSX_ARCHITECTURES entry '${BRAINFLOW_BLE_OSX_ARCH}'")
            endif ()
        endforeach ()
    endif ()

    set (BRAINFLOW_BLE_CARGO_TARGET_DIR ${CMAKE_BINARY_DIR}/brainflow_ble_cargo)
    set (BRAINFLOW_BLE_CARGO_ARGS rustc --release --lib --manifest-path ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}/Cargo.toml --target-dir ${BRAINFLOW_BLE_CARGO_TARGET_DIR})

    if (BRAINFLOW_BLE_STATIC)
        list (APPEND BRAINFLOW_BLE_CARGO_ARGS --crate-type staticlib)
        if (MSVC)
            set (BRAINFLOW_BLE_LIB_FILE_NAME brainflow_ble.lib)
        else ()
            set (BRAINFLOW_BLE_LIB_FILE_NAME libbrainflow_ble.a)
        endif ()
    else ()
        list (APPEND BRAINFLOW_BLE_CARGO_ARGS --crate-type cdylib)
        set (BRAINFLOW_BLE_LIB_FILE_NAME ${CMAKE_SHARED_LIBRARY_PREFIX}brainflow_ble${CMAKE_SHARED_LIBRARY_SUFFIX})
    endif ()

    set (BRAINFLOW_BLE_CARGO_ENV)
    if (MSVC AND MSVC_RUNTIME STREQUAL "static")
        # Match BoardController's /MT runtime so the adapter DLL needs no VC++ redistributable.
        list (APPEND BRAINFLOW_BLE_CARGO_ENV "RUSTFLAGS=-C target-feature=+crt-static")
    endif ()

    file (GLOB_RECURSE BRAINFLOW_BLE_RUST_SOURCES ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}/src/*.rs)
    set (BRAINFLOW_BLE_CARGO_COMMANDS)
    set (BRAINFLOW_BLE_TARGET_ARTIFACTS)
    if (BRAINFLOW_BLE_RUST_TARGETS)
        foreach (BRAINFLOW_BLE_TRIPLE ${BRAINFLOW_BLE_RUST_TARGETS})
            set (BRAINFLOW_BLE_TRIPLE_ENV ${BRAINFLOW_BLE_CARGO_ENV})
            if (BRAINFLOW_BLE_TRIPLE MATCHES "-apple-darwin$" AND CMAKE_OSX_DEPLOYMENT_TARGET)
                # Rust's minimum macOS for arm64 is 11.0; older values only make sense for x86_64.
                set (BRAINFLOW_BLE_MACOS_TARGET ${CMAKE_OSX_DEPLOYMENT_TARGET})
                if (BRAINFLOW_BLE_TRIPLE STREQUAL "aarch64-apple-darwin" AND BRAINFLOW_BLE_MACOS_TARGET VERSION_LESS 11.0)
                    set (BRAINFLOW_BLE_MACOS_TARGET 11.0)
                endif ()
                list (APPEND BRAINFLOW_BLE_TRIPLE_ENV MACOSX_DEPLOYMENT_TARGET=${BRAINFLOW_BLE_MACOS_TARGET})
            endif ()
            list (APPEND BRAINFLOW_BLE_CARGO_COMMANDS
                COMMAND ${CMAKE_COMMAND} -E env ${BRAINFLOW_BLE_TRIPLE_ENV} ${CARGO_EXECUTABLE} ${BRAINFLOW_BLE_CARGO_ARGS} --target ${BRAINFLOW_BLE_TRIPLE})
            list (APPEND BRAINFLOW_BLE_TARGET_ARTIFACTS ${BRAINFLOW_BLE_CARGO_TARGET_DIR}/${BRAINFLOW_BLE_TRIPLE}/release/${BRAINFLOW_BLE_LIB_FILE_NAME})
        endforeach ()
    else ()
        set (BRAINFLOW_BLE_TRIPLE_ENV ${BRAINFLOW_BLE_CARGO_ENV})
        if (APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET)
            list (APPEND BRAINFLOW_BLE_TRIPLE_ENV MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET})
        endif ()
        list (APPEND BRAINFLOW_BLE_CARGO_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E env ${BRAINFLOW_BLE_TRIPLE_ENV} ${CARGO_EXECUTABLE} ${BRAINFLOW_BLE_CARGO_ARGS})
        list (APPEND BRAINFLOW_BLE_TARGET_ARTIFACTS ${BRAINFLOW_BLE_CARGO_TARGET_DIR}/release/${BRAINFLOW_BLE_LIB_FILE_NAME})
    endif ()

    list (LENGTH BRAINFLOW_BLE_TARGET_ARTIFACTS BRAINFLOW_BLE_TARGET_COUNT)
    if (BRAINFLOW_BLE_TARGET_COUNT GREATER 1)
        find_program (LIPO_EXECUTABLE lipo)
        if (NOT LIPO_EXECUTABLE)
            message (FATAL_ERROR "BLE adapter: lipo is needed to merge ${BRAINFLOW_BLE_RUST_TARGETS}")
        endif ()
        set (BRAINFLOW_BLE_ARTIFACT ${BRAINFLOW_BLE_CARGO_TARGET_DIR}/universal/${BRAINFLOW_BLE_LIB_FILE_NAME})
        list (APPEND BRAINFLOW_BLE_CARGO_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E make_directory ${BRAINFLOW_BLE_CARGO_TARGET_DIR}/universal
            COMMAND ${LIPO_EXECUTABLE} -create ${BRAINFLOW_BLE_TARGET_ARTIFACTS} -output ${BRAINFLOW_BLE_ARTIFACT})
    else ()
        set (BRAINFLOW_BLE_ARTIFACT ${BRAINFLOW_BLE_TARGET_ARTIFACTS})
    endif ()

    add_custom_command (
        OUTPUT ${BRAINFLOW_BLE_ARTIFACT}
        ${BRAINFLOW_BLE_CARGO_COMMANDS}
        DEPENDS ${BRAINFLOW_BLE_RUST_SOURCES} ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}/Cargo.toml ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}/Cargo.lock
        WORKING_DIRECTORY ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}
        COMMENT "Building btleplug BLE adapter with cargo (${BRAINFLOW_BLE_RUST_TARGETS})"
        USES_TERMINAL
        VERBATIM
    )
    add_custom_target (brainflow_ble_btleplug ALL DEPENDS ${BRAINFLOW_BLE_ARTIFACT})

    if (NOT BRAINFLOW_BLE_STATIC)
        # Same layout as the other runtime libraries: compiled/ plus each language package.
        get_filename_component (BRAINFLOW_BLE_FILE_NAME ${BRAINFLOW_BLE_ARTIFACT} NAME)
        if (WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
            set (BRAINFLOW_BLE_FILE_NAME brainflow_ble32.dll) # matches ble_port::default_library_name
        endif ()
        add_custom_command (TARGET brainflow_ble_btleplug POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${BRAINFLOW_BLE_ARTIFACT}" "${CMAKE_CURRENT_SOURCE_DIR}/compiled/${BRAINFLOW_BLE_FILE_NAME}"
        )
        if (BRAINFLOW_COPY_TO_PACKAGE_DIRS)
            foreach (BRAINFLOW_BLE_PACKAGE_DIR
                    python_package/brainflow/lib
                    java_package/brainflow/src/main/resources
                    csharp_package/brainflow/brainflow/lib
                    matlab_package/brainflow/lib
                    julia_package/brainflow/lib
                    rust_package/brainflow/lib
                    nodejs_package/brainflow/lib)
                add_custom_command (TARGET brainflow_ble_btleplug POST_BUILD
                    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/${BRAINFLOW_BLE_PACKAGE_DIR}"
                    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${BRAINFLOW_BLE_ARTIFACT}" "${CMAKE_CURRENT_SOURCE_DIR}/${BRAINFLOW_BLE_PACKAGE_DIR}/${BRAINFLOW_BLE_FILE_NAME}"
                )
            endforeach ()
        endif ()
        install (FILES ${BRAINFLOW_BLE_ARTIFACT} DESTINATION lib RENAME ${BRAINFLOW_BLE_FILE_NAME})
    endif ()
endif (BUILD_BLE)

if (BUILD_TESTS AND NOT BRAINFLOW_BLE_STATIC)
    add_library (brainflow_ble_mock SHARED ${CMAKE_CURRENT_SOURCE_DIR}/src/ble/adapters/mock/mock_adapter.cpp)
    target_include_directories (brainflow_ble_mock PRIVATE ${BRAINFLOW_BLE_INCLUDE_DIR})
    set_target_properties (brainflow_ble_mock PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/compiled
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/compiled
        ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/compiled
    )
    if (UNIX)
        target_link_libraries (brainflow_ble_mock PRIVATE pthread)
    endif ()
endif ()

# Called from src/board_controller/build.cmake inside if (BUILD_BLE).
function (brainflow_ble_setup_board_controller target)
    add_dependencies (${target} brainflow_ble_btleplug)
    if (BRAINFLOW_BLE_STATIC)
        # TODO(android, ios): unverified; see src/ble/README.md "Platform status".
        target_compile_definitions (${target} PRIVATE STATIC_BRAINFLOW_BLE BRAINFLOW_BLE_STATIC)
        target_link_libraries (${target} PRIVATE "${BRAINFLOW_BLE_ARTIFACT}")
        if (APPLE)
            target_link_libraries (${target} PRIVATE "-framework CoreBluetooth" "-framework Foundation")
        endif ()
    endif ()
endfunction ()

# Called from src/tests/build.cmake: port sources, contract tests and the mock adapter.
function (brainflow_ble_setup_tests target)
    target_sources (${target} PRIVATE
        ${BRAINFLOW_BLE_PORT_SRC}
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ble/tests/ble_port_contract_test.cpp
    )
    if (TARGET brainflow_ble_mock)
        add_dependencies (${target} brainflow_ble_mock)
        target_compile_definitions (${target} PRIVATE BRAINFLOW_BLE_MOCK_PATH="$<TARGET_FILE:brainflow_ble_mock>")
    endif ()
endfunction ()
