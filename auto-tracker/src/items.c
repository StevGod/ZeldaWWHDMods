#include "items.h"

#include "wwhd_guest.h"
#include "collected.h"
#include "wwhd/save.h"

/*
 * Offsets are relative to the start of the save data (the save-info pointer + WWHD_OFFSET_save_info). They are the
 * ones the port's own progress page reads (runtime/src/mods/game_progress.h, checked on HD saves).
 */
#define OFF_MAX_LIFE      0x00  /* u16, quarter hearts */
#define OFF_WALLET        0x12  /* 0 = 500, 1 = 1000, 2 = 5000 rupees */
#define OFF_MAX_MAGIC     0x13  /* 0, 16 or 32 */
#define OFF_ITEMS         0x3C  /* 21 slots of one byte; 0xFF is empty */
#define OFF_GOT_ITEMS     0x51  /* per-inventory_slot_item "got" bits; the bow's hold the Fire & Ice and Light Arrows */
#define OFF_ARROW_MAX     0x6F
#define OFF_BOMB_MAX      0x70
#define OFF_COLLECT       0xB4  /* swords, shields, Power Bracelets */
#define OFF_SONGS         0xBD  /* 6 bits */
#define OFF_TRIFORCE      0xBE  /* 8 bits */
#define OFF_PEARLS        0xBF  /* 3 bits: Nayru, Din, Farore */
#define OFF_STAGES        0x380 /* stage table, 0x24 bytes each */
#define STAGE_SIZE        0x24
#define STAGE_KEYS        0x20  /* small keys in hand (s8) */
#define STAGE_ITEMS       0x21  /* save_bit_is_set 2: Big Key */
#define OFF_STAGE_COPY    0x778 /* working copy of the stage in play */
#define OFF_STAGE_NO      0x79C /* its stage number (s8) */

#define EMPTY_SLOT 0xFF
#define UNKNOWN_MOST 99

typedef volatile const unsigned char* Save;

static unsigned int save_bit_is_set(Save d, unsigned int off, unsigned int n) {
    return (d[off] >> n) & 1u;
}

static unsigned int inventory_slot_item(Save d, unsigned int n) {
    return d[OFF_ITEMS + n];
}

/* Small keys in a dungeon's stage entry; while the player is inside it, the working copy is the live one. */
static int small_key_count(Save d, int stage) {
    int value = (signed char)d[OFF_STAGES + stage * STAGE_SIZE + STAGE_KEYS];

    if ((signed char)d[OFF_STAGE_NO] == stage) {
        value = (signed char)d[OFF_STAGE_COPY + STAGE_KEYS];
    }
    return value < 0 ? 0 : value;
}

static int big_key_count(Save d, int stage) {
    unsigned int v = d[OFF_STAGES + stage * STAGE_SIZE + STAGE_ITEMS];

    if ((signed char)d[OFF_STAGE_NO] == stage) {
        v |= d[OFF_STAGE_COPY + STAGE_ITEMS];
    }
    return (v >> 2) & 1u;
}

