# Maintainer: re-v0
pkgname=tally
pkgver=0.6.0
pkgrel=1
pkgdesc="Suggests tags for your pictures from your own B.LAIR_QT library"
arch=('x86_64')
url="https://github.com/Voyd0Molnar/tally"
license=('MPL-2.0' 'MIT')
# onnxruntime is provided by onnxruntime-cpu and by its CUDA and ROCm builds.
depends=('qt6-base' 'qt6-svg' 'hicolor-icon-theme' 'onnxruntime')
optdepends=('blairqt: the library TALLY learns from, and the import that reads its tags files'
            'python-pytorch: tools/export_clip_onnx.py, to make the CLIP model once')
makedepends=('cmake' 'ninja' 'qt6-tools' 'git')
# A git tag, not the release tarball: the tarball contains this PKGBUILD, so
# its checksum could never be written into the PKGBUILD of the same tag.
source=("$pkgname::git+$url.git#tag=v$pkgver")
sha256sums=('SKIP')

build() {
    cmake -S "$pkgname" -B build \
        -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr
    cmake --build build
}

check() {
    # No network, no model, no visible window.
    QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
}

package() {
    DESTDIR="$pkgdir" cmake --install build
}
