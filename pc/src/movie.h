/* The intro movie as a host stream player (T19: movies outside the emulated drive). The game (TITLE 22C.c) starts TITLE.STR and runs its
 * own timing words (the display limit, Start to skip, the stop) around it; the player reads the stream from the asset catalog, plays its
 * XA audio through the SPU's CD input, assembles and decodes the frames (str_decode.c) into a host picture and shows it through the
 * present chain. No drive, no ring, no MDEC, no VRAM strips. */
#ifndef PC_MOVIE_H
#define PC_MOVIE_H
#include <stddef.h>

/* The memory a playing movie needs (the game's heap: it is part of the game state, so a save state or rewind taken during the movie
 * carries it): the Huffman table, the frames waiting, the decoded codes and the pictures. */
size_t pc_movie_work_size(void);
/* Starts the stream of catalog asset `asset` (its first sector, the sector clock at zero, the CD input reset), then waits (vsyncs)
 * for its first frame and holds it. `build_table` is the game's own Huffman table builder (libpress DecDCTvlcBuild); the game passes its
 * functions in (`poll`, `unmask`) because the player is host code and the game's are not its to link against. */
void pc_movie_start(int asset, void* work, void (*build_table)(unsigned short*));
/* The playing loop, as the title ran it: a picture for the frame held, the next frame awaited, one vsync, `poll` (the game's pad
 * read; returns the buttons newly pressed), then the picture shown. Returns 0 when VSync(-1) - shown_at reaches `limit`, 1 when a
 * button of `skip` is pressed. The first picture is shown with the display masked: `unmask` (SetDispMask(1)) is called after the
 * second and each later one. */
int pc_movie_play(unsigned (*poll)(void), void (*unmask)(void), unsigned shown_at, int limit, unsigned skip);
/* Ends the stream (its sound stops; the work is the game's to free). */
void pc_movie_stop(void);
/* Once per vsync (boot_runtime.c, after the drive's tick): this field's sectors. */
void pc_movie_tick(void);
/* The picture on show as the presenter and the screenshot read it: 1024 x 512 halfwords with the display's rows of R, G, B bytes at
 * their start (the packing of the 24-bit display mode); NULL when no movie picture is on show. */
const unsigned short* pc_movie_surface(void);
#endif
