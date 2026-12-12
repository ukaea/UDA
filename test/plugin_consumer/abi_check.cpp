// Checks that a plugin built outside the UDA tree, from the installed headers and pkg-config flags alone, carries the
// plugin ABI stamp, in the same library as its entry point (which is what the server requires). Argument: the plugin.
#include <dlfcn.h>

#include <cstdio>

#include <plugins/pluginStructs.h>

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s plugin-library\n", argv[0]);
        return 2;
    }
    void* handle = dlopen(argv[1], RTLD_LOCAL | RTLD_LAZY);
    if (handle == nullptr) {
        std::fprintf(stderr, "cannot load %s: %s\n", argv[1], dlerror());
        return 1;
    }
    const void* entry = dlsym(handle, "consumerPlugin");
    const void* stamp = dlsym(handle, UDA_PLUGIN_ABI_SYMBOL);
    if (entry == nullptr || stamp == nullptr) {
        std::fprintf(stderr, "%s: entry point %p, ABI stamp %p\n", argv[1], entry, stamp);
        return 1;
    }
    Dl_info entry_info;
    Dl_info stamp_info;
    if (dladdr(entry, &entry_info) == 0 || dladdr(stamp, &stamp_info) == 0 || entry_info.dli_fbase != stamp_info.dli_fbase) {
        std::fprintf(stderr, "%s: the ABI stamp is not in the library that holds the entry point\n", argv[1]);
        return 1;
    }
    const unsigned int version = *static_cast<const unsigned int*>(stamp);
    if (version != UDA_PLUGIN_ABI_VERSION) {
        std::fprintf(stderr, "%s: ABI stamp %u, expected %d\n", argv[1], version, UDA_PLUGIN_ABI_VERSION);
        return 1;
    }
    return 0;
}
