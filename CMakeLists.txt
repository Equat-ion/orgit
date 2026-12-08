cmake_minimum_required(VERSION 3.20)
project(orgit VERSION 0.1.0 DESCRIPTION "Download folder organizer daemon" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)  # renameat2() needs _GNU_SOURCE, which GNU mode provides
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(ORGIT_BUILD_TESTS "Build the test suite" ON)

include(GNUInstallDirs)
include(FetchContent)

find_package(tomlplusplus 3.4 QUIET)
if(NOT tomlplusplus_FOUND)
  FetchContent_Declare(
    tomlplusplus
    GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
    GIT_TAG v3.4.0
    GIT_SHALLOW TRUE
  )
  FetchContent_MakeAvailable(tomlplusplus)
endif()

add_library(orgit_core STATIC
  src/config.cpp
  src/log.cpp
  src/organizer.cpp
  src/watcher.cpp)
target_include_directories(orgit_core PUBLIC include)
target_link_libraries(orgit_core PRIVATE tomlplusplus::tomlplusplus)
target_compile_options(orgit_core PRIVATE -Wall -Wextra -Wpedantic)

add_executable(orgit src/main.cpp)
target_link_libraries(orgit PRIVATE orgit_core)
target_compile_definitions(orgit PRIVATE ORGIT_VERSION="${PROJECT_VERSION}")
target_compile_options(orgit PRIVATE -Wall -Wextra -Wpedantic)

# With `--prefix ~/.local` the unit lands in ~/.local/share/systemd/user, which
# systemd --user searches (XDG_DATA_HOME). The unit is generated at install
# time so ExecStart points at the prefix chosen with `cmake --install --prefix`.
install(TARGETS orgit RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(CODE "
  set(ORGIT_BINDIR \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\")
  set(ORGIT_UNIT_DIR \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/systemd/user\")
  file(READ \"${CMAKE_SOURCE_DIR}/systemd/orgit.service.in\" _unit)
  string(REPLACE \"@ORGIT_BINDIR@\" \"\${ORGIT_BINDIR}\" _unit \"\${_unit}\")
  file(MAKE_DIRECTORY \"\${ORGIT_UNIT_DIR}\")
  file(WRITE \"\${ORGIT_UNIT_DIR}/orgit.service\" \"\${_unit}\")
  message(STATUS \"Installing: \${ORGIT_UNIT_DIR}/orgit.service\")
")
install(FILES config/config.example.toml DESTINATION ${CMAKE_INSTALL_DATADIR}/orgit)

if(ORGIT_BUILD_TESTS)
  enable_testing()
  add_executable(orgit_tests tests/test_orgit.cpp)
  target_link_libraries(orgit_tests PRIVATE orgit_core)
  target_compile_options(orgit_tests PRIVATE -Wall -Wextra)
  add_test(NAME orgit_tests COMMAND orgit_tests)
endif()
