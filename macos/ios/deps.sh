#!/bin/zsh
# deps.sh [WORK]
# Builds the iPhone's libraries, static and arm64, into WORK/prefix (default build/ios-deps),
# or with SDK=iphonesimulator the Simulator's into WORK/prefix-sim, or with SDK=macosx the Mac's (default WORK
# build/macos-deps, for macOS 11 and later, FFmpeg and OpenAL Soft as dylibs for the app to bundle under the LGPL;
# ARCH=x86_64 builds the Intel Mac's into WORK/prefix-x86_64, with FFmpeg's x86 assembly if NASM is installed):
#   SDL3 3.4.22, libogg 1.3.6, libvorbis 1.3.7, and FFmpeg 9.1 with only what Mafia's
#   movies need (Bink and AVI with Indeo, MS ADPCM and PCM audio) plus swscale and swresample,
#   and OpenAL Soft 1.25.2 (the game's sound and its EAX reverb) on Core Audio.
# The device's are for iOS 12 and later, with LLVM's libc++ 22.1.6 as a static library for the app: iOS 12's own has no
# std::filesystem, and the SDK's headers don't say so.
# Needs Xcode, CMake, Ninja and curl.
set -euo pipefail
here=${0:A:h:h:h}
sdkname=${SDK:-iphoneos}
if [[ $sdkname == macosx ]]; then w=${1:-$here/build/macos-deps}; else w=${1:-$here/build/ios-deps}; fi
src=$w/src
mac= device= system=(-DCMAKE_SYSTEM_NAME=iOS) target=15.0 arch=arm64 ffarch=aarch64 asm=
if [[ $sdkname == macosx ]]; then
  mac=1 system=() target=11.0
  prefix=$w/prefix tag= minflag=-mmacosx-version-min=11.0
  if [[ ${ARCH:-arm64} == x86_64 ]]; then
    arch=x86_64 ffarch=x86_64 prefix=$w/prefix-x86_64 tag=-x86_64
    command -v nasm > /dev/null || asm=--disable-x86asm  # FFmpeg's x86 assembly needs NASM (brew install nasm)
  fi
elif [[ $sdkname == iphonesimulator ]]; then
  prefix=$w/prefix-sim tag=-sim minflag=-mios-simulator-version-min=15.0
else
  device=1 target=12.0
  prefix=$w/prefix tag= minflag=-miphoneos-version-min=$target
  # Libraries from before this script built libc++ are for iOS 15: all anew
  [[ -f $prefix/lib/libc++.a ]] || rm -rf $prefix $w/build-{sdl3,ogg,vorbis,openal,ffmpeg}
fi
mkdir -p $src
cd $src
fetch() { [[ -d $2 ]] || curl -fsSL $1 | tar x${3:-z}; }
fetch https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz SDL3-3.4.22
fetch https://downloads.xiph.org/releases/ogg/libogg-1.3.6.tar.gz libogg-1.3.6
fetch https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.gz libvorbis-1.3.7
fetch https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz ffmpeg-9.1 J
fetch https://openal-soft.org/openal-releases/openal-soft-1.25.2.tar.bz2 openal-soft-1.25.2 j
# Its fallback aligned operator new, meant for macOS before 10.13, also passes the version test on iOS, where it
# replaces the system's for the whole app and fails for alignments below a pointer's (the reverb effect's)
sed -i '' 's/^#if defined(MAC_OS_X_VERSION_MIN_REQUIRED) && MAC_OS_X_VERSION_MIN_REQUIRED < 101300$/#if 0  \/\/ deps.sh: not on iOS/' \
  openal-soft-1.25.2/common/almalloc.cpp

if [[ -n $device && ! -d llvm-project-22.1.6.src ]]; then
  curl -fsSL https://github.com/llvm/llvm-project/releases/download/llvmorg-22.1.6/llvm-project-22.1.6.src.tar.xz |
    tar xJ --include '*/libcxx/*' --include '*/libcxxabi/*' --include '*/runtimes/*' --include '*/cmake/*' \
      --include '*/libc/*' --exclude '*/test/*' --exclude '*/llvm/lib/*'
fi
# The system's libc++abi, which stays in use, has it from iOS 18
[[ -z $device ]] || sed -i '' 's/^\(#define _LIBCPP_AVAILABILITY_HAS_INIT_PRIMARY_EXCEPTION\) .*/\1 0/' \
  llvm-project-22.1.6.src/libcxx/include/__configuration/availability.h

sdk=$(xcrun --sdk $sdkname --show-sdk-path)
cmake_common=(-G Ninja $system -DCMAKE_OSX_ARCHITECTURES=$arch
              -DCMAKE_OSX_DEPLOYMENT_TARGET=$target -DCMAKE_BUILD_TYPE=Release
              -DCMAKE_INSTALL_PREFIX=$prefix -DCMAKE_PREFIX_PATH=$prefix
              -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_OSX_SYSROOT=$sdkname)
