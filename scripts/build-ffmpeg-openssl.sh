#!/bin/bash
# FFmpeg for Flux Broadcaster: Windows x64 shared DLLs cross-built in WSL/Linux
# with MinGW-w64, with OpenSSL (needed for WHIP: DTLS), libopus and libsrt,
# and hardware decoding (D3D11VA, D3D12VA, DXVA2) for media sources.
# The libraries are static inside the FFmpeg DLLs, except librist (RIST), which
# stays librist.dll beside them: obs-deps' own build, from the folder RIST_DEPS
# names (include, bin). Output: ~/ffbuild/out/ffmpeg
# (bin, include, lib with MSVC import libraries). Point FLUX_BROADCASTER_FFMPEG
# at a copy of it. Needs: mingw-w64 nasm autoconf automake libtool cmake pkg-config.
set -euo pipefail
FFMPEG_VER=8.1.4; OPENSSL_VER=3.5.10; OPUS_VER=1.6.1; SRT_VER=1.5.7; ZLIB_VER=1.3.1
RIST_DEPS=${RIST_DEPS:?set it to the obs-deps folder with include/librist and bin/librist.dll}
ROOT=$HOME/ffbuild; SRC=$ROOT/src; PREFIX=$ROOT/prefix; OUT=$ROOT/out
HOST=x86_64-w64-mingw32
export CC=$HOST-gcc-posix CXX=$HOST-g++-posix AR=$HOST-ar RANLIB=$HOST-ranlib WINDRES=$HOST-windres STRIP=$HOST-strip
export PKG_CONFIG_LIBDIR=$PREFIX/lib/pkgconfig PKG_CONFIG_PATH=
J=$(nproc)
mkdir -p "$SRC" "$PREFIX" "$OUT"; cd "$SRC"
fetch() { [ -f "$2" ] || curl -fsSL --retry 3 -o "$2" "$1"; }
fetch https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VER.tar.xz ffmpeg-$FFMPEG_VER.tar.xz
fetch https://github.com/openssl/openssl/releases/download/openssl-$OPENSSL_VER/openssl-$OPENSSL_VER.tar.gz openssl-$OPENSSL_VER.tar.gz
fetch https://downloads.xiph.org/releases/opus/opus-$OPUS_VER.tar.gz opus-$OPUS_VER.tar.gz
fetch https://github.com/Haivision/srt/archive/refs/tags/v$SRT_VER.tar.gz srt-$SRT_VER.tar.gz
fetch https://github.com/madler/zlib/releases/download/v$ZLIB_VER/zlib-$ZLIB_VER.tar.gz zlib-$ZLIB_VER.tar.gz
sha256sum *.tar.* > "$OUT/sources.sha256"
for f in *.tar.*; do d=${f%.tar.*}; [ -d "$d" ] || tar xf "$f"; done

# WHIP: signal stereo Opus (RFC 7587). Without stereo=1 in a=fmtp, WebRTC
# receivers decode the audio as mono. FFmpeg 8.1.4 writes no a=fmtp for audio.
W="$SRC/ffmpeg-$FFMPEG_VER/libavformat/whip.c"
if ! grep -q "sprop-stereo" "$W"; then
  perl -0pi -e 's/("a=rtpmap:%u %s\/%d\/%d\\r\\n"\n)/$1            "a=fmtp:%u minptime=10;useinbandfec=1;stereo=1;sprop-stereo=1\\r\\n"\n/; s/(whip->audio_par->ch_layout\.nb_channels,\n)/$1            whip->audio_payload_type,\n/' "$W"
  grep -c "sprop-stereo\|audio_payload_type," "$W"
fi

echo "== zlib"; cd "$SRC/zlib-$ZLIB_VER"
make -f win32/Makefile.gcc PREFIX=$HOST- -j$J libz.a >/dev/null
mkdir -p $PREFIX/include $PREFIX/lib/pkgconfig; cp zlib.h zconf.h $PREFIX/include; cp libz.a $PREFIX/lib
printf 'prefix=%s\nlibdir=${prefix}/lib\nincludedir=${prefix}/include\nName: zlib\nDescription: zlib\nVersion: %s\nLibs: -L${libdir} -lz\nCflags: -I${includedir}\n' "$PREFIX" "$ZLIB_VER" > $PREFIX/lib/pkgconfig/zlib.pc

echo "== openssl"; cd "$SRC/openssl-$OPENSSL_VER"
[ -f Makefile ] || ./Configure mingw64 no-shared no-tests no-docs no-apps --prefix=$PREFIX --libdir=lib --cross-compile-prefix= >/dev/null
make -j$J >/dev/null; make install_sw >/dev/null

