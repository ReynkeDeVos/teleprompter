cmake_minimum_required(VERSION 3.21)
project(teleprompter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(Renderer REQUIRED IMPORTED_TARGET libpcre2-16 md4c>=0.6)
find_package(Qt6 6.9 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus WebEngineQuick Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB teleprompter_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM teleprompter_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(teleprompter_core STATIC ${teleprompter_sources})
target_include_directories(teleprompter_core PUBLIC src)
target_link_libraries(teleprompter_core PUBLIC
  PkgConfig::Renderer Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::WebEngineQuick)
target_compile_options(teleprompter_core PUBLIC -Wall -Wextra)

add_executable(teleprompter src/main.cpp src/resources.qrc)
target_link_libraries(teleprompter PRIVATE teleprompter_core)

# Optimizing the long test functions takes over half of a build and makes no test faster.
set_source_files_properties(tests/teleprompter_tests.cpp PROPERTIES COMPILE_OPTIONS -O0)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(teleprompter_tests tests/teleprompter_tests.cpp src/resources.qrc)
target_link_libraries(teleprompter_tests PRIVATE teleprompter_core Qt6::Test)
# Most of a window test's time is spent waiting for the app's timers, so ctest runs every test function as its own process and several at once.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS tests/teleprompter_tests.cpp)
file(READ tests/teleprompter_tests.cpp test_source)
string(REGEX REPLACE "^.*private slots:" "" test_source "${test_source}")
string(REGEX MATCHALL "\n    void [A-Za-z0-9_]+\\(\\) {" test_functions "${test_source}")
list(LENGTH test_functions found_tests)
if(found_tests LESS 2)
  message(FATAL_ERROR "No test functions found in tests/teleprompter_tests.cpp")
endif()
target_compile_definitions(teleprompter_tests PRIVATE FOUND_TESTS=${found_tests})
foreach(test_function IN LISTS test_functions)
  string(REGEX REPLACE ".*void (.*)\\(\\) {" "\\1" test_function "${test_function}")
  if(NOT test_function STREQUAL "initTestCase")
    add_test(NAME ${test_function} COMMAND teleprompter_tests ${test_function})
    set_tests_properties(${test_function} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu --disable-dev-shm-usage")
  endif()
endforeach()

add_executable(renderer_tests tests/renderer.cpp src/resources.qrc)
target_link_libraries(renderer_tests PRIVATE teleprompter_core)
target_link_options(renderer_tests PRIVATE LINKER:--as-needed)
add_test(NAME renderer COMMAND /usr/bin/python -m unittest discover -s ${CMAKE_SOURCE_DIR}/tests)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS teleprompter RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/teleprompter.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/teleprompter.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/teleprompter)
install(FILES src/lexers/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/teleprompter RENAME Pygments.txt)
install(DIRECTORY examples DESTINATION ${CMAKE_INSTALL_DATADIR}/teleprompter)
install(FILES src/material/LICENSE.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/teleprompter RENAME Material-Icon-Theme.txt)
