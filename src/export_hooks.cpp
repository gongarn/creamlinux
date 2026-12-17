// Export hooks: dlsym interposition, SteamAPI_Init, SteamInternal_* interface
// creation and the flat API hooks. This file is the "front door" of the .so:
// everything here is either an exported symbol games resolve through
// LD_PRELOAD or a helper for those hooks.

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
#include <string>
#include <sys/stat.h>

#include "config.h"
#include "interface_versions.h"
#include "spdlog/spdlog.h"
#include "steam_hooks.h"

#include "ext/steam/isteamapps.h"
#include "ext/steam/isteamclient.h"
#include "ext/steam/isteamclient020.h"
#include "ext/steam/isteamuser.h"
#include "ext/steam/isteamuser021.h"
#include "ext/steam/steam_api_common.h"

using namespace std;

void* (*real_dlsym)(void *handle, const char *name);

// NOTE: we deliberately do NOT interpose dlvsym(). ensure_realdlsym()
// resolves the real dlsym via dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.2.5");
// interposing dlvsym would make that bootstrap call recurse into our own
// hook before real_dlsym exists. Games/libraries resolve SteamAPI symbols
// through dlsym() in practice, so the dlsym hook covers the real cases.

//TODO: hook dlvsym as well (would need a bootstrap-safe resolver)
void ensure_realdlsym() {
    if (real_dlsym == NULL) {
        // The x86-64 ABI exports dlsym as GLIBC_2.2.5, but the i386 ABI
        // uses GLIBC_2.0 (and GLIBC_2.34 on glibc >= 2.34). Trying only the
        // 64-bit version string left real_dlsym NULL in 32-bit builds, so
        // ANY dlsym() call in a 32-bit process with creamlinux preloaded
        // (e.g. the 32-bit Paradox launcher 'dowser') crashed with a NULL
        // call - showing up as "Killed"/SIGSEGV (issues #51, #56).
        *(void **)(&real_dlsym) = dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.2.5");
        if (real_dlsym == NULL)
            *(void **)(&real_dlsym) = dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.0");
        if (real_dlsym == NULL)
            *(void **)(&real_dlsym) = dlvsym(RTLD_NEXT, "dlsym", "GLIBC_2.34");
    }
}

// Resolve the real implementation of an SDK symbol.
//
// RTLD_NEXT only sees the global scope: our LD_PRELOADed .so plus whatever
// the main executable links. A process that loads its own SDK copy with
// dlopen(RTLD_LOCAL) - Electron/greenworks in the Paradox launcher-v2 does -
// keeps that copy out of the global scope, so RTLD_NEXT returns NULL and
// calling the result jumps to address 0. That is the SIGSEGV the CK3 launcher
// hit in SteamInternal_ContextInit under greenworks' GetSteamId.
//
// Fallback: ask every loaded libsteam_api.so for the symbol. The name filter
// keeps the search to SDK copies and skips our own hooks, which would
// otherwise resolve back to themselves.
// The callback only collects names; dlopen() is not called while the loader
// lock is held by dl_iterate_phdr().
struct SymbolSearch {
    const char* name;
    const char* paths[8];
    int count;
};

static int collect_sdk_paths(struct dl_phdr_info *info, size_t size, void *data) {
    SymbolSearch* search = static_cast<SymbolSearch*>(data);
    if (info->dlpi_name == NULL || strstr(info->dlpi_name, "libsteam_api.so") == NULL) {
        return 0;
    }
    if (search->count < 8) {
        search->paths[search->count++] = info->dlpi_name;
    }
    return 0;
}

static void* resolve_real_symbol(const char* name) {
    ensure_realdlsym();
    void* sym = real_dlsym(RTLD_NEXT, name);
    if (sym != NULL) {
        return sym;
    }

    SymbolSearch search = {name, {NULL}, 0};
    dl_iterate_phdr(collect_sdk_paths, &search);
    // Last loaded copy first: the dlopen(RTLD_LOCAL) copy is appended after
    // the executable's own NEEDED libraries.
    for (int i = search.count - 1; i >= 0; --i) {
        void* handle = dlopen(search.paths[i], RTLD_NOW | RTLD_NOLOAD | RTLD_LOCAL);
        if (handle == NULL) {
            continue;
        }
        sym = real_dlsym(handle, name);
        dlclose(handle);  // NOLOAD handle: only drops our own reference
        if (sym != NULL) {
            spdlog::info("resolved {0} from a privately loaded libsteam_api.so", name);
            return sym;
        }
    }
    return NULL;
}

