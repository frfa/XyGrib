#!/usr/bin/env bash
# Collects a runnable XyGrib folder from an MSYS2 build and zips it.
# Runs in the MSYS2 shell (UCRT64 or CLANGARM64).
#
#   ci/windows-bundle.sh <build dir> <output dir> <zip suffix, e.g. x64>
#
# XyGrib.exe, data\ next to it (Settings.cpp looks there), the Qt plugins
# it loads, the OpenSSL DLLs Qt loads by name, and every DLL from the MSYS2
# prefix that any of these imports, until nothing new turns up.
set -euo pipefail

BUILD=$(cd "$1" && pwd)
OUT=$(mkdir -p "$2" && cd "$2" && pwd)
SUFFIX=$3
SRC=$(cd "$(dirname "$0")/.." && pwd)
VERSION=$(awk -F'[ )]' '/^set\(VERSION_(MAJOR|MINOR|PATCH) /{printf "%s%s", s, $2; s="."}' \
          "$SRC/CMakeLists.txt")
P=${MINGW_PREFIX:?run in an MSYS2 MINGW shell}         # /ucrt64 or /clangarm64
NAME="XyGrib-$VERSION-windows-$SUFFIX"
DIST="$OUT/$NAME"

rm -rf "$DIST"
mkdir -p "$DIST"
cp "$BUILD/src/XyGrib.exe" "$DIST/"
cp -r "$SRC/data" "$DIST/data"
find "$DIST/data" \( -name CMakeLists.txt -o -name '*.ts' -o -name Thumbs.db \) -delete

# Qt's own translations (file dialog, message box buttons) for XyGrib's
# languages; Util::loadQtTranslation looks in <exe dir>\translations
TR="$P/share/qt6/translations"
if [ -d "$TR" ]; then
    mkdir -p "$DIST/translations"
    for l in fr fi de ru pl pt pt_BR es it nl cs ar he zh_CN; do
        cp "$TR"/qt_$l.qm "$TR"/qtbase_$l.qm "$DIST/translations/" 2>/dev/null || true
    done
    echo "== Qt translations bundled: $(ls "$DIST/translations" | wc -l) files"
else
    echo "warning: no $TR"
fi

# Qt plugins: Qt looks in <exe dir>\<category>
PLUG="$P/share/qt6/plugins"
[ -d "$PLUG" ] || PLUG="$P/lib/qt6/plugins"
for f in platforms/qwindows.dll styles/qwindowsvistastyle.dll \
         printsupport/windowsprintersupport.dll; do
    if [ -f "$PLUG/$f" ]; then
        mkdir -p "$DIST/$(dirname "$f")"; cp "$PLUG/$f" "$DIST/$f"
    else
        echo "warning: no $PLUG/$f"
    fi
done
mkdir -p "$DIST/imageformats"
cp "$PLUG"/imageformats/q{gif,ico,jpeg}.dll "$DIST/imageformats/" 2>/dev/null || true

# TLS backends: Qt6 loads these as plugins (schannel preferred on Windows,
# openssl if present). Without them QSslSocket::supportsSsl() is false and
# every HTTPS download fails with "TLS initialization failed".
if [ -d "$PLUG/tls" ]; then
    mkdir -p "$DIST/tls"
    cp "$PLUG"/tls/*.dll "$DIST/tls/" 2>/dev/null || true
    echo "== TLS plugins bundled:"
    ls -1 "$DIST/tls" 2>/dev/null | sed 's/^/   /' || true
else
    echo "warning: no $PLUG/tls (HTTPS will fail)"
fi

[ -f "$DIST/platforms/qwindows.dll" ] || { echo "qwindows.dll is required"; exit 1; }

# HTTPS (DWD, NOAA, ECMWF downloads): Qt 5 either links OpenSSL or loads it
# at run time by a fixed DLL name, which the ldd sweep would not see.
NETDLL="$P/bin/Qt6Network.dll"
echo "== Qt6Network.dll imports:"
objdump -p "$NETDLL" | awk '/DLL Name/ {print "   " $3}'
echo "== OpenSSL names in Qt6Network.dll (loaded at run time if not imported):"
# strings may be absent or Qt6 may use Schannel (no OpenSSL names); tolerate both
if command -v strings >/dev/null 2>&1; then
  strings -n 6 "$NETDLL" 2>/dev/null | grep -iE '^lib(ssl|crypto)|ssleay|libeay' | sort -u | sed 's/^/   /' || true
  for n in $(strings -n 6 "$NETDLL" 2>/dev/null | grep -iE '^lib(ssl|crypto)-[0-9]' | sort -u || true); do
      if [ -f "$P/bin/$n.dll" ]; then
          cp -n "$P/bin/$n.dll" "$DIST/"
          echo "   bundled $n.dll"
      else
          echo "   note: Qt6Network references $n.dll but it is not in $P/bin (using system TLS?)"
      fi
  done
else
  echo "   (strings not available)"
fi

# DLLs from the MSYS2 prefix, transitively, from the import tables
# (objdump -p). Not ldd: ldd starts the program to see what it loads, and
# on the ARM64 runner, where MSYS2's own tools run under x64 emulation, it
# can hang. Imports that are not in $P/bin are Windows' own.
imports() { objdump -p "$1" 2>/dev/null | awk '/DLL Name:/ {print $3}'; }
for pass in 1 2 3 4 5 6 7 8; do
    new=0
    for name in $(find "$DIST" \( -iname '*.exe' -o -iname '*.dll' \) \
                  | while read -r f; do imports "$f"; done | sort -uf); do
        [ -f "$DIST/$name" ] && continue
        if [ -f "$P/bin/$name" ]; then cp "$P/bin/$name" "$DIST/"; new=1; fi
    done
    [ "$new" -eq 0 ] && break
done

echo "== bundle:"; find "$DIST" -maxdepth 2 -iname '*.dll' | sed "s|$DIST/||" | sort | tr '\n' ' '; echo
(cd "$OUT" && rm -f "$NAME.zip" && zip -qr "$NAME.zip" "$NAME")
ls -l "$OUT/$NAME.zip"
