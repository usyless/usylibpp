# Reusable helpers for checking whether dependency versions pinned via
# set_tracked_cache_version() in a CMakeLists.txt match upstream releases.
#
# Usage from a project's cmake/CheckDependencies.cmake:
#   include(".../DepCheckHelpers.cmake")
#   depcheck_begin("${CMAKELISTS_PATH}" 16)
#   depcheck_git_tag ("foo" "FOO_VERSION" "https://github.com/org/foo.git" "v([0-9]+\\.[0-9]+\\.[0-9]+)" "TAG")
#   depcheck_git_head("bar" "BAR_VERSION" "https://github.com/org/bar.git" "HEAD")
#   depcheck_finish()

include_guard(GLOBAL)

find_program(GIT_EXECUTABLE NAMES git REQUIRED)

if(DEFINED ENV{TEMP} AND NOT "$ENV{TEMP}" STREQUAL "")
    set(_depcheck_temp_dir "$ENV{TEMP}")
elseif(DEFINED ENV{TMP} AND NOT "$ENV{TMP}" STREQUAL "")
    set(_depcheck_temp_dir "$ENV{TMP}")
elseif(DEFINED ENV{TMPDIR} AND NOT "$ENV{TMPDIR}" STREQUAL "")
    set(_depcheck_temp_dir "$ENV{TMPDIR}")
else()
    set(_depcheck_temp_dir "/tmp")
endif()

macro(depcheck_begin CMAKELISTS_FILE)
    if(NOT EXISTS "${CMAKELISTS_FILE}")
        message(FATAL_ERROR "CMakeLists.txt not found at: ${CMAKELISTS_FILE}")
    endif()

    if(${ARGC} GREATER 1)
        set(_depcheck_name_width "${ARGV1}")
    else()
        set(_depcheck_name_width 16)
    endif()

    file(READ "${CMAKELISTS_FILE}" _cmakelists_content)

    set(_outdated_count 0)
    set(_error_count 0)
    set(_checked_count 0)

    message(STATUS "Checking dependency versions in ${CMAKELISTS_FILE}...")
    message(STATUS "")
endmacro()

function(depcheck_pad_right TEXT WIDTH OUT_VAR)
    string(LENGTH "${TEXT}" _len)
    set(_result "${TEXT}")
    while(_len LESS WIDTH)
        string(APPEND _result " ")
        math(EXPR _len "${_len} + 1")
    endwhile()
    set(${OUT_VAR} "${_result}" PARENT_SCOPE)
endfunction()

function(depcheck_get_current_version VAR_NAME OUT_VAR)
    if(_cmakelists_content MATCHES "set_tracked_cache_version\\(${VAR_NAME}[ \t\r\n]+\"([^\"]+)\"")
        set(${OUT_VAR} "${CMAKE_MATCH_1}" PARENT_SCOPE)
    else()
        set(${OUT_VAR} "" PARENT_SCOPE)
    endif()
endfunction()

function(depcheck_fetch_url URL OUT_CONTENT OUT_ERROR)
    string(MD5 _url_hash "${URL}")
    set(_tmp_file "${_depcheck_temp_dir}/depcheck_${_url_hash}.tmp")
    file(DOWNLOAD "${URL}" "${_tmp_file}" STATUS _dl_status TIMEOUT 30)
    list(GET _dl_status 0 _dl_code)
    list(GET _dl_status 1 _dl_msg)
    if(NOT _dl_code EQUAL 0)
        file(REMOVE "${_tmp_file}")
        set(${OUT_CONTENT} "" PARENT_SCOPE)
        set(${OUT_ERROR} "download failed (${_dl_code}): ${_dl_msg}" PARENT_SCOPE)
        return()
    endif()
    file(READ "${_tmp_file}" _content)
    file(REMOVE "${_tmp_file}")
    set(${OUT_CONTENT} "${_content}" PARENT_SCOPE)
    set(${OUT_ERROR} "" PARENT_SCOPE)
endfunction()

