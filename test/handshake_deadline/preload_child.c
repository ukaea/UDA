/* Checks that a program started by one with stalled_lookup.c preloaded does not load it too. Our own program, because macOS
 * can remove the variable for its own programs, and so hide the fault. Exit status 0 if the parent has it and the child not. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char** argv)
{
    int loaded = dlsym(RTLD_DEFAULT, "stalled_lookup_loaded") != NULL;
    if (argc > 1) {
        const char* insert = getenv("DYLD_INSERT_LIBRARIES");
        const char* preload = getenv("LD_PRELOAD");
        if (!loaded && insert == NULL && preload == NULL) return 0;
        fprintf(stderr, "child: library %sloaded, DYLD_INSERT_LIBRARIES=%s, LD_PRELOAD=%s\n", loaded ? "" : "not ",
                insert ? insert : "", preload ? preload : "");
        return 1;
    }
    if (!loaded) {
        fprintf(stderr, "parent: the library is not loaded\n");
        return 2;
    }
    pid_t child = fork();
    if (child == 0) {
        execl(argv[0], argv[0], "child", (char*)NULL);
        _exit(3);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status)) return 4;
    return WEXITSTATUS(status);
}
