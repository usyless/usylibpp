cmake_minimum_required(VERSION 3.20)

project(
    usylibpp 
    VERSION 0.1.2
    LANGUAGES C CXX
)

set(CMAKE_SKIP_INSTALL_ALL_DEPENDENCY ON)
set(CMAKE_SKIP_INSTALL_RULES ON)

string(
    COMPARE EQUAL
    "${CMAKE_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}"
    USYLIBPP_IS_TOP_LEVEL
)

if (USYLIBPP_IS_TOP_LEVEL)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()

if (USYLIBPP_IS_TOP_LEVEL)
    set(USYLIBPP_ENABLE_WINDOWS_UNICODE ON CACHE BOOL "" FORCE)
endif()

set(USYLIBPP_DEPS_DIR "${CMAKE_CURRENT_BINARY_DIR}/_deps")
set(USYLIBPP_3RD_PARTY_DIR "${PROJECT_SOURCE_DIR}/3rdparty")

include(FetchContent)

macro(set_tracked_cache_version VAR_NAME DEFAULT_VAL DOCSTRING)
    if(NOT "${${VAR_NAME}_LAST_DEFAULT}" STREQUAL "${DEFAULT_VAL}")
        set(${VAR_NAME} "${DEFAULT_VAL}" CACHE STRING "${DOCSTRING}" FORCE)
        set(${VAR_NAME}_LAST_DEFAULT "${DEFAULT_VAL}" CACHE INTERNAL "Tracks default change for ${VAR_NAME}")
    else()
        set(${VAR_NAME} "${DEFAULT_VAL}" CACHE STRING "${DOCSTRING}")
    endif()
endmacro()

# Downloads and extracts an archive once; ${OUT_VAR} receives the extraction directory.
function(usylibpp_fetch_archive NAME URL OUT_VAR)
    set(archive "${USYLIBPP_DEPS_DIR}/${NAME}.zip")
    set(dir "${USYLIBPP_DEPS_DIR}/${NAME}")
    if(NOT EXISTS "${archive}")
        message(STATUS "[usylibpp] Downloading ${URL}")
        file(MAKE_DIRECTORY "${USYLIBPP_DEPS_DIR}")
        file(DOWNLOAD "${URL}" "${archive}" SHOW_PROGRESS STATUS st)
        list(GET st 0 code)
        if(NOT code EQUAL 0)
            file(REMOVE "${archive}")
            message(FATAL_ERROR "[usylibpp] Failed to download ${URL}")
        endif()
    endif()
    if(NOT EXISTS "${dir}/.extracted")
        file(REMOVE_RECURSE "${dir}")
        file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${dir}")
        file(TOUCH "${dir}/.extracted")
    endif()
    set(${OUT_VAR} "${dir}" PARENT_SCOPE)
endfunction()

##### Dependency Versions
set_tracked_cache_version(USYLIBPP_WIL_GIT_TAG "v1.0.260126.7" "Git tag to use when checking out wil")
set_tracked_cache_version(USYLIBPP_WINTOAST_GIT_TAG "v1.3.2" "Git tag to use when checking out WinToast")
set_tracked_cache_version(USYLIBPP_VOIDTOOLS_EVERYTHING3_GIT_TAG "4b4393519f79249e781cf40d1306d20519330c58" "Git commit or tag to use when checking out voidtools everything_sdk3")
set_tracked_cache_version(USYLIBPP_EVERYTHING_EXE_VERSION "1.5.0.1427b" "Voidtools Everything.exe release")
set_tracked_cache_version(USYLIBPP_MIMALLOC_VERSION "v3.7.2" "Version (git tag/branch) to use for mimalloc")
set_tracked_cache_version(USYLIBPP_SQLITE_YEAR "2026" "SQLite amalgamation release year")
set_tracked_cache_version(USYLIBPP_SQLITE_VERSION "3550000" "SQLite amalgamation release")
set_tracked_cache_version(USYLIBPP_GLAZE_VERSION "2a8d888dcd0d90d181d33d9b8c2dc5687fd473c1" "glaze git tag")

