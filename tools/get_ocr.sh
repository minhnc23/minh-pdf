#!/bin/sh
# Dựng Tesseract và Leptonica (phiên bản cố định) bằng MinGW-w64, tải dữ liệu tiếng Việt.
# Kết quả ở third_party/ocr: include, lib, vie.traineddata. Cần git, cmake, ninja.
set -e
cd "$(dirname "$0")/.."
OUT="$PWD/third_party/ocr"
[ -f "$OUT/vie.traineddata" ] && exit 0
SHA_LEPT=13275a278eb55b5746e33f95fbf5a2c8f604b3ab
SHA_TESS=fd17c671c51d6f752f5497345b8cd789297042a6
SHA_VIE=79df64caf7bcfb2a27df5042ecb6121e196eada34da774956995747636d5bfa1
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fetch() {  # tên, nhãn, mã commit
  git -c advice.detachedHead=false clone -q --depth 1 -b "$2" "https://github.com/$1" "$T/$4"
  [ "$(git -C "$T/$4" rev-parse HEAD)" = "$3" ] || { echo "Sai mã commit: $1" >&2; exit 1; }
}
fetch DanBloomberg/leptonica 1.87.0 $SHA_LEPT lept
fetch tesseract-ocr/tesseract 5.5.6 $SHA_TESS tess
cat > "$T/tc.cmake" <<EOF
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc-posix)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++-posix)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH $T/pfx)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
EOF
C="-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=$T/tc.cmake -DCMAKE_INSTALL_PREFIX=$T/pfx -DBUILD_SHARED_LIBS=OFF -DSW_BUILD=OFF"
F="-ffunction-sections -fdata-sections"
cmake -S "$T/lept" -B "$T/bl" $C -DCMAKE_C_FLAGS="$F" -DENABLE_ZLIB=OFF -DENABLE_PNG=OFF -DENABLE_GIF=OFF -DENABLE_JPEG=OFF -DENABLE_TIFF=OFF -DENABLE_WEBP=OFF -DENABLE_OPENJPEG=OFF
ninja -C "$T/bl" install
cmake -S "$T/tess" -B "$T/bt" $C -DCMAKE_CXX_FLAGS="$F" -DLeptonica_DIR="$T/pfx/lib/cmake/leptonica" -DGRAPHICS_DISABLED=ON -DDISABLED_LEGACY_ENGINE=ON -DBUILD_TRAINING_TOOLS=OFF -DDISABLE_TIFF=ON -DDISABLE_ARCHIVE=ON -DDISABLE_CURL=ON -DENABLE_CCACHE=OFF -DLEPT_TIFF_RESULT=1 -DLEPT_TIFF_RESULT__TRYRUN_OUTPUT=
ninja -C "$T/bt" libtesseract
mkdir -p "$OUT/lib" "$OUT/include"
# Leptonica đặt đuôi .dll cho cả thư viện tĩnh.
cp "$T"/bl/src/libleptonica-*.dll "$OUT/lib/libleptonica.a"
cp "$T"/bt/libtesseract*.a "$OUT/lib/libtesseract.a"
cp -r "$T/tess/include/tesseract" "$OUT/include/"
cp "$T"/bt/include/tesseract/*.h "$OUT/include/tesseract/"
curl -fsSL -o "$T/vie" https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/4.1.0/vie.traineddata
echo "$SHA_VIE  $T/vie" | sha256sum -c -
mv "$T/vie" "$OUT/vie.traineddata"
