cmake_minimum_required(VERSION 3.21)
project(mmoam VERSION 0.1.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Concurrent Core Gui Network Qml Quick QuickControls2 Test)

# The XDG desktop-portal picker talks over D-Bus, so it only exists on
# Unix-like systems. Windows uses Qt's own directory dialog instead, which
# lives in Qt Widgets, so the other platform never needs the DBus or the
# Widgets module.
if(UNIX)
  find_package(Qt6 REQUIRED COMPONENTS DBus)
  set(mmoam_has_portal TRUE)
else()
  find_package(Qt6 REQUIRED COMPONENTS Widgets)
  set(mmoam_has_portal FALSE)
endif()

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB mmoam_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM mmoam_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
if(mmoam_has_portal)
  # The native picker is not built here, so its header goes too: AUTOMOC
  # would otherwise generate moc code for a class that is never defined.
  list(REMOVE_ITEM mmoam_sources
    ${CMAKE_SOURCE_DIR}/src/nativefilepicker.cpp ${CMAKE_SOURCE_DIR}/src/nativefilepicker.h)
else()
  # Same the other way round: no portal client here, so no portal header.
  list(REMOVE_ITEM mmoam_sources
    ${CMAKE_SOURCE_DIR}/src/portalfilepicker.cpp ${CMAKE_SOURCE_DIR}/src/portalfilepicker.h)
endif()
add_library(mmoam_core STATIC ${mmoam_sources})
target_include_directories(mmoam_core PUBLIC src)
target_link_libraries(mmoam_core PUBLIC
  Qt6::Concurrent Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 archive)
if(mmoam_has_portal)
  target_link_libraries(mmoam_core PUBLIC Qt6::DBus)
else()
  target_link_libraries(mmoam_core PUBLIC Qt6::Widgets)
endif()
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

# The TTC user unit must land in the directory systemd's *user* instance
# actually searches: /usr/lib/systemd/user. It must not follow
# CMAKE_INSTALL_LIBDIR, because on Fedora that is "lib64" and the unit would
# end up in /usr/lib64/systemd/user, where systemd never looks.
#
# systemd's own answer is pkg-config's "systemduserunitdir" (always
# /usr/lib/systemd/user, on every distro that ships a systemd.pc). Where
# systemd ships no .pc file (Debian does not), fall back to the same path
# relative to the install prefix.
#
# The result is kept *relative* to the install prefix, so the CPack
# generators can stage it under their own DESTDIR.
set(mmoam_systemd_user_unit_dir "lib/systemd/user")
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(SYSTEMD QUIET systemd)
  if(SYSTEMD_FOUND)
    pkg_get_variable(mmoam_systemd_user_unit_dir systemd systemduserunitdir)
  endif()
endif()
if(mmoam_systemd_user_unit_dir)
  # Strip any absolute prefix (/usr, /usr/local, ...) and any lib64
  # component, leaving "lib/systemd/user".
  string(REGEX REPLACE "^.*/lib(64)?/" "lib/" mmoam_systemd_user_unit_dir
         "${mmoam_systemd_user_unit_dir}")
  # Belt and braces: the unit directory is always "lib/systemd/user".
  if(NOT mmoam_systemd_user_unit_dir MATCHES "^lib/systemd/user$")
    set(mmoam_systemd_user_unit_dir "lib/systemd/user")
  endif()
else()
  set(mmoam_systemd_user_unit_dir "lib/systemd/user")
endif()
message(STATUS "TTC user unit directory: ${mmoam_systemd_user_unit_dir}")
install(FILES share/mmoam-ttc.service
        DESTINATION ${mmoam_systemd_user_unit_dir})

# --- Packaging (CPack) -----------------------------------------------------
# The install() rules above are the single source of truth for the file
# layout; every generator below just repackages them. The Arch PKGBUILD stays
# the primary recipe — this adds .deb and .rpm for Debian/Ubuntu and
# Fedora/openSUSE.
#
# NOTE: include(CPack) must come *after* every CPACK_* variable below —
# the module encodes the variables that exist at include time into
# CPackConfig.cmake, so anything set afterwards would be ignored.

set(CPACK_PACKAGE_NAME "mmoam")
set(CPACK_PACKAGE_VENDOR "UriX3")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "UriX3 <uri@uritechlab.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "Manage Elder Scrolls Online add-ons: browse, install, update, remove and back up settings")
# One quoted argument, not several: CMake would make a list out of several
# arguments and join them with ";", which then lands in the .deb control file
# as a stray ";" in front of every description line.
set(CPACK_PACKAGE_DESCRIPTION
    "MMO Addon Manager (mmoam) is a small, keyboard-first Elder Scrolls Online\nadd-on manager: browse the mmoui catalog, install add-ons, resolve their\ndependencies, update or remove them with backups, and snapshot\nSavedVariables. Built with Qt 6 Quick.")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "MMO Addon Manager")
