//////////////////////////////////////////////////////////////////////
// OpenTibia - an opensource roleplaying game
//////////////////////////////////////////////////////////////////////
//
//////////////////////////////////////////////////////////////////////
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
// 
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software Foundation,
// Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
//////////////////////////////////////////////////////////////////////

#ifndef __CONST76_H__
#define __CONST76_H__

#define NETWORKMESSAGE_MAXSIZE 16768

// Outfit con el que se ve a si mismo un GM con /invisible (el del monstruo Ghost; ver docs/gameplay/GM_INVISIBLE.md)
#define GM_GHOST_LOOKTYPE 48

enum MagicEffectClasses {
	NM_ME_DRAW_BLOOD  	= 0x00,
	NM_ME_LOOSE_ENERGY	= 0x01, //fishing?
	NM_ME_PUFF			= 0x02,
	NM_ME_BLOCKHIT		= 0x03,
	NM_ME_EXPLOSION_AREA   = 0x04,
	NM_ME_EXPLOSION_DAMAGE = 0x05,
	NM_ME_FIRE_AREA        = 0x06,
	NM_ME_YELLOW_RINGS     = 0x07,
	NM_ME_POISEN_RINGS     = 0x08,
	NM_ME_HIT_AREA         = 0x09,
	NM_ME_ENERGY_AREA      = 0x0A, //10
	NM_ME_ENERGY_DAMAGE    = 0x0B, //11
	NM_ME_MAGIC_ENERGIE    = 0x0C, //12
	NM_ME_MAGIC_BLOOD      = 0x0D, //13
	NM_ME_MAGIC_POISEN     = 0x0E, //14
	NM_ME_HITBY_FIRE       = 0x0F, //15
	NM_ME_POISEN           = 0x10, //16
	NM_ME_MORT_AREA        = 0x11, //17
	NM_ME_SOUND_GREEN      = 0x12, //18
	NM_ME_SOUND_RED        = 0x13, //19
	/*NM_ME_POISON_AREA    = 0x14, //20*/
	NM_ME_SOUND_YELLOW     = 0x15, //21
	NM_ME_SOUND_PURPLE     = 0x16, //22
	NM_ME_SOUND_BLUE       = 0x17, //23
	NM_ME_SOUND_WHITE      = 0x18, //24
	// 25-32: packs ice y shadow (solo se usan desde Lua). 33-34: pack power de
	// scripts/client-rme/add_recolor_effects.py, para el power hit (ver docs/gameplay/POWER_HIT.md).
	NM_ME_POWER_HIT        = 0x21, //33 explosión de energía en dorado
	NM_ME_MEGA_HIT         = 0x22, //34 explosión de energía en fucsia y dorado
	// 35: NM_ME_WHIRL_SLASH (pack gran, solo Lua: exori gran)
	// 36-43: pack "spells" de scripts/client-rme/add_drawn_effects.py, un efecto
	// dibujado por hechizo nuevo (ver docs/gameplay/CLIENT_EFFECTS.md).
	NM_ME_ARROW_VOLLEY     = 0x24, //36 exori con gran: tres flechas doradas que cruzan la casilla
	NM_ME_RALLY_RING       = 0x25, //37 exeta sio: anillo dorado con chevrones que llaman al centro
	NM_ME_CLEANSE_SWIRL    = 0x26, //38 exana res: burbujas menta que suben y revientan
	NM_ME_CHAIN_ARC        = 0x27, //39 exori vis con: arcos eléctricos entrecortados
	NM_ME_SEED_BURST       = 0x28, //40 exura tera: semilla que germina en un brote con dos hojas
	NM_ME_DETONATION_RING  = 0x29, //41 exevo vis tera: destello violeta que se vuelve onda expansiva
	NM_ME_STANCE_GUARD     = 0x2A, //42 utito tera: arcos de acero que cierran un anillo
	NM_ME_BLOOD_SPIRAL     = 0x2B, //43 utamo mort: gotas carmesí que espiralan a una estrella de maná
	NM_ME_GALE_STAR_HIT    = 44,
	NM_ME_VENOM_STAR_HIT   = 45,
	NM_ME_STORM_STAR_HIT   = 46,
	NM_ME_RIFT_CUT         = 47,
	NM_ME_AETHER_RETURN    = 48,
	NM_ME_GRAVITON_CRUSH   = 49,
	NM_ME_LEVEL_UP         = 50, // subir de nivel: columna dorada con confeti (pack "levelup", docs/gameplay/LEVEL_UP_REWARDS.md)
};

