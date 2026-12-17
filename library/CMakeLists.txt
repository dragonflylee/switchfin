cmake_minimum_required(VERSION 3.15)

# add lunasvg
set(BUILD_SHARED_LIBS OFF)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
if (PLATFORM_SWITCH)
    add_compile_definitions(__SWITCH__)
elseif (PLATFORM_PSV)
    add_compile_definitions(__vita__)
endif ()
add_subdirectory(lunasvg EXCLUDE_FROM_ALL)

# add borealis
add_subdirectory(borealis/library)

if (PLATFORM_PS4)
    list(APPEND APP_PLATFORM_LIB SceNet mbedcrypto mbedtls mbedx509)
    set(APP_PLATFORM_LIB ${APP_PLATFORM_LIB} PARENT_SCOPE)
elseif (PLATFORM_PSV)
    list(APPEND APP_PLATFORM_LIB SceVshBridge_stub SceAppMgr_stub)
    set(APP_PLATFORM_LIB ${APP_PLATFORM_LIB} PARENT_SCOPE)
endif ()