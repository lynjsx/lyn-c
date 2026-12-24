#ifndef LYN_LANG_H
#define LYN_LANG_H

/* What differs between the languages that share this core: the two ends of their file names (both mean the same; new files
 * get the first unless lyn.json says "extension"), the command. */
#define LYN_EXT_NAME       "lync"             /* as "extension" in lyn.json has them: without the dot */
#define LYN_EXT_SHORT_NAME "lc"
#define LYN_EXT            "." LYN_EXT_NAME
#define LYN_EXT_SHORT      "." LYN_EXT_SHORT_NAME
#define LYN_SRC_EXT    ".c"
#define LYN_TOOL       "lync"
#define LYN_BOOTSTRAP  1       /* lyn.json has "bootstrap" */
/* What the compiler writes in the cache folder (lyn_clear.c says how to read it). A new name there belongs in this list:
 * `clear` deletes nothing else in a folder that the app shares with others. */
#define LYN_CACHE_NAMES "bin/app_#.*", "bin/new_%_#.*", "gen/mod_%.c\n/* Made by lync", "gen/lyn_manifest.c\n/* Made by lync", "sdk/lyn.h", "sdk/lyn_*.h"
#define LYN_FILES_UPPER false              /* do the files of pages begin with a capital? */

#endif