#define NM_ANI_BOLT              1
#define NM_ANI_ARROW             2
#define NM_ANI_FIRE              3
#define NM_ANI_ENERGY            4
#define NM_ANI_POISONARROW       5
#define NM_ANI_BURSTARROW        6
#define NM_ANI_THROWINGSTAR      7
#define NM_ANI_THROWINGKNIFE     8
#define NM_ANI_SMALLSTONE        9
#define NM_ANI_SUDDENDEATH       10
#define NM_ANI_LARGEROCK         11
#define NM_ANI_SNOWBALL          12
#define NM_ANI_SPEAR             0
#define NM_ANI_POWERBOLT         13
#define NM_ANI_FLYPOISONFIELD    14
// Proyectiles agregados al cliente (scripts/client-rme): 15 = bola de hielo (pack ice)
#define NM_ANI_ENCHANTED_SPEAR   16
#define NM_ANI_GALE_STAR         18
#define NM_ANI_VENOM_STAR        19
#define NM_ANI_STORM_STAR        20
#define NM_ANI_THROWABLE_FIREBALL 21

enum SpeakClasses {
	SPEAK_SAY	  		= 0x01, 
	SPEAK_WHISPER 		= 0x02, 
	SPEAK_YELL	  		= 0x03, 
	//SPEAK_			= 0x0D,	

	SPEAK_BROADCAST		= 0x09, 

	SPEAK_PRIVATE 		= 0x04, 
	SPEAK_PRIVATE_RED	= 0x0B,	//@name@text
	//SPEAK_			= 0x0F, 

	//SPEAK_CHANNEL?? 	= 0x06,

	//SPEAK_CHANNEL?? 	= 0x07,
	//SPEAK_CHANNEL?? 	= 0x08,

	SPEAK_CHANNEL_Y		= 0x05,	//yellow
	SPEAK_CHANNEL_R1	= 0x0A,	//red - #c text -- gamemaster command
	SPEAK_CHANNEL_R2	= 0x0E,	//red - #d text -- counsellor command(?)
	SPEAK_CHANNEL_O		= 0x0C,	//orange

	SPEAK_MONSTER1 		= 0x10,
	SPEAK_MONSTER2 		= 0x11,
};

enum MessageClasses {
	MSG_RED_INFO  = 0x12,
	MSG_ADVANCE   = 0x13,
	MSG_EVENT     = 0x14,
	/*MSG_EVENT     = 0x15,	*/
	MSG_INFO      = 0x16,
	MSG_SMALLINFO = 0x17,
	MSG_BLUE_TEXT = 0x18,
	MSG_RED_TEXT  = 0x19,
};

enum FluidClasses {
	FLUID_EMPTY = 0x00,	//note: class = fluid_number mod 8
	FLUID_BLUE	= 0x01,
	FLUID_RED	= 0x02,
	FLUID_BROWN = 0x03,
	FLUID_GREEN = 0x04,
	FLUID_YELLOW= 0x05,
	FLUID_WHITE = 0x06,
	FLUID_PURPLE= 0x07,
};

enum e_fluids {	
	FLUID_WATER	= FLUID_BLUE,
	FLUID_BLOOD	= FLUID_RED,
	FLUID_BEER = FLUID_BROWN,
	FLUID_SLIME = FLUID_GREEN,
	FLUID_LEMONADE= FLUID_YELLOW,
	FLUID_MILK = FLUID_WHITE,
	FLUID_MANAFLUID= FLUID_PURPLE,
	FLUID_LIFEFLUID= FLUID_RED+8,
	FLUID_OIL = FLUID_BROWN+8,
	FLUID_WINE = FLUID_PURPLE+8,
	FLUID_STRONG_MANA = 14,
};