build() {  # name source-dir cmake-args...
  local name=$1 dir=$2; shift 2
  echo "== $name"
  cmake -S $dir -B $w/build-$name$tag $cmake_common "$@" > $w/$name$tag.log
  cmake --build $w/build-$name$tag >> $w/$name$tag.log
  cmake --install $w/build-$name$tag >> $w/$name$tag.log
}
if [[ -n $device ]]; then
  # In a namespace of its own, so that nothing of it is mixed with the system's, which the frameworks use
  [[ -f $prefix/lib/libc++.a ]] || build libcxx llvm-project-22.1.6.src/runtimes -DLLVM_ENABLE_RUNTIMES=libcxx \
    -DLIBCXX_CXX_ABI=system-libcxxabi -DLIBCXX_CXX_ABI_INCLUDE_PATHS=$sdk/usr/include/c++/v1 \
    -DLIBCXX_ENABLE_SHARED=OFF -DLIBCXX_ENABLE_STATIC=ON \
    -DLIBCXX_HERMETIC_STATIC_LIBRARY=ON -DLIBCXX_ABI_NAMESPACE=__mafia -DLIBCXX_ENABLE_NEW_DELETE_DEFINITIONS=OFF \
    -DLIBCXX_ENABLE_TIME_ZONE_DATABASE=OFF -DLIBCXX_INCLUDE_TESTS=OFF -DLIBCXX_INCLUDE_BENCHMARKS=OFF \
    -DLIBCXX_INSTALL_MODULES=OFF -DLLVM_INCLUDE_TESTS=OFF -Wno-dev
  cmake_common+=("-DCMAKE_CXX_FLAGS=-nostdinc++ -isystem $prefix/include/c++/v1"
                 "-DCMAKE_EXE_LINKER_FLAGS=-nostdlib++ $prefix/lib/libc++.a -lc++abi"
                 -DSDL_CAMERA=OFF)  # its CoreMedia becomes a Swift library that iOS 12 doesn't have
fi
[[ -f $prefix/lib/libSDL3.a ]] || build sdl3 SDL3-3.4.22 -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF
[[ -f $prefix/lib/libogg.a ]] || build ogg libogg-1.3.6 -DBUILD_SHARED_LIBS=OFF -DINSTALL_DOCS=OFF -DBUILD_TESTING=OFF
build vorbis libvorbis-1.3.7 -DBUILD_SHARED_LIBS=OFF -DOGG_INCLUDE_DIR=$prefix/include -DOGG_LIBRARY=$prefix/lib/libogg.a
if [[ -n $mac ]]; then altype=SHARED alfile=libopenal.dylib; else altype=STATIC alfile=libopenal.a; fi
[[ -f $prefix/lib/$alfile ]] || build openal openal-soft-1.25.2 -DLIBTYPE=$altype -DALSOFT_UTILS=OFF \
  -DALSOFT_EXAMPLES=OFF -DALSOFT_TESTS=OFF -DALSOFT_INSTALL_CONFIG=OFF -DALSOFT_INSTALL_HRTF_DATA=OFF \
  -DALSOFT_INSTALL_AMBDEC_PRESETS=OFF -DALSOFT_INSTALL_EXAMPLES=OFF -DALSOFT_INSTALL_UTILS=OFF \
  -DALSOFT_ENABLE_MODULES=OFF -DHAVE_WFUNCTION_EFFECTS=OFF -DALSOFT_RTKIT=OFF \
  -DALSOFT_REQUIRE_COREAUDIO=ON -DALSOFT_BACKEND_SDL2=OFF -DALSOFT_BACKEND_SDL3=OFF -DALSOFT_BACKEND_WAVE=OFF

echo "== ffmpeg"
mkdir -p $w/build-ffmpeg$tag
(cd $w/build-ffmpeg$tag &&
 $src/ffmpeg-9.1/configure --prefix=$prefix --enable-cross-compile --target-os=darwin \
   --arch=$ffarch $asm --cc="$(xcrun --sdk $sdkname -f clang)" --sysroot="$sdk" \
   --extra-cflags="-arch $arch $minflag" \
   --extra-ldflags="-arch $arch $minflag" \
   $([[ -n $mac ]] && echo --enable-shared --disable-static --install-name-dir=@rpath || echo --enable-static --disable-shared) \
   --disable-programs --disable-doc --disable-everything \
   --disable-network --disable-autodetect --enable-avcodec --enable-avformat --enable-avutil \
   --enable-swscale --enable-swresample \
   --enable-decoder=bink,binkaudio_rdft,binkaudio_dct,indeo3,indeo4,indeo5,adpcm_ms,adpcm_ima_wav,pcm_s16le,pcm_u8,mp3,mp3float \
   --enable-demuxer=bink,avi,wav,mp3 --enable-parser=mpegaudio --enable-protocol=file \
   > $w/ffmpeg$tag.log &&
 make -j"$(sysctl -n hw.ncpu)" >> $w/ffmpeg$tag.log && make install >> $w/ffmpeg$tag.log)
# The licences the app carries for what it bundles
lic=$prefix/share/licenses
mkdir -p $lic
cp libogg-1.3.6/COPYING $lic/libogg-1.3.6.txt
cp libvorbis-1.3.7/COPYING $lic/libvorbis-1.3.7.txt
cp openal-soft-1.25.2/COPYING $lic/openal-soft-1.25.2.txt
cp ffmpeg-9.1/COPYING.LGPLv2.1 $lic/ffmpeg-9.1.txt
[[ -z $device ]] || cp llvm-project-22.1.6.src/libcxx/LICENSE.TXT $lic/libcxx-22.1.6.txt
echo "== done: $prefix"
