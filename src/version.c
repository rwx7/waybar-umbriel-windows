/* Umbriel window-minimap module for Waybar — the build's version stamp.
 *
 * The string lives in its own section so a release artifact can be identified
 * without loading it: `readelf -p .note.umbriel.version waybar-umbriel-windows.so`
 * prints it, and `strings` finds it too. It stays a local symbol like every other
 * internal one, because src/exports.map leaves only Waybar's six wbcffi_* names
 * in the dynamic table.
 */
#include "version.h"

#if defined(__GNUC__)
__attribute__((used, section(".note.umbriel.version")))
#endif
/* The leading NUL separates the stamp from whatever byte precedes this section in
 * the linked file, so even raw `strings` sees the version as its own line. */
const char wnw_version_stamp[] = "\0" WNW_VERSION;