enum Icons {
	ICON_POISON = 1,
	ICON_BURN = 2, 
	ICON_ENERGY =  4, 
	ICON_DRUNK = 8, 
	ICON_MANASHIELD = 16, 
	ICON_PARALYZE = 32, 
	ICON_HASTE = 64, 
	ICON_SWORDS = 128
};

enum WeaponType 
{
	NONE = 0,
	SWORD = 1, 
	CLUB = 2,
	AXE = 3,
	SHIELD = 4,
	DIST = 5,
	MAGIC = 6,
	AMO = 7,
};

enum amu_t{
	AMU_NONE = 0,
	AMU_BOLT = 1,
	AMU_ARROW = 2
};

enum subfight_t {
	DIST_NONE = 0,
	DIST_BOLT = NM_ANI_BOLT,
	DIST_ARROW = NM_ANI_ARROW, 
	DIST_FIRE = NM_ANI_FIRE,
	DIST_ENERGY = NM_ANI_ENERGY,
	DIST_POISONARROW = NM_ANI_POISONARROW,
	DIST_BURSTARROW = NM_ANI_BURSTARROW,
	DIST_THROWINGSTAR = NM_ANI_THROWINGSTAR,
	DIST_THROWINGKNIFE = NM_ANI_THROWINGKNIFE,
	DIST_SMALLSTONE = NM_ANI_SMALLSTONE,
	DIST_SUDDENDEATH = NM_ANI_SUDDENDEATH,
	DIST_LARGEROCK = NM_ANI_LARGEROCK,
	DIST_SNOWBALL = NM_ANI_SNOWBALL,
	DIST_POWERBOLT = NM_ANI_POWERBOLT,
	DIST_SPEAR = NM_ANI_SPEAR,
	DIST_POISONFIELD = NM_ANI_FLYPOISONFIELD,
	DIST_GALE_STAR = NM_ANI_GALE_STAR,
	DIST_VENOM_STAR = NM_ANI_VENOM_STAR,
	DIST_STORM_STAR = NM_ANI_STORM_STAR,
	DIST_ENCHANTED_SPEAR = NM_ANI_ENCHANTED_SPEAR,
	DIST_THROWABLE_FIREBALL = NM_ANI_THROWABLE_FIREBALL
};

enum magicfield_t {
	MAGIC_FIELD_FIRE,
	MAGIC_FIELD_POISON_GREEN,
	MAGIC_FIELD_ENERGY,	
};

