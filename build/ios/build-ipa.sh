#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
work="$root/work/ios-arm64"
deps="$work/deps-ios"
prefix="$deps/ios/device"
src="$deps/src"
output="$root/dist/MazeOfGalious-0.63-ios-arm64-zh.ipa"

sdk=${IPHONEOS_SDK_PATH:-}
if [[ -z "$sdk" ]]; then
    sdk=$(xcrun --sdk iphoneos --show-sdk-path 2>/dev/null || true)
fi
if [[ -z "$sdk" || ! -f "$sdk/SDKSettings.plist" && ! -f "$sdk/SDKSettings.json" ]]; then
    echo 'iPhoneOS SDK not found. Set IPHONEOS_SDK_PATH or select a full Xcode installation.' >&2
    exit 1
fi
sdk=$(cd "$sdk" && pwd -P)

mkdir -p "$src" "$root/dist"

fetch() {
    local name=$1 repo=$2 revision=$3
    local checkout="$src/$name"
    if [[ -d "$checkout/.git" ]] && [[ $(git -C "$checkout" rev-parse HEAD) == "$revision" ]]; then
        return
    fi
    if [[ ! -d "$checkout/.git" ]]; then
        git init -q "$checkout"
    fi
    git -C "$checkout" fetch -q --depth 1 "https://github.com/$repo.git" "$revision"
    git -C "$checkout" checkout -q --detach FETCH_HEAD
}

fetch SDL2 libsdl-org/SDL 5d249570393f7a37e037abf22cd6012a4cc56a71
fetch sdl12-compat libsdl-org/sdl12-compat e5fdbd3fe054f19ffe410275435e38ad17ac2bee
fetch SDL_image libsdl-org/SDL_image 2ffb2e3e1eba037897164e3ac6c67570d8bccd79
fetch SDL_mixer libsdl-org/SDL_mixer 16407659fd7a3af53171d6561fd7681593591509
fetch SDL_sound icculus/SDL_sound 756519dd014b6513a1fa27dcdcbd44d6011d2971
fetch ogg xiph/ogg be05b13e98b048f0b5a0f5fa8ce514d56db5f822
fetch vorbis xiph/vorbis 0657aee69dec8508a0011f47f3b69d7538e9d262

toolchain=(
    -DCMAKE_SYSTEM_NAME=iOS
    "-DCMAKE_OSX_SYSROOT=$sdk"
    -DCMAKE_OSX_ARCHITECTURES=arm64
    -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5
)

build_library() {
    local name=$1
    shift
    cmake -S "$src/$name" -B "$work/$name" -G 'Unix Makefiles' "${toolchain[@]}" \
        "-DCMAKE_INSTALL_PREFIX=$prefix" -DCMAKE_INSTALL_LIBDIR=lib "$@"
    cmake --build "$work/$name" --parallel
    cmake --install "$work/$name"
}

build_library ogg -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF
build_library vorbis -DBUILD_SHARED_LIBS=OFF \
    "-DOGG_INCLUDE_DIR=$prefix/include" "-DOGG_LIBRARY=$prefix/lib/libogg.a"
build_library SDL2 -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF

cmake -S "$root" -B "$work/game" -G 'Unix Makefiles' "${toolchain[@]}" \
    -DMOG_IOS=ON -DMOG_IOS_SDK=device "-DMOG_IOS_DEPS_ROOT=$deps"
cmake --build "$work/game" --parallel

app="$work/Payload/Maze of Galious.app"
rm -rf "$work/Payload"
mkdir -p "$work/Payload"
ditto --norsrc "$work/game/Maze of Galious.app" "$app"
for asset_dir in graphics rooms sound; do
    ditto --norsrc "$root/$asset_dir" "$app/$asset_dir"
done
ditto --norsrc "$prefix/lib/libSDL2-2.0.0.dylib" "$app/libSDL2-2.0.0.dylib"
plutil -lint "$app/Info.plist"
otool -L "$app/Maze of Galious" | grep -F '@rpath/libSDL2-2.0.0.dylib'
for binary in "$app/Maze of Galious" "$app/libSDL2-2.0.0.dylib"; do
    xcrun lipo "$binary" -verify_arch arm64
    xcrun vtool -show-build "$binary" | grep -E 'platform[[:space:]]+IOS$'
done

ditto -c -k --norsrc --keepParent "$work/Payload" "$output"
unzip -tq "$output"
(
    cd "$root/dist"
    shasum -a 256 "$(basename "$output")" > "$(basename "$output").sha256"
)
printf 'IPA: %s\n' "$output"
