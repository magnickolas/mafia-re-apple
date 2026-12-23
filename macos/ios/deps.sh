#!/bin/zsh
# deps.sh [WORK]
# Builds the iPhone's libraries, static and arm64, into WORK/prefix (default build/ios-deps),
# or with SDK=iphonesimulator the Simulator's into WORK/prefix-sim, or with SDK=macosx the Mac's (default WORK
# build/macos-deps, for macOS 11 and later, FFmpeg and OpenAL Soft as dylibs for the app to bundle under the LGPL;
# ARCH=x86_64 builds the Intel Mac's into WORK/prefix-x86_64, with FFmpeg's x86 assembly if NASM is installed):
#   SDL3 3.4.22, libogg 1.3.6, libvorbis 1.3.7, and FFmpeg 9.1 with only what Mafia's
#   movies need (Bink and AVI with Indeo, MS ADPCM and PCM audio) plus swscale and swresample,
#   and OpenAL Soft 1.25.2 (the game's sound and its EAX reverb) on Core Audio.
# Needs Xcode, CMake, Ninja and curl.
set -euo pipefail
here=${0:A:h:h:h}
sdkname=${SDK:-iphoneos}
if [[ $sdkname == macosx ]]; then w=${1:-$here/build/macos-deps}; else w=${1:-$here/build/ios-deps}; fi
src=$w/src
mac= system=(-DCMAKE_SYSTEM_NAME=iOS) target=17.0 arch=arm64 ffarch=aarch64 asm=
if [[ $sdkname == macosx ]]; then
  mac=1 system=() target=11.0
  prefix=$w/prefix tag= minflag=-mmacosx-version-min=11.0
  if [[ ${ARCH:-arm64} == x86_64 ]]; then
    arch=x86_64 ffarch=x86_64 prefix=$w/prefix-x86_64 tag=-x86_64
    command -v nasm > /dev/null || asm=--disable-x86asm  # FFmpeg's x86 assembly needs NASM (brew install nasm)
  fi
elif [[ $sdkname == iphonesimulator ]]; then
  prefix=$w/prefix-sim tag=-sim minflag=-mios-simulator-version-min=17.0
else
  prefix=$w/prefix tag= minflag=-miphoneos-version-min=17.0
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
echo "== done: $prefix"
