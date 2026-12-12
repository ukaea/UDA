// Loads a plugin library and checks that it exports its entry function, as the server does.
#include <dlfcn.h>

#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::fprintf(stderr, "usage: load_plugin LIBRARY ENTRY_FUNCTION\n");
        return 2;
    }
    void* handle = dlopen(argv[1], RTLD_NOW);
    if (handle == nullptr) {
        std::fprintf(stderr, "dlopen(%s) failed: %s\n", argv[1], dlerror());
        return 1;
    }
    if (dlsym(handle, argv[2]) == nullptr) {
        std::fprintf(stderr, "%s does not export %s: %s\n", argv[1], argv[2], dlerror());
        return 1;
    }
    dlclose(handle);
    return 0;
}
