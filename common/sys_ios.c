/* iOS/iPadOS startup helpers: Files-visible Documents directory and pre-engine UIKit launcher. */
#include "common/common.h"
#include "common/online.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#if defined(__APPLE__) && (TARGET_OS_IPHONE || TARGET_IPHONE_SIMULATOR)
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include "../packaging/ipad/launcher/OWWLauncher.h"

/* The Files-visible Documents folder is both the data import drop point and the writable home. */
bool Sys_iOSDocumentsDir(string_t out, size_t out_size) {
    cstring_t home = getenv("HOME");
    if (!home || !*home) return false;
    snprintf(out, out_size, "%s/Documents", home);
    return true;
}

/* The Documents folder always exists; check for war3.mpq explicitly (case-insensitive on iOS). */
static bool Sys_iOSHasWarcraftArchive(cstring_t dirname) {
    DIR *dir = opendir(dirname);
    struct dirent *entry;
    bool found = false;
    if (!dir) return false;
    while (!found && (entry = readdir(dir)) != NULL) found = !strcasecmp(entry->d_name, "war3.mpq");
    closedir(dir);
    return found;
}

bool Sys_iOSInitData(cstring_t *data_dir) {
    PATHSTR ios_data_dir = { 0 };
    if ((!*data_dir || !**data_dir || !Sys_iOSHasWarcraftArchive(*data_dir)) &&
        Sys_iOSDocumentsDir(ios_data_dir, sizeof(ios_data_dir))) {
        Cvar_Set("data", ios_data_dir);
        *data_dir = Cvar_String("data", "");
        fprintf(stderr, "iOS data directory: %s\n", *data_dir);
    }
    int edition_tft = 0;
    if (!OWW_iOSLauncherRun(*data_dir, &edition_tft)) return false;
    Cvar_Set("fs_expansion", edition_tft ? "1" : "0");
    fprintf(stderr, "iOS launcher edition: %s\n", edition_tft ? "The Frozen Throne" : "Reign of Chaos");
    return true;
}

void Sys_iOSSetApplicationActive(bool active) { Online_SetApplicationActive(active); }
#else
bool Sys_iOSDocumentsDir(string_t out, size_t out_size) { (void)out; (void)out_size; return false; }
bool Sys_iOSInitData(cstring_t *data_dir) { (void)data_dir; return true; }
void Sys_iOSSetApplicationActive(bool active) { (void)active; }
#endif
