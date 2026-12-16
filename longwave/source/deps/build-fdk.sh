#!/bin/bash
# Builds the Fraunhofer FDK AAC decoder (third_party/fdk-aac, decoder parts only) into a static library.
#   ./deps/build-fdk.sh host   -> deps/host/lib/libfdkaac.a
#   ./deps/build-fdk.sh ps4    -> deps/ps4/lib/libfdkaac.a   (needs OO_PS4_TOOLCHAIN)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/.."
T=${1:-host}
FDK="$ROOT/third_party/fdk-aac"
INC=""
for d in libAACdec libFDK libMpegTPDec libPCMutils libSBRdec libSYS libArithCoding libDRCdec libSACdec; do INC="$INC -I$FDK/$d/include"; done
OUT="$HERE/build-fdk-$T"
mkdir -p "$OUT" "$HERE/$T/lib"
COMMON="-O2 -fno-exceptions -fno-rtti -fPIC -w -DFDK_STATIC"
if [ "$T" = ps4 ]; then
  : "${OO_PS4_TOOLCHAIN:?}"
  FLAGS="--target=x86_64-pc-freebsd12-elf $COMMON -funwind-tables -D__PS4__ -D_DEFAULT_SOURCE -D_BSD_SOURCE -isysroot $OO_PS4_TOOLCHAIN -isystem $OO_PS4_TOOLCHAIN/include/c++/v1 -isystem $OO_PS4_TOOLCHAIN/include -include $HERE/ps4_errno.h -std=c++14"
else
  FLAGS="$COMMON -std=c++14"
fi
SRCS=$(ls $FDK/libAACdec/src/*.cpp $FDK/libFDK/src/*.cpp $FDK/libMpegTPDec/src/*.cpp $FDK/libPCMutils/src/*.cpp \
          $FDK/libSBRdec/src/*.cpp $FDK/libSYS/src/*.cpp $FDK/libArithCoding/src/*.cpp $FDK/libDRCdec/src/*.cpp $FDK/libSACdec/src/*.cpp)
printf '%s\n' $SRCS | xargs -P"$(nproc)" -I{} sh -c 'o="'"$OUT"'/$(echo {} | md5sum | cut -c1-8)_$(basename {}).o"; [ "$o" -nt "{}" ] || clang++ '"$FLAGS $INC"' -c {} -o "$o"'
rm -f "$HERE/$T/lib/libfdkaac.a"
ar rcs "$HERE/$T/lib/libfdkaac.a" "$OUT"/*.o
mkdir -p "$HERE/$T/include/fdk-aac"
cp $FDK/libAACdec/include/aacdecoder_lib.h $FDK/libSYS/include/*.h "$HERE/$T/include/fdk-aac/"
echo "Built $HERE/$T/lib/libfdkaac.a"