set(CPACK_PACKAGE_CHECKSUM "SHA256")
set(CPACK_STRIP_FILES ON)
set(CPACK_VERBATIM_VARIABLES ON)
set(CPACK_SET_DESTDIR ON)
# Packages install under /usr, never /usr/local.
set(CPACK_INSTALL_PREFIX "/usr")

# Debian/Ubuntu. The dependency names mirror the Arch PKGBUILD's
# qt6-base/qt6-declarative/qt6-svg/qt6-wayland/libarchive, renamed to the
# Debian equivalents; they are best-effort per distro and may need adjusting.
set(CPACK_GENERATOR "DEB")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${CPACK_PACKAGE_CONTACT}")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://uritechlab.com")
# The hand-written fallback list, used when dpkg-shlibdeps cannot run. The
# "t64" names are the Debian 13 / Ubuntu 24.04 ones and the alternatives keep
# the older releases, which still use the plain names, working.
set(mmoam_deb_depends
    "libqt6core6t64 | libqt6core6, libqt6gui6, libqt6network6, libqt6qml6, libqt6quick6, libqt6quickcontrols2-6, libqt6dbus6, libqt6svg6, libqt6waylandclient6, libarchive13t64 | libarchive13")
# The long description; CPackDeb prepends the summary line itself.
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
# Debian file name convention: name_version_arch.deb
set(CPACK_DEBIAN_FILE_NAME "DEB-DEFAULT")
# dpkg-shlibdeps needs dpkg tooling; skip it when dpkg-deb is missing so
# cpack still produces a package on a non-Debian build host.
find_program(CPACK_DPKG_DEB_EXECUTABLE dpkg-deb)
if(CPACK_DPKG_DEB_EXECUTABLE)
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  # dpkg-shlibdeps resolves the shared libraries itself, with the exact
  # versions the binary was linked against. Repeating them here would only
  # duplicate them in Depends, so the hand-written list shrinks to the two
  # runtime plugin packages dpkg-shlibdeps cannot see: the SVG icon engine
  # and the Wayland client library.
  set(CPACK_DEBIAN_PACKAGE_DEPENDS "libqt6svg6, libqt6waylandclient6")
else()
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
  set(CPACK_DEBIAN_PACKAGE_DEPENDS "${mmoam_deb_depends}")
endif()

# Fedora/openSUSE. Best-effort dependency names, mirroring the PKGBUILD.
set(CPACK_RPM_PACKAGE_NAME "mmoam")
set(CPACK_RPM_PACKAGE_VENDOR "UriX3")
set(CPACK_RPM_PACKAGE_GROUP "Applications/Utilities")
set(CPACK_RPM_PACKAGE_LICENSE "Apache-2.0")
set(CPACK_RPM_PACKAGE_SUMMARY "${CPACK_PACKAGE_DESCRIPTION_SUMMARY}")
set(CPACK_RPM_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
set(CPACK_RPM_PACKAGE_URL "https://uritechlab.com")
set(CPACK_RPM_PACKAGE_CONTACT "${CPACK_PACKAGE_CONTACT}")
set(CPACK_RPM_PACKAGE_REQUIRES
    "qt6-qtbase, qt6-qtdeclarative, qt6-qtsvg, qt6-qtwayland, libarchive")
# The PKGBUILD's pkgrel=1 equivalent, and the conventional rpm file name
# name-version-release.arch.rpm.
set(CPACK_RPM_PACKAGE_RELEASE "1")
set(CPACK_RPM_PACKAGE_AUTOREQPROV ON)

# Install prefix for the RPM is /usr as well; CPACK_SET_DESTDIR keeps the
# staging tree separate from the host.
# Map the build host to the deb and rpm architecture names; both need an
# explicit value, because CPackDeb falls back to i386 when dpkg is absent.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
  set(mmoam_deb_arch "amd64")
  set(mmoam_rpm_arch "x86_64")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
  set(mmoam_deb_arch "arm64")
  set(mmoam_rpm_arch "aarch64")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(i[3-6]86)$")
  set(mmoam_deb_arch "i386")
  set(mmoam_rpm_arch "i386")
else()
  set(mmoam_deb_arch "all")
  set(mmoam_rpm_arch "noarch")
endif()
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "${mmoam_deb_arch}")
set(CPACK_RPM_PACKAGE_ARCHITECTURE "${mmoam_rpm_arch}")
# Conventional rpm file name: name-version-release.arch.rpm
set(CPACK_RPM_FILE_NAME
    "mmoam-${PROJECT_VERSION}-${CPACK_RPM_PACKAGE_RELEASE}.${CPACK_RPM_PACKAGE_ARCHITECTURE}.rpm")

# The default generator for `cpack` with no -G argument.
set(CPACK_GENERATOR "DEB;RPM")
set(CPACK_SOURCE_GENERATOR "TGZ")
set(CPACK_SOURCE_IGNORE_FILES "/build/" "/\\\\.makepkg/" "/\\\\.git/" "\\\\.pkg\\\\.tar\\\\.zst$" "\\\\.png$")

# Must be last: the module snapshots every CPACK_* variable set above.
include(CPack)