message(STATUS "[usylibpp] WIL version (USYLIBPP_WIL_GIT_TAG): ${USYLIBPP_WIL_GIT_TAG}")
message(STATUS "[usylibpp] WinToast version (USYLIBPP_WINTOAST_GIT_TAG): ${USYLIBPP_WINTOAST_GIT_TAG}")
message(STATUS "[usylibpp] Voidtools Everything SDK3 version (USYLIBPP_VOIDTOOLS_EVERYTHING3_GIT_TAG): ${USYLIBPP_VOIDTOOLS_EVERYTHING3_GIT_TAG}")
message(STATUS "[usylibpp] Voidtools Everything.exe version (USYLIBPP_EVERYTHING_EXE_VERSION): ${USYLIBPP_EVERYTHING_EXE_VERSION}")
message(STATUS "[usylibpp] mimalloc version (USYLIBPP_MIMALLOC_VERSION): ${USYLIBPP_MIMALLOC_VERSION}")
message(STATUS "[usylibpp] SQLite version (USYLIBPP_SQLITE_VERSION): ${USYLIBPP_SQLITE_VERSION} (${USYLIBPP_SQLITE_YEAR})")
message(STATUS "[usylibpp] glaze version (USYLIBPP_GLAZE_VERSION): ${USYLIBPP_GLAZE_VERSION}")

configure_file(
    "${PROJECT_SOURCE_DIR}/cmake/usylibppconfig.hpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/usylibpp_config/usylibppconfig.hpp"
)

add_library(usylibpp_usylibpp INTERFACE)
add_library(usylibpp::usylibpp ALIAS usylibpp_usylibpp)

target_compile_features(usylibpp_usylibpp INTERFACE
    cxx_std_20
)

set(USYLIBPP_ENABLE_PCH
    OFF
    CACHE BOOL
    "Enable PCH for quicker compilation"
)

message(STATUS "Using PCH: (USYLIBPP_ENABLE_PCH): ${USYLIBPP_ENABLE_PCH}")

target_include_directories(usylibpp_usylibpp INTERFACE
    "${PROJECT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_BINARY_DIR}/usylibpp_config"
)

if(USYLIBPP_ENABLE_PCH)
    if (USYLIBPP_IS_TOP_LEVEL)
        target_precompile_headers(usylibpp_usylibpp INTERFACE 
            <usylibpp/pch_top_level.hpp>
        )
    else()
        target_precompile_headers(usylibpp_usylibpp INTERFACE 
            <usylibpp/usylibpp.hpp>
        )
    endif()
endif()

add_library(usylibpp_common INTERFACE)

target_link_libraries(usylibpp_usylibpp INTERFACE usylibpp_common)

