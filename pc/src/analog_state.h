/* Analog movement's state that carries from frame to frame (analog_move.c): in its own unit so that save states and
 * rewinds keep it (build_boot.py STATE_HOST_UNITS: its .data is game state). */
#ifndef ANALOG_STATE_H
#define ANALOG_STATE_H

#define PC_ANALOG_ACTORS 17

struct pc_analog_state {
    int sticky;                              /* the last movement input was the stick (not the D-pad) */
    int latch;                               /* the tile direction interaction last chose (-1: none) */
    int anim_acc;                            /* Ashley's stride playback fraction (1/256 frame) */
    float last_stick[2];                     /* the left stick the last live frame read (a photo render's stick) */
    int remainders[PC_ANALOG_ACTORS][2];     /* each actor's lost step fractions (units / 0x1000000) */
    struct pc_actor_sub { /* where an actor truly is past its whole-unit position (analog_move.c pc_actor_subunit_offset) */
        int at[3];        /* the position the fraction belongs to */
        int valid;        /* at and sub are set (the actor has not been moved by anything else since) */
        float sub[3];     /* units, |sub| < 1 */
        int ease;         /* an eased move is being followed (the fields below) */
        int start[3];     /* its start, the displacement it covers, the frames it takes and those done */
        int delta[3], frames, done;
        float gain[3];    /* what share of the distance to the uniform move is drawn (1 unless the game strays a unit or more from it) */
    } subunit[PC_ANALOG_ACTORS];
};
extern struct pc_analog_state pc_analog_st;

#endif
