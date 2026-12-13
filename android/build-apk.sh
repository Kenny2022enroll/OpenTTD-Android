#!/usr/bin/env bash
# Build an experimental OpenTTD Android APK.
#
# Required environment:
#   ANDROID_HOME or ANDROID_SDK_ROOT pointing at an SDK with NDK 28.2.13676358
#   JAVA_HOME pointing at JDK 17
#
# Optional:
#   OPENTTD_ANDROID_ABI=arm64-v8a|x86_64|both (default: arm64-v8a)
#   SDL2_SOURCE_DIR=/path/to/SDL2 (default: ../../SDL2 next to this repository)
#   FREETYPE_SOURCE_DIR=/path/to/freetype (optional; default: ../../freetype)
#   LIBLZMA_SOURCE_DIR=/path/to/xz (optional; needed to load network maps from
#     servers that compress them with lzma)
#   OPENTTD_REVISION_OVERRIDE=15.3 (match official desktop servers)
#   HOST_BUILD_DIR=/path/to/host-tools (default: ../build-host-15)
set -euo pipefail

ANDROID_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_DIR="$(cd "${ANDROID_DIR}/.." && pwd)"
WORKSPACE_DIR="$(cd "${SOURCE_DIR}/.." && pwd)"
ABI="${OPENTTD_ANDROID_ABI:-arm64-v8a}"
SDL2_SOURCE_DIR="${SDL2_SOURCE_DIR:-${WORKSPACE_DIR}/SDL2}"
FREETYPE_SOURCE_DIR="${FREETYPE_SOURCE_DIR:-${WORKSPACE_DIR}/freetype}"
LIBLZMA_SOURCE_DIR="${LIBLZMA_SOURCE_DIR:-${WORKSPACE_DIR}/xz}"
REVISION_OVERRIDE="${OPENTTD_REVISION_OVERRIDE:-15.3}"
HOST_BUILD_DIR="${HOST_BUILD_DIR:-${WORKSPACE_DIR}/build-host-15}"
SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-/opt/android-sdk}}"
NDK="${SDK}/ndk/28.2.13676358"
CMAKE_TOOLCHAIN="${NDK}/build/cmake/android.toolchain.cmake"
STRIP="${NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"

if [[ ! -f "${CMAKE_TOOLCHAIN}" ]]; then
    echo "Android NDK not found at ${NDK}" >&2
    exit 1
fi

# OpenTTD refuses network games unless both sides report the same revision, and a
# dirty working tree adds a "modified" marker to the revision. Warning about it
# here saves a lot of confusion when testing multiplayer against a Mac or PC.
if [[ -z "${OPENTTD_REVISION_OVERRIDE:-}" ]] && command -v git >/dev/null 2>&1 && git -C "${SOURCE_DIR}" rev-parse --git-dir >/dev/null 2>&1; then
    if ! git -C "${SOURCE_DIR}" diff --quiet HEAD -- 2>/dev/null; then
        echo "WARNING: ${SOURCE_DIR} has uncommitted changes." >&2
        echo "         This build reports a modified revision and cannot join servers" >&2
        echo "         built from clean source. The default 15.3 override avoids this." >&2
    fi
fi

if [[ ! -x "${HOST_BUILD_DIR}/strgen" && ! -x "${HOST_BUILD_DIR}/src/strgen/strgen" ]]; then
    cmake -S "${SOURCE_DIR}" -B "${HOST_BUILD_DIR}" -G Ninja \
        -DOPTION_TOOLS_ONLY=ON -DCMAKE_BUILD_TYPE=Release
    cmake --build "${HOST_BUILD_DIR}" -j"${BUILD_JOBS:-2}"
fi

