# Maintainer: Tigransharajyan
pkgname=ascii-eye-git
_name=ascii-eye
pkgver=r0
pkgrel=1
pkgdesc='Living ASCII eye wallpaper for Hyprland that follows the cursor'
arch=('x86_64' 'aarch64')
url='https://github.com/Tigransharajyan/ascii-eye'
license=('MIT')
depends=('wayland' 'freetype2' 'fontconfig' 'ttf-jetbrains-mono')
makedepends=('git' 'wayland-protocols' 'pkgconf')
optdepends=('hyprland: cursor tracking and the fullscreen pause')
provides=("$_name")
conflicts=("$_name")
source=("$pkgname::git+$url.git")
sha256sums=('SKIP')

pkgver() {
  cd "$pkgname"
  printf 'r%s.%s' "$(git rev-list --count HEAD)" "$(git rev-parse --short=7 HEAD)"
}

build() {
  cd "$pkgname"
  make
}

package() {
  cd "$pkgname"
  make PREFIX=/usr DESTDIR="$pkgdir" install
  install -Dm644 LICENSE "$pkgdir/usr/share/licenses/$pkgname/LICENSE"
  install -Dm644 README.md "$pkgdir/usr/share/doc/$pkgname/README.md"
}
