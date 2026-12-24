#!/bin/bash
# Fetches Qt 6.11.3 (MSVC 2022, x64) into <folder>/qt; every file is checked against Qt's sha256.
[ -n "$1" ] || { echo "get_qt.sh <folder>"; exit 1; }
R=https://download.qt.io/online/qtsdkrepository/windows_x86; D=$R/desktop/qt6_6113/qt6_6113_msvc2022_64
T=$1/qt_downloads; OUT=$1/qt/6.11.3/msvc2022_64; mkdir -p "$T" "$OUT" && cd "$T" || exit 1
PATH=$PATH:"/c/Program Files/7-Zip"
ls_() { curl -sL --retry 5 "$1/" | grep -oE 'href="6[^"]+\.7z"' | sed 's/href="//;s/"//' | sort -u | grep -E "$2" | grep -v 'meta.7z' | sed "s#^#$1/#"; }
{ ls_ $D/qt.qt6.6113.win64_msvc2022_64 '(qtbase|qtdeclarative|qtsvg|qttools|qttranslations|d3dcompiler|opengl32sw)'
  for m in qtpositioning qtwebchannel qtwebsockets qtnetworkauth; do ls_ $D/qt.qt6.6113.addons.$m.win64_msvc2022_64 .; done
  ls_ $R/extensions/qtwebengine/6113/msvc2022_64/extensions.qtwebengine.6113.win64_msvc2022_64 . ; } > list.txt
[ "$(wc -l < list.txt)" -ge 12 ] || { echo "Qt's file list is incomplete:"; cat list.txt; exit 1; }
one() { f=${1##*/}; want=$(curl -sL --retry 5 "$1.sha256" | cut -c1-64)
  [ ${#want} = 64 ] || { echo "BAD $f: no checksum"; touch "$f.bad"; return; }
  for i in 1 2 3 4 5; do [ "$(sha256sum "$f" 2>/dev/null | cut -c1-64)" = "$want" ] && { echo "ok $f"; return; }; curl -sL -C - -o "$f" "$1" || rm -f "$f"; done
  [ "$(sha256sum "$f" | cut -c1-64)" = "$want" ] && echo "ok $f" || { echo "BAD $f"; mv "$f" "$f.bad"; }; }
rm -f -- *.bad; export -f one; xargs -a list.txt -P 5 -I{} bash -c 'one {}'
ls *.bad 2>/dev/null && exit 1
while read -r u; do 7z x -y -o"$OUT" "${u##*/}" >/dev/null || { echo "extract failed ${u##*/}"; exit 1; }; done < list.txt
[ -f "$OUT/bin/qmake.exe" ]
