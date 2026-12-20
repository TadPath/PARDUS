#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT_DIR"

BUILD_DIR="$ROOT_DIR/build_macos"
APP_DIR="$BUILD_DIR/PARDUS.app"
CONTENTS="$APP_DIR/Contents"
MACOS_BIN="$CONTENTS/MacOS"
FRAMEWORKS="$CONTENTS/Frameworks"
RESOURCES="$CONTENTS/Resources"
DMG_STAGING="$BUILD_DIR/dmg_staging"
DMG_OUT="$BUILD_DIR/PARDUS-macOS.dmg"

rm -rf "$BUILD_DIR"
mkdir -p "$MACOS_BIN" "$FRAMEWORKS" "$RESOURCES" "$DMG_STAGING"

echo "==> 1. Compiling PARDUS binaries for macOS..."
GTK_CFLAGS=$(pkg-config --cflags gtk4)
GTK_LIBS=$(pkg-config --libs gtk4)
MEDIA_CFLAGS=$(pkg-config --cflags gtk4 libpng libjpeg fontconfig)
MEDIA_LIBS=$(pkg-config --libs gtk4 libpng libjpeg fontconfig)
ZMQ_CFLAGS=$(pkg-config --cflags libzmq libsodium)
ZMQ_LIBS=$(pkg-config --libs libzmq libsodium)

cc -O2 $GTK_CFLAGS $ZMQ_CFLAGS -Wall -Wno-format-truncation \
   resources.c pardclient.c -o "$MACOS_BIN/pardclient" \
   $GTK_LIBS $ZMQ_LIBS -lm -lpng -ljpeg -lfontconfig \
   -framework AudioToolbox -framework CoreFoundation

cc -O2 -w $GTK_CFLAGS $ZMQ_CFLAGS \
   resources.c pcs-cli.c -o "$MACOS_BIN/pcs-cli" \
   $GTK_LIBS $ZMQ_LIBS -lm -lpng -ljpeg -lfontconfig \
   -framework AudioToolbox -framework CoreFoundation

clang -std=gnu2x -O2 -Wall $ZMQ_CFLAGS \
   pardserver.c -o "$MACOS_BIN/pardserver" \
   $ZMQ_LIBS -lm

clang -std=gnu2x -x objective-c -fobjc-arc -O2 -Wall $MEDIA_CFLAGS \
   pardcap.c -o "$MACOS_BIN/pardcap" \
   $MEDIA_LIBS -lm \
   -framework Foundation -framework AVFoundation -framework CoreMedia \
   -framework CoreVideo -framework IOKit -framework CoreFoundation -framework AudioToolbox

clang -O2 -Wall \
   aperta.c -o "$MACOS_BIN/aperta"

echo "==> 2. Generating pardus.icns and dove.icns..."
make_icns() {
    local src_png="$1"
    local out_icns="$2"
    local iconset="$BUILD_DIR/tmp.iconset"
    rm -rf "$iconset"
    mkdir -p "$iconset"
    for sz in 16 32 128 256 512; do
        sips -z $sz $sz "$src_png" --out "$iconset/icon_${sz}x${sz}.png" >/dev/null
        dbl=$((sz * 2))
        sips -z $dbl $dbl "$src_png" --out "$iconset/icon_${sz}x${sz}@2x.png" >/dev/null
    done
    iconutil -c icns "$iconset" -o "$out_icns"
    rm -rf "$iconset"
}

[ -f "pardclient.png" ] && make_icns "pardclient.png" "$RESOURCES/pardus.icns"
[ -f "dove.png" ]       && make_icns "dove.png"       "$RESOURCES/dove.icns"

# Either copy your pre-built pcs-file.icns OR generate it from pcs_icon_1024.png:
if [ -f "pcs-file.icns" ]; then
    cp "pcs-file.icns" "$RESOURCES/pcs-file.icns"
elif [ -f "pcs_icon_1024.png" ]; then
    make_icns "pcs_icon_1024.png" "$RESOURCES/pcs-file.icns"
fi


echo "==> 3. Bundling Homebrew shared libraries (.dylib) into Contents/Frameworks..."
BREW_PREFIX="$(brew --prefix)"
BREW_LIB="$BREW_PREFIX/lib"

for bin in pardclient pcs-cli pardserver pardcap; do
    dylibbundler -od -b \
        -s "$BREW_LIB" \
        -x "$MACOS_BIN/$bin" \
        -d "$FRAMEWORKS" \
        -p "@executable_path/../Frameworks" </dev/null
done

echo "==> 4. Bundling GTK 4 GSettings schemas and GdkPixbuf loaders..."
PIXBUF_VER=$(pkg-config --variable=gdk_pixbuf_binary_version gdk-pixbuf-2.0)

mkdir -p "$RESOURCES/share/glib-2.0/schemas"
if [ -d "$BREW_PREFIX/share/glib-2.0/schemas" ]; then
    cp -RL "$BREW_PREFIX/share/glib-2.0/schemas/"* "$RESOURCES/share/glib-2.0/schemas/" || true
    glib-compile-schemas "$RESOURCES/share/glib-2.0/schemas" || true
