#!/bin/bash
# build.sh -- build/d3d9.dll, the mod, and build/test/d3d9.dll, the same with what only tests need (COOP_TEST: cmd.txt, COOP_VIDEO, COOP_DUMP, COOP_STICK; no message boxes).
# Compiles only what has changed, headers too, on JOBS processors (4).
cd "$(dirname "$0")" && mkdir -p build/{zlib,core,mod,test} || exit 1
CC=i686-w64-mingw32-gcc CXX=i686-w64-mingw32-g++ JOBS=${JOBS:-4}
F="-std=c++17 -O2 -mstackrealign -Wall -Wno-misleading-indentation -Wno-cast-function-type"
# VERSION and, for a development build, COOP_VERSION_SUFFIX (.github/workflows/build.yml); written only when it changes
v="#define MOD_VERSION \"$(tr -d ' \r\n' < VERSION)$COOP_VERSION_SUFFIX\""
[ "$(cat build/version.h 2>/dev/null)" = "$v" ] || echo "$v" > build/version.h
list=$(mktemp) || exit 1; trap 'rm -f "$list"' EXIT

compile() { # <object> <source> <compiler and flags...>: only if the object is older than anything it was made from
	local o=$1 f=$2 d; shift 2
	if [ -f "$o" ] && [ -f "${o%.o}.d" ] && [ ! build.sh -nt "$o" ]; then
		for d in $(sed 's/^[^:]*: *//; s/\\$//' "${o%.o}.d"); do [ -f "$d" ] && [ ! "$d" -nt "$o" ] || { d=; break; }; done
		[ -n "$d" ] && return
	fi
	printf '%s\0' "$* -MMD -MF ${o%.o}.d -c $f -o $o" >> "$list"
}

for f in third_party/zlib/*.c; do compile build/zlib/$(basename "$f" .c).o "$f" $CC -O2; done
# the GTA mods' network code (core/, a git submodule): only its files without any game in them. COOP_TESTHOOKS: the simulated
# lag and loss, and the host's key that src/net.cpp keeps
for f in core/shared/coop_{transport,rules,os,nat,natlink,update,crashreport}.cpp core/shared/coopupnp.cpp core/src/win.cpp; do
	compile build/core/$(basename "$f" .cpp).o "$f" $CXX $F -w -DCOOP_TESTHOOKS -Icore/shared
done
# without COOP_TESTHOOKS: with it no report is ever offered. MSVC's export and link lines mean nothing here (src/d3d9.def)
compile build/core/crashwatch.o core/src/crashwatch.cpp $CXX $F -w -Icore/shared
for f in src/*.cpp; do
	compile build/mod/$(basename "$f" .cpp).o "$f" $CXX $F -DCOOP_TESTHOOKS
	compile build/test/$(basename "$f" .cpp).o "$f" $CXX $F -DCOOP_TESTHOOKS -DCOOP_TEST
done
xargs -0 -r -P "$JOBS" -I{} sh -c '{} || exit 255' < "$list" || exit 1
for d in mod test; do
	out=build/d3d9.dll; [ $d = test ] && out=build/test/d3d9.dll
	$CXX -shared -static -o $out build/$d/*.o build/core/*.o build/zlib/*.o src/d3d9.def -Wl,--enable-stdcall-fixup \
		-lws2_32 -lwinmm -lwinhttp -liphlpapi -lgdi32 -luser32 -ladvapi32 -lbcrypt || exit 1
done
