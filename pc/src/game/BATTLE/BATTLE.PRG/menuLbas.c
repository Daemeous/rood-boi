#include "build/src/include/lbas.h"
#include "build/src/include/asset_ids.h"
#include "lbaMacros.h"
#include "pc/src/game/SLUS_010.40/main.h"

// The main menu with its background (MENUBG.BIN) after it: main.c reads each from its own file
vs_main_AssetFile _menuFiles[] = { { VS_MAINMENU_PRG_ASSET, VS_MAINMENU_PRG_SIZE + VS_MENUBG_BIN_SIZE },
    mkAssetFile(MENU0_PRG), mkAssetFile(MENU1_PRG), mkAssetFile(MENU2_PRG),
    mkAssetFile(MENU3_PRG), mkAssetFile(MENU4_PRG), mkAssetFile(MENU5_PRG),
    mkAssetFile(MENU7_PRG), mkAssetFile(MENU8_PRG), mkAssetFile(MENU9_PRG),
    mkAssetFile(MENUE_PRG), { VS_MENUA_PRG_ASSET, 0 }, mkAssetFile(MENUB_PRG),
    mkAssetFile(MENUC_PRG), mkAssetFile(MENUD_PRG), mkAssetFile(MENUF_PRG) };
