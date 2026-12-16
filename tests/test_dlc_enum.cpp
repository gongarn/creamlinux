// Unit tests for make_dlc_enumeration() (src/config.cpp): the DLC list a game
// sees through ISteamApps::GetDLCCount/BGetDLCDataByIndex.
//
// Regression: EU4 (Clausewitz) decides which DLC are installed from this
// enumeration alone, so DLC missing from it stayed disabled even with
// unlockall = true. Steam reported only 64 DLC for EU4 (last one 642780), so
// every expansion from Cradle of Civilization (721340) onwards was invisible
// to the game while the ownership hooks answered "owned".

#include <cstdio>
#include <string>
#include <tuple>
#include <vector>

#include "../src/config.h"

static int failures = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL: %s (line %d): %s\n", __FILE__, __LINE__,    \
                    msg);                                                      \
            failures++;                                                        \
        } else {                                                               \
            printf("ok: %s\n", msg);                                           \
        }                                                                      \
    } while (0)

static std::vector<std::tuple<int, std::string>> ini_list() {
    return {{241369, "Europa Universalis IV: Conquest of Paradise"},
            {721340, "Europa Universalis IV: Cradle of Civilization"},
            {2854750, "Europa Universalis IV: Winds of Change"}};
}

static bool contains(const std::vector<DlcEntry>& list, AppId_t id) {
    for (const DlcEntry& entry : list) {
        if (entry.id == id) return true;
    }
    return false;
}

int main() {
    // --- without unlockall: the [dlc] list is the whole answer --------------
    {
        std::vector<DlcEntry> list = make_dlc_enumeration({}, ini_list(), false);
        CHECK(list.size() == 3, "non-unlockall: one entry per listed DLC");
        CHECK(list[0].id == 241369 && list[0].name ==
                                          "Europa Universalis IV: Conquest of Paradise",
              "non-unlockall: order and name come from the ini");
        CHECK(list[0].available && list[2].available,
              "non-unlockall: entries are reported as available");
    }

    // --- unlockall: Steam entries first, missing ini ids appended -----------
    {
        std::vector<DlcEntry> steam = {{241369, false, "Steam name"},
                                       {486570, true, "Rights of Man"}};
        std::vector<DlcEntry> list = make_dlc_enumeration(steam, ini_list(), true);
        CHECK(list.size() == 4, "unlockall: Steam entries plus missing ini ids");
        CHECK(list[0].id == 241369 && list[0].name == "Steam name",
              "unlockall: Steam entry kept as-is (name)");
        CHECK(list[0].available == false,
              "unlockall: Steam entry keeps its availability flag");
        CHECK(list[1].id == 486570, "unlockall: Steam order preserved");
        CHECK(contains(list, 721340) && contains(list, 2854750),
              "unlockall: ini-only ids (EU4 expansions since 721340) appended");
        CHECK(!contains(list, 0), "unlockall: no empty entry created");
    }

    // --- unlockall: duplicate ini ids are appended only once ---------------
    {
        std::vector<std::tuple<int, std::string>> dup = {
            {721340, "Cradle of Civilization"},
            {721340, "Cradle of Civilization"},
            {721340, "Cradle of Civilization"}};
        std::vector<DlcEntry> list = make_dlc_enumeration({}, dup, true);
        CHECK(list.size() == 1, "unlockall: duplicate ini ids are deduplicated");
    }

    // --- unlockall: Steam already reports every listed id ------------------
    {
        std::vector<DlcEntry> steam = {{241369, true, "a"},
                                       {721340, true, "b"},
                                       {2854750, true, "c"}};
        std::vector<DlcEntry> list = make_dlc_enumeration(steam, ini_list(), true);
        CHECK(list.size() == 3, "unlockall: nothing appended when Steam is complete");
        CHECK(list[1].name == "b", "unlockall: Steam names win over ini names");
    }

    // --- empty inputs ------------------------------------------------------
    {
        CHECK(make_dlc_enumeration({}, {}, true).empty(),
              "unlockall: empty inputs give an empty list");
        CHECK(make_dlc_enumeration({}, {}, false).empty(),
              "non-unlockall: empty inputs give an empty list");
    }

    if (failures == 0) {
        printf("\nAll tests passed.\n");
        return 0;
    }
    printf("\n%d test(s) FAILED.\n", failures);
    return 1;
}
