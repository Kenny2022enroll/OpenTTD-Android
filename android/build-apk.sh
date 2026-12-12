#!/usr/bin/env bash
# Build an experimental OpenTTD Android APK.
#
# Required environment:
#   ANDROID_HOME or ANDROID_SDK_ROOT pointing at an SDK with NDK 28.2.13676358
#   JAVA_HOME pointing at JDK 17
#
# Optional:
#   OPENTTD_ANDROID_ABI=arm64-v8a|x86_64|both (default: arm64-v8a)
#   SDL3_SOURCE_DIR=/path/to/SDL (default: ../../SDL next to this repository)
#   FREETYPE_SOURCE_DIR=/path/to/freetype (optional; default: ../../freetype)
#   HOST_BUILD_DIR=/path/to/host-tools (default: ../build-host)
set -euo pipefail

ANDROID_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_DIR="$(cd "${ANDROID_DIR}/.." && pwd)"
WORKSPACE_DIR="$(cd "${SOURCE_DIR}/.." && pwd)"
ABI="${OPENTTD_ANDROID_ABI:-arm64-v8a}"
SDL3_SOURCE_DIR="${SDL3_SOURCE_DIR:-${WORKSPACE_DIR}/SDL}"
FREETYPE_SOURCE_DIR="${FREETYPE_SOURCE_DIR:-${WORKSPACE_DIR}/freetype}"
HOST_BUILD_DIR="${HOST_BUILD_DIR:-${WORKSPACE_DIR}/build-host}"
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
if command -v git >/dev/null 2>&1 && git -C "${SOURCE_DIR}" rev-parse --git-dir >/dev/null 2>&1; then
    if ! git -C "${SOURCE_DIR}" diff --quiet HEAD -- 2>/dev/null; then
        echo "WARNING: ${SOURCE_DIR} has uncommitted changes." >&2
        echo "         This build reports a modified revision and cannot join servers" >&2
        echo "         built from clean source." >&2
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

    local build_dir="${WORKSPACE_DIR}/${build_name}"
    cmake -S "${SOURCE_DIR}" -B "${build_dir}" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="${CMAKE_TOOLCHAIN}" \
        -DANDROID_ABI="${android_abi}" \
        -DANDROID_PLATFORM=android-24 \
        -DANDROID_STL=c++_static \
        -DHOST_BINARY_DIR="${HOST_BUILD_DIR}" \
        -DANDROID_SDL_SOURCE_DIR="${SDL3_SOURCE_DIR}" \
        -DANDROID_FREETYPE_SOURCE_DIR="${FREETYPE_SOURCE_DIR}" \
        -DCMAKE_BUILD_TYPE=Release \
        -DOPTION_USE_ASSERTS=OFF \
        -DOPTION_INSTALL_FHS=OFF
    cmake --build "${build_dir}" --target openttd -j"${BUILD_JOBS:-2}"

    local jni_dir="${ANDROID_DIR}/app/src/main/jniLibs/${android_abi}"
    mkdir -p "${jni_dir}"
    "${STRIP}" --strip-debug -o "${jni_dir}/libmain.so" "${build_dir}/libmain.so"
    "${STRIP}" --strip-debug -o "${jni_dir}/libSDL3.so" "${build_dir}/sdl3/libSDL3.so"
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
