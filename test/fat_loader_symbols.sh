#!/bin/sh
# The IDL fat client is linked from object libraries with -z defs. Check that what its server objects need of the lazy
# plugin loader (pluginLoader.cpp) is defined by the objects it is linked from, as an IDL build would find out too late.
# usage: fat_loader_symbols.sh object...
nm -g "$@" 2>/dev/null | awk '
    /^$/ { next }
    $1 == "U" && $2 ~ /udaEnsurePluginLoaded|udaLoadPluginSymbol|pluginLoadFailure/ { need[$2] = 1; next }
    $2 ~ /^[TDBRW]$/ { have[$3] = 1 }
    END {
        n = 0
        for (s in need) { n++; if (!(s in have)) { print "undefined in the fat client objects: " s; bad = 1 } }
        if (n == 0) { print "no use of the plugin loader found in the objects: nm failed or the check is stale"; bad = 1 }
        exit bad
    }'
