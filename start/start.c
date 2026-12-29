// Starts Pingberry as a plain program (Qnx/Elf). BB10's own loader for apps with a screen has the
// phone's old network libraries open already, so an app that it starts can't use the ones of
// Trellis, which have TLS 1.3. The price is a slower start, as nothing is loaded in advance.
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>

int main(int argc, char **argv)
{
    struct timeval now;
    char began[32];
    gettimeofday(&now, 0);
    snprintf(began, sizeof began, "%lld", now.tv_sec * 1000LL + now.tv_usec / 1000);
    setenv("PINGBERRY_BEGAN", began, 1); // for the log, see main.cpp

    void *app = dlopen("app/native/MatrixClient.so", RTLD_NOW | RTLD_GLOBAL);
    int (*run)(int, char **) = app ? (int (*)(int, char **))dlsym(app, "main") : 0;
    if (!run) {
        fprintf(stderr, "Pingberry can't start: %s\n", dlerror());
        return 1;
    }
    return run(argc, argv);
}
