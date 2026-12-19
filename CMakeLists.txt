cmake_minimum_required(VERSION 3.21)
project(mmoam LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Concurrent Core Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB mmoam_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM mmoam_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(mmoam_core STATIC ${mmoam_sources})
target_include_directories(mmoam_core PUBLIC src)
target_link_libraries(mmoam_core PUBLIC
  Qt6::Concurrent Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus archive)
target_compile_options(mmoam_core PUBLIC -Wall -Wextra)

add_executable(mmoam src/main.cpp src/resources.qrc)
target_link_libraries(mmoam PRIVATE mmoam_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(mmoam_tests tests/mmoam_tests.cpp src/resources.qrc)
target_link_libraries(mmoam_tests PRIVATE mmoam_core Qt6::Test)
add_test(NAME mmoam_tests COMMAND mmoam_tests)
set_tests_properties(mmoam_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS mmoam RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/mmoam.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/mmoam.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/mmoam)
install(FILES share/mmoam-ttc.service DESTINATION ${CMAKE_INSTALL_LIBDIR}/systemd/user)