extern "C" void* CreateInterface(const char *pName, int *pReturnCode) {
    ensure_realdlsym();
    void *S_CALLTYPE (*real)(const char *pName, int *pReturnCode);
    *(void**)(&real) = resolve_real_symbol("CreateInterface");
    spdlog::info("CreateInterface called pszVersion: {}", pName);
    if (real == NULL) {
        spdlog::error("CreateInterface: no real implementation found");
        return NULL;
    }
    return real(pName, pReturnCode);
}

// ---- Flat API hooks (steam_api_flat.h) ----
// Some games (e.g. Unity titles) call SteamAPI_ISteamApps_* and SteamAPI_ISteamUser_*
// directly instead of going through the C++ interface accessors. Since creamlinux is
// LD_PRELOADed before libsteam_api.so, these symbols interpose the real ones.
// NOTE: the real flat API passes `self` as the first argument; it must stay in the
// signature or 32-bit builds will read the wrong stack slot.

extern "C" int SteamAPI_ISteamApps_GetDLCCount(ISteamApps* self) {
    spdlog::info("SteamAPI_ISteamApps_GetDLCCount called (flat API)");
    return (int)effective_dlc_enumeration(self).size();
}

extern "C" bool SteamAPI_ISteamApps_BIsDlcInstalled(ISteamApps* self, AppId_t appID) {
    spdlog::info("SteamAPI_ISteamApps_BIsDlcInstalled called (flat API) appID {}", appID);
    if (is_unlockall()) {
        spdlog::info("SteamAPI_ISteamApps_BIsDlcInstalled unlockall: unlocked {}", appID);
        return true;
    }
    if (is_dlc_unlocked(appID)) {
        spdlog::info("SteamAPI_ISteamApps_BIsDlcInstalled unlocked {}", appID);
        return true;
    }
    return false;
}

extern "C" bool SteamAPI_ISteamApps_BIsSubscribedApp(ISteamApps* self, AppId_t appID) {
    spdlog::info("SteamAPI_ISteamApps_BIsSubscribedApp called (flat API) appID {}", appID);
    if (ini["methods"]["disable_steamapps_issubscribedapp"] == "true") {
        return self->BIsSubscribedApp(appID);
    }
    if (is_unlockall()) {
        spdlog::info("SteamAPI_ISteamApps_BIsSubscribedApp unlockall: unlocked {}", appID);
        return true;
    }
    if (is_dlc_unlocked(appID)) {
        spdlog::info("SteamAPI_ISteamApps_BIsSubscribedApp unlocked {}", appID);
        return true;
    }
    return false;
}

extern "C" bool SteamAPI_ISteamApps_BGetDLCDataByIndex(ISteamApps* self, int iDLC, AppId_t* pAppID, bool* pbAvailable, char* pchName, int cchNameBufferSize) {
    spdlog::info("SteamAPI_ISteamApps_BGetDLCDataByIndex called (flat API)");
    const std::vector<DlcEntry>& list = effective_dlc_enumeration(self);
    if (iDLC < 0 || (size_t)iDLC >= list.size()) {
        return false;
    }

    const DlcEntry& entry = list[iDLC];
    if (pAppID != nullptr) {
        *pAppID = entry.id;
    }
    if (pbAvailable != nullptr) {
        *pbAvailable = entry.available;
    }
    if (pchName != nullptr && cchNameBufferSize > 0) {
        size_t slen = std::min((size_t)cchNameBufferSize - 1, entry.name.size());
        memcpy((void*)pchName, (void*)entry.name.c_str(), slen);
        *(pchName + slen) = 0x0;
    }

    return true;
}

extern "C" EUserHasLicenseForAppResult SteamAPI_ISteamUser_UserHasLicenseForApp(ISteamUser* self, uint64 steamID, AppId_t appID) {
    spdlog::info("SteamAPI_ISteamUser_UserHasLicenseForApp called (flat API) appID {}", appID);
    if (is_unlockall() || is_dlc_unlocked(appID)) {
        spdlog::info("SteamAPI_ISteamUser_UserHasLicenseForApp result: owned");
        return (EUserHasLicenseForAppResult)0;
    }
    spdlog::info("SteamAPI_ISteamUser_UserHasLicenseForApp result: not owned");
    return (EUserHasLicenseForAppResult)2;
}

