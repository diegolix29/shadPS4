# SPDX-FileCopyrightText: Copyright 2025 shadPS4 Emulator Project
# SPDX-License-Identifier: GPL-2.0-or-later

string(TOLOWER "${CMAKE_SYSTEM_NAME}" PGO_SYSTEM_NAME)

set(ENABLE_PGO "OFF" CACHE STRING "Profile-guided optimization mode (OFF, GENERATE or USE)")
set_property(CACHE ENABLE_PGO PROPERTY STRINGS OFF GENERATE USE)
set(PGO_PROFILE "${PROJECT_SOURCE_DIR}/pgo/${PGO_SYSTEM_NAME}.profdata" CACHE FILEPATH
    "Merged profile written by the pgo-merge target and read when ENABLE_PGO is USE")

if (NOT ENABLE_PGO)
    return()
endif()

if (NOT ENABLE_PGO MATCHES "^(GENERATE|USE)$")
    message(FATAL_ERROR "ENABLE_PGO must be OFF, GENERATE or USE, not '${ENABLE_PGO}'")
endif()

if (NOT CMAKE_C_COMPILER_ID MATCHES "Clang" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "ENABLE_PGO requires Clang")
endif()

if (ENABLE_PGO STREQUAL "GENERATE")
    set(PGO_RAW_PROFILE_DIR "${PROJECT_BINARY_DIR}/pgo-profiles")

    # Instrumented build tools (e.g. protoc) write here, keeping them out of the emulator's profile.
    set(PGO_GENERATE_FLAG "-fprofile-generate=${PROJECT_BINARY_DIR}/pgo-build-tools")
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:${PGO_GENERATE_FLAG}>"
                        "$<$<COMPILE_LANGUAGE:C,CXX>:-fprofile-update=atomic>")
    # clang-cl embeds the profile runtime dependency in the object files instead.
    if (NOT MSVC)
        add_link_options("${PGO_GENERATE_FLAG}")
    endif()

    string(REGEX MATCH "^[0-9]+" PGO_CLANG_MAJOR "${CMAKE_CXX_COMPILER_VERSION}")
    file(REAL_PATH "${CMAKE_CXX_COMPILER}" PGO_COMPILER_PATH)
    cmake_path(GET PGO_COMPILER_PATH PARENT_PATH PGO_COMPILER_DIR)
    find_program(LLVM_PROFDATA NAMES llvm-profdata llvm-profdata-${PGO_CLANG_MAJOR} NAMES_PER_DIR
                 HINTS "${PGO_COMPILER_DIR}" REQUIRED)

    cmake_path(GET PGO_PROFILE PARENT_PATH PGO_PROFILE_DIR)
    add_custom_target(pgo-merge
        COMMAND ${CMAKE_COMMAND} -E make_directory "${PGO_PROFILE_DIR}"
        COMMAND "${LLVM_PROFDATA}" merge "--output=${PGO_PROFILE}" "${PGO_RAW_PROFILE_DIR}"
        COMMENT "Merging PGO profiles into ${PGO_PROFILE}"
        VERBATIM)
else()
    if (NOT EXISTS "${PGO_PROFILE}")
        message(FATAL_ERROR "PGO profile not found: ${PGO_PROFILE}\n"
                            "Run an ENABLE_PGO=GENERATE build, then build its pgo-merge target.")
    endif()

    # Naming the copy after its contents forces a full rebuild whenever the profile changes.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PGO_PROFILE}")
    file(SHA256 "${PGO_PROFILE}" PGO_PROFILE_HASH)
    set(PGO_HASHED_PROFILE "${PROJECT_BINARY_DIR}/pgo/${PGO_PROFILE_HASH}.profdata")
    configure_file("${PGO_PROFILE}" "${PGO_HASHED_PROFILE}" COPYONLY)

    # Functions changed since the profile was collected would otherwise each emit a warning.
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fprofile-use=${PGO_HASHED_PROFILE}>"
                        "$<$<COMPILE_LANGUAGE:C,CXX>:-Wno-backend-plugin>")
endif()

message(STATUS "PGO mode: ${ENABLE_PGO}")
