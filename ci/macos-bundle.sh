#!/usr/bin/env bash
# Makes the built XyGrib.app self-contained and packs it into a .dmg.
#
#   ci/macos-bundle.sh <build dir> <output dir>
#
# - data goes to XyGrib.app/Contents/Resources/data (Settings.cpp looks
#   there), the icon next to it;
# - macdeployqt copies the Qt frameworks and plugins and the other Homebrew
#   libraries, then a sweep catches what it misses (libraries pulled in by
#   other libraries) until nothing points into Homebrew;
# - the bundle is signed ad hoc: arm64 macOS does not run a binary whose
#   signature no longer matches, and rewriting install names breaks it.
# The script fails if anything in the bundle still loads from Homebrew.
set -euo pipefail

BUILD=$(cd "$1" && pwd)
OUT=$(mkdir -p "$2" && cd "$2" && pwd)
SRC=$(cd "$(dirname "$0")/.." && pwd)
ARCH=$(uname -m)
VERSION=$(awk -F'[ )]' '/^set\(VERSION_(MAJOR|MINOR|PATCH) /{printf "%s%s", s, $2; s="."}' \
          "$SRC/CMakeLists.txt")
BREW=$(brew --prefix)
QT=$(brew --prefix qt@6)

STAGE=$(mktemp -d)
APP="$STAGE/XyGrib.app"
cp -R "$BUILD/src/XyGrib.app" "$APP"

RES="$APP/Contents/Resources"
mkdir -p "$RES"
cp -R "$SRC/data" "$RES/data"
# Qt's own translations (file dialog, message box buttons) for XyGrib's
# languages; Util::loadQtTranslation looks in Contents/Resources/translations
mkdir -p "$RES/translations"
for l in fr fi de ru pl pt pt_BR es it nl cs ar he zh_CN; do
    cp "$QT"/share/qt/translations/qt_$l.qm "$QT"/share/qt/translations/qtbase_$l.qm \
       "$RES/translations/" 2>/dev/null || true
done
echo "== Qt translations bundled: $(ls "$RES/translations" | wc -l) files"
find "$RES/data" \( -name CMakeLists.txt -o -name '*.ts' -o -name Thumbs.db \) -delete
cp "$SRC/data/img/xyGrib.icns" "$RES/"

# macdeployqt aborts on optional plugins (virtualkeyboard) and some
# Homebrew transitive libs it cannot resolve. The sweep below already
# copies anything that is still missing, and the final check fails the
# build if a reference does not resolve inside the bundle.
"$QT/bin/macdeployqt" "$APP" -verbose=1 || true

# Plugins XyGrib never loads. macdeployqt copies every plugin in the
# Qt plugins directory; some of them (svg icon engine, pdf viewer,
# virtual keyboard) pull in frameworks that Homebrew's qt@6 meta
# package does not install, and then the rpath check fails.
rm -rf "$APP/Contents/PlugIns/virtualkeyboard"        "$APP/Contents/PlugIns/platforminputcontexts"        "$APP/Contents/PlugIns/iconengines"        "$APP/Contents/PlugIns/pdf"        "$APP/Contents/PlugIns/imageformats/libqsvg.dylib"        "$APP/Contents/PlugIns/imageformats/libqpdf.dylib"

# Libraries macdeployqt leaves out: references that still point into
# Homebrew, and relative ones (@rpath/..., @loader_path/...) to non-Qt
# libraries it did not copy (e.g. libwebp -> @rpath/libsharpyuv.0.dylib).
# Copy each into Frameworks and repoint; repeat, since a copied library may
# need others.
FW="$APP/Contents/Frameworks"
mkdir -p "$FW"
find_in_brew() {     # basename -> a file in Homebrew, or nothing
    for c in "$BREW/lib/$1" "$BREW"/opt/*/lib/"$1"; do
        [ -f "$c" ] && { echo "$c"; return; }
    done
}
for pass in 1 2 3 4 5 6; do
    moved=0
    while IFS= read -r -d '' f; do
        file "$f" | grep -q 'Mach-O' || continue
        own=$(otool -D "$f" | sed -n 2p)
        for d in $(otool -L "$f" | awk 'NR>1 {print $1}'); do
            [ "$d" = "$own" ] && continue
            case "$d" in
                *.framework/*) continue ;;                 # Qt: macdeployqt's job
                "$BREW"/*|/usr/local/*) src="$d" ;;
                @rpath/*|@loader_path/*)
                    src=""
                    if [ ! -f "$FW/$(basename "$d")" ]; then
                        src=$(find_in_brew "$(basename "$d")")
                        [ -n "$src" ] || continue         # left to the final check
                    fi ;;
                *) continue ;;                            # @executable_path/..., system
            esac
            base=$(basename "$d")
            if [ ! -f "$FW/$base" ]; then
                cp "$src" "$FW/$base"
                chmod u+w "$FW/$base"
                install_name_tool -id "@executable_path/../Frameworks/$base" "$FW/$base"
            fi
            install_name_tool -change "$d" "@executable_path/../Frameworks/$base" "$f"
            echo "  pass $pass: $d in $(basename "$f")"
            moved=1
        done
    done < <(find "$APP" -type f -print0)
    [ "$moved" -eq 0 ] && break
done

# A library's own install name (its id) may still say Homebrew: it is not
# used for loading, but set it to where the library now is.
while IFS= read -r -d '' f; do
    file "$f" | grep -q 'Mach-O.*dynamically linked shared library' || continue
    own=$(otool -D "$f" | sed -n 2p)
    case "$own" in "$BREW"/*|/usr/local/*)
        install_name_tool -id "@executable_path/../${f#"$APP"/Contents/}" "$f" ;;
    esac
done < <(find "$APP" -type f -print0)

codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"

# Every reference of every binary must resolve to a file in the bundle (or
# to macOS itself), and nothing may load from Homebrew.
bad=""
while IFS= read -r -d '' f; do
    file "$f" | grep -q 'Mach-O' || continue
    own=$(otool -D "$f" | sed -n 2p)
    dir=$(dirname "$f")
    for d in $(otool -L "$f" | awk 'NR>1 {print $1}'); do
        [ "$d" = "$own" ] && continue
        case "$d" in
            /System/*|/usr/lib/*) continue ;;
            @executable_path/*) t="$APP/Contents/MacOS/${d#@executable_path/}" ;;
            @loader_path/*)     t="$dir/${d#@loader_path/}" ;;
            @rpath/*)           t="$FW/${d#@rpath/}" ;;
            *)                  t="$d" ;;
        esac
        case "$t" in "$APP"/*) [ -e "$t" ] && continue ;; esac
        bad="$bad
  $(basename "$f") -> $d"
    done
done < <(find "$APP" -type f -print0)
if [ -n "$bad" ]; then
    echo "references that do not resolve inside the bundle:$bad"; exit 1
fi
echo "all library references resolve inside the bundle"

DMG="$OUT/XyGrib-$VERSION-macos-$ARCH.dmg"
ln -s /Applications "$STAGE/Applications"
hdiutil create -volname "XyGrib $VERSION" -srcfolder "$STAGE" -ov -format UDZO "$DMG"
rm -rf "$OUT/XyGrib.app" && cp -R "$APP" "$OUT/XyGrib.app"     # for the smoke test
ls -l "$DMG"
