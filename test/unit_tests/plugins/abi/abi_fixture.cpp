// A minimal plugin library built several ways (see CMakeLists.txt) to exercise the plugin ABI check. Built with the
// header's stamp unless UDA_PLUGIN_NO_ABI_STAMP is in effect (the tree-wide default), in which case ABI_FIXTURE_STAMP is
// -1 for no stamp at all, or the stamp value to export. ABI_FIXTURE_USE_DEP makes the library depend on
// abi_fixture_dep, which has a stamp: a stamp found only there must not count.
#include <plugins/pluginStructs.h>

#if ABI_FIXTURE_STAMP >= 0
extern "C" UDA_PLUGIN_API const unsigned int udaPluginAbiVersion = ABI_FIXTURE_STAMP;
#endif

#ifdef ABI_FIXTURE_USE_DEP
extern "C" int abi_fixture_dep_function();
#endif

#ifdef ABI_FIXTURE_COUNT_LOADS
// Records each time the library is loaded (its static initialisers run once per dlopen of an unloaded library), in the file
// the test names, so that the test can tell whether a refused library was opened again
#include <cstdio>
#include <cstdlib>
namespace {
struct LoadRecorder {
    LoadRecorder()
    {
        const char* file = std::getenv("ABI_FIXTURE_LOAD_FILE");
        if (FILE* f = file != nullptr ? std::fopen(file, "a") : nullptr) {
            std::fputs("loaded\n", f);
            std::fclose(f);
        }
    }
} load_recorder;
}
#endif

extern "C" UDA_PLUGIN_API int abi_fixture_entry(IDAM_PLUGIN_INTERFACE*)
{
#ifdef ABI_FIXTURE_USE_DEP
    return abi_fixture_dep_function() == 0;
#else
    return 0;
#endif
}
