// Minimal stand-in for a privately loaded libsteam_api.so: the CK3 launcher's
// Electron/greenworks dlopen()s its own SDK copy with RTLD_LOCAL, so the
// symbols are invisible to RTLD_NEXT inside the creamlinux hooks. Every
// function returns the address of one static marker so the test can tell
// whose implementation actually ran.

static char marker = 0;

extern "C" {

void* cream_test_marker() { return &marker; }

void* SteamInternal_ContextInit(void* data) { return &marker; }
void* SteamInternal_CreateInterface(const char* version) { return &marker; }
void* SteamInternal_FindOrCreateUserInterface(int user, const char* version) { return &marker; }
bool SteamAPI_Init() { return true; }

}
