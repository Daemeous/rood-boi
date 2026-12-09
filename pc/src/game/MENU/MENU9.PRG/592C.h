#pragma once

void vs_menu9_loadZudFile(int id);
int vs_menu9_parseZudFile(void);
void vs_menu9_freeZudFile();
/* For the modern menus' Bestiary viewer (pc/src/ui/bestiary_bridge.c): see 592C.c. */
int vs_menu9_zudCount(void);
int vs_menu9_zudHeapBytes(int id, int* file, int* buffer);
int vs_menu9_zudVariant(int id);
