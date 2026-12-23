#!/bin/sh
# Rebuild src/remaps_matched.inc and the coverage report from the two game executables.
# Usage: tools/idmatch/run.sh   (exe paths: tests/refpaths.py, or SKB_EXE_OLD / SKB_EXE_NEW). Needs g++, python3, pefile, capstone.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${SKB_IDMATCH_BUILD:-${TMPDIR:-/tmp}/skb-idmatch}   # dumps are ~20 MB each: kept off the (slow) Windows mount
mkdir -p "$out"
${CXX:-g++} -std=c++20 -O2 -o "$out/dump" "$here/dump.cpp" "$here/../../src/insnlen.cpp"
old=${SKB_EXE_OLD:-$(python3 -B -c "import sys; sys.path.insert(0, '$here/../../tests'); from refpaths import ref; print(ref('1.6.1170', 'Skyrim Special Edition', 'SkyrimSE.exe'))")}
new=${SKB_EXE_NEW:-$(python3 -B -c "import sys; sys.path.insert(0, '$here/../../tests'); from refpaths import ref; print(ref('skyrim', 'SkyrimSE.exe'))")}
"$out/dump" "$old" > "$out/old.txt"
"$out/dump" "$new" > "$out/new.txt"
SKB_EXE_OLD="$old" SKB_EXE_NEW="$new" python3 -B "$here/match.py" "$out"
# Hook-site table (src/sitemap_data.inc): where the calls of changed functions are in the newer build. Needs pefile, capstone.
lib="$here/../../Address Library/SKSE/Plugins"
python3 -B "$here/sites.py" "$old" "$new" "$lib/versionlib-1-6-1170-0.bin" "$lib/versionlib-1-7-104-0.bin" \
    "$here/../../docs/research/1.7-transition/evidence/matched_ids.csv" "$here/../../src/sitemap_data.inc" \
    "$here/../../docs/research/1.7-transition/evidence/hook_sites_stats.json"
