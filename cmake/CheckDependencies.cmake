# Checks whether the dependency versions pinned in CMakeLists.txt match the
# latest available upstream releases/commits.
#
# Usage:
#   cmake -P cmake/CheckDependencies.cmake
#   cmake -DFAIL_ON_OUTDATED=ON -P cmake/CheckDependencies.cmake

cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED CMAKELISTS_PATH)
    get_filename_component(CMAKELISTS_PATH "${CMAKE_CURRENT_LIST_DIR}/../CMakeLists.txt" ABSOLUTE)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/DepCheckHelpers.cmake")

function(_check_sqlite NAME VER_VAR YEAR_VAR URL)
    depcheck_get_current_version("${VER_VAR}" _current_ver)
    depcheck_get_current_version("${YEAR_VAR}" _current_year)
    depcheck_pad_right("${NAME}" ${_depcheck_name_width} _padded_name)

    if(_current_ver STREQUAL "" OR _current_year STREQUAL "")
        message(STATUS "[ERROR]    ${_padded_name} Could not find ${VER_VAR} / ${YEAR_VAR} in CMakeLists.txt")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    depcheck_fetch_url("${URL}" _html _err)
    if(NOT _err STREQUAL "")
        message(STATUS "[ERROR]    ${_padded_name} ${_err}")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    if(_html MATCHES "PRODUCT,([0-9]+\\.[0-9]+\\.[0-9]+),([0-9][0-9][0-9][0-9])/sqlite-amalgamation-([0-9]+)\\.zip")
        set(_latest_semver "${CMAKE_MATCH_1}")
        set(_latest_year "${CMAKE_MATCH_2}")
        set(_latest_ver "${CMAKE_MATCH_3}")
    else()
        message(STATUS "[ERROR]    ${_padded_name} Could not parse amalgamation version from ${URL}")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    math(EXPR _cc "${_checked_count} + 1")
    set(_checked_count "${_cc}" PARENT_SCOPE)

    if(_current_ver STREQUAL _latest_ver AND _current_year STREQUAL _latest_year)
        message(STATUS "[OK]       ${_padded_name} ${_current_ver} (${_current_year}, v${_latest_semver})")
    else()
        message(STATUS "[OUTDATED] ${_padded_name} ${_current_ver} (${_current_year}) -> ${_latest_ver} (${_latest_year}, v${_latest_semver})  (${VER_VAR}, ${YEAR_VAR})")
        math(EXPR _oc "${_outdated_count} + 1")
        set(_outdated_count "${_oc}" PARENT_SCOPE)
    endif()
endfunction()

function(_check_everything_exe NAME VAR_NAME URL)
    depcheck_get_current_version("${VAR_NAME}" _current)
    depcheck_pad_right("${NAME}" ${_depcheck_name_width} _padded_name)

    if(_current STREQUAL "")
        message(STATUS "[ERROR]    ${_padded_name} Could not find ${VAR_NAME} in CMakeLists.txt")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    depcheck_fetch_url("${URL}" _html _err)
    if(NOT _err STREQUAL "")
        message(STATUS "[ERROR]    ${_padded_name} ${_err}")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    string(REGEX MATCHALL "Everything-[0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9]+[a-z]?\\.x64\\.zip" _matches "${_html}")

    set(_best_num "")
    set(_best_suf "")
    set(_best_val "")

    foreach(_match IN LISTS _matches)
        if(_match MATCHES "^Everything-([0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9]+)([a-z]?)\\.x64\\.zip$")
            set(_num "${CMAKE_MATCH_1}")
            set(_suf "${CMAKE_MATCH_2}")
            set(_val "${_num}${_suf}")
            if(_best_num STREQUAL ""
               OR _num VERSION_GREATER _best_num
               OR (_num VERSION_EQUAL _best_num AND _suf STRGREATER _best_suf))
                set(_best_num "${_num}")
                set(_best_suf "${_suf}")
                set(_best_val "${_val}")
            endif()
        endif()
    endforeach()

    if(_best_val STREQUAL "")
        message(STATUS "[ERROR]    ${_padded_name} Could not parse Everything.exe version from ${URL}")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    math(EXPR _cc "${_checked_count} + 1")
    set(_checked_count "${_cc}" PARENT_SCOPE)

    if(_current STREQUAL _best_val)
        message(STATUS "[OK]       ${_padded_name} ${_current}")
    else()
        message(STATUS "[OUTDATED] ${_padded_name} ${_current} -> ${_best_val}  (${VAR_NAME})")
        math(EXPR _oc "${_outdated_count} + 1")
        set(_outdated_count "${_oc}" PARENT_SCOPE)
    endif()
endfunction()

depcheck_begin("${CMAKELISTS_PATH}" 16)

depcheck_git_tag     ("wil"             "USYLIBPP_WIL_GIT_TAG"                   "https://github.com/microsoft/wil.git"             "v([0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9]+)" "TAG")
depcheck_git_tag     ("WinToast"        "USYLIBPP_WINTOAST_GIT_TAG"              "https://github.com/mohabouje/WinToast.git"        "v([0-9]+\\.[0-9]+\\.[0-9]+)"          "TAG")
depcheck_git_head    ("everything_sdk3" "USYLIBPP_VOIDTOOLS_EVERYTHING3_GIT_TAG" "https://github.com/voidtools/everything_sdk3.git" "HEAD")
_check_everything_exe("Everything.exe"  "USYLIBPP_EVERYTHING_EXE_VERSION"        "https://www.voidtools.com/forum/viewtopic.php?t=9787")
depcheck_git_tag     ("mimalloc"        "USYLIBPP_MIMALLOC_VERSION"              "https://github.com/microsoft/mimalloc.git"        "v([0-9]+\\.[0-9]+\\.[0-9]+)"          "TAG")
_check_sqlite        ("SQLite"          "USYLIBPP_SQLITE_VERSION" "USYLIBPP_SQLITE_YEAR" "https://sqlite.org/download.html")
depcheck_git_tag     ("glaze"           "USYLIBPP_GLAZE_VERSION"                 "https://github.com/stephenberry/glaze.git"        "v([0-9]+\\.[0-9]+\\.[0-9]+)"          "TAG")

depcheck_finish()
