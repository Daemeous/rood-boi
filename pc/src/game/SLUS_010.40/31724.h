#pragma once
#include <stddef.h>
#include <libgte.h>

void vs_main_setGeomScreen(int);
void vs_main_setGeomOffset(int, int);
void vs_core_mathMultiplyMatrixIntoRight(MATRIX* pitchMatrix, MATRIX* cameraMatrix);

extern u_short const _trig_table[1026];
