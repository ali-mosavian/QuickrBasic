/* The app's demos in the user's folder: copied where missing, kept fresh where not edited.
 *
 * # How it works
 * MANIFEST in the user's folder lists each file the app put there, by its path, with the hash of
 * its bytes then (FNV-1a). A file there that still hashes the same was not edited: the app's, if
 * newer, takes its place. One edited since stays. One from before the manifest that is unlike the
 * app's moves to old/, the app's in its place: its edits, if any, kept there.
 */
#ifndef PLAT_HOST_DEMOS_H
#define PLAT_HOST_DEMOS_H

/* The files of folder from, and of its folders, refreshed in folder to: the demos and the modules
   they import, which sit in a folder beside them. */
void demos_refresh(const char *from, const char *to);
#endif