if (WIN32)
    set(USYLIBPP_ENABLE_WINDOWS
        ON
        CACHE BOOL
        "Enable Windows Functions.
        
This includes windows.h along with various other headers, but enables all of the windows wrappers"
    )

    message(STATUS "Windows support (USYLIBPP_ENABLE_WINDOWS): ${USYLIBPP_ENABLE_WINDOWS}")

    if (USYLIBPP_ENABLE_WINDOWS)
        target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_WINDOWS")

        set(USYLIBPP_ENABLE_WINDOWS_UNICODE
            ON
            CACHE BOOL
            "Enable unicode for windows stuff"
        )

        message(STATUS "Using unicode defines: (USYLIBPP_ENABLE_WINDOWS_UNICODE): ${USYLIBPP_ENABLE_WINDOWS_UNICODE}")

        set(USYLIBPP_ENABLE_BASIC_WINDOWS_DEFINES
            ON
            CACHE BOOL
            "Define lean and mean, unicode, and nominmax"
        )

        message(STATUS "Basic windows defines (USYLIBPP_ENABLE_BASIC_WINDOWS_DEFINES): ${USYLIBPP_ENABLE_BASIC_WINDOWS_DEFINES}")

        if(USYLIBPP_ENABLE_BASIC_WINDOWS_DEFINES)
            target_compile_definitions(usylibpp_usylibpp INTERFACE
                "WIN32_LEAN_AND_MEAN"
                "NOMINMAX"
            )
        endif()

        if(USYLIBPP_ENABLE_WINDOWS_UNICODE)
            target_compile_definitions(usylibpp_common INTERFACE 
                "_UNICODE"
                "UNICODE"
            )
        endif()

        set(USYLIBPP_ENABLE_TASK_DIALOG_DARK_MODE
            ON
            CACHE BOOL
            "Enable Windows Task Dialog, and win32 dark mode enabling support.

    When enabled, the library injects a Common Controls v6 manifest into the final executable,
    and links against Comctl32"
        )

        message(STATUS "Task dialog/dark mode support (USYLIBPP_ENABLE_TASK_DIALOG_DARK_MODE): ${USYLIBPP_ENABLE_TASK_DIALOG_DARK_MODE}")

        if(USYLIBPP_ENABLE_TASK_DIALOG_DARK_MODE)
            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_TASK_DIALOG_DARK_MODE")
            target_link_libraries(usylibpp_usylibpp INTERFACE Comctl32)
        endif()

        set(USYLIBPP_ENABLE_WIL
            ON
            CACHE BOOL
            "Download wil(windows implementation libraries) to enable stuff like the windows::process namespace"
        )

        message(STATUS "WIL support (USYLIBPP_ENABLE_WIL): ${USYLIBPP_ENABLE_WIL}")

        if(USYLIBPP_ENABLE_WIL)
            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_WIL")

            cmake_policy(SET CMP0169 OLD)

            FetchContent_Declare(
                microsoft_wil
                GIT_REPOSITORY https://github.com/microsoft/wil.git
                GIT_TAG ${USYLIBPP_WIL_GIT_TAG}
                GIT_SHALLOW TRUE
                EXCLUDE_FROM_ALL
            )

            set(WIL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
            set(WIL_BUILD_PACKAGING OFF CACHE BOOL "" FORCE)
            FetchContent_MakeAvailable(microsoft_wil)

            add_library(microsoft_wil INTERFACE)

            target_include_directories(microsoft_wil INTERFACE
                ${microsoft_wil_SOURCE_DIR}/include
            )

            target_link_libraries(usylibpp_usylibpp INTERFACE microsoft_wil)
        endif()

        set(USYLIBPP_ENABLE_WINTOAST
            OFF
            CACHE BOOL
            "Download WinToast (https://github.com/mohabouje/WinToast) to include in your projects conveniently"
        )

        message(STATUS "WinToast (USYLIBPP_ENABLE_WINTOAST): ${USYLIBPP_ENABLE_WINTOAST}")

        if(USYLIBPP_ENABLE_WINTOAST)
            if(NOT USYLIBPP_ENABLE_WIL)
                message(FATAL_ERROR "USYLIBPP_ENABLE_WINTOAST requires USYLIBPP_ENABLE_WIL")
            endif()

            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_WINTOAST")

            cmake_policy(SET CMP0169 OLD)

            FetchContent_Declare(
                mohabouje_wintoast
                GIT_REPOSITORY https://github.com/mohabouje/WinToast.git
                GIT_TAG ${USYLIBPP_WINTOAST_GIT_TAG}
                GIT_SHALLOW TRUE
                EXCLUDE_FROM_ALL
            )

            FetchContent_MakeAvailable(mohabouje_wintoast)

            add_library(mohabouje_wintoast STATIC
                "${mohabouje_wintoast_SOURCE_DIR}/src/wintoastlib.cpp"
            )

            target_compile_features(mohabouje_wintoast PRIVATE 
                cxx_std_20
            )

            if (MSVC)
                target_compile_options(mohabouje_wintoast PRIVATE
                    /EHsc
                    /Zc:preprocessor

                    $<$<CONFIG:Debug>:
                        /RTC1
                        /Zi
                        /Od
                    >

                    $<$<CONFIG:Release>:
                        /O2
                        /Ob2
                        /Oi
                        /Oy
                        /Gy
                    >
                )
            elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
                target_compile_options(mohabouje_wintoast PRIVATE
                    $<$<CONFIG:Debug>:
                        -g
                        -O0
                    >

                    $<$<CONFIG:Release>:
                        -O3
                        -ffunction-sections
                        -fdata-sections
                        -fomit-frame-pointer
                    >
                )
            endif()

            target_link_libraries(mohabouje_wintoast PUBLIC usylibpp_common)

            target_include_directories(mohabouje_wintoast PUBLIC
                ${mohabouje_wintoast_SOURCE_DIR}/include
            )

            target_link_libraries(mohabouje_wintoast PUBLIC
                psapi
            )

            target_link_libraries(usylibpp_usylibpp INTERFACE mohabouje_wintoast)
        endif()

        set(USYLIBPP_ENABLE_WINDOWS_IMAGING
            OFF
            CACHE BOOL
            "Enable windows imaging components and wrappers"
        )

        message(STATUS "Windows imaging components (USYLIBPP_ENABLE_WINDOWS_IMAGING): ${USYLIBPP_ENABLE_WINDOWS_IMAGING}")

        if(USYLIBPP_ENABLE_WINDOWS_IMAGING)
            if(NOT USYLIBPP_ENABLE_WIL)
                message(FATAL_ERROR "USYLIBPP_ENABLE_WINDOWS_IMAGING requires USYLIBPP_ENABLE_WIL (wil::com_ptr)")
            endif()

            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_WINDOWS_IMAGING")
        endif()

        set(USYLIBPP_ENABLE_WINDOWS_HID
            OFF
            CACHE BOOL
            "Enable Windows HID enumeration and handle helpers (links hid and setupapi)"
        )

        message(STATUS "Windows HID helpers (USYLIBPP_ENABLE_WINDOWS_HID): ${USYLIBPP_ENABLE_WINDOWS_HID}")

        if(USYLIBPP_ENABLE_WINDOWS_HID)
            if(NOT USYLIBPP_ENABLE_WIL)
                message(FATAL_ERROR "USYLIBPP_ENABLE_WINDOWS_HID requires USYLIBPP_ENABLE_WIL")
            endif()

            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_WINDOWS_HID")
            target_link_libraries(usylibpp_usylibpp INTERFACE hid setupapi)
        endif()

        set(USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING
            OFF
            CACHE BOOL
            "Enable use of the voidtools everything sdk"
        )

        message(STATUS "Voidtools Everything SDK Support (USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING): ${USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING}")

        if(USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING)
            if(NOT USYLIBPP_ENABLE_WIL)
                message(FATAL_ERROR "USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING requires USYLIBPP_ENABLE_WIL")
            endif()

            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING")

            set(USYLIBPP_VOIDTOOLS_EVERYTHING_DIR "${USYLIBPP_3RD_PARTY_DIR}/voidtools-everything-sdk")

            add_library(voidtools_everything STATIC 
                "${USYLIBPP_VOIDTOOLS_EVERYTHING_DIR}/src/Everything.c"
            )

            target_compile_features(voidtools_everything PRIVATE 
                c_std_17
            )

            target_include_directories(voidtools_everything PUBLIC 
                "${USYLIBPP_VOIDTOOLS_EVERYTHING_DIR}/include"
            )

            target_compile_definitions(voidtools_everything PRIVATE
                $<$<CONFIG:Debug>:BZ_NO_STDIO>
            )

            if (MSVC)
                target_compile_options(voidtools_everything PRIVATE
                    /EHsc

                    $<$<CONFIG:Debug>:
                        /RTC1
                        /Zi
                        /Od
                    >

                    $<$<CONFIG:Release>:
                        /O2
                        /Ob2
                        /Oi
                        /Oy
                        /Gy
                    >
                )
            elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
                target_compile_options(voidtools_everything PRIVATE
                    $<$<CONFIG:Debug>:
                        -g
                        -O0
                    >

                    $<$<CONFIG:Release>:
                        -O3
                        -ffunction-sections
                        -fdata-sections
                        -fomit-frame-pointer
                    >
                )
            endif()

            target_link_libraries(voidtools_everything PUBLIC usylibpp_common)
            target_link_libraries(usylibpp_usylibpp INTERFACE voidtools_everything)
        endif()

        set(USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING3
            OFF
            CACHE BOOL
            "Enable use of the voidtools everything sdk3"
        )

        message(STATUS "Voidtools Everything SDK3 Support (USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING3): ${USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING3}")

        if(USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING3)
            if(NOT USYLIBPP_ENABLE_WIL)
                message(FATAL_ERROR "USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING3 requires USYLIBPP_ENABLE_WIL")
            endif()

            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_VOIDTOOLS_EVERYTHING3")

            cmake_policy(SET CMP0169 OLD)

            FetchContent_Declare(
                voidtools_everything3
                GIT_REPOSITORY https://github.com/voidtools/everything_sdk3.git
                GIT_TAG ${USYLIBPP_VOIDTOOLS_EVERYTHING3_GIT_TAG}
                EXCLUDE_FROM_ALL
            )

            FetchContent_MakeAvailable(voidtools_everything3)

            add_library(voidtools_everything3 STATIC
                "${voidtools_everything3_SOURCE_DIR}/src/Everything3.c"
            )

            target_compile_features(voidtools_everything3 PRIVATE
                c_std_17
            )

            target_include_directories(voidtools_everything3 PUBLIC
                "${voidtools_everything3_SOURCE_DIR}/include"
            )

            target_compile_definitions(voidtools_everything3
                PRIVATE
                    EVERYTHING3_LIB
                INTERFACE
                    "EVERYTHING3_USERAPI="
            )

            if (MSVC)
                target_compile_options(voidtools_everything3 PRIVATE
                    /EHsc

                    $<$<CONFIG:Debug>:
                        /RTC1
                        /Zi
                        /Od
                    >

                    $<$<CONFIG:Release>:
                        /O2
                        /Ob2
                        /Oi
                        /Oy
                        /Gy
                    >
                )
            elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
                target_compile_options(voidtools_everything3 PRIVATE
                    $<$<CONFIG:Debug>:
                        -g
                        -O0
                    >

                    $<$<CONFIG:Release>:
                        -O3
                        -ffunction-sections
                        -fdata-sections
                        -fomit-frame-pointer
                    >
                )
            endif()

            target_link_libraries(voidtools_everything3 PUBLIC
                usylibpp_common
                ole32
                oleaut32
                user32
            )
            target_link_libraries(usylibpp_usylibpp INTERFACE voidtools_everything3)
        endif()

        set(USYLIBPP_ENABLE_EVERYTHING_EXE
            OFF
            CACHE BOOL
            "Download Voidtools Everything.exe and expose its path via USYLIBPP_EVERYTHING_EXE"
        )

        message(STATUS "[usylibpp] Voidtools Everything.exe (USYLIBPP_ENABLE_EVERYTHING_EXE): ${USYLIBPP_ENABLE_EVERYTHING_EXE}")

        if(USYLIBPP_ENABLE_EVERYTHING_EXE)
            usylibpp_fetch_archive("everything-${USYLIBPP_EVERYTHING_EXE_VERSION}"
                "https://www.voidtools.com/Everything-${USYLIBPP_EVERYTHING_EXE_VERSION}.x64.zip"
                _usylibpp_everything_dir
            )
            file(GLOB _usylibpp_everything_exes "${_usylibpp_everything_dir}/Everything*.exe")
            if(NOT _usylibpp_everything_exes)
                message(FATAL_ERROR "[usylibpp] Everything*.exe not found in ${_usylibpp_everything_dir}")
            endif()
            list(GET _usylibpp_everything_exes 0 _usylibpp_everything_exe)
            set(USYLIBPP_EVERYTHING_EXE "${_usylibpp_everything_exe}" CACHE FILEPATH "Path to downloaded Voidtools Everything.exe" FORCE)
            message(STATUS "[usylibpp] Voidtools Everything.exe path (USYLIBPP_EVERYTHING_EXE): ${USYLIBPP_EVERYTHING_EXE}")
        endif()

        set(USYLIBPP_ENABLE_HTTP
            OFF
            CACHE BOOL
            "Enable WinHTTP client helper (windows/http.hpp)"
        )

        message(STATUS "WinHTTP support (USYLIBPP_ENABLE_HTTP): ${USYLIBPP_ENABLE_HTTP}")

        if(USYLIBPP_ENABLE_HTTP)
            if(NOT USYLIBPP_ENABLE_WIL)
                message(FATAL_ERROR "USYLIBPP_ENABLE_HTTP requires USYLIBPP_ENABLE_WIL")
            endif()

            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_HTTP")
            target_link_libraries(usylibpp_usylibpp INTERFACE winhttp)
        endif()

        set(USYLIBPP_ENABLE_UPDATER
            OFF
            CACHE BOOL
            "Enable GitHub release updater helpers (windows/updater.hpp)"
        )

        message(STATUS "Updater support (USYLIBPP_ENABLE_UPDATER): ${USYLIBPP_ENABLE_UPDATER}")

        if(USYLIBPP_ENABLE_UPDATER)
            if(NOT USYLIBPP_ENABLE_HTTP)
                message(FATAL_ERROR "USYLIBPP_ENABLE_UPDATER requires USYLIBPP_ENABLE_HTTP")
            endif()

            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_UPDATER")
            target_link_libraries(usylibpp_usylibpp INTERFACE bcrypt shell32)
        endif()

        set(USYLIBPP_ENABLE_UI
            OFF
            CACHE BOOL
            "Enable Direct2D / Direct3D11 / DirectComposition / Media Foundation UI module (ui/ui.hpp)"
        )

        message(STATUS "UI module (USYLIBPP_ENABLE_UI): ${USYLIBPP_ENABLE_UI}")

        if(USYLIBPP_ENABLE_UI)
            if(NOT USYLIBPP_ENABLE_WIL)
                message(FATAL_ERROR "USYLIBPP_ENABLE_UI requires USYLIBPP_ENABLE_WIL")
            endif()

            target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_UI")
            target_link_libraries(usylibpp_usylibpp INTERFACE
                d2d1
                d3d11
                dcomp
                dwmapi
                dwrite
                dxgi
                runtimeobject
                windowscodecs
                mfplat
                mf
                mfuuid
                shlwapi
                ole32
                shell32
                gdi32
                wtsapi32
            )
        endif()
    endif()
endif()

if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(USYLIBPP_ENABLE_LINUX
        ON
        CACHE BOOL
        "Enable Linux Functions.
        
Will likely be a very small subset of the windows wrappers that I've needed"
    )

    message(STATUS "Linux support (USYLIBPP_ENABLE_LINUX): ${USYLIBPP_ENABLE_LINUX}")

    if (USYLIBPP_ENABLE_LINUX)
        target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_LINUX")
    endif()
endif()

set(USYLIBPP_ENABLE_SQLITE
    OFF
    CACHE BOOL
    "Download and build SQLite amalgamation (usylibpp::sqlite3, linked into usylibpp::usylibpp)"
)

message(STATUS "[usylibpp] SQLite support (USYLIBPP_ENABLE_SQLITE): ${USYLIBPP_ENABLE_SQLITE}")

if(USYLIBPP_ENABLE_SQLITE)
    target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_SQLITE")

    FetchContent_Declare(
        sqlite3
        URL "https://sqlite.org/${USYLIBPP_SQLITE_YEAR}/sqlite-amalgamation-${USYLIBPP_SQLITE_VERSION}.zip"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(sqlite3)

    add_library(usylibpp_sqlite3 STATIC "${sqlite3_SOURCE_DIR}/sqlite3.c")
    add_library(usylibpp::sqlite3 ALIAS usylibpp_sqlite3)
    set_target_properties(usylibpp_sqlite3 PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    target_include_directories(usylibpp_sqlite3 SYSTEM PUBLIC "${sqlite3_SOURCE_DIR}")
    target_compile_definitions(usylibpp_sqlite3 PRIVATE
        SQLITE_THREADSAFE=1
        SQLITE_DEFAULT_WAL_SYNCHRONOUS=1
        SQLITE_DQS=0
    )
    if(MSVC)
        target_compile_options(usylibpp_sqlite3 PRIVATE /W0)
    endif()

    target_link_libraries(usylibpp_usylibpp INTERFACE usylibpp_sqlite3)
endif()

set(USYLIBPP_ENABLE_MIMALLOC
    OFF
    CACHE BOOL
    "Replace default allocator with mimalloc (static CRT override is skipped in MSVC Debug builds)"
)

message(STATUS "[usylibpp] mimalloc support (USYLIBPP_ENABLE_MIMALLOC): ${USYLIBPP_ENABLE_MIMALLOC}")

if(USYLIBPP_ENABLE_MIMALLOC AND NOT (MSVC AND CMAKE_BUILD_TYPE STREQUAL "Debug"))
    target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_MIMALLOC")

    if(WIN32)
        if(NOT CMAKE_MSVC_RUNTIME_LIBRARY OR CMAKE_MSVC_RUNTIME_LIBRARY MATCHES "DLL")
            message(WARNING "[usylibpp] mimalloc static overloading on Windows requires the static CRT runtime (/MT). Currently CMAKE_MSVC_RUNTIME_LIBRARY is '${CMAKE_MSVC_RUNTIME_LIBRARY}' (defaults to /MD). Set CMAKE_MSVC_RUNTIME_LIBRARY before fetching usylibpp to 'MultiThreaded' or 'MultiThreaded$<$<CONFIG:Debug>:Debug>' to ensure mimalloc takes precedence over the CRT.")
        endif()
    endif()

    set(MI_OVERRIDE ON CACHE BOOL "" FORCE)
    set(MI_BUILD_OBJECT ON CACHE BOOL "" FORCE)
    set(MI_BUILD_STATIC OFF CACHE BOOL "" FORCE)
    set(MI_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(MI_BUILD_TESTS OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(
        mimalloc
        GIT_REPOSITORY https://github.com/microsoft/mimalloc.git
        GIT_TAG "${USYLIBPP_MIMALLOC_VERSION}"
        EXCLUDE_FROM_ALL
        SYSTEM
    )
    FetchContent_MakeAvailable(mimalloc)

    target_link_libraries(usylibpp_usylibpp INTERFACE mimalloc-obj)
    target_sources(usylibpp_usylibpp INTERFACE $<TARGET_OBJECTS:mimalloc-obj>)
endif()

set(USYLIBPP_ENABLE_GLAZE
    OFF
    CACHE BOOL
    "Download glaze JSON/serialization library and link glaze::glaze into usylibpp::usylibpp"
)

message(STATUS "[usylibpp] glaze support (USYLIBPP_ENABLE_GLAZE): ${USYLIBPP_ENABLE_GLAZE}")

if(USYLIBPP_ENABLE_GLAZE)
    target_compile_definitions(usylibpp_usylibpp INTERFACE "USYLIBPP_ENABLE_GLAZE")

    FetchContent_Declare(
        glaze
        GIT_REPOSITORY https://github.com/stephenberry/glaze.git
        GIT_TAG "${USYLIBPP_GLAZE_VERSION}"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL
        SYSTEM
    )
    FetchContent_MakeAvailable(glaze)

    target_link_libraries(usylibpp_usylibpp INTERFACE glaze::glaze)
endif()


if (USYLIBPP_IS_TOP_LEVEL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG   "${CMAKE_BINARY_DIR}/builddebug")
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/build")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_DEBUG   "${CMAKE_BINARY_DIR}/builddebug")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/build")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_DEBUG   "${CMAKE_BINARY_DIR}/builddebug")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/build")

    add_executable(usylibpp_test 
        "${PROJECT_SOURCE_DIR}/src/test.cpp"
    )

    set(USYLIBPP_ENABLE_WINDOWS_UNICODE ON CACHE BOOL "" FORCE)

    target_link_libraries(usylibpp_test PRIVATE 
        usylibpp::usylibpp
    )

    if (MSVC)
        target_compile_options(usylibpp_test PRIVATE
            /EHsc
            /W4
            /Zc:preprocessor
            /await:strict

            $<$<CONFIG:Debug>:
                /RTC1
                /Zi
                /Od
            >

            $<$<CONFIG:Release>:
                /O2
                /Ob2
                /Oi
                /Oy
                /Gy
            >
        )

        target_link_options(usylibpp_test PRIVATE
            # /SUBSYSTEM:WINDOWS

            $<$<CONFIG:Debug>:
                "/DEBUG"
            >
            $<$<CONFIG:Release>:
                "/OPT:ICF"
                "/OPT:REF"
            >
        )
    elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(usylibpp_test PRIVATE
            $<$<CONFIG:Debug>:
                -g
                -O0
            >

            $<$<CONFIG:Release>:
                -O3
                -ffunction-sections
                -fdata-sections
                -fomit-frame-pointer
            >
        )

        target_link_options(usylibpp_test PRIVATE 
            $<$<CONFIG:Release>:
                -Wl,--gc-sections
                -s
            >
        )
    endif()
endif()

if(NOT TARGET usylibpp_check_dependencies)
    add_custom_target(usylibpp_check_dependencies
        COMMAND "${CMAKE_COMMAND}" -P "${PROJECT_SOURCE_DIR}/cmake/CheckDependencies.cmake"
        COMMENT "[${PROJECT_NAME}] Checking for newer dependency versions..."
        USES_TERMINAL
    )
endif()