fi

mkdir -p "$RESOURCES/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders"
if [ -d "$BREW_PREFIX/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders" ]; then
    # 1. Generate loaders.cache while loaders still point to Homebrew paths
    gdk-pixbuf-query-loaders > "$RESOURCES/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders.cache"

    # 2. Copy loaders and make them writable so dylibbundler can rewrite paths
    cp -L "$BREW_PREFIX/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders/"*.so "$RESOURCES/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders/"
    chmod -R u+w "$RESOURCES/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders"

    for loader in "$RESOURCES/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders/"*.so; do
        dylibbundler -of -od -cd -b \
            -s "$BREW_LIB" \
            -x "$loader" \
            -d "$FRAMEWORKS" \
            -p "@executable_path/../Frameworks" </dev/null || true
        install_name_tool -delete_rpath "@executable_path/../Frameworks/" "$loader" 2>/dev/null || true
    done

    for extra in "$BREW_LIB"/librsvg-2*.dylib "$BREW_LIB"/libtiff*.dylib; do
        if [ -f "$extra" ]; then
            cp -nL "$extra" "$FRAMEWORKS/" || true
            chmod -R u+w "$FRAMEWORKS"
            dylibbundler -of -od -cd -b \
                -s "$BREW_LIB" \
                -x "$FRAMEWORKS/$(basename "$extra")" \
                -d "$FRAMEWORKS" \
                -p "@executable_path/../Frameworks" </dev/null || true
        fi
    done

    # 3. Rewrite loader directory paths in loaders.cache to relative bundle paths
    ORIG_LOADER_DIR="$(dirname "$(grep -m1 '\.so"' "$RESOURCES/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders.cache" | tr -d '"')")"
    sed -i '' "s|$ORIG_LOADER_DIR|@executable_path/../Resources/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders|g" \
        "$RESOURCES/lib/gdk-pixbuf-2.0/$PIXBUF_VER/loaders.cache"
fi



echo "==> 5. Copying Manuals, AI Guides, PCS Samples, and Default Configs..."
cp "$ROOT_DIR/macos/Info.plist" "$CONTENTS/Info.plist"
printf "APPL????" > "$CONTENTS/PkgInfo"

[ -d "AI" ]           && cp -R "AI" "$RESOURCES/"
[ -d "PCS" ]          && cp -R "PCS" "$RESOURCES/"
[ -d "User_Manuals" ] && cp -R "User_Manuals" "$RESOURCES/"
for cfg in pardserver.config pardusers.txt server_identity.key pcscli.cfg; do
    [ -f "$cfg" ] && cp "$cfg" "$RESOURCES/"
done

echo "==> 6. Creating PARDUSLauncher wrapper (GUI + .dove Finder double-click)..."
printf '%s\n' \
  '#!/usr/bin/env bash' \
  'DIR="$(cd "$(dirname "$0")" && pwd)"' \
  'RES="$(cd "$DIR/../Resources" && pwd)"' \
  '' \
  'export XDG_DATA_DIRS="$RES/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"' \
  'export GSETTINGS_SCHEMA_DIR="$RES/share/glib-2.0/schemas"' \
  'export GDK_PIXBUF_MODULE_FILE="$RES/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache"' \
  '' \
  'USER_CFG_DIR="$HOME/Library/Application Support/pardus"' \
  'mkdir -p "$USER_CFG_DIR"' \
  'for cfg in pardserver.config pardusers.txt server_identity.key pcscli.cfg; do' \
  '    if [ -f "$RES/$cfg" ] && [ ! -f "$USER_CFG_DIR/$cfg" ]; then' \
  '        cp "$RES/$cfg" "$USER_CFG_DIR/$cfg"' \
  '    fi' \
  'done' \
  '' \
  'if [ $# -gt 0 ] && [[ "$1" == *.dove ]]; then' \
  '    DOVE_FILE="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"' \
  '    osascript -e "tell application \"Terminal\"" -e "activate" -e "do script \"'\''$DIR/pcs-cli'\'' '\''$DOVE_FILE'\''\"" -e "end tell"' \
  '    exit 0' \
  'fi' \
  '' \
  'cd "$HOME"' \
  'exec "$DIR/pardclient" "$@"' \
  > "$MACOS_BIN/PARDUSLauncher"
chmod +x "$MACOS_BIN/PARDUSLauncher"


echo "==> 7. Ad-hoc signing PARDUS.app and building PARDUS-macOS.dmg..."
codesign --force --deep --sign - "$APP_DIR"

cp -R "$APP_DIR" "$DMG_STAGING/"
ln -s /Applications "$DMG_STAGING/Applications"
hdiutil create -volname "PARDUS" \
    -srcfolder "$DMG_STAGING" \
    -ov -format UDZO \
    "$DMG_OUT"

echo "==> Done! Bundle ready at: $DMG_OUT"