extern "C" void* S_CALLTYPE SteamInternal_FindOrCreateUserInterface(HSteamUser hSteamUser, const char *pszVersion) {
    ensure_realdlsym();
    void* S_CALLTYPE (*real)(HSteamUser hSteamUser, const char *pszVersion);
    *(void**)(&real) = resolve_real_symbol("SteamInternal_FindOrCreateUserInterface");
    spdlog::info("SteamInternal_FindOrCreateUserInterface called pszVersion: {}", pszVersion);
    if (real == NULL) {
        spdlog::error("SteamInternal_FindOrCreateUserInterface: no real implementation found");
        return NULL;
    }
    // Steamapps Interface call is hooked here (v008 and v009 share a vtable prefix, one wrapper is enough)
    if (strstr(pszVersion, STEAMAPPS_INTERFACE_VERSION_N008) == pszVersion ||
        strstr(pszVersion, STEAMAPPS_INTERFACE_VERSION_N009) == pszVersion) {
        ISteamApps* val = (ISteamApps*)real(hSteamUser, pszVersion);
        spdlog::info("SteamInternal_FindOrCreateUserInterface hooked ISteamApps {}", pszVersion);
        return Hookey_SteamApps(val);
    }

    // SteamUser v022/v023 (GetAuthTicketForWebApi shifted the vtable)
    if (strstr(pszVersion, STEAMUSER_INTERFACE_VERSION_022) == pszVersion ||
        strstr(pszVersion, STEAMUSER_INTERFACE_VERSION_023) == pszVersion) {
        ISteamUser* val = (ISteamUser*)real(hSteamUser, pszVersion);
        spdlog::info("SteamInternal_FindOrCreateUserInterface ISteamUser hook {}", pszVersion);
        return Hookey_SteamUser23(val);
    }
    // SteamUser v020/v021
    if (strstr(pszVersion, STEAMUSER_INTERFACE_VERSION_020) == pszVersion ||
        strstr(pszVersion, STEAMUSER_INTERFACE_VERSION_021) == pszVersion) {
        ISteamUser021* val = (ISteamUser021*)real(hSteamUser, pszVersion);
        spdlog::info("SteamInternal_FindOrCreateUserInterface ISteamUser(legacy) hook {}", pszVersion);
        return Hookey_SteamUser21(val);
    }
    auto val = real(hSteamUser, pszVersion);
    return val;
}

extern "C" void* S_CALLTYPE SteamInternal_CreateInterface(const char *pszVersion) {
    ensure_realdlsym();
     void* S_CALLTYPE (*real)(const char *pszVersion);
    *(void**)(&real) = resolve_real_symbol("SteamInternal_CreateInterface");
    spdlog::info("SteamInternal_CreateInterface called pszVersion: {}", pszVersion);
    if (real == NULL) {
        spdlog::error("SteamInternal_CreateInterface: no real implementation found");
        return NULL;
    }

    // Steamapps Interface call is hooked here (v008 and v009 share a vtable prefix, one wrapper is enough)
    if (strstr(pszVersion, STEAMAPPS_INTERFACE_VERSION_N008) == pszVersion ||
        strstr(pszVersion, STEAMAPPS_INTERFACE_VERSION_N009) == pszVersion) {
        ISteamApps* val = (ISteamApps*)real(pszVersion);
        spdlog::info("SteamInternal_CreateInterface hooked ISteamApps {}", pszVersion);
        return Hookey_SteamApps(val);
    }

    // SteamUser v022/v023 (GetAuthTicketForWebApi shifted the vtable)
    if (strstr(pszVersion, STEAMUSER_INTERFACE_VERSION_022) == pszVersion ||
        strstr(pszVersion, STEAMUSER_INTERFACE_VERSION_023) == pszVersion) {
        ISteamUser* val = (ISteamUser*)real(pszVersion);
        spdlog::info("SteamInternal_CreateInterface ISteamUser hook {}", pszVersion);
        return Hookey_SteamUser23(val);
    }

    // SteamUser v020/v021
    if (strstr(pszVersion, STEAMUSER_INTERFACE_VERSION_020) == pszVersion ||
        strstr(pszVersion, STEAMUSER_INTERFACE_VERSION_021) == pszVersion) {
        ISteamUser021* val = (ISteamUser021*)real(pszVersion);
        spdlog::info("SteamInternal_CreateInterface ISteamUser(legacy) hook {}", pszVersion);
        return Hookey_SteamUser21(val);
    }

    // SteamClient v021/v022/v023
    if (strstr(pszVersion, STEAMCLIENT_INTERFACE_VERSION_021) == pszVersion ||
        strstr(pszVersion, STEAMCLIENT_INTERFACE_VERSION_022) == pszVersion ||
        strstr(pszVersion, STEAMCLIENT_INTERFACE_VERSION_023) == pszVersion) {
        ISteamClient* val = (ISteamClient*)real(pszVersion);
        spdlog::info("SteamInternal_CreateInterface ISteamClient hook {}", pszVersion);
        return Hookey_SteamClient23(val);
    }

    // SteamClient v017-v020 (legacy, vtable compatible)
    if (strstr(pszVersion, STEAMCLIENT_INTERFACE_VERSION_017) == pszVersion ||
        strstr(pszVersion, STEAMCLIENT_INTERFACE_VERSION_018) == pszVersion ||
        strstr(pszVersion, STEAMCLIENT_INTERFACE_VERSION_019) == pszVersion ||
        strstr(pszVersion, STEAMCLIENT_INTERFACE_VERSION_020) == pszVersion) {
        ISteamClient020* val = (ISteamClient020*)real(pszVersion);
        spdlog::info("SteamInternal_CreateInterface ISteamClient(legacy) hook {}", pszVersion);
        return Hookey_SteamClient20(val);
    }

    auto val = real(pszVersion);
    return val;
}

