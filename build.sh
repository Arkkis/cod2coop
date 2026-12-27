#!/bin/bash
cd "$(dirname "$0")" && mkdir -p build/zlib || exit 1
for f in third_party/zlib/*.c; do o=build/zlib/$(basename "$f" .c).o; [ -f "$o" ] || i686-w64-mingw32-gcc -O2 -c "$f" -o "$o" || exit 1; done
# the GTA mods' network code (core/, a git submodule): only its files without any game in them. COOP_TESTHOOKS: the simulated lag and loss
mkdir -p build/core; F="-std=c++17 -O2 -mstackrealign -DCOOP_TESTHOOKS"
for f in core/shared/coop_{transport,rules,os,nat,natlink,update}.cpp core/shared/coopupnp.cpp core/shared/coop_crashreport.cpp core/src/win.cpp; do o=build/core/$(basename "$f" .cpp).o; [ "$o" -nt "$f" ] || i686-w64-mingw32-g++ $F -Icore/shared -c "$f" -o "$o" || exit 1; done
# without COOP_TESTHOOKS: with it no report is ever offered. MSVC's export and link lines mean nothing here (src/d3d9.def)
f=core/src/crashwatch.cpp; o=build/core/crashwatch.o; [ "$o" -nt "$f" ] || i686-w64-mingw32-g++ ${F/-DCOOP_TESTHOOKS/} -Icore/shared -c "$f" -o "$o" || exit 1
i686-w64-mingw32-g++ $F -shared -static -Wall -Wno-misleading-indentation -Wno-cast-function-type -o build/d3d9.dll src/*.cpp build/core/*.o build/zlib/*.o src/d3d9.def -Wl,--enable-stdcall-fixup -lws2_32 -lwinmm -lwinhttp -liphlpapi -lgdi32 -luser32 -ladvapi32 -lbcrypt