enum item_t {
	ITEM_FISHING_ROD	= 2580,
	ITEM_SHOVEL			= 2554,
	ITEM_ROPE			= 2120,
	ITEM_MACHETE		= 2420,
	ITEM_SCYTHE			= 2550,
	ITEM_COINS_GOLD		= 2148,
	ITEM_COINS_PLATINUM	= 2152,
	ITEM_COINS_CRYSTAL	= 2160,
	ITEM_DEPOT			= 2594,
	ITEM_RUNE_BLANK		= 2260,
	ITEM_MALE_CORPSE	= 3058,
	ITEM_FEMALE_CORPSE	= 3065,
	ITEM_MEAT			= 2666,
	ITEM_HAM			= 2671,
	ITEM_GRAPE			= 2681,
	ITEM_APPLE			= 2674,
	ITEM_BREAD			= 2689,
	ITEM_ROLL			= 2690,
	ITEM_CHEESE			= 2696,
	ITEM_ROPE_SPOT1		= 384,
	ITEM_ROPE_SPOT2		= 418,
	ITEM_HUMAN_CORPSE	= 3128,
	ITEM_ICE_RAPIER		= 2396,
	ITEM_AOL			= 2173,
	ITEM_GOLDEN_AMULET	= 2130,
	ITEM_GOLDEN_RING	= 2179,
	ITEM_BOH			= 2195,
	ITEM_SOFT_BOOTS		= 2640,
	ITEM_WORN_SOFT_BOOTS	= 2641,
	ITEM_SOFT_BOOTS_IN_USE	= 20670, // puestas: brillan como los anillos (clientId 6070)
	ITEM_HASTE_ENCHANT_AID = 9020,
	ITEM_HASTE_ENCHANT_AID_MAX = 9022,
	ITEM_VIOLET_ML_AID = 9030,
	ITEM_VIOLET_ML_AID_MAX = 9033,
	ITEM_RUBY_ATTACK_AID = 9040,
	ITEM_RUBY_ATTACK_AID_MAX = 9042,
	ITEM_EMERALD_SKILL_AID = 9050,
	ITEM_EMERALD_SKILL_AID_MAX = 9055, /* 1..6 stacks; demon armor usa hasta 6, resto tope en Lua a 4 */
	ITEM_EMERALD_SKILL_AID_LEGACY = 9041,
	ITEM_NIGHTGLASS_SPEED_AID = 9060,
	ITEM_NIGHTGLASS_SPEED_AID_MAX = 9064,
	ITEM_CRYSTAL_ARROW_SPEED_AID = 9070,
	ITEM_CRYSTAL_ARROW_SPEED_AID_MAX = 9074,
	ITEM_MAGIC_TURBAN = 2663,
	ITEM_DEMON_ARMOR = 2494,
	ITEM_NIGHTGLASS_DAGGER = 20137,
	ITEM_CRYSTAL_ARROW = 2352,
	ITEM_CRIMSON_HELMET = 20113,
	ITEM_CRIMSON_WAND = 20123,
	ITEM_TRAIN_WAND = 20126,
	ITEM_FURY_CAPE = 20114,
	ITEM_MEDUSA_SWORD = 20105,
	ITEM_SWORD_OF_SILENCE = 20139,
	ITEM_WINDSTING_AXE = 20130,
	/* El Crisol — armas exclusivas (puerta Oro) */
	ITEM_VENOMQUEEN_FANG = 20100,
	ITEM_STORMCALLER_MAUL = 20110,
	ITEM_ASHLORD_EMBERBLADE = 20112,
	ITEM_IRONHIDE_CRUSHER = 20121,
	ITEM_BLOODREAVER_SABER = 20122,
	ITEM_FROSTWARDEN_CHILLBLADE = 20138,
	ITEM_BONEPRIEST_REAVER = 20154,
	ITEM_PRIVATE_TRAINER_DUMMY = 20155,
	ITEM_ENCHANTED_SPEAR = 20156,
	ITEM_GALE_STAR = 20211,
	ITEM_VENOM_STAR = 20212,
	ITEM_STORM_STAR = 20213,
	ITEM_RIFTBLADE = 20250,
	ITEM_AETHERCLEAVER = 20251,
	ITEM_GRAVITON_MAUL = 20252,
	/* Crimson Cage Rune: encierra al blanco en paredes rojas 3 s (docs/gameplay/CRIMSON_CAGE_RUNE.md) */
	ITEM_CRIMSON_CAGE_RUNE = 20273,
	ITEM_CRIMSON_CAGE_WALL = 20274,
	ITEM_FROST_MINE_RUNE = 20369,
	ITEM_FROST_MINE_FIRE = 20370,
	ITEM_QUICKSILVER_KATANA = 20660,
	/* Crown armors recoloreadas: loot raro de monstruos fuertes (docs/items-and-map/CROWN_ARMORS.md) */
	ITEM_IMPERIAL_CROWN_ARMOR = 20161,
	ITEM_SAPPHIRE_CROWN_ARMOR = 20162,
	/* Sets endgame de Mago (Starbinder) y Metal (Machina), reutilizando sprites Zagan */
	ITEM_STARBINDER_HOOD = 20118,
	ITEM_KILNFIRE_LEGGINGS = 20148,
	ITEM_WAYFARER_BOOTS = 20129,
	ITEM_MOSAIC_SHIELD = 20149,
	ITEM_FOX_MACHINA_HELMET = 20152,
	ITEM_BASALT_GREAVES = 20104,
	ITEM_OBSIDIAN_REGALIA = 20147,
	ITEM_SUNFORGE_SHIELD = 20151,
	ITEM_SPLASH			= 2019,
	ITEM_POOL			= 2025,
	ITEM_BOW			= 2456,
	ITEM_BURST_ARROW	= 2546,
	ITEM_SPEAR			= 2389,
	ITEM_TORCH_FULL		= 2051,
	ITEM_TORCH_MEDIUM	= 2053,
	ITEM_TORCH_LOW		= 2055,
	ITEM_STONE_SKIN_AMULET	= 2197,
	ITEM_BRONZE_AMULET		= 2126,
	ITEM_GARLIC_NECKLACE	= 2199,
	ITEM_PROTECTION_AMULET	= 2200,
	ITEM_DRAGON_NECKLACE	= 2201,
	ITEM_ELVEN_AMULET		= 2198,
	ITEM_SILVER_AMULET		= 2132,
	ITEM_STRANGE_TALISMAN	= 2161,
	ITEM_MIGHT_RING			= 2164,
	ITEM_TIME_RING			= 2169,
	ITEM_TIME_RING_IN_USE	= 2206,
	ITEM_SWORD_RING			= 2207,
	ITEM_SWORD_RING_IN_USE	= 2210,
	ITEM_AXE_RING			= 2208,
	ITEM_AXE_RING_IN_USE	= 2211,
	ITEM_CLUB_RING			= 2209,
	ITEM_CLUB_RING_IN_USE	= 2212,
	ITEM_POWER_RING			= 2166,
	ITEM_POWER_RING_IN_USE	= 2203,
	ITEM_ENERGY_RING		= 2167,
	ITEM_ENERGY_RING_IN_USE	= 2204,
	ITEM_STEALTH_RING		= 2165,
	ITEM_STEALTH_RING_IN_USE	= 2202,
	ITEM_LIFE_RING			= 2168,
	ITEM_LIFE_RING_IN_USE		= 2205,
	ITEM_RING_OF_HEALING		= 2214,
	ITEM_RING_OF_HEALING_IN_USE	= 2216,
	ITEM_MAGIC_LIGHTWAND		= 2162,
	ITEM_MAGIC_LIGHTWAND_IN_USE	= 2163,
	ITEM_QUAGMIRE_ROD			= 2181,
	ITEM_SNAKEBITE_ROD			= 2182,
	ITEM_TEMPEST_ROD			= 2183,
	ITEM_VOLCANIC_ROD			= 2185,
	ITEM_MOONLIGHT_ROD			= 2186,
	ITEM_WAND_OF_INFERNO		= 2187,
	ITEM_WAND_OF_PLAGUE			= 2188,
	ITEM_WAND_OF_COSMIC_ENERGY	= 2189,
	ITEM_WAND_OF_VORTEX			= 2190,
	ITEM_WAND_OF_DRAGONBREATH	= 2191,
};

