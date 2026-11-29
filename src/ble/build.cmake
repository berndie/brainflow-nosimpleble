# BrainFlow BLE port and adapters.
#
#   src/ble/include/brainflow_ble/brainflow_ble.h   the port (C ABI every adapter implements)
#   src/ble/adapters/btleplug                       production adapter (Rust, btleplug)
#   src/ble/adapters/mock                           simulated peripherals for tests
#
# BUILD_BLE=ON builds the btleplug adapter with cargo. Set CARGO_EXECUTABLE if cargo is not on
# PATH and BRAINFLOW_BLE_RUST_TARGET to cross-compile (e.g. aarch64-linux-android).

set (BRAINFLOW_BLE_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/ble/include)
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

    if (MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 4 AND NOT BRAINFLOW_BLE_RUST_TARGET)
        set (BRAINFLOW_BLE_RUST_TARGET i686-pc-windows-msvc)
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

    set (BRAINFLOW_BLE_CARGO_TARGET_DIR ${CMAKE_BINARY_DIR}/brainflow_ble_cargo)
    set (BRAINFLOW_BLE_CARGO_ARGS rustc --release --lib --manifest-path ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}/Cargo.toml --target-dir ${BRAINFLOW_BLE_CARGO_TARGET_DIR})
    set (BRAINFLOW_BLE_CARGO_OUT_DIR ${BRAINFLOW_BLE_CARGO_TARGET_DIR}/release)
    if (BRAINFLOW_BLE_RUST_TARGET)
        list (APPEND BRAINFLOW_BLE_CARGO_ARGS --target ${BRAINFLOW_BLE_RUST_TARGET})
        set (BRAINFLOW_BLE_CARGO_OUT_DIR ${BRAINFLOW_BLE_CARGO_TARGET_DIR}/${BRAINFLOW_BLE_RUST_TARGET}/release)
    endif ()

    if (BRAINFLOW_BLE_STATIC)
        list (APPEND BRAINFLOW_BLE_CARGO_ARGS --crate-type staticlib)
        if (MSVC)
            set (BRAINFLOW_BLE_ARTIFACT ${BRAINFLOW_BLE_CARGO_OUT_DIR}/brainflow_ble.lib)
        else ()
            set (BRAINFLOW_BLE_ARTIFACT ${BRAINFLOW_BLE_CARGO_OUT_DIR}/libbrainflow_ble.a)
        endif ()
    else ()
        list (APPEND BRAINFLOW_BLE_CARGO_ARGS --crate-type cdylib)
        set (BRAINFLOW_BLE_ARTIFACT ${BRAINFLOW_BLE_CARGO_OUT_DIR}/${CMAKE_SHARED_LIBRARY_PREFIX}brainflow_ble${CMAKE_SHARED_LIBRARY_SUFFIX})
    endif ()

    set (BRAINFLOW_BLE_CARGO_ENV)
    if (APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET)
        list (APPEND BRAINFLOW_BLE_CARGO_ENV MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET})
    endif ()

    file (GLOB_RECURSE BRAINFLOW_BLE_RUST_SOURCES ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}/src/*.rs)
    add_custom_command (
        OUTPUT ${BRAINFLOW_BLE_ARTIFACT}
        COMMAND ${CMAKE_COMMAND} -E env ${BRAINFLOW_BLE_CARGO_ENV} ${CARGO_EXECUTABLE} ${BRAINFLOW_BLE_CARGO_ARGS}
        DEPENDS ${BRAINFLOW_BLE_RUST_SOURCES} ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}/Cargo.toml ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}/Cargo.lock
        WORKING_DIRECTORY ${BRAINFLOW_BLE_ADAPTER_SOURCE_DIR}
        COMMENT "Building btleplug BLE adapter with cargo"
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
