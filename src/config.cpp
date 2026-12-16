#include "config.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

#include "spdlog/spdlog.h"

std::vector<std::tuple<int, std::string>> dlcs;
mINI::INIStructure ini;

bool is_dlc_unlocked(AppId_t appID) {
    return std::find_if(
        std::begin(dlcs),
        std::end(dlcs),
        [&](const std::tuple<int, std::string>& a) { return std::get<0>(a) == appID; }) != std::end(dlcs);
}

bool is_unlockall() {
    return ini["config"]["unlockall"] == "true";
}

void load_config(const std::string& creaminipath) {
    spdlog::info("Reading config from {}", creaminipath);

    // SteamAPI_Init can run several times per process (Clausewitz titles
    // re-init Steam on launcher/mod changes). Without resetting, every call
    // would append the [dlc] section again and the DLC enumeration would grow
    // with duplicate ids.
    dlcs.clear();
    ini.clear();

    mINI::INIFile file(creaminipath);

    // Open ini file
    file.read(ini);
    // Find dlc's and add to vector
    for (std::pair<std::string, std::string> entry : ini["dlc"]) {
        auto dlctuple = std::make_tuple(stoi(entry.first), entry.second);
        dlcs.push_back(dlctuple);
        spdlog::info("Added dlc with id: {0}, name: {1}", entry.first, entry.second);
    }
}

std::vector<DlcEntry> make_dlc_enumeration(
    std::vector<DlcEntry> steam_entries,
    const std::vector<std::tuple<int, std::string>>& ini_dlcs,
    bool unlockall) {
    // Without unlockall the [dlc] section is the whole answer, exactly as
    // before: every listed id is reported as available/installed.
    if (!unlockall) {
        std::vector<DlcEntry> list;
        list.reserve(ini_dlcs.size());
        for (const auto& dlc : ini_dlcs) {
            list.push_back(DlcEntry{(AppId_t)std::get<0>(dlc), true, std::get<1>(dlc)});
        }
        return list;
    }

    // unlockall: keep Steam's own entries (games look up their DLC by id and
    // rely on Steam's names/order) and append the listed ids Steam does not
    // report at all - those are the ones that otherwise stay disabled.
    std::vector<DlcEntry> list = std::move(steam_entries);
    for (const auto& dlc : ini_dlcs) {
        const AppId_t id = (AppId_t)std::get<0>(dlc);
        const bool known = std::find_if(
                               list.begin(), list.end(),
                               [&](const DlcEntry& entry) { return entry.id == id; }) != list.end();
        if (!known) {
            list.push_back(DlcEntry{id, true, std::get<1>(dlc)});
        }
    }
    return list;
}

std::string resolve_config_path(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        return path + "/cream_api.ini";
    }
    return path;
}
