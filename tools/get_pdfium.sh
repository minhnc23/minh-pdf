#!/bin/sh
# Tải PDFium dựng sẵn (phiên bản cố định, kiểm tra SHA-256).
set -e
VER=8230
SHA=87e9e231c61305fb571cd18e2fa19f9d95a2f3604bd2214a82153da9bfaebdfa
cd "$(dirname "$0")/.."
mkdir -p third_party/pdfium
curl -fsSL -o third_party/pdfium.tgz "https://github.com/bblanchon/pdfium-binaries/releases/download/chromium/$VER/pdfium-win-x64.tgz"
echo "$SHA  third_party/pdfium.tgz" | sha256sum -c -
tar xzf third_party/pdfium.tgz -C third_party/pdfium
rm third_party/pdfium.tgz
