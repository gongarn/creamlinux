// Regression test: hooks must work with an SDK copy that is NOT in the
// global scope. The Paradox launcher-v2 (Electron/greenworks, CK3) dlopen()s
// its own libsteam_api.so with RTLD_LOCAL, so RTLD_NEXT inside our hooks
// returned NULL and calling the result jumped to address 0 - SIGSEGV in
// SteamInternal_ContextInit under greenworks' GetSteamId.
//
// Compiles export_hooks.cpp + steam_hooks.cpp directly, like test_flat.cpp.
// Usage: creamlinux_private_sdk_test <path-to-fake-libsteam_api.so>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <unistd.h>

#include "../src/config.h"

#include "../src/export_hooks.cpp"
#include "../src/steam_hooks.cpp"

static int failures = 0;

#define CHECK(cond, msg)                                       \
    do {                                                       \
        if (!(cond)) {                                         \
            fprintf(stderr, "FAIL: %s\n", msg);                \
            failures++;                                        \
        }                                                      \
    } while (0)

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <fake libsteam_api.so>\n", argv[0]);
        return 2;
    }

    // SteamAPI_Init() loads the config from CREAM_CONFIG_PATH; keep it out of
    // the repo's own cream_api.ini.
    char tmpl[] = "/tmp/creampriv_XXXXXX";
    int fd = mkstemp(tmpl);
    CHECK(fd >= 0, "mkstemp failed");
    if (fd >= 0) {
        const char* body = "[config]\nunlockall = false\n\n[dlc]\n";
        ssize_t n = write(fd, body, strlen(body));
        CHECK(n == (ssize_t)strlen(body), "write ini failed");
        close(fd);
        setenv("CREAM_CONFIG_PATH", tmpl, 1);
    }

    void* sdk = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    CHECK(sdk != NULL, "fake SDK loads with RTLD_LOCAL");
    if (sdk == NULL) {
        fprintf(stderr, "dlopen: %s\n", dlerror());
        return 1;
    }

    ensure_realdlsym();  // real_dlsym is a function pointer set up by the hooks

    // Precondition: the private copy is invisible to RTLD_NEXT.
    CHECK(real_dlsym(RTLD_NEXT, "SteamInternal_ContextInit") == NULL,
          "private SDK copy is invisible to RTLD_NEXT");

    typedef void* (*marker_fn)();
    marker_fn marker = (marker_fn)real_dlsym(sdk, "cream_test_marker");
    CHECK(marker != NULL, "fake marker resolvable");
    void* expected = marker ? marker() : NULL;

    // greenworks resolves the symbol through dlsym(handle).
    CHECK(dlsym(sdk, "SteamInternal_ContextInit") ==
              (void*)SteamInternal_ContextInit,
          "dlsym(handle) hands out our ContextInit hook");

    // The hook must delegate to the private copy, not jump to NULL.
    CHECK(SteamInternal_ContextInit((void*)0x1) == expected,
          "ContextInit delegates to the privately loaded SDK copy");

    CHECK(SteamInternal_CreateInterface("SteamUtils010") == expected,
          "CreateInterface passes through unhooked versions");
    void* wrapped = SteamInternal_CreateInterface("SteamClient023");
    CHECK(wrapped != NULL && wrapped != expected,
          "CreateInterface wraps SteamClient023");

    CHECK(SteamInternal_FindOrCreateUserInterface(1, "SteamUtils010") == expected,
          "FindOrCreateUserInterface passes through unhooked versions");

    CHECK(SteamAPI_Init() == true,
          "SteamAPI_Init delegates to the private SDK copy");

    // No loaded library exports these: the hooks must return NULL instead of
    // calling address 0.
    CHECK(SteamApps() == NULL,
          "SteamApps() returns NULL without a real implementation");
    CHECK(SteamUser() == NULL,
          "SteamUser() returns NULL without a real implementation");
    CHECK(SteamClient() == NULL,
          "SteamClient() returns NULL without a real implementation");
    CHECK(CreateInterface("SteamUtils010", NULL) == NULL,
          "CreateInterface returns NULL without a real implementation");

    unlink(tmpl);

    if (failures == 0) {
        printf("private SDK OK\n");
        return 0;
    }
    printf("%d private SDK failure(s)\n", failures);
    return 1;
}