enum skull_t {
	SKULL_NONE = 0,
	SKULL_YELLOW = 1,
	SKULL_WHITE = 3,
	SKULL_RED = 4,
	SKULL_PINK = 7		// castigo de GM (/pink): al morir cae todo; el cliente Retro76 la dibuja rosa
};

enum bloodcolor_t // for dmg string
{
    COLOR_NONE = 255,
	COLOR_WHITE_EXP = 215,
	COLOR_WHITE = 208,
	COLOR_BLUE = 2,
	COLOR_RED = 180,
	COLOR_GREEN = 50,
	COLOR_PARTY_EXP = 35,
};

enum bloodeffect_t //like draw_blood, or hit_area etc
{
    EFFECT_RED = NM_ME_DRAW_BLOOD,
    EFFECT_UNDEAD = NM_ME_HIT_AREA,
    EFFECT_POISON = NM_ME_POISEN,
    EFFECT_NONE = 255,
};

enum bloodsplash_t
{
    SPLASH_RED = FLUID_BLOOD,
	SPLASH_GREEN = FLUID_SLIME,
	//SPLASH_PINK = FLUID_PINK,
	SPLASH_NONE = 0,
}; 

#define HASTE_ENCHANT_SPEED 10

#define SOFT_BOOTS_INTERVAL_MS 3000
#define SOFT_BOOTS_MANA_GAIN 12
#define SOFT_BOOTS_HP_GAIN 3
#define SOFT_BOOTS_DURATION_MS (240 * 60 * 1000)
#define SOFT_BOOTS_EQUIP_PENALTY_MS 3000
#define PLAYER_ATTACK_DELAY_MS (2000 * 100 / 150)  /* Tibia clásico 2000ms, x1.5 */
#define QUICKSILVER_KATANA_ATTACK_DELAY_MS 650
#define ATTACK_SPEED_BUFF_MIN_DELAY_MS 500     /* Frenzy / Rapid Fire nunca bajan de acá */
/* Ayuda para los que llegan (docs/gameplay/NEWBIE_PROTECTION.md).
   Ataque básico más rápido contra monstruos (no trainers, no summons de jugadores, no jugadores):
   40 % menos espera hasta el nivel 8, baja de a poco y desaparece en el nivel 30. */
