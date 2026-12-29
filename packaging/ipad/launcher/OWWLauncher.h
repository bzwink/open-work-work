/* OWWLauncher.h - the iPad launcher shown before the engine starts.
 *
 * A jagged diagonal split-screen (Reign of Chaos left, The Frozen Throne
 * right, the unselected side desaturated): tap once to highlight an
 * edition in full color, tap again to play. A settings panel drops from
 * the top-right corner with the game-file status and an MPQ import
 * picker, so the whole setup can be done on the iPad itself once the
 * player has their 1.29.2 files somewhere the Files app can reach.
 */
#ifndef OWW_LAUNCHER_H
#define OWW_LAUNCHER_H

#ifdef __cplusplus
extern "C" {
#endif

/* Shows the launcher and blocks until the player chooses an edition.
 * documents_dir is the app's Files-visible Documents folder, where the
 * MPQ archives live and imports are copied to. On a play choice returns
 * 1 and sets *edition_tft (1 = The Frozen Throne, 0 = Reign of Chaos).
 * Returns 0 only if the launcher could not be shown at all. */
int OWW_iOSLauncherRun(const char *documents_dir, int *edition_tft);

#ifdef __cplusplus
}
#endif

#endif
