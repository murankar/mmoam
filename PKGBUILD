# Maintainer: UriX3
pkgname=mmoam
pkgver=0.1.0
pkgrel=1
pkgdesc="Manage Elder Scrolls Online add-ons: browse, install, update, remove and back up settings"
arch=('x86_64')
url="https://uritechlab.com"
license=('Apache-2.0')
depends=(qt6-base qt6-declarative qt6-svg qt6-wayland libarchive)
makedepends=(cmake)
# ctest loads the real QML window offscreen, so a bare CI container needs a font.
checkdepends=(noto-fonts)
# No other package provides or conflicts with this name yet.
source=()
options=(!debug)

# The checkout itself is the source; point makepkg's work area at a dot dir so
# `-C` can never delete the tracked src/ tree.
BUILDDIR="$startdir/.makepkg"

build() {
  cmake -S "$startdir" -B "$srcdir/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
  cmake --build "$srcdir/build"
}

check() {
  QT_QPA_PLATFORM=offscreen ctest --test-dir "$srcdir/build" --output-on-failure --no-tests=error
}

package() {
  DESTDIR="$pkgdir" cmake --install "$srcdir/build"
}