// for older games
// NOTE: the v009/v023 headers define inline accessors with these names; we export our
// own symbols instead so old binaries that link SteamApps()/SteamUser() directly get hooked.
// The SteamClient() accessor is opt-in via [methods] hook_steamclient_accessor = true
// because hooking it historically broke PAYDAY 2 (Paradox launcher 'Not owned').
extern "C" ISteamClient *S_CALLTYPE SteamClient() {
    ensure_realdlsym();
    spdlog::info("SteamClient() called");
    void* S_CALLTYPE (*real)();
    *(void**)(&real) = resolve_real_symbol("SteamClient");
    if (real == NULL) {
        spdlog::error("SteamClient(): no real implementation found");
        return NULL;
    }
    ISteamClient* val = (ISteamClient*)real();
    if (ini["methods"]["hook_steamclient_accessor"] == "true") {
        spdlog::info("SteamClient() hooked (hook_steamclient_accessor=true)");
        return Hookey_SteamClient23(val);
    }
    return val;
}

// Newer SDKs create interfaces through SteamInternal_ContextInit; hook it so
// games that resolve it via dlsym get a consistent path. The real call is
// delegated unchanged - FindOrCreateUserInterface is already hooked.
extern "C" void* S_CALLTYPE SteamInternal_ContextInit(void *pContextInitData) {
    ensure_realdlsym();
    void* S_CALLTYPE (*real)(void *pContextInitData);
    *(void**)(&real) = resolve_real_symbol("SteamInternal_ContextInit");
    spdlog::info("SteamInternal_ContextInit called");
    if (real == NULL) {
        spdlog::error("SteamInternal_ContextInit: no real implementation found");
        return NULL;
    }
    return real(pContextInitData);
}

// for older games
// NOTE: the v009/v023 headers define inline accessors with these names; we export our
// own symbols instead so old binaries that link SteamApps()/SteamUser() directly get hooked.
extern "C" ISteamApps *S_CALLTYPE SteamApps() {
    ensure_realdlsym();
    spdlog::info("SteamApps() called");

    //get isteamapps
    void* S_CALLTYPE (*real)();
    *(void**)(&real) = resolve_real_symbol("SteamApps");
    if (real == NULL) {
        spdlog::error("SteamApps(): no real implementation found");
        return NULL;
    }
    ISteamApps* val = (ISteamApps*)real();
    //return val;
    return Hookey_SteamApps(val);
}
// for older games
extern "C" ISteamUser *S_CALLTYPE SteamUser() {
    ensure_realdlsym();
    spdlog::info("SteamUser() called");

    //get isteamuser
    void* S_CALLTYPE (*real)();
    *(void**)(&real) = resolve_real_symbol("SteamUser");
    if (real == NULL) {
        spdlog::error("SteamUser(): no real implementation found");
        return NULL;
    }
    ISteamUser* val = (ISteamUser*)real();
    //return val;
    // legacy accessor: games on old SDKs expect the SteamUser020/021 vtable
    return (ISteamUser*)Hookey_SteamUser21((ISteamUser021*)val);
}

// Used by SteamAPI_Init() to list loaded libraries when dlsym resolution fails.
static int printdliter(struct dl_phdr_info *info, size_t size, void *data) {
  printf("%s\n", info->dlpi_name);
  return 0;
}

