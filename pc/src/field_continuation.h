#ifndef ROOD_FIELD_CONTINUATION_H
#define ROOD_FIELD_CONTINUATION_H

/* The active phase has returned to the root dispatcher at this field cut. */
extern int vs_main_phaseFieldWait;
void pc_main_run_phases(int resume);

#endif
