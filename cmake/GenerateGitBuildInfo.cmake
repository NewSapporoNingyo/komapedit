cmake_minimum_required(VERSION 3.20)

set(git_suffix "")
if(EXISTS "${KOMAPEDIT_SOURCE_DIR}/.git")
    find_package(Git REQUIRED QUIET)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --short=7 HEAD
        WORKING_DIRECTORY "${KOMAPEDIT_SOURCE_DIR}"
        OUTPUT_VARIABLE git_commit
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" symbolic-ref --quiet HEAD
        WORKING_DIRECTORY "${KOMAPEDIT_SOURCE_DIR}"
        ENCODING UTF-8
        OUTPUT_VARIABLE git_ref
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE git_ref_result
    )
    if(git_ref_result STREQUAL "1")
        set(git_branch "detached")
    elseif(git_ref_result STREQUAL "0")
        string(REGEX REPLACE "^refs/heads/" "" git_branch "${git_ref}")
    else()
        message(FATAL_ERROR "git symbolic-ref --quiet HEAD failed in ${KOMAPEDIT_SOURCE_DIR}: ${git_ref_result}")
    endif()
    set(git_suffix "(git ${git_commit}/${git_branch})")
endif()

file(CONFIGURE OUTPUT "${KOMAPEDIT_GIT_HEADER}" CONTENT [=[
#pragma once

#define KOMAPEDIT_GIT_VERSION_SUFFIX "@git_suffix@"
]=] @ONLY ESCAPE_QUOTES NEWLINE_STYLE UNIX)
