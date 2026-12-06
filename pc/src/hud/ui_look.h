/* The classic UI's look as data: pc/assets/ui/classic_<name>.json (the bounce curves, digit cells, colours and
 * layout the plugin and the renderer's UI pass both evaluate). Read once per name; null when the file is missing
 * or does not parse. */
#ifndef ROOD_HUD_UI_LOOK_H
#define ROOD_HUD_UI_LOOK_H
#include "light_prefabs.h"

const prefab::Json* pc_ui_look(const char* name);

#endif
