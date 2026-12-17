cmake_minimum_required(VERSION 3.16)
project(FunkyMac C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

if(CMAKE_SYSTEM_NAME MATCHES "Retro")
    set(FUNKYMAC_MACOS9 ON)
else()
    set(FUNKYMAC_MACOS9 OFF)
endif()

if(FUNKYMAC_MACOS9)
    file(STRINGS ${CMAKE_SOURCE_DIR}/src/macos9/version.h fm_ver_line REGEX "^#define FUNKYMAC_VERSION ")
    string(REGEX REPLACE "^#define FUNKYMAC_VERSION \"([^\"]*)\".*$" "\\1" FM_VERSION "${fm_ver_line}")
    if(NOT FM_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
        message(FATAL_ERROR "FUNKYMAC_VERSION \"${FM_VERSION}\" is not MAJOR.MINOR.FIX")
    endif()
    set(FM_VERS_MAJOR ${CMAKE_MATCH_1})
    set(fm_minor ${CMAKE_MATCH_2})
    set(fm_fix ${CMAKE_MATCH_3})
    if(fm_minor GREATER 9)
        set(fm_minor 9)
        set(fm_fix 9)
    elseif(fm_fix GREATER 9)
        set(fm_fix 9)
    endif()
    set(FM_VERS_MINOR ${fm_minor}${fm_fix})
    if(FM_VERS_MAJOR LESS 10)
        set(FM_VERS_MAJOR 0${FM_VERS_MAJOR})
    endif()
    if(FM_VERSION MATCHES "^0\\.")
        set(FM_VERS_STAGE development)
    else()
        set(FM_VERS_STAGE release)
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/macos9/version.h)
    configure_file(src/macos9/funkymac_vers.r.in ${CMAKE_CURRENT_BINARY_DIR}/funkymac_vers.r @ONLY)

    file(GLOB ENGINE_SOURCES CONFIGURE_DEPENDS
        src/*.c
        src/character/*.c
        src/object/*.c
        src/stage/*.c
        src/macos9/*.c
    )

    add_application(FunkyMac
        ${ENGINE_SOURCES}
        src/macos9/funkymac.r
        ${CMAKE_CURRENT_BINARY_DIR}/funkymac_vers.r
        CREATOR FMAC
    )
    target_include_directories(FunkyMac PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_compile_options(FunkyMac PRIVATE -O2 -Wall -Wno-unused-parameter -Wno-unused-variable -Wno-sign-compare -Wno-missing-field-initializers)
    target_compile_definitions(FunkyMac PRIVATE FUNKYMAC_MACOS9=1 FUNKYMAC_BIG_ENDIAN=1)
    target_link_libraries(FunkyMac m)

    add_application(FunkyMacSEA
        installer/sea.c
        installer/sea_archive.c
        installer/inflate.c
        installer/sea.r
        ${CMAKE_CURRENT_BINARY_DIR}/funkymac_vers.r
        CREATOR FMSX
    )
    target_include_directories(FunkyMacSEA PRIVATE ${CMAKE_SOURCE_DIR}/installer)
    target_compile_options(FunkyMacSEA PRIVATE -O2 -Wall -Wno-unused-parameter)
else()
    add_executable(test_funkymac
        tests/test_funkymac.c
        src/mutil.c
        src/random.c
        installer/sea_archive.c
        installer/inflate.c
    )
    target_include_directories(test_funkymac PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/installer)
    target_compile_options(test_funkymac PRIVATE -Wall -Wextra -Wno-unused-parameter)
    target_link_libraries(test_funkymac m)
endif()