build_abi() {
    local android_abi="$1"
    local build_name
    case "${android_abi}" in
        arm64-v8a) build_name=build-android-arm64 ;;
        x86_64) build_name=build-android-x86_64 ;;
        *) echo "Unsupported ABI: ${android_abi}" >&2; return 1 ;;
    esac

    local build_dir="${WORKSPACE_DIR}/${build_name}-15"

    # Network games send the map as a savegame, and servers pick the best
    # available compression for that. Desktop builds have liblzma, so without it
    # the client cannot load their maps. Build a static liblzma for Android.
    local lzma_args=()
    if [[ -n "${LIBLZMA_SOURCE_DIR:-}" && -f "${LIBLZMA_SOURCE_DIR}/CMakeLists.txt" ]]; then
        local lzma_build="${build_dir}-liblzma"
        cmake -S "${LIBLZMA_SOURCE_DIR}" -B "${lzma_build}" -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE="${CMAKE_TOOLCHAIN}" \
            -DANDROID_ABI="${android_abi}" \
            -DANDROID_PLATFORM=android-24 \
            -DANDROID_STL=c++_static \
            -DCMAKE_BUILD_TYPE=Release \
            -DBUILD_SHARED_LIBS=OFF \
            -DBUILD_TESTING=OFF
        cmake --build "${lzma_build}" --target liblzma -j"${BUILD_JOBS:-2}"
        lzma_args+=(
            "-DLIBLZMA_INCLUDE_DIR=${LIBLZMA_SOURCE_DIR}/src/liblzma/api"
            "-DLIBLZMA_LIBRARY=${lzma_build}/liblzma.a"
        )
    else
        echo "WARNING: LIBLZMA_SOURCE_DIR not set; network games with servers that" >&2
        echo "         compress maps with lzma will fail to load." >&2
    fi

    cmake -S "${SOURCE_DIR}" -B "${build_dir}" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="${CMAKE_TOOLCHAIN}" \
        -DANDROID_ABI="${android_abi}" \
        -DANDROID_PLATFORM=android-24 \
        -DANDROID_STL=c++_static \
        -DHOST_BINARY_DIR="${HOST_BUILD_DIR}" \
        -DANDROID_SDL2_SOURCE_DIR="${SDL2_SOURCE_DIR}" \
        -DOPENTTD_REVISION_OVERRIDE="${REVISION_OVERRIDE}" \
        -DANDROID_FREETYPE_SOURCE_DIR="${FREETYPE_SOURCE_DIR}" \
        -DCMAKE_BUILD_TYPE=Release \
        -DOPTION_USE_ASSERTS=OFF \
        -DOPTION_INSTALL_FHS=OFF \
        "${lzma_args[@]}"
    cmake --build "${build_dir}" --target openttd -j"${BUILD_JOBS:-2}"

    local jni_dir="${ANDROID_DIR}/app/src/main/jniLibs/${android_abi}"
    mkdir -p "${jni_dir}"
    "${STRIP}" --strip-debug -o "${jni_dir}/libmain.so" "${build_dir}/libmain.so"
    "${STRIP}" --strip-debug -o "${jni_dir}/libSDL2.so" "${build_dir}/sdl2/libSDL2.so"
    echo "Built ${android_abi} -> ${jni_dir}"
}

case "${ABI}" in
    both|arm64-v8a|x86_64) ;;
    *) echo "Unknown OPENTTD_ANDROID_ABI=${ABI}" >&2; exit 1 ;;
esac

if [[ "${SKIP_NATIVE_BUILD:-0}" != "1" ]]; then
    case "${ABI}" in
        both) build_abi arm64-v8a; build_abi x86_64 ;;
        arm64-v8a|x86_64) build_abi "${ABI}" ;;
    esac
fi

cd "${ANDROID_DIR}"
if command -v gradle >/dev/null 2>&1; then
    GRADLE_CMD=(gradle)
else
    GRADLE_CMD=(./gradlew)
fi
"${GRADLE_CMD[@]}" :app:assembleDebug \
    -PopenttdAbi="${ABI}" --no-daemon

echo "APK: ${ANDROID_DIR}/app/build/outputs/apk/debug/app-debug.apk"
