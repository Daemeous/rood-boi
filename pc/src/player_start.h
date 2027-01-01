#ifndef PLAYER_START_H
#define PLAYER_START_H
/* A start without a launcher: the executable double-clicked, or run from any folder.
 *
 * pc_home_folder: the game reads its own files (pc/assets, lighting, the fonts, the plugins) and keeps the player's (pc/user, pc/save) by
 * paths from the working directory. When that has no pc/assets, the executable's folder, or the nearest one above it that has
 * them, becomes the working directory (a checkout's executable is in pc/build/boot64). Paths the environment gives keep their meaning.
 *
 * pc_player_start: a start with no arguments at all (and no ROOD_TEST) is a player's: 1, and a window opens. What pc/run-game.sh and play.bat
 * set is set here when it is not already: ROOD_SETTINGS, so that settings are kept. It is pc/user/settings.cfg in the game's folder, or, when
 * nothing can be written there (an installed game), settings.cfg in the user's folder (content_root.h user_dir), with the saves, the save
 * states and the photos beside it. A start with arguments is a launcher's, a developer's or a test's: 0, nothing is set. */
#ifdef __cplusplus
extern "C" {
#endif
void pc_home_folder(void);
int pc_player_start(int argc);
extern int pc_player_started; /* what it returned */
#ifdef __cplusplus
}
#endif
#endif
