#!/bin/sh
# Patch guard and vtable-change regression tests. Native build: the code under test (src/patchsite.cpp,
# src/insnlen.cpp, src/vtchange.cpp) includes no Windows header. Usage: tests/run.sh   (from anywhere; CXX=clang++ to change compiler)
set -e
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$here/build"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/patchguard_test" \
    "$here/patchguard_test.cpp" "$here/../src/patchsite.cpp" "$here/../src/insnlen.cpp"
"$here/build/patchguard_test"
# Same checks against the real executables and Address Library files, when they are on this machine.
python3 -B "$here/real_40445.py" "$here/build/patchguard_test"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/vtchange_test" \
    "$here/vtchange_test.cpp" "$here/../src/vtchange.cpp"
"$here/build/vtchange_test"
python3 -B "$here/real_vtables.py" "$here/build/vtchange_test"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/shadow_test" \
    "$here/shadow_test.cpp" "$here/../src/shadowlogic.cpp" "$here/../src/insnlen.cpp"
"$here/build/shadow_test"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/remap_test" "$here/remap_test.cpp" "$here/../src/remaps.cpp"
"$here/build/remap_test"
python3 -B "$here/real_remaps.py" "$here/build/remap_test"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/cosave_test" "$here/cosave_test.cpp" "$here/../src/cosavefile.cpp"
"$here/build/cosave_test"
# Default object table in the plugin's layout: index map, copy, plugin writes; then every entry's name in the real executables.
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/defobj_test" "$here/defobj_test.cpp" "$here/../src/defobj.cpp"
"$here/build/defobj_test"
python3 -B "$here/real_defobj.py" "$here/build/defobj_test"
# Co-save data across sessions (into, out of and back into Legacy): the real skseproxy.cpp on a model of SKSE's save/load code.
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -I"$here/shim" -o "$here/build/cosave_flow_test" "$here/cosave_flow_test.cpp" "$here/../src/skseproxy.cpp" "$here/../src/cosavefile.cpp"
mkdir -p "$here/build/cosave_flow"
"$here/build/cosave_flow_test" "$here/build/cosave_flow"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/loadrules_test" "$here/loadrules_test.cpp" "$here/../src/loadrules.cpp"
"$here/build/loadrules_test"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/idscan_test" "$here/idscan_test.cpp" "$here/../src/idscan.cpp" "$here/../src/insnlen.cpp"
"$here/build/idscan_test"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/placement_test" "$here/placement_test.cpp" "$here/../src/placement.cpp" "$here/../src/loadrules.cpp"
"$here/build/placement_test"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/evidence_test" "$here/evidence_test.cpp" "$here/../src/evidence.cpp" "$here/../src/placement.cpp" "$here/../src/loadrules.cpp"
"$here/build/evidence_test"
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/mover_test" "$here/mover_test.cpp" "$here/../tools/mover/mo2.cpp" "$here/../tools/mover/vfs.cpp"
"$here/build/mover_test"
# Address Library loader probe on the real plugin DLLs in example-sources/ (skipped when they are not on this machine).
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/alprobe_test" "$here/alprobe_test.cpp" "$here/../src/alprobe.cpp" "$here/../src/idscan.cpp" "$here/../src/insnlen.cpp"
"$here/build/alprobe_test" "$here/.."
# Hook-site map: table decoding, lookups by address, hook arithmetic; then every table entry against the real executables.
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/sitemap_test" "$here/sitemap_test.cpp" "$here/../src/sitemap.cpp"
"$here/build/sitemap_test"
python3 -B "$here/real_sites.py" "$here/build/sitemap_test"
# Address Library file writer (plugins that read the file themselves): round trip, then the real 1.6.1170 library re-encoded.
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/libfile_test" "$here/libfile_test.cpp" "$here/../src/libfile.cpp"
"$here/build/libfile_test"
python3 -B "$here/real_libfile.py" "$here/build/libfile_test"
# Plugin classes that derive from a changed game interface: a module image built in memory; the new tables are called.
${CXX:-g++} -std=c++20 -O1 -Wall -Wextra -Werror -o "$here/build/vtderive_test" "$here/vtderive_test.cpp" "$here/../src/vtderive.cpp" "$here/../src/vtchange.cpp"
"$here/build/vtderive_test"
