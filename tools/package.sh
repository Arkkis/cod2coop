#!/bin/bash
# tools/package.sh -- builds and makes build/cod2coop.zip: the mod, both installers, the changelog and the licences
cd "$(dirname "$0")/.." && rm -rf build/mod build/cod2coop && ./build.sh || exit 1 # all anew: the log names the build's time
d=build/cod2coop; mkdir -p $d; cp build/d3d9.dll installer/* README.md CHANGELOG.md LICENSE $d/; cp core/LICENSE $d/LICENSE-core.txt; cp third_party/zlib/LICENSE $d/LICENSE-zlib.txt
cd build && rm -f cod2coop.zip && python3 -m zipfile -c cod2coop.zip cod2coop && ls -l cod2coop.zip