extern "C" bool SteamAPI_Init()
{
    ensure_realdlsym();
    std::string creaminipath = "cream_api.ini";
    // for developers: enable these 2 lines if you want to log output to a file
    // auto logger = std::make_shared<spdlog::sinks::basic_file_sink_mt>("creamlinux_log.txt", true);
    // spdlog::default_logger().get()->sinks().push_back(logger);

    auto env = std::getenv("CREAM_CONFIG_PATH");
    //f env exists, use it
    if (env != NULL) {
        // Accept both a path to the ini file and a directory containing cream_api.ini
        creaminipath = resolve_config_path(env);
    }

    load_config(creaminipath);
    // [config] logging = false silences all spdlog output (stderr)
    if (ini["config"]["logging"] == "false") {
        spdlog::set_level(spdlog::level::off);
    }
    spdlog::info("SteamAPI_Init called in PID {0}", getpid());

    // finish api call
    // the spaghetti below this comment is calling the original Init function
    // can probably be simplified but i'm no c++ expert
    bool (*real)();
    *(void**)(&real) = resolve_real_symbol("SteamAPI_Init");
    if (real == NULL) {
        spdlog::error("SteamAPI_Init failed; no real implementation found");
        spdlog::error("Listing open libraries.");
        dl_iterate_phdr(printdliter, NULL);
        return false;
    }
    spdlog::info("Calling real SteamAPI_Init");
    auto retval = real();
    spdlog::info("SteamAPI_Init returned {0}", retval);

    return retval;
}

//TODO: add a flag to allow users to disable the dlsym hooking method
extern "C" void *dlsym(void *handle, const char *name)
{
    // filelog->info("modified dlsym called with {0}", name); // enable dlsym logging for quirky use cases (Proton, mono apps)

    ensure_realdlsym();

    /* my target binary is even asking for dlsym() via dlsym()... */
    if (!strcmp(name,"dlsym"))
        return (void*)dlsym;

    if (!strcmp(name, "SteamAPI_Init") && handle != RTLD_NEXT) {
        spdlog::info("returning custom impl for {0}", name);
        spdlog::info("custom: {0}, real: {1}", (void *)SteamAPI_Init, real_dlsym(RTLD_NEXT, "SteamAPI_Init"));
        return (void *)SteamAPI_Init;
    }
    if (!strcmp(name, "SteamInternal_CreateInterface") && handle != RTLD_NEXT) {
        spdlog::info("returning custom impl for {0}", name);
        spdlog::info("custom: {0}, real: {1}", (void *)SteamInternal_CreateInterface, real_dlsym(RTLD_NEXT, "SteamInternal_CreateInterface"));
        return (void *)SteamInternal_CreateInterface;
    }
    if (!strcmp(name, "SteamInternal_ContextInit") && handle != RTLD_NEXT) {
        spdlog::info("returning custom impl for {0}", name);
        return (void *)SteamInternal_ContextInit;
    }
    // enabling this makes some games (golf with your friends) start calling non-existing functions
    //TODO: add a setting to let users use this as a hooking method
    // if (!strcmp(name, "CreateInterface") && handle != RTLD_NEXT) {
    //     filelog->info("returning custom impl for {0}", name);
    //     filelog->info("custom: {0}, real: {1}", (void *)CreateInterface, real_dlsym(RTLD_NEXT, "CreateInterface"));
    //     return (void *)CreateInterface;
    // }

    // Flat API interposition (issue #60): Mono-based Steamworks.NET games
    // (e.g. Battletech) resolve the flat API via dlsym(handle) on the
    // already-loaded libsteam_api.so, which bypasses LD_PRELOAD symbol
    // interposition entirely. Hand out our DLC-related flat hooks for those
    // names so the unlock logic applies there too. RTLD_NEXT stays real.
    if (handle != RTLD_NEXT) {
        if (!strcmp(name, "SteamAPI_ISteamApps_GetDLCCount"))
            return (void *)SteamAPI_ISteamApps_GetDLCCount;
        if (!strcmp(name, "SteamAPI_ISteamApps_BIsDlcInstalled"))
            return (void *)SteamAPI_ISteamApps_BIsDlcInstalled;
        if (!strcmp(name, "SteamAPI_ISteamApps_BIsSubscribedApp"))
            return (void *)SteamAPI_ISteamApps_BIsSubscribedApp;
        if (!strcmp(name, "SteamAPI_ISteamApps_BGetDLCDataByIndex"))
            return (void *)SteamAPI_ISteamApps_BGetDLCDataByIndex;
        if (!strcmp(name, "SteamAPI_ISteamUser_UserHasLicenseForApp"))
            return (void *)SteamAPI_ISteamUser_UserHasLicenseForApp;
    }

    return real_dlsym(handle,name);
}
