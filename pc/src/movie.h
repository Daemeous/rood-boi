/* The intro movie as a host stream player (T21). The game (TITLE 22C.c) starts TITLE.STR and runs its own timing words (the display
 * limit, Start to skip, the stop) around it; the player reads the stream from the asset catalog as a timeline in the game's time, plays
 * its XA audio through the SPU's CD input as it comes due, assembles each frame from the stream by index when it is due, decodes it
 * (str_decode.c) into a host picture and shows it through the present chain. */
#ifndef PC_MOVIE_H
#define PC_MOVIE_H

/* Starts the stream at its first sector with the CD input reset. */
void pc_movie_start(int asset);
/* Rebuilds host video buffers after the saved state and SPU are restored. */
void pc_movie_restore(void);

enum pc_movie_step_result {
    PC_MOVIE_LIMIT,
    PC_MOVIE_SKIP,
    PC_MOVIE_WAIT,
    PC_MOVIE_PRIMED,
};
/* Call after each vsync. PRIMED marks the tick when the first frame was
 * taken, which the game uses as shown_at on subsequent calls. On a picture's
 * display tick: poll, check the limit, show, unmask after every picture
 * following the first, then check the newly pressed buttons for a skip. */
enum pc_movie_step_result pc_movie_step(unsigned (*poll)(void), void (*unmask)(void),
    unsigned shown_at, int limit, unsigned skip);
/* Ends the stream and clears its audio. */
void pc_movie_stop(void);
/* Once per vsync (boot_runtime.c): the movie's time moves a field, and the sound that came due plays. */
void pc_movie_tick(void);
/* The picture on show as the presenters and the screenshot read it: 320 x 224 pixels of R, G, B bytes, rows from the top; NULL when no
 * movie picture is on show. */
const unsigned char* pc_movie_picture(void);
#endif