bool read_items_from_save(short* sure, short* most) {
    unsigned int base = WWHD_GAME_DATA(WWHD_ADDR_save_info_pointer, u32);
    unsigned int max_life;
    unsigned int i, sword, shield, bow, bow_got, sail, picto, bombs, arrows, magic;
    Save d;

    if (base == 0) {
        return false;
    }

    max_life = dComIfGs_player_status_a.max_life;
    if (max_life < 12 || max_life > 80) {
        return false; /* no save file loaded */
    }

    d = (Save)(base + WWHD_OFFSET_save_info);

    for (i = 0; i < LG_ITEMS; i++) {
        sure[i] = 0;
        most[i] = i < LG_TRACKED ? 0 : UNKNOWN_MOST;
    }

    sure[LG_HEARTS] = (short)(max_life / 4);

    /* Progressive items: how far along each chain the player is. */
    sword = save_bit_is_set(d, OFF_COLLECT, 3) ? 4 : save_bit_is_set(d, OFF_COLLECT, 2) ? 3 : save_bit_is_set(d, OFF_COLLECT, 1) ? 2 : save_bit_is_set(d, OFF_COLLECT, 0);
    shield = save_bit_is_set(d, OFF_COLLECT + 1, 1) ? 2 : save_bit_is_set(d, OFF_COLLECT + 1, 0);

    bow = inventory_slot_item(d, 12);
    bow_got = d[OFF_GOT_ITEMS + 12];
    if (bow == EMPTY_SLOT) {
        sure[LG_PROGRESSIVE_BOW] = 0;
    } else if ((bow_got & 4) || bow == 0x36) {
        sure[LG_PROGRESSIVE_BOW] = 3;
    } else if ((bow_got & 2) || bow >= 0x35) {
        sure[LG_PROGRESSIVE_BOW] = 2;
    } else {
        sure[LG_PROGRESSIVE_BOW] = 1;
    }

    sail = inventory_slot_item(d, 1);
    sure[LG_PROGRESSIVE_SAIL] = sail == 0x77 ? 2 : (sail == EMPTY_SLOT ? 0 : 1);

    picto = inventory_slot_item(d, 8);
    sure[LG_PROGRESSIVE_PICTO_BOX] = picto == 0x26 ? 2 : (picto == EMPTY_SLOT ? 0 : 1);

    bombs = d[OFF_BOMB_MAX];
    arrows = d[OFF_ARROW_MAX];
    magic = d[OFF_MAX_MAGIC];

    sure[LG_PROGRESSIVE_SWORD] = (short)sword;
    sure[LG_PROGRESSIVE_SHIELD] = (short)shield;
    sure[LG_PROGRESSIVE_WALLET] = d[OFF_WALLET] > 2 ? 2 : d[OFF_WALLET];
    sure[LG_PROGRESSIVE_BOMB_BAG] = bombs >= 99 ? 2 : (bombs >= 60 ? 1 : 0);
    sure[LG_PROGRESSIVE_QUIVER] = arrows >= 99 ? 2 : (arrows >= 60 ? 1 : 0);
    sure[LG_PROGRESSIVE_MAGIC_METER] = magic >= 32 ? 2 : (magic > 0 ? 1 : 0);

    /* Items that sit in one inventory inventory_slot_item under their own ID. */
    sure[LG_WIND_WAKER]     = inventory_slot_item(d, 2) == 0x22;
    sure[LG_GRAPPLING_HOOK] = inventory_slot_item(d, 3) == 0x25;
    sure[LG_SPOILS_BAG]     = inventory_slot_item(d, 4) == 0x24;
    sure[LG_BOOMERANG]      = inventory_slot_item(d, 5) == 0x2D;
    sure[LG_DEKU_LEAF]      = inventory_slot_item(d, 6) == 0x34;
    sure[LG_IRON_BOOTS]     = inventory_slot_item(d, 9) == 0x29;
    sure[LG_MAGIC_ARMOR]    = inventory_slot_item(d, 10) == 0x2A;
    sure[LG_BAIT_BAG]       = inventory_slot_item(d, 11) == 0x2C;
    sure[LG_BOMBS]          = inventory_slot_item(d, 13) == 0x31;
    sure[LG_DELIVERY_BAG]   = inventory_slot_item(d, 18) == 0x30;
    sure[LG_HOOKSHOT]       = inventory_slot_item(d, 19) == 0x2F;
    sure[LG_SKULL_HAMMER]   = inventory_slot_item(d, 20) == 0x33;
    sure[LG_POWER_BRACELETS] = (short)save_bit_is_set(d, OFF_COLLECT + 2, 0);

    /* Any of the four bottle slots. */
    for (i = 14; i < 18; i++) {
        if (inventory_slot_item(d, i) != EMPTY_SLOT) {
            sure[LG_EMPTY_BOTTLE] = 1;
        }
    }

    /* Songs: Wind's Requiem, Ballad of Gales, Command Melody, Earth God's Lyric, Wind God's Aria, Song of Passing. */
    sure[LG_WINDS_REQUIEM]    = (short)save_bit_is_set(d, OFF_SONGS, 0);
    sure[LG_BALLAD_OF_GALES]  = (short)save_bit_is_set(d, OFF_SONGS, 1);
    sure[LG_COMMAND_MELODY]   = (short)save_bit_is_set(d, OFF_SONGS, 2);
    sure[LG_EARTH_GODS_LYRIC] = (short)save_bit_is_set(d, OFF_SONGS, 3);
    sure[LG_WIND_GODS_ARIA]   = (short)save_bit_is_set(d, OFF_SONGS, 4);
    sure[LG_SONG_OF_PASSING]  = (short)save_bit_is_set(d, OFF_SONGS, 5);

    sure[LG_NAYRUS_PEARL]  = (short)save_bit_is_set(d, OFF_PEARLS, 0);
    sure[LG_DINS_PEARL]    = (short)save_bit_is_set(d, OFF_PEARLS, 1);
    sure[LG_FARORES_PEARL] = (short)save_bit_is_set(d, OFF_PEARLS, 2);

    for (i = 0; i < 8; i++) {
        sure[LG_TRIFORCE_SHARD_1 + i] = (short)save_bit_is_set(d, OFF_TRIFORCE, i);
    }

    /* Dungeon keys. Stage entries: 3 Dragon Roost, 4 Forbidden Woods, 5 Tower of the Gods, 6 Earth, 7 Wind. */
    sure[LG_DRAGON_ROOST_CAVERN_SMALL_KEY] = (short)small_key_count(d, 3);
    sure[LG_DRAGON_ROOST_CAVERN_BIG_KEY]   = (short)big_key_count(d, 3);
    sure[LG_FORBIDDEN_WOODS_SMALL_KEY]     = (short)small_key_count(d, 4);
    sure[LG_FORBIDDEN_WOODS_BIG_KEY]       = (short)big_key_count(d, 4);
    sure[LG_TOWER_OF_THE_GODS_SMALL_KEY]   = (short)small_key_count(d, 5);
    sure[LG_TOWER_OF_THE_GODS_BIG_KEY]     = (short)big_key_count(d, 5);
    sure[LG_EARTH_TEMPLE_SMALL_KEY]        = (short)small_key_count(d, 6);
    sure[LG_EARTH_TEMPLE_BIG_KEY]          = (short)big_key_count(d, 6);
    sure[LG_WIND_TEMPLE_SMALL_KEY]         = (short)small_key_count(d, 7);
    sure[LG_WIND_TEMPLE_BIG_KEY]           = (short)big_key_count(d, 7);

    /* The most the player could hold: what the save shows, except small keys (used keys leave the save). */
    for (i = 0; i < LG_TRACKED; i++) {
        most[i] = sure[i];
    }
    most[LG_DRAGON_ROOST_CAVERN_SMALL_KEY] = UNKNOWN_MOST;
    most[LG_FORBIDDEN_WOODS_SMALL_KEY]     = UNKNOWN_MOST;
    most[LG_TOWER_OF_THE_GODS_SMALL_KEY]   = UNKNOWN_MOST;
    most[LG_EARTH_TEMPLE_SMALL_KEY]        = UNKNOWN_MOST;
    most[LG_WIND_TEMPLE_SMALL_KEY]         = UNKNOWN_MOST;

    /* Charts, statues, letters and keys found in chests the player has opened. */
    collected_apply_items(sure, most);

    return true;
}