#define NEWBIE_ATTACK_SPEED_MAX_PERCENT 40
#define NEWBIE_ATTACK_SPEED_FULL_LEVEL 8
#define NEWBIE_ATTACK_SPEED_END_LEVEL 30
/* Hasta este nivel (incluido) morir no quita mochila, equipo, nivel, skills ni magic level (salvo red/pink skull). */
#define NEWBIE_PROTECTION_MAX_LEVEL 15
#define STORAGE_NEWBIE_PROTECTED_DEATH 9131   /* 1 = murió protegido; se avisa y se borra al entrar */
#define ASHLORD_ATTACK_DELAY_MS 1100
#define FROSTWARDEN_ATTACK_DELAY_MS 1200
#define IRONHIDE_ATTACK_DELAY_MS 1700
#define VENOMQUEEN_ATTACK_DELAY_MS 950
#define STORMCALLER_ATTACK_DELAY_MS 1000
#define BLOODREAVER_ATTACK_DELAY_MS 1200
#define AURORA_BLADE_ATTACK_DELAY_MS 1250
#define AURORA_AXE_ATTACK_DELAY_MS 1250
#define NIGHTGLASS_FIRST_HIT_FASTER_PERCENT 6   /* solo el primer golpe al apuntar */
/* Primer golpe a un monstruo (docs/gameplay/PRIMER_GOLPE.md): sale a los FIRST_HIT_MIN_MS de apuntar si ya pasó la
   espera desde el último golpe; con arma cuerpo a cuerpo, mientras no está al lado se revisa cada
   FIRST_HIT_RETRY_MS para pegar apenas llega. Nunca más seguido que la espera normal entre golpes. */
#define FIRST_HIT_MIN_MS 100
#define FIRST_HIT_RETRY_MS 150
#define CROWN_ARMOR_REDUCTION_PERCENT 10        /* imperial: daño mágico elemental; sapphire: daño físico */
#define SPEAR_HIT_CHANCE 70           /* thrown spear (era 50 genérico) */
#define CRYSTAL_ARROW_HIT_CHANCE 85   /* crystal arrow: menos miss que spear */
#define ENCHANTED_SPEAR_HIT_CHANCE 80 /* enchanted spear: spear mejorada (ataque 36 en el OTB) */
#define ITEM_SMALL_DIAMOND  2145
#define ITEM_SMALL_SAPPHIRE 2146
#define ITEM_SMALL_RUBY     2147
#define ITEM_SMALL_EMERALD  2149
#define ITEM_SMALL_AMETHYST 2150
#define ITEM_TALON          2151
#define ITEM_VIOLET_GEM     2153
#define ITEM_YELLOW_GEM     2154
#define ITEM_BIG_EMERALD    2155
#define ITEM_BIG_RUBY       2156
#define ITEM_GOLD_NUGGET    2157
#define ITEM_BLUE_GEM       2158
#define ITEM_SCARAB_COIN    2159

#endif
