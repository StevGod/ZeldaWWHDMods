#ifndef AUTO_TRACKER_ITEMS_H
#define AUTO_TRACKER_ITEMS_H

#include <stdbool.h>

#include "logic_data.h"

/*
 * Reads the save file in play and fills, for every logic item (LG_ITEMS of them):
 *   sure[i]  how many of it the save proves the player has;
 *   most[i]  the most the player could have: equal to sure for everything the save shows, and large for items the
 *            save cannot show (treasure charts, Tingle statues, trading-quest items) and for small keys, which the
 *            game removes from the save when a door uses them.
 * Returns false while no save file is loaded.
 */
bool read_items_from_save(short* sure, short* most);

#endif