function(depcheck_git_tag NAME VAR_NAME REPO TAG_REGEX VALUE_MODE)
    depcheck_get_current_version("${VAR_NAME}" _current)
    depcheck_pad_right("${NAME}" ${_depcheck_name_width} _padded_name)

    if(_current STREQUAL "")
        message(STATUS "[ERROR]    ${_padded_name} Could not find ${VAR_NAME} in CMakeLists.txt")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    execute_process(
        COMMAND "${GIT_EXECUTABLE}" ls-remote --tags --refs "${REPO}"
        OUTPUT_VARIABLE _ls_out
        ERROR_VARIABLE _ls_err
        RESULT_VARIABLE _ls_res
    )

    if(NOT _ls_res EQUAL 0)
        string(STRIP "${_ls_err}" _ls_err)
        message(STATUS "[ERROR]    ${_padded_name} git ls-remote failed: ${_ls_err}")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    string(REPLACE "\r\n" "\n" _ls_out "${_ls_out}")
    string(REPLACE "\n" ";" _lines "${_ls_out}")

    set(_best_ver "")
    set(_best_val "")

    foreach(_line IN LISTS _lines)
        if(_line MATCHES "refs/tags/(.+)$")
            set(_tag "${CMAKE_MATCH_1}")
            if(_tag MATCHES "^${TAG_REGEX}$")
                set(_ver "${CMAKE_MATCH_1}")
                if(VALUE_MODE STREQUAL "MATCH")
                    set(_val "${_ver}")
                else()
                    set(_val "${_tag}")
                endif()

                if(_best_ver STREQUAL "" OR _ver VERSION_GREATER _best_ver)
                    set(_best_ver "${_ver}")
                    set(_best_val "${_val}")
                endif()
            endif()
        endif()
    endforeach()

    if(_best_val STREQUAL "")
        message(STATUS "[ERROR]    ${_padded_name} No matching tags found in ${REPO}")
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

function(depcheck_git_head NAME VAR_NAME REPO REF)
    depcheck_get_current_version("${VAR_NAME}" _current)
    depcheck_pad_right("${NAME}" ${_depcheck_name_width} _padded_name)

    if(_current STREQUAL "")
        message(STATUS "[ERROR]    ${_padded_name} Could not find ${VAR_NAME} in CMakeLists.txt")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    execute_process(
        COMMAND "${GIT_EXECUTABLE}" ls-remote "${REPO}" "${REF}"
        OUTPUT_VARIABLE _ls_out
        ERROR_VARIABLE _ls_err
        RESULT_VARIABLE _ls_res
    )

    if(NOT _ls_res EQUAL 0)
        string(STRIP "${_ls_err}" _ls_err)
        message(STATUS "[ERROR]    ${_padded_name} git ls-remote failed: ${_ls_err}")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    if(NOT _ls_out MATCHES "^([0-9a-fA-F]+)[ \t]")
        message(STATUS "[ERROR]    ${_padded_name} Could not resolve ${REF} in ${REPO}")
        math(EXPR _ec "${_error_count} + 1")
        set(_error_count "${_ec}" PARENT_SCOPE)
        return()
    endif()

    set(_latest_sha "${CMAKE_MATCH_1}")
    string(SUBSTRING "${_latest_sha}" 0 12 _latest_short)

    math(EXPR _cc "${_checked_count} + 1")
    set(_checked_count "${_cc}" PARENT_SCOPE)

    string(LENGTH "${_current}" _cur_len)
    if(_current MATCHES "^[0-9a-fA-F]+$" AND _cur_len GREATER_EQUAL 7 AND _cur_len LESS_EQUAL 40)
        string(TOLOWER "${_current}" _cur_lower)
        string(TOLOWER "${_latest_sha}" _lat_lower)
        string(FIND "${_lat_lower}" "${_cur_lower}" _sha_pos)
        if(_cur_len GREATER 12)
            string(SUBSTRING "${_current}" 0 12 _cur_short)
        else()
            set(_cur_short "${_current}")
        endif()
        if(_sha_pos EQUAL 0)
            message(STATUS "[OK]       ${_padded_name} ${_cur_short}")
        else()
            message(STATUS "[OUTDATED] ${_padded_name} ${_cur_short} -> ${_latest_sha}  (${VAR_NAME})")
            math(EXPR _oc "${_outdated_count} + 1")
            set(_outdated_count "${_oc}" PARENT_SCOPE)
        endif()
    else()
        message(STATUS "[BRANCH]   ${_padded_name} ${_current} (HEAD is ${_latest_short})")
    endif()
endfunction()

macro(depcheck_finish)
    message(STATUS "")
    if(_error_count GREATER 0)
        message(STATUS "Summary: ${_checked_count} checked, ${_outdated_count} outdated, ${_error_count} error(s).")
    elseif(_outdated_count GREATER 0)
        message(STATUS "Summary: ${_checked_count} checked, ${_outdated_count} update(s) available.")
    else()
        message(STATUS "Summary: All ${_checked_count} dependencies are up to date.")
    endif()

    if(FAIL_ON_OUTDATED AND (_outdated_count GREATER 0 OR _error_count GREATER 0))
        message(FATAL_ERROR "Dependency check failed (${_outdated_count} outdated, ${_error_count} errors).")
    endif()
endmacro()
