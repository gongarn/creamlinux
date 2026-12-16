#pragma once

#include <string>
#include <tuple>
#include <vector>

#include "ext/ini.h"
#include "ext/steam/steamtypes.h"

// DLC list loaded from cream_api.ini ([dlc] section: "<appid> = <name>").
extern std::vector<std::tuple<int, std::string>> dlcs;
// Parsed cream_api.ini structure (also holds [methods]/[config] toggles).
extern mINI::INIStructure ini;

// Returns true if the given appID is present in the cream_api.ini [dlc] list.
bool is_dlc_unlocked(AppId_t appID);

// Returns true when [config] unlockall is enabled: every DLC the game knows
// about is treated as installed, no ID list required.
bool is_unlockall();

// One DLC entry as exposed through ISteamApps::GetDLCCount/BGetDLCDataByIndex.
struct DlcEntry {
    AppId_t id;
    bool available;
    std::string name;
};

// Builds the DLC list games see when they enumerate DLC through Steam.
//
// Clausewitz games (EU4) derive the "installed DLC" set from this enumeration
// rather than from BIsDlcInstalled/BIsSubscribedApp, so a DLC that Steam does
// not report in the list stays disabled even though the ownership hooks answer
// true. Steam's own list can lag behind reality (EU4: it stops at 642780, so
// every expansion since Cradle of Civilization was missing). With unlockall the
// Steam entries are therefore kept first (games rely on their order and names)
// and every [dlc] id Steam does not report is appended, deduplicated by id.
std::vector<DlcEntry> make_dlc_enumeration(
    std::vector<DlcEntry> steam_entries,
    const std::vector<std::tuple<int, std::string>>& ini_dlcs,
    bool unlockall);

// Reads the ini file and fills the global dlcs vector.
void load_config(const std::string& creaminipath);

// Resolves a user-supplied CREAM_CONFIG_PATH (file or directory) to the ini
// file path: appends /cream_api.ini when the path is a directory.
std::string resolve_config_path(const std::string& path);