echo "== opus"; cd "$SRC/opus-$OPUS_VER"
[ -f Makefile ] || ./configure --host=$HOST --prefix=$PREFIX --enable-static --disable-shared --disable-doc --disable-extra-programs >/dev/null
make -j$J >/dev/null; make install >/dev/null

echo "== srt"; mkdir -p "$SRC/srt-build"; cd "$SRC/srt-build"
cmake "$SRC/srt-$SRT_VER" -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=$CC -DCMAKE_CXX_COMPILER=$CXX -DCMAKE_RC_COMPILER=$WINDRES \
  -DCMAKE_INSTALL_PREFIX=$PREFIX -DCMAKE_BUILD_TYPE=Release -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DENABLE_APPS=OFF \
  -DENABLE_ENCRYPTION=ON -DUSE_ENCLIB=openssl-evp -DOPENSSL_ROOT_DIR=$PREFIX -DOPENSSL_USE_STATIC_LIBS=ON -DCMAKE_FIND_ROOT_PATH=$PREFIX >/dev/null
make -j$J >/dev/null; make install >/dev/null
# srt.pc asks for the shared libgcc (-lgcc_s); everything here links statically.
sed -i 's/^Libs.private:.*/Libs.private: -lstdc++ -lws2_32 -lwsock32 -lpthread -ladvapi32 -lshell32 -luser32 -lkernel32/' $PREFIX/lib/pkgconfig/srt.pc

echo "== librist"  # obs-deps' own build (BSD), linked through an import library
mkdir -p $PREFIX/include/librist; cp "$RIST_DEPS"/include/librist/*.h $PREFIX/include/librist/
{ echo "LIBRARY librist.dll"; echo EXPORTS
  $HOST-objdump -p "$RIST_DEPS/bin/librist.dll" | awk '/\[Ordinal\/Name Pointer\] Table/{f=1;next} f && NF==0{f=0} f{print $NF}' | grep -v '^Name$'
} > $ROOT/librist.def
echo "librist exports: $(($(wc -l < $ROOT/librist.def) - 2))"
$HOST-dlltool -d $ROOT/librist.def -D librist.dll -l $PREFIX/lib/librist.a
printf 'prefix=%s\nlibdir=${prefix}/lib\nincludedir=${prefix}/include\nName: librist\nDescription: librist\nVersion: %s\nLibs: -L${libdir} -lrist\nCflags: -I${includedir}\n' "$PREFIX" 0.2.7 > $PREFIX/lib/pkgconfig/librist.pc

echo "== ffmpeg"; mkdir -p "$SRC/ffmpeg-build"; cd "$SRC/ffmpeg-build"
"$SRC/ffmpeg-$FFMPEG_VER/configure" --prefix=$OUT/ffmpeg --arch=x86_64 --target-os=mingw32 --cross-prefix=$HOST- \
  --cc=$CC --cxx=$CXX --pkg-config=pkg-config --pkg-config-flags=--static \
  --enable-shared --disable-static --enable-version3 --disable-debug --disable-doc \
  --disable-autodetect --enable-w32threads \
  --enable-openssl --enable-libopus --enable-libsrt --enable-librist --enable-zlib \
  --enable-d3d11va --enable-d3d12va --enable-dxva2 \
  --extra-cflags="-I$PREFIX/include" --extra-ldflags="-L$PREFIX/lib -static" \
  --extra-libs="-lstdc++ -lws2_32 -lcrypt32 -lbcrypt -luser32 -ladvapi32 -lpthread" > "$OUT/configure.log"
grep -E "^(External libraries|Enabled protocols)" -A12 "$OUT/configure.log" | head -40 || true
# --disable-autodetect leaves out whatever is not named above: stop if hardware
# decoding or a protocol the Broadcaster uses went missing.
for want in CONFIG_D3D11VA CONFIG_D3D12VA CONFIG_DXVA2 CONFIG_H264_D3D11VA2_HWACCEL CONFIG_HEVC_D3D11VA2_HWACCEL \
            CONFIG_AV1_D3D11VA2_HWACCEL CONFIG_VP9_D3D11VA2_HWACCEL CONFIG_OPENSSL CONFIG_LIBOPUS CONFIG_LIBSRT_PROTOCOL \
            CONFIG_LIBRIST_PROTOCOL CONFIG_WHIP_MUXER; do
  grep -qhs "^#define $want 1" config.h config_components.h || { echo "FFmpeg was configured without $want" >&2; exit 1; }
done
make -j$J >/dev/null; make install >/dev/null
cp "$RIST_DEPS/bin/librist.dll" $OUT/ffmpeg/bin/
echo "== done"; ls $OUT/ffmpeg/bin
