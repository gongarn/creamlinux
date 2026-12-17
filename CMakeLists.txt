# My version, use previous version at own risk
CMAKE_MINIMUM_REQUIRED(VERSION 3.9)

PROJECT(Creamlinux)
SET(CMAKE_CXX_STANDARD 14) # no explicit compiler flags if possible
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

link_directories(${CMAKE_SOURCE_DIR}/lib)

INCLUDE_DIRECTORIES(${CMAKE_SOURCE_DIR})

ADD_LIBRARY(Creamlinux SHARED
	${CMAKE_SOURCE_DIR}/src/config.cpp
	${CMAKE_SOURCE_DIR}/src/steam_hooks.cpp
	${CMAKE_SOURCE_DIR}/src/export_hooks.cpp
)
message("CMAKE_SIZEOF_VOID_P is ${CMAKE_SIZEOF_VOID_P}")
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    # 64 bits
    set(CMAKE_SHARED_LIBRARY_PREFIX "lib64")
elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
    # 32 bits
    set(CMAKE_SHARED_LIBRARY_PREFIX "lib32")
endif()

# --- tests -----------------------------------------------------------------
enable_testing()
ADD_EXECUTABLE(creamlinux_tests
    ${CMAKE_SOURCE_DIR}/tests/test_config.cpp
    ${CMAKE_SOURCE_DIR}/src/config.cpp
)
add_test(NAME config COMMAND creamlinux_tests)

ADD_EXECUTABLE(creamlinux_vtable_test
    ${CMAKE_SOURCE_DIR}/tests/test_vtable.cpp
    ${CMAKE_SOURCE_DIR}/src/config.cpp
)
add_test(NAME vtable COMMAND creamlinux_vtable_test)

ADD_EXECUTABLE(creamlinux_dlc_enum_test
    ${CMAKE_SOURCE_DIR}/tests/test_dlc_enum.cpp
    ${CMAKE_SOURCE_DIR}/src/config.cpp
)
add_test(NAME dlc_enum COMMAND creamlinux_dlc_enum_test)

ADD_EXECUTABLE(creamlinux_fork_test
    ${CMAKE_SOURCE_DIR}/tests/test_fork.cpp
    ${CMAKE_SOURCE_DIR}/src/config.cpp
)
add_test(NAME fork COMMAND creamlinux_fork_test)

ADD_EXECUTABLE(creamlinux_flat_test
    ${CMAKE_SOURCE_DIR}/tests/test_flat.cpp
    ${CMAKE_SOURCE_DIR}/src/config.cpp
)
TARGET_LINK_LIBRARIES(creamlinux_flat_test ${CMAKE_DL_LIBS})
add_test(NAME flat COMMAND creamlinux_flat_test)

# Regression for launchers that bundle their own libsteam_api.so and dlopen()
# it with RTLD_LOCAL (Paradox launcher-v2 / greenworks, CK3): the hooks must
# resolve the real symbols in that private copy instead of calling NULL.
ADD_LIBRARY(creamlinux_fake_steam_sdk SHARED
    ${CMAKE_SOURCE_DIR}/tests/fake_steam_sdk.cpp
)
SET_TARGET_PROPERTIES(creamlinux_fake_steam_sdk PROPERTIES
    PREFIX ""
    OUTPUT_NAME "libsteam_api")

ADD_EXECUTABLE(creamlinux_private_sdk_test
    ${CMAKE_SOURCE_DIR}/tests/test_private_sdk.cpp
    ${CMAKE_SOURCE_DIR}/src/config.cpp
)
TARGET_LINK_LIBRARIES(creamlinux_private_sdk_test ${CMAKE_DL_LIBS})
add_test(NAME private_sdk COMMAND creamlinux_private_sdk_test
    $<TARGET_FILE:creamlinux_fake_steam_sdk>)

add_test(NAME cream_sh COMMAND bash
    ${CMAKE_SOURCE_DIR}/tests/test_cream_sh.sh
    ${CMAKE_SOURCE_DIR}/package)

add_custom_command(
        TARGET Creamlinux POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_SOURCE_DIR}/package/
                ${CMAKE_CURRENT_BINARY_DIR}/lib/)


# If you want to build the testapp, you'll need to find libsteam_api and copy it to lib/libsteam_api.so
#ADD_EXECUTABLE(Testapp ${CMAKE_SOURCE_DIR}/test.cpp)
#TARGET_LINK_LIBRARIES(Testapp libsteam_api.so)
