//////////////////////////////////////////////////////////////////////
// OpenTibia - an opensource roleplaying game
//////////////////////////////////////////////////////////////////////
// class representing the gamestate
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

#include "definitions.h"
#include "paladin_stars.h"
#include "frost_mine.h"

#include <string>
#include <sstream>
#include <fstream>

#include <map>
#include <set>
//#include <algorithm>

#ifdef __DEBUG_CRITICALSECTION__
#include <iostream>
#include <fstream>
#endif

#include <boost/config.hpp>
#include <boost/bind.hpp>

using namespace std;

#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include "otsystem.h"
#include "items.h"
#include "commands.h"
#include "creature.h"
#include "player.h"
#include "monster.h"
#include "npc.h"
#include "game.h"
#include "tile.h"

#include "spells.h"
#include "exhaust.h"
#include "playerstates.h"
#include "playlog.h"
#include "actions.h"
#include "ioplayer.h"
#include "chat.h"
#include "status.h"

#include "luascript.h"
#include "templates.h"
#include "houses.h"
#include "summons.h"
#include "pvparena.h"
#include "tools.h"
#include "private_trainers.h"
#include <ctype.h>

#define EVENT_CHECKCREATURE          123
#define EVENT_CHECKCREATUREATTACKING 124

extern LuaScript g_config;
extern Spells spells;
extern Actions actions;
extern Commands commands;
extern Chat g_chat;
extern Monsters g_monsters;

static void trimSpellText(std::string& text)
{
	std::string::size_type start = 0;
	while(start < text.length() && isspace((unsigned char)text[start]))
		++start;

	std::string::size_type end = text.length();
	while(end > start && isspace((unsigned char)text[end - 1]))
		--end;

	if(start == 0 && end == text.length())
		return;

	text = text.substr(start, end - start);
}

// Heuristic for Lua scripts that spend mana/soul but return false.
// Only mana/soul count ‚Äî never exhaustedTicks (failed casts must not look like success).
static bool didPlayerSpendSpellResources(const Player* player, int64_t manaBefore, unsigned short soulBefore)
{
	return player && (
		player->mana < manaBefore ||
		player->getSoul() < soulBefore
	);
}

namespace {

Position getStepInDirection(const Position& pos, Direction dir)
{
	Position step = pos;

	switch(dir){
	case NORTH: step.y--; break;
	case SOUTH: step.y++; break;
	case EAST: step.x++; break;
	case WEST: step.x--; break;
	default: break;
	}

	return step;
}

// Levitaci√≥n (exani hur up / down), como en Tibia y OpenTibia (TFS levitate):
//  up:   sobre el jugador no hay techo (x,y,z-1 sin casilla o sin suelo) y la casilla
//        de adelante en el piso de arriba tiene suelo libre.
//  down: adelante, en el piso actual, hay vac√≠o (sin casilla o sin suelo) y debajo de
//        ese vac√≠o, en el piso de abajo, hay suelo libre.
//  Destino libre: con suelo, sin bloqueo s√≥lido ni criaturas, sin escaleras/agujeros
//  ni teleports. No cruza entre superficie (z7) y subsuelo (z8).
static bool levitateTargetFree(Game* game, const Position& pos)
{
	Tile* tile = game->getTile(pos.x, pos.y, pos.z);
	return tile && tile->ground && !tile->floorChange() && !tile->getTeleportItem()
		&& tile->isBlocking(BLOCK_SOLID) == RET_NOERROR;
}

static bool levitateOpen(Game* game, int x, int y, int z)
{
	Tile* tile = game->getTile(x, y, z);
	return !tile || !tile->ground;
}

bool getLevitateUpDestination(Game* game, const Player* player, Position& dest)
{
	if(player->pos.z == 0 || player->pos.z == 8)
		return false;

	if(!levitateOpen(game, player->pos.x, player->pos.y, player->pos.z - 1))
		return false;

	Position front = getStepInDirection(player->pos, player->direction);
	Position target(front.x, front.y, player->pos.z - 1);
	if(!levitateTargetFree(game, target))
		return false;

	dest = target;
	return true;
}

bool getLevitateDownDestination(Game* game, const Player* player, Position& dest)
{
	if(player->pos.z == 7 || player->pos.z >= 15)
		return false;

	Position front = getStepInDirection(player->pos, player->direction);
	if(!levitateOpen(game, front.x, front.y, player->pos.z))
		return false;

	Position target(front.x, front.y, player->pos.z + 1);
	if(!levitateTargetFree(game, target))
		return false;

	dest = target;
	return true;
}

bool getLevitateDestination(Game* game, const Player* player, std::string var, Position& dest)
{
	while(!var.empty() && isspace(var[var.size() - 1]))
		var.erase(var.size() - 1);

	if(!var.empty() && var[var.size() - 1] == '"')
		var.erase(var.size() - 1);

	while(!var.empty() && isspace(var[0]))
		var.erase(0, 1);

	std::transform(var.begin(), var.end(), var.begin(), (int(*)(int))tolower);

	if(var == "up")
		return getLevitateUpDestination(game, player, dest);

	if(var == "down")
		return getLevitateDownDestination(game, player, dest);

	return false;
}

bool canAttackPrivateTrainerInHouse(const Creature* attacker, const Creature* target, const Tile* attackerTile, const Tile* targetTile)
{
	if(!attacker || !target || !attackerTile || !targetTile)
		return false;

	if(!dynamic_cast<const Player*>(attacker))
		return false;

	if(!attackerTile->isHouse() || !targetTile->isHouse() || attackerTile->getHouse() != targetTile->getHouse())
		return false;

	const Monster* targetMonster = dynamic_cast<const Monster*>(target);
	if(!targetMonster)
		return false;

	MonsterType* monsterType = targetMonster->getMonsterType();
	return monsterType && monsterType->trainer && targetMonster->getName() == PrivateTrainers::MONSTER_NAME;
}

}

static bool isTrainingNoPvpTilePair(const Tile* attackerTile, const Tile* targetTile)
{
	return attackerTile && targetTile && attackerTile->isTrainingArea() && targetTile->isTrainingArea();
}

static bool isTrainingNoPvp(Game* game, const Creature* attacker, const Creature* target)
{
	if (!game || !attacker || !target)
		return false;

	return isTrainingNoPvpTilePair(game->getTile(attacker->pos), game->getTile(target->pos));
}

static int resolveSkillTriesFromRate(double skillRate)
{
	if(skillRate <= 0.0)
		return 0;

	int skillTries = (int)skillRate;
	const double fractional = skillRate - skillTries;
	if(fractional > 0.0) {
		const int rollMax = 1000000;
		if(random_range(1, rollMax) <= (int)(fractional * rollMax))
			++skillTries;
	}

	return skillTries;
}

extern std::vector< std::pair<unsigned long, unsigned long> > bannedIPs;

GameState::GameState(Game *game, const Range &range)
{
	this->game = game;
	this->powerHitTier = -1;
	game->getSpectators(range, spectatorlist);
}

// Power hit: cualquier ataque de jugador (melee, distancia, runas, hechizos) puede salir con m√°s
// poder al azar. Probabilidades (por mil) y da√±o (%) en config.lua. Se tira una sola vez por
// GameState, as√≠ un hechizo de √°rea no saca un power hit casi seguro por tener muchos objetivos.
// Contra jugadores el mega baja a power salvo megahitpvp = "yes". Ver docs/gameplay/POWER_HIT.md.
int64_t GameState::applyPowerHit(Creature* attacker, Creature* target, int64_t damage)
{
	if(damage <= 0 || !target || !dynamic_cast<Player*>(attacker))
		return damage;

	if(powerHitTier < 0) {
		int64_t megaChance = g_config.MEGAHIT_CHANCE;
		int64_t powerChance = g_config.POWERHIT_CHANCE;
		// Niveles bajos contra monstruos: chances x(1 + lowlevelpowerhitboost % ◊ lowLevelHelp()).
		// Ver docs/gameplay/NIVELES_BAJOS.md.
		if(dynamic_cast<Monster*>(target) && !target->isPlayersSummon()) {
			const int64_t boost = (int64_t)g_config.LOWLEVEL_POWERHIT_BOOST *
				static_cast<Player*>(attacker)->lowLevelHelp() / 100;
			if(boost > 0) {
				megaChance += megaChance * boost / 100;
				powerChance += powerChance * boost / 100;
			}
		}
		int64_t roll = random_range(1, 1000);
		if(roll <= megaChance)
			powerHitTier = 2;
		else if(roll <= megaChance + powerChance)
			powerHitTier = 1;
		else
			powerHitTier = 0;
	}

	int tier = powerHitTier;
	if(tier == 2 && dynamic_cast<Player*>(target) && !g_config.MEGAHIT_PVP)
		tier = 1;
	if(tier == 0)
		return damage;

	const bool mega = (tier == 2);
	damage = damage * (mega ? g_config.MEGAHIT_DAMAGE : g_config.POWERHIT_DAMAGE) / 100;

	game->sendMagicEffect(target->pos, mega ? NM_ME_MEGA_HIT : NM_ME_POWER_HIT);
	SpectatorVec list;
	game->getSpectators(Range(target->pos, true), list);
	for(SpectatorVec::iterator it = list.begin(); it != list.end(); ++it) {
		if(Player* spectator = dynamic_cast<Player*>(*it))
			spectator->sendAnimatedText(target->pos, mega ? 190 : 210, mega ? "MEGA!" : "POWER!");   // fucsia / amarillo
	}
	return damage;
}

bool GameState::isPvpArena(Creature* c)
{
	if (!c)
		return false;
	Tile *tile = game->map->getTile(c->pos);
	return tile && tile->isPvpArena();
}

int applyCounterStance(Game* game, Player* defender, Creature* attacker,
	int damage, attacktype_t atype)
{
	if(damage <= 0 || !defender || !attacker || atype == ATTACK_NONE)
		return damage;

	std::map<unsigned long, CounterStanceState>::iterator it =
		g_counterStance.find(defender->getID());
	if(it == g_counterStance.end())
		return damage;
	if(it->second.hits <= 0 || OTSYS_TIME() >= it->second.until) {
		// Se venciÛ (el aviso de fin lo manda el evento de spells.cpp).
		g_counterStance.erase(it);
		return damage;
	}

	int reduction = it->second.reduction;
	if(reduction < 0)
		reduction = 0;
	if(reduction > 100)
		reduction = 100;

	int absorbed = damage * reduction / 100;
	int reduced = damage - absorbed;

	game->sendMagicEffect(defender->pos, NM_ME_STANCE_GUARD);
	std::stringstream msg;
	msg << "Your counter stance absorbs " << absorbed << " damage.";
	defender->sendTextMessage(MSG_SMALLINFO, msg.str().c_str());
	if(--it->second.hits <= 0) {
		g_counterStance.erase(it);
		// El cliente apaga el Ìcono con este texto exacto (inventory.lua de clienteretro).
		defender->sendTextMessage(MSG_SMALLINFO, "Your counter stance ends.");
	}

	// El contraataque solo funciona contra monstruos, para no complicar PvP.
	Monster* monster = dynamic_cast<Monster*>(attacker);
	if(monster && absorbed > 0) {
		int64_t counter = absorbed;
		if(counter > attacker->health)
			counter = attacker->health;
		if(counter > 0) {
			attacker->health -= counter;
			game->sendMagicEffect(attacker->pos, NM_ME_HIT_AREA);
		}
	}

	return reduced;
}

// Monstruos (no summons de jugadores) pegan menos a niveles bajos: `lowlevelmonsterdamage` % con la
// ayuda completa (hasta nivel 15) y vuelve de a poco al 100 % en el 31. Ver Player::lowLevelHelp().
static int64_t applyLowLevelShield(Player* defender, Creature* attacker, int64_t damage)
{
	if(damage <= 0 || !defender || !attacker || attacker->isPlayersSummon())
		return damage;
	if(!dynamic_cast<Monster*>(attacker))
		return damage;
	const int help = defender->lowLevelHelp();
	const int full = g_config.LOWLEVEL_MONSTER_DAMAGE;
	if(help <= 0 || full >= 100 || full < 0)
		return damage;
	const int64_t percent = 100 - (int64_t)(100 - full) * help / 100;
	const int64_t reduced = damage * percent / 100;
	return reduced > 0 ? reduced : 1;
}

int GameState::applyAmulets(Player* player, int damage, attacktype_t atype)
{
	if (!player || atype == ATTACK_NONE)
		return damage;

	double newDamage = (double)damage;
	Item* necklace = player->getItem(SLOT_NECKLACE);
	Item* ring = player->getItem(SLOT_RING);

	if (necklace && necklace->getCharges() > 0)
	{
		if (necklace->getID() == ITEM_STONE_SKIN_AMULET)
		{
			newDamage *= 0.05;
			necklace->useCharge();
		}
		else if (necklace->getID() == ITEM_PROTECTION_AMULET)
		{
			newDamage *= 0.95;
			necklace->useCharge();
		}
		else if ((necklace->getID() == ITEM_DRAGON_NECKLACE && (atype & ATTACK_FIRE)) ||
			(necklace->getID() == ITEM_SILVER_AMULET && (atype & ATTACK_POISON)) ||
			(necklace->getID() == ITEM_STRANGE_TALISMAN && (atype & ATTACK_ENERGY)) ||
			(necklace->getID() == ITEM_ELVEN_AMULET))
		{
			newDamage *= 0.9;
			necklace->useCharge();
		}
		else if (necklace->getID() == ITEM_BRONZE_AMULET && (atype & ATTACK_MANADRAIN))
		{
			newDamage *= 0.5;
			necklace->useCharge();
		}
		else if (necklace->getID() == ITEM_GARLIC_NECKLACE && (atype & ATTACK_LIFEDRAIN))
		{
			newDamage = 0.05;
			necklace->useCharge();
		}

		if (necklace->getCharges() <= 0)
			player->removeItemInventory(SLOT_NECKLACE);
	}

	if (ring && ring->getCharges() > 0)
	{
		if (ring->getID() == ITEM_MIGHT_RING)
		{
			newDamage *= 0.9;
			ring->useCharge();
		}

		if (ring->getCharges() <= 0)
			player->removeItemInventory(SLOT_RING);
	}

	// Armaduras y sets endgame de loot: sin cargas, mientras se lleven puestos.
	if (damage > 0)
	{
		const int elemental = ATTACK_ENERGY | ATTACK_BURST | ATTACK_FIRE | ATTACK_POISON | ATTACK_LIFEDRAIN;
		Item* armor = player->getItem(SLOT_ARMOR);
		if (armor)
		{
			if ((armor->getID() == ITEM_IMPERIAL_CROWN_ARMOR && (atype & elemental)) ||
				(armor->getID() == ITEM_SAPPHIRE_CROWN_ARMOR && (atype & ATTACK_PHYSICAL)))
				newDamage *= (100 - CROWN_ARMOR_REDUCTION_PERCENT) / 100.0;
			else if (armor->getID() == ITEM_OBSIDIAN_REGALIA && (atype & elemental))
				newDamage *= 0.94;
		}
		Item* head = player->getItem(SLOT_HEAD);
		if (head && (atype & elemental))
		{
			if (head->getID() == ITEM_STARBINDER_HOOD)
				newDamage *= 0.95;
			else if (head->getID() == ITEM_FOX_MACHINA_HELMET)
				newDamage *= 0.94;
		}
		Item* legs = player->getItem(SLOT_LEGS);
		if (legs)
		{
			if (legs->getID() == ITEM_KILNFIRE_LEGGINGS && (atype & elemental))
				newDamage *= 0.95;
			else if (legs->getID() == ITEM_BASALT_GREAVES && (atype & ATTACK_PHYSICAL))
				newDamage *= 0.95;
		}
		Item* feet = player->getItem(SLOT_FEET);
		if (feet && feet->getID() == ITEM_WAYFARER_BOOTS && (atype & elemental))
			newDamage *= 0.95;
		if (atype & elemental)
		{
			for (int slot = SLOT_RIGHT; slot <= SLOT_LEFT; ++slot)
			{
				Item* hand = player->getItem((slots_t)slot);
				if (!hand)
					continue;
				if (hand->getID() == ITEM_MOSAIC_SHIELD)
				{
					newDamage *= 0.94;
					break;
				}
				if (hand->getID() == ITEM_SUNFORGE_SHIELD)
				{
					newDamage *= 0.95;
					break;
				}
			}
		}
	}

	return (int)newDamage;
}

static bool isRageMonsterName(const std::string& name);

namespace {
const long MEDUSA_PARALYZE_MS = 6000;
const unsigned short MEDUSA_PARALYZE_SPEED = 40;

const int SILENCE_CHANCE_PERCENT = 10;
const long SILENCE_DURATION_MIN_MS = 2000;
const long SILENCE_DURATION_MAX_MS = 3000;
const long SILENCE_COOLDOWN_PER_TARGET_MS = 12000;

const int WINDSTING_DRUNK_CHANCE_PERCENT = 20;
const long WINDSTING_DRUNK_MS = 6000;

const int ASHLORD_BURN_CHANCE_PERCENT = 20;
const int FROSTWARDEN_CHILL_CHANCE_PERCENT = 18;
const long FROSTWARDEN_CHILL_MS = 4000;
const unsigned short FROSTWARDEN_CHILL_SPEED = 120;
const long FROSTWARDEN_CHILL_COOLDOWN_MS = 8000;
const int BONEPRIEST_MANA_CHANCE_PERCENT = 15;
const int IRONHIDE_ROOT_CHANCE_PERCENT = 22;
const long IRONHIDE_ROOT_MS = 2500;
const int VENOMQUEEN_POISON_CHANCE_PERCENT = 25;
const int STORMCALLER_BURST_CHANCE_PERCENT = 20;
const int BLOODREAVER_LEECH_CHANCE_PERCENT = 30;
const int BLOODREAVER_LEECH_PERCENT = 25;

// attackerId -> (targetId -> cooldown-until ms)
std::map<unsigned long, std::map<unsigned long, int64_t> > g_silenceCooldownUntil;
std::map<unsigned long, std::map<unsigned long, int64_t> > g_chillCooldownUntil;

bool wieldsMedusaSword(const Player* player)
{
	if(!player)
		return false;

	for(int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++) {
		Item* item = player->getItem(slot);
		if(item && item->getID() == ITEM_MEDUSA_SWORD)
			return true;
	}

	return false;
}

bool wieldsSwordOfSilence(const Player* player)
{
	if(!player)
		return false;

	for(int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++) {
		Item* item = player->getItem(slot);
		if(item && item->getID() == ITEM_SWORD_OF_SILENCE)
			return true;
	}

	return false;
}

bool wieldsWindstingAxe(const Player* player)
{
	if(!player)
		return false;

	for(int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++) {
		Item* item = player->getItem(slot);
		if(item && item->getID() == ITEM_WINDSTING_AXE)
			return true;
	}

	return false;
}

void restoreFromMedusaParalyze(Game* game, unsigned long creatureId)
{
	if(!game)
		return;

	Creature* creature = game->getCreatureByID(creatureId);
	if(!creature)
		return;

	creature->hasteTicks = 0;
	game->changeSpeed(creatureId, creature->getNormalSpeed());
	creature->getConditions()[ATTACK_PARALYZE].clear();

	Player* player = dynamic_cast<Player*>(creature);
	if(player)
		player->sendIcons();
}

void applyMedusaParalyze(Game* game, Player* attacker, Player* target)
{
	if(!game || !target || target->access >= g_config.ACCESS_PROTECT)
		return;

	if((target->getImmunities() & ATTACK_PARALYZE) == ATTACK_PARALYZE)
		return;

	target->hasteTicks = 0;
	game->changeSpeed(target->getID(), MEDUSA_PARALYZE_SPEED);

	MagicEffectTargetCreatureCondition paralyzeCond(attacker ? attacker->getID() : 0);
	paralyzeCond.attackType = ATTACK_PARALYZE;
	CreatureCondition condition(1000, MEDUSA_PARALYZE_MS / 1000, paralyzeCond);
	target->addCondition(condition, true);
	target->hasteTicks = MEDUSA_PARALYZE_MS;
	target->sendIcons();

	game->addEvent(makeTask(MEDUSA_PARALYZE_MS,
		boost::bind(&restoreFromMedusaParalyze, game, target->getID())));
}

void applySwordOfSilence(Game* game, Player* attacker, Player* target)
{
	if(!game || !attacker || !target || target->access >= g_config.ACCESS_PROTECT)
		return;

	const int64_t now = OTSYS_TIME();
	std::map<unsigned long, int64_t>& byTarget = g_silenceCooldownUntil[attacker->getID()];
	std::map<unsigned long, int64_t>::iterator cit = byTarget.find(target->getID());
	if(cit != byTarget.end() && cit->second > now)
		return;

	if((rand() % 100) >= SILENCE_CHANCE_PERCENT)
		return;

	const long durationMs = SILENCE_DURATION_MIN_MS +
		(rand() % (SILENCE_DURATION_MAX_MS - SILENCE_DURATION_MIN_MS + 1));

	target->silenceTicks = durationMs;
	byTarget[target->getID()] = now + SILENCE_COOLDOWN_PER_TARGET_MS;

	game->sendMagicEffect(target->pos, NM_ME_SOUND_BLUE);
	target->sendTextMessage(MSG_SMALLINFO, "You are silenced.");
	attacker->sendTextMessage(MSG_SMALLINFO, "Your sword of silence muted your target.");
}

void applyWindstingDrunk(Game* game, Player* attacker, Player* target)
{
	if(!game || !attacker || !target || target->access >= g_config.ACCESS_PROTECT)
		return;

	if((target->getImmunities() & ATTACK_DRUNKNESS) == ATTACK_DRUNKNESS)
		return;

	if((rand() % 100) >= WINDSTING_DRUNK_CHANCE_PERCENT)
		return;

	target->drunkTicks = WINDSTING_DRUNK_MS;
	target->sendIcons();

	game->sendMagicEffect(target->pos, NM_ME_LOOSE_ENERGY);
	target->sendTextMessage(MSG_SMALLINFO, "You feel drunk.");
	attacker->sendTextMessage(MSG_SMALLINFO, "Your windsting axe intoxicated your target.");
}

void restoreFromFrostwardenChill(Game* game, unsigned long creatureId)
{
	if(!game)
		return;

	Creature* creature = game->getCreatureByID(creatureId);
	if(!creature)
		return;

	creature->chillTicks = 0;
	game->changeSpeed(creatureId, creature->getNormalSpeed());

	Player* player = dynamic_cast<Player*>(creature);
	if(player)
		player->sendIcons();
}

void applyAshlordBurn(Game* game, Player* attacker, Creature* target)
{
	if(!game || !attacker || !target || target->access >= g_config.ACCESS_PROTECT)
		return;
	if((target->getImmunities() & ATTACK_FIRE) == ATTACK_FIRE)
		return;
	if((rand() % 100) >= ASHLORD_BURN_CHANCE_PERCENT)
		return;

	MagicEffectTargetCreatureCondition fireCond(attacker->getID());
	fireCond.attackType = ATTACK_FIRE;
	fireCond.minDamage = 15;
	fireCond.maxDamage = 28;
	fireCond.offensive = true;
	fireCond.drawblood = false;
	fireCond.damageEffect = NM_ME_HITBY_FIRE;
	fireCond.hitEffect = NM_ME_HITBY_FIRE;
	fireCond.animationColor = 198;
	CreatureCondition condition(2000, 4, fireCond);
	target->addCondition(condition, true);

	game->sendMagicEffect(target->pos, NM_ME_HITBY_FIRE);
	if(Player* targetPlayer = dynamic_cast<Player*>(target))
		targetPlayer->sendTextMessage(MSG_SMALLINFO, "You are burning.");
	attacker->sendTextMessage(MSG_SMALLINFO, "Ashlord emberblade scorches your foe.");
}

void applyFrostwardenChill(Game* game, Player* attacker, Player* target)
{
	if(!game || !attacker || !target || target->access >= g_config.ACCESS_PROTECT)
		return;
	if((target->getImmunities() & ATTACK_PARALYZE) == ATTACK_PARALYZE)
		return;

	const int64_t now = OTSYS_TIME();
	std::map<unsigned long, int64_t>& byTarget = g_chillCooldownUntil[attacker->getID()];
	std::map<unsigned long, int64_t>::iterator cit = byTarget.find(target->getID());
	if(cit != byTarget.end() && cit->second > now)
		return;
	if((rand() % 100) >= FROSTWARDEN_CHILL_CHANCE_PERCENT)
		return;

	target->hasteTicks = 0;
	target->chillTicks = FROSTWARDEN_CHILL_MS;
	game->changeSpeed(target->getID(), FROSTWARDEN_CHILL_SPEED);
	target->sendIcons();
	byTarget[target->getID()] = now + FROSTWARDEN_CHILL_COOLDOWN_MS;

	game->sendMagicEffect(target->pos, NM_ME_SOUND_BLUE);
	target->sendTextMessage(MSG_SMALLINFO, "You feel chilled.");
	attacker->sendTextMessage(MSG_SMALLINFO, "Frostwarden chillblade slows your target.");

	game->addEvent(makeTask(FROSTWARDEN_CHILL_MS,
		boost::bind(&restoreFromFrostwardenChill, game, target->getID())));
}

void applyBonepriestManaDrain(Game* game, Player* attacker, Player* target)
{
	if(!game || !attacker || !target || target->access >= g_config.ACCESS_PROTECT)
		return;
	if((rand() % 100) >= BONEPRIEST_MANA_CHANCE_PERCENT)
		return;

	const int64_t drain = 40 + (rand() % 41);
	const int64_t actual = std::min(drain, target->mana);
	if(actual <= 0)
		return;

	target->drainMana(actual);
	target->sendStats();
	game->sendMagicEffect(target->pos, NM_ME_LOOSE_ENERGY);
	target->sendTextMessage(MSG_SMALLINFO, "Your mana is drained.");
	attacker->sendTextMessage(MSG_SMALLINFO, "Bonepriest reaver drains mana.");
}

void applyIronhideRoot(Game* game, Player* attacker, Player* target)
{
	if(!game || !attacker || !target || target->access >= g_config.ACCESS_PROTECT)
		return;
	if((rand() % 100) >= IRONHIDE_ROOT_CHANCE_PERCENT)
		return;

	target->rootTicks = IRONHIDE_ROOT_MS;
	game->sendMagicEffect(target->pos, NM_ME_SOUND_YELLOW);
	target->sendTextMessage(MSG_SMALLINFO, "You are rooted.");
	attacker->sendTextMessage(MSG_SMALLINFO, "Ironhide crusher roots your target.");
}

void applyVenomqueenPoison(Game* game, Player* attacker, Creature* target)
{
	if(!game || !attacker || !target || target->access >= g_config.ACCESS_PROTECT)
		return;
	if((target->getImmunities() & ATTACK_POISON) == ATTACK_POISON)
		return;
	if((rand() % 100) >= VENOMQUEEN_POISON_CHANCE_PERCENT)
		return;

	MagicEffectTargetCreatureCondition poisonCond(attacker->getID());
	poisonCond.attackType = ATTACK_POISON;
	poisonCond.minDamage = 12;
	poisonCond.maxDamage = 22;
	poisonCond.offensive = true;
	poisonCond.drawblood = false;
	poisonCond.damageEffect = NM_ME_POISEN;
	poisonCond.hitEffect = NM_ME_POISEN_RINGS;
	poisonCond.animationColor = 96;
	CreatureCondition condition(2000, 5, poisonCond);
	target->addCondition(condition, true);

	game->sendMagicEffect(target->pos, NM_ME_POISEN);
	if(Player* targetPlayer = dynamic_cast<Player*>(target)){
		targetPlayer->sendIcons();
		targetPlayer->sendTextMessage(MSG_SMALLINFO, "You are poisoned.");
	}
	attacker->sendTextMessage(MSG_SMALLINFO, "Venomqueen fang injects poison.");
}

void applyStormcallerBurst(Game* game, Player* attacker, Creature* target)
{
	if(!game || !attacker || !target || target->access >= g_config.ACCESS_PROTECT)
		return;
	if((target->getImmunities() & ATTACK_ENERGY) == ATTACK_ENERGY)
		return;
	if((rand() % 100) >= STORMCALLER_BURST_CHANCE_PERCENT)
		return;

	int64_t dmg = 30 + (rand() % 26);
	if(dmg > target->health)
		dmg = target->health;
	if(dmg > 0)
		target->health -= dmg;
	game->sendMagicEffect(target->pos, NM_ME_ENERGY_DAMAGE);
	if(Player* targetPlayer = dynamic_cast<Player*>(target))
		targetPlayer->sendStats();
	attacker->sendTextMessage(MSG_SMALLINFO, "Stormcaller maul unleashes energy.");
}

void applyBloodreaverLeech(Game* game, Player* attacker, int64_t damageDealt)
{
	if(!game || !attacker || damageDealt <= 0)
		return;
	if((rand() % 100) >= BLOODREAVER_LEECH_CHANCE_PERCENT)
		return;

	int64_t heal = damageDealt * BLOODREAVER_LEECH_PERCENT / 100;
	if(heal < 1)
		heal = 1;
	attacker->health = std::min(attacker->healthmax, attacker->health + heal);
	attacker->sendStats();
	game->sendMagicEffect(attacker->pos, NM_ME_MAGIC_BLOOD);
	attacker->sendTextMessage(MSG_SMALLINFO, "Bloodreaver saber drinks blood.");
}

void applyCrucibleWeaponProcs(Game* game, Player* attackPlayer, Creature* attackedCreature,
	Player* attackedPlayer, int64_t damageDealt, bool trainingNoPvp)
{
	if(!game || !attackPlayer || !attackedCreature || trainingNoPvp || damageDealt <= 0)
		return;

	const unsigned short wid = attackPlayer->getCrucibleWeaponId();
	if(wid == 0)
		return;

	switch(wid){
		case ITEM_ASHLORD_EMBERBLADE:
			applyAshlordBurn(game, attackPlayer, attackedCreature);
			break;
		case ITEM_FROSTWARDEN_CHILLBLADE:
			if(attackedPlayer)
				applyFrostwardenChill(game, attackPlayer, attackedPlayer);
			break;
		case ITEM_BONEPRIEST_REAVER:
			if(attackedPlayer)
				applyBonepriestManaDrain(game, attackPlayer, attackedPlayer);
			break;
		case ITEM_IRONHIDE_CRUSHER:
			if(attackedPlayer)
				applyIronhideRoot(game, attackPlayer, attackedPlayer);
			break;
		case ITEM_VENOMQUEEN_FANG:
			applyVenomqueenPoison(game, attackPlayer, attackedCreature);
			break;
		case ITEM_STORMCALLER_MAUL:
			applyStormcallerBurst(game, attackPlayer, attackedCreature);
			break;
		case ITEM_BLOODREAVER_SABER:
			applyBloodreaverLeech(game, attackPlayer, damageDealt);
			break;
		default:
			break;
	}
}
bool paladinStarProcAllowed(Game* game, Creature* target, bool trainingNoPvp)
{
	if(trainingNoPvp || target->isGmProtected() || target->health <= 0)
		return false;
	const Monster* monster = dynamic_cast<const Monster*>(target);
	if(monster && monster->getMonsterType() && monster->getMonsterType()->trainer)
		return false;
	return game->getWorldType() != WORLD_TYPE_NO_PVP ||
		(!dynamic_cast<Player*>(target) && !target->isPlayersSummon());
}

void applyVenomStar(Game* game, Player* attacker, Creature* target)
{
	if((target->getImmunities() & ATTACK_POISON) || (rand() % 100) >= VENOM_STAR_CHANCE)
		return;
	MagicEffectTargetCreatureCondition poison(attacker->getID());
	poison.attackType = ATTACK_POISON;
	poison.minDamage = VENOM_STAR_MIN_DAMAGE;
	poison.maxDamage = VENOM_STAR_MAX_DAMAGE;
	poison.offensive = true;
	poison.drawblood = false;
	poison.damageEffect = NM_ME_POISEN;
	poison.hitEffect = NM_ME_VENOM_STAR_HIT;
	poison.animationColor = 96;
	CreatureCondition condition(VENOM_STAR_INTERVAL_MS, VENOM_STAR_TICKS, poison);
	target->addCondition(condition, true);
	game->sendMagicEffect(target->pos, NM_ME_VENOM_STAR_HIT);
	if(Player* player = dynamic_cast<Player*>(target))
		player->sendIcons();
}
} // namespace

void GameState::onAttack(Creature* attacker, const Position& pos, const MagicEffectClass* me)
{
	Tile *tile = game->map->getTile(pos);

	if(!tile)
		return;

	CreatureVector arenaLosers;

	CreatureVector::iterator cit;
	Player* attackPlayer = dynamic_cast<Player*>(attacker);
	Creature *targetCreature = NULL;
	Player *targetPlayer = NULL;
	for(cit = tile->creatures.begin(); cit != tile->creatures.end(); ++cit) {
		targetCreature = (*cit);
		targetPlayer = dynamic_cast<Player*>(targetCreature);

		bool pvpArena = false;
		bool trainingNoPvp = false;

		bool targetIsSummon = (targetCreature && targetCreature->isPlayersSummon());
		bool summonVsPlayer = (attacker && attacker->isPlayersSummon() && targetPlayer);

		trainingNoPvp = isTrainingNoPvp(game, attacker, targetCreature);

		int64_t damage = me->getDamage(targetCreature, attacker);
		int64_t manaDamage = 0;

		damage = applyAmulets(targetPlayer, damage, me->attackType);
		damage = applyCounterStance(game, targetPlayer, attacker, damage, me->attackType);
		damage = applyLowLevelShield(targetPlayer, attacker, damage);

		if (damage > 0) {
			if(attackPlayer && attackPlayer->access < g_config.ACCESS_PROTECT && !trainingNoPvp) {
				if(targetPlayer && targetPlayer != attackPlayer && game->getWorldType() != WORLD_TYPE_NO_PVP)
					attackPlayer->pzLocked = true;
			}

			if(targetCreature->access < g_config.ACCESS_PROTECT && targetPlayer &&
				game->getWorldType() != WORLD_TYPE_NO_PVP && !trainingNoPvp)
			{
				targetPlayer->inFightTicks = std::max(g_config.PZ_LOCKED, targetPlayer->inFightTicks);
				targetPlayer->sendIcons();
			}

			pvpArena = isPvpArena(attacker) && isPvpArena(targetCreature);

			if ((((game->getWorldType() == WORLD_TYPE_NO_PVP) || trainingNoPvp) && !pvpArena && summonVsPlayer) ||
				(((game->getWorldType() == WORLD_TYPE_NO_PVP) || trainingNoPvp) && !pvpArena &&
				attackPlayer && (targetPlayer || targetIsSummon) && attackPlayer->access < g_config.ACCESS_PROTECT)) {
				damage = 0;
			}
		}

		if (damage != 0)
		{
			if (!(me->attackType & ATTACK_MANADRAIN))
				damage = applyPowerHit(attacker, targetCreature, damage);   // runas y hechizos (las curas son negativas)

			if (me->attackType & ATTACK_MANADRAIN)
			{
				manaDamage = std::min(damage, targetCreature->mana);
				targetCreature->drainMana(manaDamage);
				damage = 0;
			}
			else
			{
				game->creatureApplyDamage(targetCreature, damage, damage, manaDamage
					, (pvpArena? &arenaLosers : NULL)
					);
			}

			if (me->attackType & ATTACK_LIFEDRAIN)
			{
				attacker->health = std::min(attacker->healthmax, attacker->health + damage);
				addCreatureState(tile, attacker, 0, 0, false);	// update attacker health
			}

			if (targetCreature && !targetPlayer)
			{
				targetCreature->setInvisible(0);
				game->creatureChangeOutfit(targetCreature);
			}
		}

		if (me->offensive && game->getWorldType() == WORLD_TYPE_PVP)
			game->onPvP(attacker, targetCreature, targetCreature->health <= 0);

		addCreatureState(tile, targetCreature, damage, manaDamage, me->drawblood);
	}

	//Solid ground items/Magic items (fire/poison/energy)
	MagicEffectItem *newmagicItem = me->getMagicItem(attacker, tile->isPz(),
		(tile->isBlocking(BLOCK_SOLID, true) != RET_NOERROR));

	if(newmagicItem) {

		MagicEffectItem *magicItem = tile->getFieldItem();

		if(magicItem) {
			// Quitar el field anterior por completo. transform() in-place no reiniciaba
			// el timer de decay (isDecaying quedaba true y startDecay early-return),
			// asi que un MW/field relanzado sobre otro heredaba el tiempo restante.
			int stackpos = tile->getThingStackPos(magicItem);
			if(tile->removeThing(magicItem)) {
				SpectatorVec list;
				SpectatorVec::iterator it;

				game->getSpectators(Range(pos, true), list);

				for(it = list.begin(); it != list.end(); ++it) {
					if(dynamic_cast<Player*>(*it)) {
						(*it)->onThingDisappear(magicItem, stackpos);
					}
				}

				for(it = list.begin(); it != list.end(); ++it) {
					if(!dynamic_cast<Player*>(*it)) {
						(*it)->onThingDisappear(magicItem, stackpos);
					}
				}

				magicItem->isRemoved = true;
				game->FreeThing(magicItem);
			}
			magicItem = NULL;
		}

		magicItem = new MagicEffectItem(*newmagicItem);
		magicItem->useThing();
		magicItem->pos = pos;

		tile->addThing(magicItem);

		SpectatorVec list;
		SpectatorVec::iterator it;

		game->getSpectators(Range(pos, true), list);

		for(it = list.begin(); it != list.end(); ++it) {
			if(dynamic_cast<Player*>(*it)) {
				(*it)->onThingAppear(magicItem);
			}
		}

		for(it = list.begin(); it != list.end(); ++it) {
			if(!dynamic_cast<Player*>(*it)) {
				(*it)->onThingAppear(magicItem);
			}
		}

		magicItem->isRemoved = false;
		game->startDecay(magicItem);
	}

	//Clean up
	for(CreatureStateVec::const_iterator csIt = creaturestates[tile].begin(); csIt != creaturestates[tile].end(); ++csIt) {
		onAttackedCreature(tile, attacker, csIt->first, csIt->second.damage, csIt->second.drawBlood);
	}

	if(attackPlayer && attackPlayer->access < g_config.ACCESS_PROTECT) {
		//Add exhaustion (la repetici√≥n del Eco no agrega espera)
		if(me->causeExhaustion(true) && !SpellScript::echoCast)
		{
			// Non-offensive = heal + support (haste, light, food, conjure‚Ä¶), like Nostalrius aggressive=false ‚Üí 1s.
			if (!me->offensive)
				PlayerExhaust::set(attackPlayer, g_config.EXHAUSTED_HEAL);
			else
				PlayerExhaust::set(attackPlayer, g_config.EXHAUSTED);
		}

		//Fight symbol
		if(me->offensive /*&& !areaTargetVec.empty()*/)
		{
			attackPlayer->inFightTicks = std::max(g_config.PZ_LOCKED, attackPlayer->inFightTicks);
		}
	}

	for (CreatureVector::iterator it = arenaLosers.begin(); it != arenaLosers.end(); ++it)
	{
		Tile* tile = game->getTile((*it)->pos);
		if (tile)
			game->teleport(*it, tile->getPvpArenaExit());	// kick losers
	}
}

void GameState::onAttack(Creature* attacker, const Position& pos, Creature* attackedCreature)
{
	bool pvpArena = false;
	bool trainingNoPvp = false;
	CreatureVector arenaLosers;
	pvpArena = isPvpArena(attacker) && isPvpArena(attackedCreature);
	trainingNoPvp = isTrainingNoPvp(game, attacker, attackedCreature);

	//TODO: Decent formulas and such...
	int64_t damage = attacker->getWeaponDamage();
	int armor = attackedCreature->getArmor();
	int defense = attackedCreature->getDefense();

	Player* attackPlayer = dynamic_cast<Player*>(attacker);
	Player* attackedPlayer = dynamic_cast<Player*>(attackedCreature);

	if(attackedPlayer)
		attackedPlayer->addSkillShieldTry(1);

	int probability = rand() % 10000;

	if (probability * damage < defense * 1000)
		damage = 0;
	else
		damage -= (int)(damage*(armor/100.0)*(rand()/(RAND_MAX+1.0))) + armor;
		//damage -= (int)((armor)*(rand()/(RAND_MAX+1.0))) + armor;	// wik's

	// Niveles bajos fallan menos contra monstruos: si el golpe no hizo daÒo (fallÛ el arma a distancia o
	// lo parÛ la defensa/armadura), con `lowlevelmisscut` % ◊ lowLevelHelp() se tira otra vez.
	// PvP y summons de jugadores no cambian. Ver docs/gameplay/NIVELES_BAJOS.md.
	if(damage <= 0 && attackPlayer && attackedCreature && !attackedCreature->isPlayersSummon() &&
		dynamic_cast<Monster*>(attackedCreature)) {
		const int help = attackPlayer->lowLevelHelp();
		if(help > 0 && (rand() % 100) < g_config.LOWLEVEL_MISS_CUT * help / 100) {
			damage = attacker->getWeaponDamage();
			if ((rand() % 10000) * damage < defense * 1000)
				damage = 0;
			else
				damage -= (int)(damage*(armor/100.0)*(rand()/(RAND_MAX+1.0))) + armor;
		}
	}

	int64_t manaDamage = 0;
	const bool summonVsPlayer = attacker && attacker->isPlayersSummon() && attackedPlayer;
	const bool playerVsSummon = attackedCreature && attackedCreature->isPlayersSummon() && attackPlayer;

	if(attackPlayer && attackedPlayer){
		damage -= damage / 2;
	}

	if(trainingNoPvp && (summonVsPlayer || playerVsSummon || (attackPlayer && attackedPlayer))) {
		damage = 0;
	}

	if (attacker->isGmProtected())
		damage += 1337;

	if(damage < 0 || attackedCreature->isGmProtected())
		damage = 0;

	damage = applyPowerHit(attacker, attackedCreature, damage);   // melee y distancia

	Tile* tile = game->map->getTile(pos);
	bool blood;
	Item* relicWeapon = attackPlayer ? attackPlayer->getActiveWeapon() : NULL;
	const unsigned short relic = relicWeapon && isMeleeRelic(relicWeapon->getID()) ? relicWeapon->getID() : 0;
	const bool relicAllowed = relic && paladinStarProcAllowed(game, attackedCreature, trainingNoPvp) &&
		!attackedCreature->isPlayersSummon();
	if(attackPlayer && (relic != ITEM_RIFTBLADE || !relicAllowed || damage <= 0))
		attackPlayer->riftCombo.reset();
	if(damage != 0)
	{
		if (attackPlayer)
			for (int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++)
				if(attackPlayer->getItem(slot) && attackPlayer->getItem(slot)->getID() == ITEM_ICE_RAPIER)
					attackPlayer->removeItemInventory(slot);

		bool gravityCrush = false;
		if(relicAllowed && relic == ITEM_GRAVITON_MAUL && damage > 0 &&
			!(attackedCreature->getImmunities() & ATTACK_PHYSICAL) && (rand() % 100) < GRAVITON_CHANCE){
			damage += gravitonDamage(armor, attackedPlayer != NULL);
			gravityCrush = true;
		}
		damage = applyAmulets(attackedPlayer, damage, ATTACK_PHYSICAL);
		damage = applyCounterStance(game, attackedPlayer, attacker, damage, ATTACK_PHYSICAL);
		damage = applyLowLevelShield(attackedPlayer, attacker, damage);
		bool riftCut = false;
		if(relicAllowed && relic == ITEM_RIFTBLADE){
			if(damage <= 0)
				attackPlayer->riftCombo.reset();
			else if(attackPlayer->riftCombo.advance(attackedCreature->getID(), OTSYS_TIME()) &&
				!(attackedCreature->getImmunities() & ATTACK_ENERGY)){
				int extra = random_range(RIFT_MIN_DAMAGE, RIFT_MAX_DAMAGE);
				if(attackedPlayer)
					extra /= 2;
				extra = applyAmulets(attackedPlayer, extra, ATTACK_ENERGY);
				damage += extra;
				riftCut = extra > 0;
			}
		}

		const unsigned short star = attackPlayer ? attackPlayer->getPaladinStarId() : 0;
		const bool starProcAllowed = star && damage > 0 &&
			paladinStarProcAllowed(game, attackedCreature, trainingNoPvp);
		bool stormBurst = false;
		if(starProcAllowed && star == ITEM_STORM_STAR &&
			!(attackedCreature->getImmunities() & ATTACK_ENERGY) && (rand() % 100) < STORM_STAR_CHANCE){
			int extra = random_range(STORM_STAR_MIN_DAMAGE, STORM_STAR_MAX_DAMAGE);
			if(attackedPlayer)
				extra /= 2;
			extra = applyAmulets(attackedPlayer, extra, ATTACK_ENERGY);
			damage += extra;
			stormBurst = extra > 0;
		}
		const int64_t healthBeforeRelicHit = attackedCreature->health;
		game->creatureApplyDamage(attackedCreature, damage, damage, manaDamage
			, (pvpArena? &arenaLosers : NULL)
			);

		if((damage > 0 || manaDamage > 0) && riftCut)
			game->sendMagicEffect(pos, NM_ME_RIFT_CUT);
		if((damage > 0 || manaDamage > 0) && gravityCrush)
			game->sendMagicEffect(pos, NM_ME_GRAVITON_CRUSH);
		if(relicAllowed && relic == ITEM_AETHERCLEAVER){
			const int64_t actualHealthDamage = std::min(damage, healthBeforeRelicHit - attackedCreature->health);
			const int gain = aetherManaGain(actualHealthDamage, attackPlayer->manamax - attackPlayer->mana,
				attackedPlayer != NULL);
			if(gain > 0){
				attackPlayer->mana += gain;
				attackPlayer->sendStats();
				game->sendMagicEffect(attackPlayer->pos, NM_ME_AETHER_RETURN);
			}
		}
		if(attackPlayer && attackedCreature->health <= 0)
			attackPlayer->riftCombo.reset();

		if(stormBurst)
			game->sendMagicEffect(pos, NM_ME_STORM_STAR_HIT);
		if(star == ITEM_GALE_STAR && damage > 0)
			game->sendMagicEffect(pos, NM_ME_GALE_STAR_HIT);
		if(starProcAllowed && star == ITEM_VENOM_STAR && damage > 0 && attackedCreature->health > 0)
			applyVenomStar(game, attackPlayer, attackedCreature);

		if(attackPlayer && attackedPlayer && !trainingNoPvp && wieldsMedusaSword(attackPlayer))
			applyMedusaParalyze(game, attackPlayer, attackedPlayer);

		if(attackPlayer && attackedPlayer && !trainingNoPvp && wieldsSwordOfSilence(attackPlayer))
			applySwordOfSilence(game, attackPlayer, attackedPlayer);

		if(attackPlayer && attackedPlayer && !trainingNoPvp && wieldsWindstingAxe(attackPlayer))
			applyWindstingDrunk(game, attackPlayer, attackedPlayer);

		if(attackPlayer)
			applyCrucibleWeaponProcs(game, attackPlayer, attackedCreature, attackedPlayer, damage, trainingNoPvp);

		if (game->getWorldType() == WORLD_TYPE_PVP)
			game->onPvP(attacker, attackedCreature, attackedCreature->health <= 0);

		blood = true;
	}
	else{//no draw blood
		blood = false;
	}

	addCreatureState(tile, attackedCreature, damage, manaDamage, blood);
	onAttackedCreature(tile, attacker, attackedCreature, damage,  true);

	if (attackPlayer && attackPlayer->isUsingSpears() && random_range(1,100000) > g_config.SPEAR_LOSE_CHANCE)
	{
		Item* spear = Item::CreateItem(ITEM_SPEAR, 1);
		spear->pos = attackedCreature->pos;
		game->addThing(attackPlayer, spear->pos, spear);
	}

	for (CreatureVector::iterator it = arenaLosers.begin(); it != arenaLosers.end(); ++it)
	{
		Tile* tile = game->getTile((*it)->pos);
		if (tile)
			game->teleport(*it, tile->getPvpArenaExit());
	}
}

void GameState::addCreatureState(Tile* tile, Creature* attackedCreature, int64_t damage, int64_t manaDamage, bool drawBlood)
{
	CreatureState cs;
	cs.damage = damage;
	cs.manaDamage = manaDamage;
	cs.drawBlood = drawBlood;

	creaturestates[tile].push_back( make_pair(attackedCreature, cs) );
}

static bool isRareLootItem(unsigned short itemId)
{
	switch(itemId) {
	case ITEM_VIOLET_GEM:
	case ITEM_YELLOW_GEM:
	case ITEM_BIG_EMERALD:
	case ITEM_BIG_RUBY:
	case ITEM_GOLD_NUGGET:
	case ITEM_BLUE_GEM:
	case ITEM_SCARAB_COIN:
	case ITEM_TALON:
		return true;
	default:
		return false;
	}
}

static bool isRareEquipmentLootItem(unsigned short itemId)
{
	switch(itemId) {
	case ITEM_BOH:
	case 2392: // fire sword
	case 2393: // giantsword
	case 2396: // ice rapier
	case 2400: // magic sword
	case 2407: // bright sword
	case 2414: // dragon lance
	case 2421: // thunder hammer
	case 2466: // golden armor
	case 2470: // golden legs
	case 2472: // magic plate armor
	case 2487: // crown armor
	case 2488: // crown legs
	case 2491: // crown helmet
	case 2492: // dragon scale mail
	case 2494: // demon armor
	case ITEM_CRYSTAL_ARROW:
	case ITEM_GALE_STAR:
	case ITEM_VENOM_STAR:
	case ITEM_STORM_STAR:
	case ITEM_RIFTBLADE:
	case ITEM_AETHERCLEAVER:
	case ITEM_GRAVITON_MAUL:
		return true;
	default:
		break;
	}

	const ItemType& itemType = Item::items[itemId];
	if(!itemType.pickupable)
		return false;

	if((itemType.weaponType == SWORD || itemType.weaponType == CLUB || itemType.weaponType == AXE)
		&& itemType.attack >= 30)
		return true;

	if(itemType.weaponType == SHIELD && itemType.defence >= 28)
		return true;

	if((itemType.slot_position & SLOTP_ARMOR) && itemType.armor >= 10)
		return true;

	if((itemType.slot_position & SLOTP_HEAD) && itemType.armor >= 7)
		return true;

	if((itemType.slot_position & SLOTP_LEGS) && itemType.armor >= 6)
		return true;

	if((itemType.slot_position & SLOTP_FEET) && (itemType.speed > 0 || itemType.armor >= 3))
		return true;

	return false;
}

static bool isHighlightedLootItem(unsigned short itemId)
{
	return isRareLootItem(itemId) || isRareEquipmentLootItem(itemId);
}

static void notifyMonsterLoot(Game* game, Creature* victim, Creature* attacker,
	Creature* attackerMaster, Monster* lootMonster, const std::string& lootText, bool hasHighlightedLoot,
	Player* exclusiveRecipient = NULL, uint64_t bankedGold = 0, unsigned long goldenRingBonus = 0)
{
	std::string monsterLabel = lootMonster->getName();
	std::transform(monsterLabel.begin(), monsterLabel.end(), monsterLabel.begin(), (int(*)(int))tolower);

	time_t now = time(0);
	struct tm* t = localtime(&now);
	char timeBuf[8];
	snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", t->tm_hour, t->tm_min);
	std::ostringstream logLine;
	logLine << timeBuf << " Loot of " << article(monsterLabel) << ": " << lootText << ".";
	const std::string logText = logLine.str();

	if(bankedGold > 0)
		std::cout << "\033[1;32m" << logText << "\033[0m" << std::endl;
	else if(goldenRingBonus > 0)
		std::cout << "\033[1;33m" << logText << "\033[0m" << std::endl;
	else if(hasHighlightedLoot)
		std::cout << "\033[1;31m" << logText << "\033[0m" << std::endl;
	else
		std::cout << logText << std::endl;
	std::cout.flush();
	std::ofstream serverLog("server.log", std::ios::app);
	if(serverLog.is_open()) {
		serverLog << logText << std::endl;
	}

	std::ostringstream playerMsg;
	playerMsg << "Loot of " << article(monsterLabel) << ": " << lootText << ".";
	const std::string msg = playerMsg.str();
	MessageClasses msgClass = MSG_EVENT;
	if(bankedGold > 0 || goldenRingBonus > 0)
		msgClass = MSG_ADVANCE;
	else if(hasHighlightedLoot)
		msgClass = MSG_RED_TEXT;

	std::set<Player*> notified;
	auto sendTo = [&](Player* player) {
		if(!player || notified.find(player) != notified.end())
			return;
		player->sendTextMessage(msgClass, msg.c_str());
		player->flushMsg();
		notified.insert(player);
	};

	if(exclusiveRecipient) {
		sendTo(exclusiveRecipient);
		return;
	}

	sendTo(dynamic_cast<Player*>(attacker));
	if(attackerMaster)
		sendTo(dynamic_cast<Player*>(attackerMaster));
	const std::vector<long>& damagers = victim->getInflicatedDamageCreatureList();
	for(std::vector<long>::const_iterator dit = damagers.begin(); dit != damagers.end(); ++dit) {
		Player* damagePlayer = game->getPlayerByID(*dit);
		if(!damagePlayer) {
			Creature* damageCreature = game->getCreatureByID(*dit);
			if(damageCreature && damageCreature->getMaster())
				damagePlayer = dynamic_cast<Player*>(damageCreature->getMaster());
		}
		sendTo(damagePlayer);
	}
}

static void notifyPlayerKill(Player* victim, Player* killer)
{
	if(!victim || !killer || victim == killer)
		return;

	std::ostringstream msg;
	msg << victim->getName() << " [" << victim->level << "] was killed by "
		<< killer->getName() << " [" << killer->level << "].";
	const std::string text = msg.str();

	std::cout << "\033[1;31m" << text << "\033[0m" << std::endl;
	std::cout.flush();

	std::ofstream serverLog("server.log", std::ios::app);
	if(serverLog.is_open()) {
		serverLog << text << std::endl;
	}

	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it) {
		if(it->second)
			it->second->sendTextMessage(MSG_RED_TEXT, text.c_str());
	}
}

// Aviso a todo el server cuando sale un raro (docs/gameplay/LEVEL_UP_REWARDS.md): un Ìtem marcado como raro
// (isHighlightedLootItem) que este monstruo suelta con chance base <= rarelootbroadcastchance (de 100000).
static bool isBroadcastRareLoot(Monster* monster, unsigned short itemId)
{
	if(g_config.RARE_LOOT_BROADCAST_CHANCE <= 0 || !isHighlightedLootItem(itemId))
		return false;
	MonsterType* type = monster->getMonsterType();
	if(!type)
		return false;
	const unsigned long chance = type->getLootChance(itemId);
	return chance > 0 && chance <= (unsigned long)g_config.RARE_LOOT_BROADCAST_CHANCE;
}

static void broadcastRareLoot(Player* finder, Monster* monster, unsigned short itemId)
{
	std::string monsterName = monster->getName();
	std::transform(monsterName.begin(), monsterName.end(), monsterName.begin(), (int(*)(int))tolower);
	std::ostringstream msg;
	const std::string& itemName = Item::items[itemId].name;
	const bool plural = itemName.compare(0, 5, "boots") == 0 ||
		(itemName.size() >= 5 && itemName.compare(itemName.size() - 5, 5, "boots") == 0) ||
		(itemName.size() >= 4 && itemName.compare(itemName.size() - 4, 4, "legs") == 0);
	msg << finder->getName() << " found " << (plural ? itemName : article(itemName)) << " on "
		<< article(monsterName) << "!";
	const std::string text = msg.str();

	std::cout << "\033[1;35m[rare] " << text << "\033[0m" << std::endl;
	std::ofstream serverLog("server.log", std::ios::app);
	if(serverLog.is_open())
		serverLog << "[rare] " << text << std::endl;

	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it) {
		if(it->second)
			it->second->sendTextMessage(MSG_ADVANCE, text.c_str());
	}
}

static std::string formatLootItemName(unsigned short itemId, const std::string& itemName)
{
	if(!isHighlightedLootItem(itemId))
		return itemName;

	std::string styledName = itemName;
	std::transform(styledName.begin(), styledName.end(), styledName.begin(), (int(*)(int))toupper);
	return styledName;
}

// Exp compartida y bonus en party cuando hay >= 2 miembros vivos cerca del monstruo (docs/gameplay/PARTY_EXP.md).
static exp_t applyMonsterExpRates(const Player* player, exp_t rawExp)
{
	if(rawExp <= 0)
		return 0;
	exp_t result = rawExp * g_config.EXP_MUL;
	if(player) {
		result = g_config.applyLowLevelExpBonus(player->level, rawExp * g_config.getExpMulForLevel(player->level));
		if(player->isPremium() && g_config.PREMMY_EXP_BONUS > 0)
			result = result * (100 + g_config.PREMMY_EXP_BONUS) / 100;
	}
	return result;
}

static int getPartyExpBonusPercent(int nearbyCount)
{
	if(nearbyCount >= 4) return g_config.PARTY_EXP_BONUS_4;
	if(nearbyCount == 3) return g_config.PARTY_EXP_BONUS_3;
	if(nearbyCount == 2) return g_config.PARTY_EXP_BONUS_2;
	return 0;
}

static std::vector<Player*> getNearbyPartyMembers(unsigned long partyId, const Position& center)
{
	std::vector<Player*> members;
	if(partyId == 0)
		return members;
	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it) {
		Player* p = it->second;
		if(!p || p->isRemoved || p->health <= 0 || p->party != partyId)
			continue;
		if(std::abs(p->pos.x - center.x) <= g_config.PARTY_EXP_RANGE &&
		   std::abs(p->pos.y - center.y) <= g_config.PARTY_EXP_RANGE &&
		   std::abs(p->pos.z - center.z) <= g_config.PARTY_EXP_FLOOR_DIFF) {
			members.push_back(p);
		}
	}
	return members;
}

void GameState::recordExpAward(Creature* recipient, exp_t baseExp, exp_t partyBonusExp,
                               Monster* slainMonster, CreatureState* attackedCreatureState)
{
	if(!recipient || (baseExp <= 0 && partyBonusExp <= 0))
		return;
	Player* gainExpPlayer = dynamic_cast<Player*>(recipient);
	if(gainExpPlayer) {
		gainExpPlayer->addExp(baseExp + partyBonusExp);
		if(slainMonster) {
			MonsterType* slainType = slainMonster->getMonsterType();
			if(slainType && !slainType->trainer) {
				gainExpPlayer->tryProgressDailyTask(slainMonster->getName());
				playlogKill(gainExpPlayer, slainMonster->getName(), (long long)(baseExp + partyBonusExp));
			}
		}
	}
	SpectatorVec nearSpec;
	game->getSpectators(Range(recipient->pos, true), nearSpec);
	for(SpectatorVec::const_iterator cit = nearSpec.begin(); cit != nearSpec.end(); ++cit) {
		if(std::find(spectatorlist.begin(), spectatorlist.end(), *cit) == spectatorlist.end()) {
			spectatorlist.push_back(*cit);
		}
	}
	ExpGainDisplay disp;
	disp.creature = recipient;
	disp.baseExp = baseExp;
	disp.partyBonusExp = partyBonusExp;
	attackedCreatureState->expGains.push_back(disp);
}

void GameState::onAttackedCreature(Tile* tile, Creature *attacker, Creature* attackedCreature, int64_t damage, bool drawBlood)
{
	Player *attackedplayer = dynamic_cast<Player*>(attackedCreature);
	Position CreaturePos = attackedCreature->pos;

	bool dead = false;

	Creature* attackerMaster = attacker? attacker->getMaster() : NULL;
	if (attackerMaster && dynamic_cast<Player*>(attackerMaster))	// attacker is players summon
	{
		attackedCreature->addInflictedDamage(attacker, damage/2);
		attackedCreature->addInflictedDamage(attackerMaster, damage/2);
	}
	else
		attackedCreature->addInflictedDamage(attacker, damage);

	if(attackedplayer){
		attackedplayer->sendStats();
	}
	//Remove player?
	if(attackedCreature->health <= 0 && attackedCreature->isRemoved == false)
	{
		dead = true;
		if (attackedplayer && attacker)
			attackedplayer->addDeath(attacker->getName(), attackedplayer->level, time(0));
		unsigned char stackpos = tile->getThingStackPos(attackedCreature);

		//Prepare body
		Item *corpseitem = Item::CreateItem(attackedCreature->getLookCorpse());
		corpseitem->pos = CreaturePos;
		tile->addThing(corpseitem);

		//Add eventual loot
		Container *lootcontainer = dynamic_cast<Container*>(corpseitem);
		Player* killerPlayer = dynamic_cast<Player*>(attacker);
		if(!killerPlayer && attackerMaster)
			killerPlayer = dynamic_cast<Player*>(attackerMaster);
		if(lootcontainer) {
			attackedCreature->dropLoot(lootcontainer, killerPlayer);
		}

		uint64_t bankedGold = 0;
		unsigned long goldenRingBonus = 0;
		if(killerPlayer && lootcontainer) {
			bankedGold = killerPlayer->bankMonsterLootCoins(lootcontainer);
			goldenRingBonus = killerPlayer->takeGoldenRingBonus();
		}

		//Log loot of monsters (server log + default channel in client)
		Monster* lootMonster = dynamic_cast<Monster*>(attackedCreature);
		if(lootMonster) {
			std::string lootText = "nothing";
			bool hasHighlightedLoot = false;
			std::vector<unsigned short> broadcastRares;
			if(lootcontainer && lootcontainer->size() > 0) {
				std::stringstream lootStr;
				bool first = true;
				for(ContainerList::const_iterator cit = lootcontainer->getItems(); cit != lootcontainer->getEnd(); ++cit) {
					Item* lootItem = *cit;
					if(!lootItem) continue;
					if(!first) lootStr << ", ";
					first = false;
					unsigned short iid = lootItem->getID();
					std::string itemName = Item::items[iid].name;
					if(itemName.empty()) itemName = "item";
					if(isHighlightedLootItem(iid))
						hasHighlightedLoot = true;
					if(isBroadcastRareLoot(lootMonster, iid))
						broadcastRares.push_back(iid);
					itemName = formatLootItemName(iid, itemName);
					if(Item::items[iid].stackable && lootItem->getItemCountOrSubtype() > 1) {
						lootStr << (int)lootItem->getItemCountOrSubtype() << " " << itemName;
					} else {
						lootStr << itemName;
					}
					Container* subContainer = dynamic_cast<Container*>(lootItem);
					if(subContainer && subContainer->size() > 0) {
						lootStr << " (inside: ";
						bool subFirst = true;
						for(ContainerList::const_iterator sit = subContainer->getItems(); sit != subContainer->getEnd(); ++sit) {
							Item* subItem = *sit;
							if(!subItem) continue;
							if(!subFirst) lootStr << ", ";
							subFirst = false;
							unsigned short sid = subItem->getID();
							std::string subName = Item::items[sid].name;
							if(subName.empty()) subName = "item";
							if(isHighlightedLootItem(sid))
								hasHighlightedLoot = true;
							if(isBroadcastRareLoot(lootMonster, sid))
								broadcastRares.push_back(sid);
							subName = formatLootItemName(sid, subName);
							if(Item::items[sid].stackable && subItem->getItemCountOrSubtype() > 1) {
								lootStr << (int)subItem->getItemCountOrSubtype() << " " << subName;
							} else {
								lootStr << subName;
							}
						}
						lootStr << ")";
					}
				}
				if(!first)
					lootText = lootStr.str();
			}
			if(bankedGold > 0) {
				std::ostringstream bankNote;
				bankNote << bankedGold << " gp transferred to bank account";
				if(lootText == "nothing")
					lootText = bankNote.str();
				else
					lootText += "; " + bankNote.str();
			}
			if(goldenRingBonus > 0) {
				std::ostringstream ringNote;
				ringNote << goldenRingBonus << " gp golden ring bonus";
				if(lootText == "nothing")
					lootText = ringNote.str();
				else
					lootText += "; " + ringNote.str();
			}
			if((bankedGold > 0 || goldenRingBonus > 0) && killerPlayer)
				notifyMonsterLoot(game, attackedCreature, attacker, attackerMaster, lootMonster, lootText, hasHighlightedLoot, killerPlayer, bankedGold, goldenRingBonus);
			else
				notifyMonsterLoot(game, attackedCreature, attacker, attackerMaster, lootMonster, lootText, hasHighlightedLoot);
			if(killerPlayer && killerPlayer->access == 0) {   // los GMs prueban loot sin avisar a todos
				for(size_t r = 0; r < broadcastRares.size(); ++r)
					broadcastRareLoot(killerPlayer, lootMonster, broadcastRares[r]);
			}
		}

		if(attackedplayer) {
			Player* killNotifyPlayer = dynamic_cast<Player*>(attacker);
			if(!killNotifyPlayer && attackerMaster)
				killNotifyPlayer = dynamic_cast<Player*>(attackerMaster);
			notifyPlayerKill(attackedplayer, killNotifyPlayer);
		}

		if(attackedplayer){
			attackedplayer->onThingDisappear(attackedplayer,stackpos);
			playlogDeath(attackedplayer, attacker, (long long)attackedplayer->getLostExperience(),
				attackedplayer->isNewbieProtected());   // PRIMEROS_PASOS.md
			attackedplayer->die();        //handles exp/skills/maglevel loss
		}
		//remove creature
		game->removeCreature(attackedCreature);
		// Update attackedCreature pos because contains
		//  temple position for players
		attackedCreature->pos = CreaturePos;

		//add body
		game->sendAddThing(NULL,corpseitem->pos,corpseitem);

		if(attackedplayer){
			std::stringstream ss;
			ss << corpseitem->getDescription(false);

			ss << "You recognize " << attackedplayer->getName() << ". ";
			if(attacker){
				ss << (attackedplayer->getSex() == PLAYERSEX_FEMALE ? "She" : "He") << " was killed by ";

				Player *attackerplayer = dynamic_cast<Player*>(attacker);
				if(attackerplayer) {
					ss << attacker->getName();
				}
				else {
					std::string creaturename = attacker->getName();
					std::transform(creaturename.begin(), creaturename.end(), creaturename.begin(), (int(*)(int))tolower);
					ss << article(creaturename);
				}
			}

			//set body special description
			corpseitem->setSpecialDescription(ss.str());
			//send corpse to the dead player. It is not in spectator list
			// because was removed
			attackedplayer->onThingAppear(corpseitem);
		}
		game->startDecay(corpseitem);

		Monster* slainMonster = dynamic_cast<Monster*>(attackedCreature);
		if(slainMonster) {
			game->trySpawnRageMonster(slainMonster, CreaturePos);
		}

		//Get all creatures that will gain xp from this kill..
		CreatureState* attackedCreatureState = NULL;
		std::vector<long> creaturelist;
		if(!(dynamic_cast<Player*>(attackedCreature) && game->getWorldType() != WORLD_TYPE_PVP_ENFORCED)){
			creaturelist = attackedCreature->getInflicatedDamageCreatureList();
			CreatureStateVec& creatureStateVec = creaturestates[tile];
			for(CreatureStateVec::iterator csIt = creatureStateVec.begin(); csIt != creatureStateVec.end(); ++csIt) {
				if(csIt->first == attackedCreature) {
					attackedCreatureState = &csIt->second;
					break;
				}
			}
		}

		if(attackedCreatureState) { //should never be NULL..
			//Add experience (con exp compartida + bonus para parties con >= 2 miembros cerca)
			const int totalDamage = attackedCreature->getTotalInflictedDamage();
			const exp_t lostExp = attackedCreature->getLostExperience();
			std::map<unsigned long, int> partyDamage;
			std::map<unsigned long, std::vector<Player*> > partyAttackers;
			for(std::vector<long>::const_iterator iit = creaturelist.begin(); iit != creaturelist.end(); ++iit) {
				Creature* gainExpCreature = game->getCreatureByID(*iit);
				if(!gainExpCreature)
					continue;
				Player* gainExpPlayer = dynamic_cast<Player*>(gainExpCreature);
				if(slainMonster && totalDamage > 0 && lostExp > 0 && gainExpPlayer && gainExpPlayer->party != 0) {
					int dmg = attackedCreature->getInflicatedDamage(gainExpCreature);
					if(dmg > 0) {
						partyDamage[gainExpPlayer->party] += dmg;
						partyAttackers[gainExpPlayer->party].push_back(gainExpPlayer);
					}
					continue;
				}
				exp_t gainedExperience = attackedCreature->getGainedExperience(gainExpCreature);
				if(gainedExperience <= 0)
					continue;
				recordExpAward(gainExpCreature, gainedExperience, 0, slainMonster, attackedCreatureState);
			}
			for(std::map<unsigned long, int>::const_iterator pit = partyDamage.begin(); pit != partyDamage.end(); ++pit) {
				unsigned long partyId = pit->first;
				int pDmg = pit->second;
				std::vector<Player*> nearby = getNearbyPartyMembers(partyId, CreaturePos);
				if(nearby.size() >= 2) {
					exp_t partyRawPool = (exp_t)pDmg * lostExp / totalDamage;
					if(partyRawPool <= 0)
						continue;
					exp_t rawShare = partyRawPool / (exp_t)nearby.size();
					if(rawShare <= 0)
						rawShare = 1;
					int bonusPct = getPartyExpBonusPercent((int)nearby.size());
					for(std::vector<Player*>::const_iterator mit = nearby.begin(); mit != nearby.end(); ++mit) {
						Player* member = *mit;
						exp_t baseExp = applyMonsterExpRates(member, rawShare);
						exp_t bonusExp = (bonusPct > 0 && baseExp > 0) ? (baseExp * bonusPct) / 100 : 0;
						if(bonusPct > 0 && baseExp > 0 && bonusExp == 0)
							bonusExp = 1;
						recordExpAward(member, baseExp, bonusExp, slainMonster, attackedCreatureState);
					}
				}
				else {
					const std::vector<Player*>& attackers = partyAttackers[partyId];
					for(std::vector<Player*>::const_iterator ait = attackers.begin(); ait != attackers.end(); ++ait) {
						Player* member = *ait;
						exp_t baseExp = attackedCreature->getGainedExperience(member);
						if(baseExp > 0)
							recordExpAward(member, baseExp, 0, slainMonster, attackedCreatureState);
					}
				}
			}
		}

		if(attackedplayer && g_config.PVP_UNDERDOG_EXP && game->getWorldType() != WORLD_TYPE_NO_PVP
			&& game->getWorldType() != WORLD_TYPE_PVP_ENFORCED) {
			Player* killerPlayer = dynamic_cast<Player*>(attacker);
			if(!killerPlayer && attackerMaster)
				killerPlayer = dynamic_cast<Player*>(attackerMaster);
			if(killerPlayer && killerPlayer != attackedplayer && killerPlayer->access < g_config.ACCESS_PROTECT) {
				exp_t lostExp = attackedplayer->getLostExperience();
				int totalDamage = attackedCreature->getTotalInflictedDamage();
				int killerDamage = attackedCreature->getInflicatedDamage(killerPlayer);
				exp_t gainExp = 0;

				if(totalDamage > 0 && killerDamage > 0)
					gainExp = (exp_t)killerDamage * lostExp * g_config.PVP_UNDERDOG_EXP_PERCENT / (100 * totalDamage);
				else if(attacker)
					gainExp = lostExp * g_config.PVP_UNDERDOG_EXP_PERCENT / 100;

				if(gainExp > 0) {
					killerPlayer->addExp(gainExp);
					killerPlayer->sendStats();
					std::stringstream msg;
					msg << "You gained " << gainExp << " experience for defeating another player.";
					killerPlayer->sendTextMessage(MSG_ADVANCE, msg.str().c_str());
				}
			}
		}

		Player *player = dynamic_cast<Player*>(attacker);
		if(player){
			player->sendStats();
		}

		if(attackedCreature && attackedCreature->getMaster() != NULL) {
			attackedCreature->getMaster()->removeSummon(attackedCreature);
		}
	}

	//Add blood?
	if((drawBlood || attackedCreature->health <= 0) && damage > 0 && attackedCreature->bloodsplash != 255) {
		Item* splash = Item::CreateItem(dead? ITEM_POOL : ITEM_SPLASH, attackedCreature->bloodsplash);
		game->addThing(NULL, CreaturePos, splash);
		game->startDecay(splash);
	}
}

Game::Game()
{
	eventIdCount = 1000;
	this->game_state = GAME_STATE_NORMAL;
	this->map = NULL;
	this->worldType = WORLD_TYPE_PVP;
	OTSYS_THREAD_LOCKVARINIT(gameLock);
	OTSYS_THREAD_LOCKVARINIT(eventLock);
	OTSYS_THREAD_LOCKVARINIT(AutoID::autoIDLock);
	OTSYS_THREAD_SIGNALVARINIT(eventSignal);
	BufferedPlayers.clear();
	OTSYS_CREATE_THREAD(eventThread, this);

#ifdef __DEBUG_CRITICALSECTION__
	OTSYS_CREATE_THREAD(monitorThread, this);
#endif

	addEvent(makeTask(DECAY_INTERVAL, boost::bind(&Game::checkDecay,this,DECAY_INTERVAL)));

	int daycycle = 3600;
	light_hour_delta = 1440*10/daycycle;
	light_hour = 0;
	lightlevel = LIGHT_LEVEL_NIGHT;
	light_state = LIGHT_STATE_NIGHT;
	addEvent(makeTask(10000, boost::bind(&Game::checkLight, this, 10000)));
}

Game::~Game()
{
	if(map) {
		delete map;
	}
}

void Game::setWorldType(enum_world_type type)
{
	this->worldType = type;
}

enum_game_state Game::getGameState()
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::getGameState()");
	return game_state;
}

int Game::loadMap(std::string filename, std::string filekind) {
	if(!map)
		map = new Map;

	max_players = atoi(g_config.getGlobalString("maxplayers").c_str());
	return map->loadMap(filename, filekind);
}

/*****************************************************************************/

#ifdef __DEBUG_CRITICALSECTION__

OTSYS_THREAD_RETURN Game::monitorThread(void *p)
{
  Game* _this = (Game*)p;

	while (true) {
		OTSYS_SLEEP(6000);

		int ret = OTSYS_THREAD_LOCKEX(_this->gameLock, 60 * 2 * 1000);
		if(ret != OTSYS_THREAD_TIMEOUT) {
			OTSYS_THREAD_UNLOCK(_this->gameLock, NULL);
			continue;
		}

		bool file = false;
		std::ostream *outdriver;
		std::cout << "Error: generating critical section file..." <<std::endl;
		std::ofstream output("deadlock.txt",std::ios_base::app);
		if(output.fail()){
			outdriver = &std::cout;
			file = false;
		}
		else{
			file = true;
			outdriver = &output;
		}

		time_t rawtime;
		time(&rawtime);
		*outdriver << "*****************************************************" << std::endl;
		*outdriver << "Error report - " << std::ctime(&rawtime) << std::endl;

		OTSYS_THREAD_LOCK_CLASS::LogList::iterator it;
		for(it = OTSYS_THREAD_LOCK_CLASS::loglist.begin(); it != OTSYS_THREAD_LOCK_CLASS::loglist.end(); ++it) {
			*outdriver << (it->lock ? "lock - " : "unlock - ") << it->str
				<< " threadid: " << it->threadid
				<< " time: " << it->time
				<< " ptr: " << it->mutexaddr
				<< std::endl;
		}

		*outdriver << "*****************************************************" << std::endl;
		if(file)
			((std::ofstream*)outdriver)->close();

		std::cout << "Error report generated. Killing server." <<std::endl;
		exit(1); //force exit
	}
}
#endif

OTSYS_THREAD_RETURN Game::eventThread(void *p)
{

  Game* _this = (Game*)p;

  // basically what we do is, look at the first scheduled item,
  // and then sleep until it's due (or if there is none, sleep until we get an event)
  // of course this means we need to get a notification if there are new events added
  while (true)
  {
#ifdef __DEBUG__EVENTSCHEDULER__
    std::cout << "schedulercycle start..." << std::endl;
#endif

    SchedulerTask* task = NULL;
		bool runtask = false;

    // check if there are events waiting...
    OTSYS_THREAD_LOCK(_this->eventLock, "eventThread()")

		int ret;
    if (_this->eventList.size() == 0) {
      // unlock mutex and wait for signal
      ret = OTSYS_THREAD_WAITSIGNAL(_this->eventSignal, _this->eventLock);
    } else {
      // unlock mutex and wait for signal or timeout
      ret = OTSYS_THREAD_WAITSIGNAL_TIMED(_this->eventSignal, _this->eventLock, _this->eventList.top()->getCycle());
    }
    // the mutex is locked again now...
    if (ret == OTSYS_THREAD_TIMEOUT) {
      // ok we had a timeout, so there has to be an event we have to execute...
#ifdef __DEBUG__EVENTSCHEDULER__
      std::cout << "event found at " << OTSYS_TIME() << " which is to be scheduled at: " << _this->eventList.top()->getCycle() << std::endl;
#endif
      task = _this->eventList.top();
      _this->eventList.pop();
		}

		if(task) {
			std::map<unsigned long, SchedulerTask*>::iterator it = _this->eventIdMap.find(task->getEventId());
			if(it != _this->eventIdMap.end()) {
				_this->eventIdMap.erase(it);
				runtask = true;
			}
		}

		OTSYS_THREAD_UNLOCK(_this->eventLock, "eventThread()");
    if (task) {
			if(runtask) {
				(*task)(_this);
			}
			delete task;
    }
  }

}

unsigned long Game::addEvent(SchedulerTask* event) {
  bool do_signal = false;
  OTSYS_THREAD_LOCK(eventLock, "addEvent()")

	if(event->getEventId() == 0) {
		++eventIdCount;
		event->setEventId(eventIdCount);
	}

#ifdef __DEBUG__EVENTSCHEDULER__
		std::cout << "addEvent - " << event->getEventId() << std::endl;
#endif

	const unsigned long eventId = event->getEventId();
	eventIdMap[eventId] = event;

	do_signal = eventList.empty() || event->getCycle() < eventList.top()->getCycle();
	eventList.push(event);

  OTSYS_THREAD_UNLOCK(eventLock, "addEvent()")

	if (do_signal)
		OTSYS_THREAD_SIGNAL_SEND(eventSignal);

	return eventId;
}

bool Game::stopEvent(unsigned long eventid) {
	if(eventid == 0)
		return false;

  OTSYS_THREAD_LOCK(eventLock, "stopEvent()")

	std::map<unsigned long, SchedulerTask*>::iterator it = eventIdMap.find(eventid);
	if(it != eventIdMap.end()) {

#ifdef __DEBUG__EVENTSCHEDULER__
		std::cout << "stopEvent - eventid: " << eventid << "/" << it->second->getEventId() << std::endl;
#endif

		//it->second->setEventId(0); //invalidate the event
		eventIdMap.erase(it);

	  OTSYS_THREAD_UNLOCK(eventLock, "stopEvent()")
		return true;
	}

  OTSYS_THREAD_UNLOCK(eventLock, "stopEvent()")
	return false;
}

/*****************************************************************************/

uint32_t Game::getPlayersOnline() {return (uint32_t)Player::listPlayer.list.size();};
uint32_t Game::getMonstersOnline() {return (uint32_t)Monster::listMonster.list.size();};
uint32_t Game::getNpcsOnline() {return (uint32_t)Npc::listNpc.list.size();};
uint32_t Game::getCreaturesOnline() {return (uint32_t)listCreature.list.size();};

Tile* Game::getTile(unsigned short _x, unsigned short _y, unsigned char _z)
{
	return map->getTile(_x, _y, _z);
}

Tile* Game::getTile(const Position& pos)
{
	return map->getTile(pos);
}

ReturnValue Game::canThrowObjectTo(const Position& from, const Position& to, int objectstate)
{
	return map->canThrowObjectTo(from, to, objectstate);
}

void Game::sendMagicEffect(const Position& pos, unsigned char type)
{
	SpectatorVec list;
	SpectatorVec::iterator it;

	getSpectators(Range(pos, true), list);
	for(it = list.begin(); it != list.end(); ++it) {
		Player* player = dynamic_cast<Player*>(*it);
		if(player)
			player->sendMagicEffect(pos, type);
	}
}

void Game::setTile(unsigned short _x, unsigned short _y, unsigned char _z, unsigned short groundId)
{
	map->setTile(_x, _y, _z, groundId);
}

Creature* Game::getCreatureByID(unsigned long id)
{
	if(id == 0)
		return NULL;

	AutoList<Creature>::listiterator it = listCreature.list.find(id);
	if(it != listCreature.list.end()) {
		return (*it).second;
	}

	return NULL; //just in case the player doesnt exist
}

Player* Game::getPlayerByID(unsigned long id)
{
	if(id == 0)
		return NULL;

	AutoList<Player>::listiterator it = Player::listPlayer.list.find(id);
	if(it != Player::listPlayer.list.end()) {
		return (*it).second;
	}

	return NULL; //just in case the player doesnt exist
}

Creature* Game::getCreatureByName(const std::string &s)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::getCreatureByName()");

	std::string txt1 = s;
	std::transform(txt1.begin(), txt1.end(), txt1.begin(), upchar);
	for(AutoList<Creature>::listiterator it = listCreature.list.begin(); it != listCreature.list.end(); ++it){
		std::string txt2 = (*it).second->getName();
		std::transform(txt2.begin(), txt2.end(), txt2.begin(), upchar);
		if(txt1 == txt2)
			return it->second;
	}

	return NULL; //just in case the creature doesnt exist
}

Player* Game::getPlayerByName(const std::string &s)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::getPlayerByName()");

	std::string txt1 = s;
	std::transform(txt1.begin(), txt1.end(), txt1.begin(), upchar);
	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it){
		std::string txt2 = (*it).second->getName();
		std::transform(txt2.begin(), txt2.end(), txt2.begin(), upchar);
		if(txt1 == txt2)
			return it->second;
	}

	return NULL; //just in case the player doesnt exist
}

bool Game::placeCreature(Position &pos, Creature* c
						 , int* placeInQueue
						 )
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::placeCreature()");
	bool success = false;
	Player *p = dynamic_cast<Player*>(c);

	if (!p || c->access >= g_config.ACCESS_ENTER ||
		(p->isPremium() && !g_config.QUEUE_PREMMY) ||
		loginQueue.login(p->accountNumber, getPlayersOnline(), max_players, placeInQueue)) {

		success = map->placeCreature(pos, c);
		if(success) {
			c->useThing();

			c->setID();

			listCreature.addList(c);
			c->addList();
			c->isRemoved = false;

			sendAddThing(NULL,c->pos,c);

			if(p)
			{
				std::cout << (uint32_t)getPlayersOnline() << " players online." << std::endl;
				Guilds::ReloadGuildInfo(p);
				vipLogin(p);
			}

			if(p){
				c->eventCheck = addEvent(makeTask(1000, std::bind2nd(std::mem_fun(&Game::checkCreature), c->getID())));
			}
			else{
				c->eventCheck = addEvent(makeTask(500, std::bind2nd(std::mem_fun(&Game::checkCreature), c->getID())));
			}

		}
	}
	else {
		//we cant add the player, server is full
		success = false;
	}

  return success;
}

bool Game::removeCreature(Creature* c)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::removeCreature()");
	if(c->isRemoved == true)
		return false;
#ifdef __DEBUG__
	std::cout << "removing creature "<< std::endl;
#endif

	if(!removeThing(NULL,c->pos,c))
		return false;

	listCreature.removeList(c->getID());
	c->removeList();
	c->isRemoved = true;

	for(std::list<Creature*>::iterator cit = c->summons.begin(); cit != c->summons.end(); ++cit) {
		removeCreature(*cit);
	}

	stopEvent(c->eventCheck);
	stopEvent(c->eventCheckAttacking);

	Player* player = dynamic_cast<Player*>(c);
	if(player){
		if(player->party != 0)
			LeaveParty(player);

		if(player->tradePartner != 0) {
			playerCloseTrade(player);
		}
		if(player->eventAutoWalk)
			stopEvent(player->eventAutoWalk);
		if(player->eventFollow)
			stopEvent(player->eventFollow);

		g_chat.removeUserFromAllChannels(player);
		if(!IOPlayer::instance()->savePlayer(player)){
			std::cout << "Error while saving player: " << player->getName() << std::endl;
		}
		std::cout << (uint32_t)getPlayersOnline() << " players online." << std::endl;

		vipLogout(c->getName());
	}

	this->FreeThing(c);
	return true;
}

void Game::thingMove(Creature *creature, Thing *thing,
	unsigned short to_x, unsigned short to_y, unsigned char to_z, unsigned char count)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::thingMove() - 1");

	Tile *fromTile = map->getTile(thing->pos);

	if (fromTile)
	{
		int oldstackpos = fromTile->getThingStackPos(thing);
		thingMoveInternal(creature, thing->pos.x, thing->pos.y, thing->pos.z, oldstackpos, 0, to_x, to_y, to_z, count);
	}
}

void Game::thingMove(Creature *creature, unsigned short from_x, unsigned short from_y, unsigned char from_z,
	unsigned char stackPos, unsigned short itemid, unsigned short to_x, unsigned short to_y, unsigned char to_z, unsigned char count)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::thingMove() - 2");

	Tile *fromTile = getTile(from_x, from_y, from_z);
	if(!fromTile)
		return;

	Thing* thing = fromTile->getThingByStackPos(stackPos);
	if(!thing)
		return;

	Item* item = dynamic_cast<Item*>(thing);

	if(item && (!Item::items.sameClientItem(item->getID(), itemid) || item != fromTile->getTopDownItem()))
		return;

	thingMoveInternal(creature, from_x, from_y, from_z, stackPos, itemid, to_x, to_y, to_z, count);
}

//container/inventory to container/inventory
void Game::thingMove(Player *player,
	unsigned char from_cid, unsigned char from_slotid, unsigned short itemid, bool fromInventory,
	unsigned char to_cid, unsigned char to_slotid, bool toInventory,
	unsigned char count)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::thingMove() - 3");

	thingMoveInternal(player, from_cid, from_slotid, itemid, fromInventory,
		to_cid, to_slotid, toInventory, count);
}

//container/inventory to ground
void Game::thingMove(Player *player,
	unsigned char from_cid, unsigned char from_slotid, unsigned short itemid, bool fromInventory,
	const Position& toPos, unsigned char count)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::thingMove() - 4");

	thingMoveInternal(player, from_cid, from_slotid, itemid, fromInventory, toPos, count);
}

//ground to container/inventory
void Game::thingMove(Player *player,
	const Position& fromPos, unsigned char stackPos, unsigned short itemid,
	unsigned char to_cid, unsigned char to_slotid, bool toInventory,
	unsigned char count)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::thingMove() - 5");
	thingMoveInternal(player, fromPos, stackPos, itemid, to_cid, to_slotid, toInventory, count);
}

/*ground -> ground*/
// Colgar o descolgar algo (tapestry) en una pared de casa: solo quien tiene permiso en esa casa o un GM.
// Las paredes con gancho hacia adentro son de la casa (Houses::Load); asÌ nadie lo saca desde afuera.
static bool canUseHouseWall(Creature* c, const Tile* tile, const Item* item)
{
	if (!c || !tile || !item || !Item::items[item->getID()].hangable || !tile->hasHook() || !tile->isHouse())
		return true;
	Player* p = dynamic_cast<Player*>(c);
	if (!p || p->access >= g_config.ACCESS_HOUSE || tile->getHouse()->getPlayerRights(p->getName()) != HOUSE_NONE)
		return true;
	c->sendCancel("Only the house owner and their guests may hang or remove items on these walls.");
	return false;
}

bool Game::onPrepareMoveThing(Creature* player, const Thing* thing,
	const Position& fromPos, const Position& toPos, int count)
{
	if ((player->access < g_config.ACCESS_REMOTE || dynamic_cast<const Player*>(thing)) &&
		((abs(player->pos.x - fromPos.x) > 1) || (abs(player->pos.y - fromPos.y) > 1) || (player->pos.z != fromPos.z)))
	{
		player->sendCancel("Too far away...");
		return false;
	}
	else if ((player->access < g_config.ACCESS_REMOTE || dynamic_cast<const Player*>(thing)) &&
		((abs(fromPos.x - toPos.x) > thing->throwRange) || (abs(fromPos.y - toPos.y) > thing->throwRange)
		|| (fromPos.z != toPos.z) /*TODO: Make it possible to throw items to different floors*/ ))
	{
		player->sendCancel("Destination is out of reach.");
		return false;
	}
	else {
		const Item* item = dynamic_cast<const Item*>(thing);
		if(item) {
			if(!canUseHouseWall(player, getTile(fromPos), item) || !canUseHouseWall(player, getTile(toPos), item))
				return false;

			// Tapestry sobre una pared con gancho: la pared no lo bloquea; solo hace falta camino libre.
			const Tile* hangTile = Item::items[item->getID()].hangable ? getTile(toPos) : NULL;
			if(hangTile && hangTile->hasHook()) {
				if(hangTile->hasHangable()) {
					player->sendCancel("There is already something hanging there.");
					return false;
				}
				if(map->canThrowObjectTo(fromPos, toPos, 0) != RET_NOERROR) {
					player->sendCancel("You cannot throw there.");
					return false;
				}
				return true;
			}

			int blockstate = 0;
			if(item->isBlocking())
				blockstate |= BLOCK_SOLID;

			if(item->isPickupable() || !item->isNotMoveable())
				blockstate |= BLOCK_PICKUPABLE;

			if(blockstate != 0) {
				switch(map->canThrowObjectTo(fromPos, toPos, blockstate)) {
					case RET_NOERROR:
						return true;
						break;

					case RET_CANNOTTHROW:
						player->sendCancel("You cannot throw there.");
						return false;
						break;

					case RET_CREATUREBLOCK:
					case RET_NOTENOUGHROOM:
						player->sendCancel("There is not enough room.");
						return false;
						break;

					default:
						player->sendCancel("Sorry not possible.");
						return false;
						break;
				}
			}
		}
	}

	return true;
}

/*ground -> ground*/
bool Game::onPrepareMoveThing(Creature* creature, const Thing* thing,
	const Tile* fromTile, const Tile *toTile, int count)
{
	const Player* player = dynamic_cast<const Player*>(creature);

	const Item *item = dynamic_cast<const Item*>(thing);
	const Creature* movingCreature = dynamic_cast<const Creature*>(thing);
	const Player* movingPlayer = dynamic_cast<const Player*>(thing);

	if(item && !item->canMovedTo(toTile)) {
	 	creature->sendCancel("Sorry, not possible.");
		return false;
	}
	else if(movingCreature && !movingCreature->canMovedTo(toTile)) {
    if(player) {
		  player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
		  player->sendCancelWalk();
    }

		return false;
	}
	else if(!movingPlayer && toTile && toTile->floorChange()) {
		creature->sendCancel("Sorry, not possible.");
		return false;
	}
  else if(movingCreature && toTile && !toTile->ground) {
    if(player) {
      player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
      player->sendCancelWalk();
    }

		return false;
	}

	if (fromTile && fromTile->splash == thing && fromTile->splash->isNotMoveable()) {
			creature->sendCancel("You cannot move this object.");
#ifdef __DEBUG__
		cout << creature->getName() << " is trying to move a splash item!" << std::endl;
#endif
		return false;
	}
	else if (item && item->isNotMoveable()) {
			creature->sendCancel("You cannot move this object.");
#ifdef __DEBUG__
		cout << creature->getName() << " is trying to move an unmoveable item!" << std::endl;
#endif
		return false;
	}

	if (item && toTile && toTile->isHouse())
	{
		const Container* container = dynamic_cast<const Container*>(item);
		int moving = container? container->getItemHoldingCount() : 1;

		if (moving + toTile->getItemHoldingCount() > g_config.MAX_HOUSE_TILE_ITEMS)
		{
			creature->sendCancel("You cannot put more items on a house tile.");
			return false;
		}
	}

	return true;
}

/*inventory -> container*/
bool Game::onPrepareMoveThing(Player* player, const Item* fromItem, slots_t fromSlot,
	const Container* toContainer, const Item* toItem, int count)
{
	if(!fromItem->isPickupable()) {
		player->sendCancel("Sorry, not possible.");
		return false;
	}
	else {
		const Container *itemContainer = dynamic_cast<const Container*>(fromItem);
		if(itemContainer) {
			if(itemContainer->isHoldingItem(toContainer) || (toContainer == itemContainer)) {
				player->sendCancel("This is impossible.");
				return false;
			}
		}

		if((!fromItem->isStackable() || !toItem || fromItem->getID() != toItem->getID() || toItem->getItemCountOrSubtype() >= 100) && toContainer->size() + 1 > toContainer->capacity()) {
			player->sendCancel("Sorry, not enough room.");
			return false;
		}

		Container const *topContainer = toContainer->getTopParent();
		int itemsToadd;
		if(!topContainer)
			topContainer = toContainer;

		Container const *fromContainer = dynamic_cast<const Container*>(fromItem);
		if(fromContainer)
			itemsToadd = fromContainer->getItemHoldingCount() + 1;
		else
			itemsToadd = 1;

		if(topContainer->depot != 0 && player->max_depot_items != 0 && topContainer->getItemHoldingCount() + itemsToadd >= player->max_depot_items){
			player->sendCancel("You can not put more items in this depot.");
			return false;
		}
	}

	return true;
}

/*container -> container*/
/*ground -> container*/
bool Game::onPrepareMoveThing(Player* player,
	const Position& fromPos, const Container* fromContainer, const Item* fromItem,
	const Position& toPos, const Container* toContainer, const Item* toItem, int count)
{
	if (player->access < g_config.ACCESS_REMOTE &&
		((abs(player->pos.x - fromPos.x) > 1) || (abs(player->pos.y - fromPos.y) > 1) || (player->pos.z != fromPos.z)))
	{
		player->sendCancel("Too far away...");
		return false;
	}
	else if (player->access < g_config.ACCESS_REMOTE &&
		((abs(fromPos.x - toPos.x) > fromItem->throwRange) || (abs(fromPos.y - toPos.y) > fromItem->throwRange)
		|| (fromPos.z != toPos.z)))
	{
		player->sendCancel("Destination is out of reach.");
		return false;
	}

	if(!fromItem->isPickupable()) {
		player->sendCancel("You cannot move this object.");
		return false;
	}
	else if(!fromContainer && !canUseHouseWall(player, getTile(fromPos), fromItem))
		return false;
	else if((!fromContainer || !player->isHoldingContainer(fromContainer)) && player->isHoldingContainer(toContainer)
		&& player->aolRareConflict(fromItem))           // de afuera a una mochila propia
		return false;
	else {
		if((!fromItem->isStackable() || !toItem || fromItem->getID() != toItem->getID() || toItem->getItemCountOrSubtype() >= 100) && toContainer->size() + 1 > toContainer->capacity()) {
			player->sendCancel("Sorry, not enough room.");
			return false;
		}

		const Container *itemContainer = dynamic_cast<const Container*>(fromItem);
		if(itemContainer) {
			if(itemContainer->isHoldingItem(toContainer) || (toContainer == itemContainer) || (fromContainer && fromContainer == itemContainer)) {
				player->sendCancel("This is impossible.");
				return false;
			}
		}

		double itemWeight = (fromItem->isStackable() ? Item::items[fromItem->getID()].weight * std::max(1, count) : fromItem->getWeight());
		if((!fromContainer || !player->isHoldingContainer(fromContainer)) && player->isHoldingContainer(toContainer)) {
			if(player->access < g_config.ACCESS_PROTECT && player->getFreeCapacity() < itemWeight) {
				player->sendCancel("This object is too heavy.");
				return false;
			}
		}

		Container const *topContainer = toContainer->getTopParent();
		int itemsToadd;
		if(!topContainer)
			topContainer = toContainer;

		Container const *fromContainer = dynamic_cast<const Container*>(fromItem);
		if(fromContainer)
			itemsToadd = fromContainer->getItemHoldingCount() + 1;
		else
			itemsToadd = 1;

		if(topContainer->depot != 0 && player->max_depot_items != 0 && topContainer->getItemHoldingCount() >= player->max_depot_items){
			player->sendCancel("You can not put more items in this depot.");
			return false;
		}
	}

	return true;
}

/*ground -> ground*/
bool Game::onPrepareMoveCreature(Creature *creature, const Creature* creatureMoving,
	const Tile *fromTile, const Tile *toTile)
{
	const Player* playerMoving = dynamic_cast<const Player*>(creatureMoving);
	Player* player = dynamic_cast<Player*>(creature);

	if(creatureMoving && (isCreatureRooted(creatureMoving) || creatureMoving->rootTicks >= 1000) &&
		creatureMoving->access < g_config.ACCESS_PROTECT)
	{
		if(creature == creatureMoving && player) {
			player->sendTextMessage(MSG_SMALLINFO, "You are rooted.");
			player->sendCancelWalk();
		}
		else {
			creature->sendCancel("Sorry, not possible.");
		}
		return false;
	}

	if (creature->access < g_config.ACCESS_PROTECT && creature != creatureMoving && !creatureMoving->isPushable()) {
		creature->sendCancel("Sorry, not possible.");
    return false;
  }
	if(!toTile){
		if(creature == creatureMoving && player) {
			player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
			player->sendCancelWalk();
		}

		return false;
	}
  else if (playerMoving && toTile->isPz() && playerMoving->pzLocked) {
		if (creature == creatureMoving && creature->pzLocked) {

			if(player) {
				player->sendTextMessage(MSG_SMALLINFO, "You can not enter a protection zone after attacking another player.");
				player->sendCancelWalk();
			}

			return false;
		}
		else if (playerMoving->pzLocked) {
			creature->sendCancel("Sorry, not possible.");
			return false;
		}
  }
  else if (playerMoving && fromTile->isPz() && !toTile->isPz() && creature != creatureMoving) {
		creature->sendCancel("Sorry, not possible.");
		return false;
  }
	else if(creature != creatureMoving && toTile->floorChange()){
		creature->sendCancel("Sorry, not possible.");
		return false;
	}
  else if(creature != creatureMoving && toTile->getTeleportItem()){
		creature->sendCancel("Sorry, not possible.");
		return false;
  }

	return true;
}

/*ground -> inventory*/
bool Game::onPrepareMoveThing(Player *player, const Position& fromPos, const Item *item,
	slots_t toSlot, int count)
{
	if (player->access < g_config.ACCESS_REMOTE &&
		((abs(player->pos.x - fromPos.x) > 1) || (abs(player->pos.y - fromPos.y) > 1) || (player->pos.z != fromPos.z)))
	{
		player->sendCancel("Too far away...");
		return false;
	}
	else if(!item->isPickupable()) {
		player->sendCancel("You cannot move this object.");
		return false;
	}
	else if(!canUseHouseWall(player, getTile(fromPos), item))
		return false;
	else if(player->aolRareConflict(item))              // del suelo al inventario
		return false;

	double itemWeight = (item->isStackable() ? Item::items[item->getID()].weight * std::max(1, count) : item->getWeight());
	if(player->access < g_config.ACCESS_PROTECT && player->getFreeCapacity() < itemWeight) {
		player->sendCancel("This object is too heavy.");
		return false;
	}

	return true;
}

/*inventory -> inventory*/
bool Game::onPrepareMoveThing(Player *player, slots_t fromSlot, const Item *fromItem,
	slots_t toSlot, const Item *toItem, int count)
{
	if(toItem && (!toItem->isStackable() || toItem->getID() != fromItem->getID())) {
		player->sendCancel("Sorry, not enough room.");
		return false;
	}

	return true;
}

/*container -> inventory*/
bool Game::onPrepareMoveThing(Player *player, const Container *fromContainer, const Item *fromItem,
	slots_t toSlot, const Item *toItem, int count)
{
	// Slot ocupado: se intercambian (lo que estaba puesto vuelve al lugar del Ìtem en la mochila; lo hace
	// thingMoveInternal con fromContainer->addItem(toItem)). No si lo puesto es esa mochila o la contiene.
	if(toItem && (!toItem->isStackable() || toItem->getID() != fromItem->getID())) {
		const Container* toContainer = dynamic_cast<const Container*>(toItem);
		if(toContainer && (toContainer == fromContainer || toContainer->isHoldingItem(fromContainer))) {
			player->sendCancel("Sorry, not enough room.");
			return false;
		}
		// Parte de un stack: el resto se queda en la mochila, asÌ que lo que estaba puesto necesita un lugar m·s.
		// Container::addItem no lo agrega si est· llena y el Ìtem se perderÌa.
		if(fromItem->isStackable() && count < fromItem->getItemCountOrSubtype() &&
			fromContainer->size() >= fromContainer->capacity()) {
			player->sendCancel("Sorry, not enough room.");
			return false;
		}
	}

	if(!player->isHoldingContainer(fromContainer) && player->aolRareConflict(fromItem))   // de un contenedor ajeno a un slot
		return false;

	double itemWeight = (fromItem->isStackable() ? Item::items[fromItem->getID()].weight * std::max(1, count) : fromItem->getWeight());
	if(player->access < g_config.ACCESS_PROTECT && !player->isHoldingContainer(fromContainer) &&
		player->getFreeCapacity() < itemWeight) {
		player->sendCancel("This object is too heavy.");
		return false;
	}

	return true;
}

/*->inventory*/
bool Game::onPrepareMoveThing(Player *player, const Item *item,
	slots_t toSlot, int count)
{
	switch(toSlot)
	{
	case SLOT_HEAD:
		if(item->getSlotPosition() & SLOTP_HEAD)
			return true;
		break;
	case SLOT_NECKLACE:
		if(item->getSlotPosition() & SLOTP_NECKLACE)
			return true;
		break;
	case SLOT_BACKPACK:
		if(item->getSlotPosition() & SLOTP_BACKPACK)
			return true;
		break;
	case SLOT_ARMOR:
		if(item->getSlotPosition() & SLOTP_ARMOR)
			return true;
		break;
	case SLOT_RIGHT:
		if(item->getSlotPosition() & SLOTP_RIGHT){
			if(item->getSlotPosition() & SLOTP_TWO_HAND){
				if(player->items[SLOT_LEFT] != NULL){
					player->sendCancel("First remove the two-handed item.");
					return false;
				}
				return true	;
			}
			else{
				if(player->items[SLOT_LEFT]){
					if(player->items[SLOT_LEFT]->getSlotPosition() & SLOTP_TWO_HAND){
						player->sendCancel("First remove the two-handed item.");
						return false;
					}
					return true;
				}
				return true;
			}
		}
		break;
	case SLOT_LEFT:
		if(item->getSlotPosition() & SLOTP_LEFT){
			if(item->getSlotPosition() & SLOTP_TWO_HAND){
				if(player->items[SLOT_RIGHT] != NULL){
					player->sendCancel("First remove the two-handed item.");
					return false;
				}
				return true	;
			}
			else{
				if(player->items[SLOT_RIGHT]){
					if(player->items[SLOT_RIGHT]->getSlotPosition() & SLOTP_TWO_HAND){
						player->sendCancel("First remove the two-handed item.");
						return false;
					}
					return true;
				}
				return true;
			}
		}
		break;
	case SLOT_LEGS:
		if(item->getSlotPosition() & SLOTP_LEGS)
			return true;
		break;
	case SLOT_FEET:
		if(item->getSlotPosition() & SLOTP_FEET)
			return true;
		break;
	case SLOT_RING:
		if(item->getSlotPosition() & SLOTP_RING)
			return true;
		break;
	case SLOT_AMMO:
		if(item->getSlotPosition() & SLOTP_AMMO)
			return true;
		break;
	}

	player->sendCancel("You cannot put that object in that place.");
	return false;
}

//container/inventory to container/inventory
void Game::thingMoveInternal(Player *player,
	unsigned char from_cid, unsigned char from_slotid, unsigned short itemid,
	bool fromInventory,unsigned char to_cid, unsigned char to_slotid, bool toInventory,
	unsigned char count)
{
	Container *fromContainer = NULL;
	Container *toContainer = NULL;
	Item *fromItem = NULL;
	Item *toItem = NULL;

	if(fromInventory) {
		fromItem = player->getItem(from_cid);
		fromContainer = dynamic_cast<Container *>(fromItem);
	}
	else {
		fromContainer = player->getContainer(from_cid);

		if(fromContainer) {
			if(from_slotid >= fromContainer->size())
				return;

			fromItem = fromContainer->getItem(from_slotid);
		}
	}

	if(toInventory) {
		toItem = player->getItem(to_cid);
		toContainer = dynamic_cast<Container *>(toItem);
	}
	else {
		toContainer = player->getContainer(to_cid);

		if(toContainer) {
			if(to_slotid >= toContainer->capacity())
				return;

			toItem = toContainer->getItem(to_slotid);
			Container *toSlotContainer = dynamic_cast<Container*>(toItem);
			if(toSlotContainer) {
				toContainer = toSlotContainer;
				toItem = NULL;
			}
		}
	}

	if(!fromItem || (toItem == fromItem) || (fromItem->isStackable() && count > fromItem->getItemCountOrSubtype()) || !Item::items.sameClientItem(fromItem->getID(), itemid))
		return;

	//Container to container
	if(!fromInventory && fromContainer && toContainer) {
		Position fromPos = (fromContainer->pos.x == 0xFFFF ? player->pos : fromContainer->pos);
		Position toPos = (toContainer->pos.x == 0xFFFF ? player->pos : toContainer->pos);

		if(onPrepareMoveThing(player, fromPos, fromContainer, fromItem, toPos, toContainer, toItem, count)) {

			autoCloseTrade(fromItem, true);
			int oldFromCount = fromItem->getItemCountOrSubtype();
			int oldToCount = 0;

			//move around an item in a container
			if(fromItem->isStackable()) {
				if(toItem && toItem != fromItem && toItem->getID() == fromItem->getID())
				{
					oldToCount = toItem->getItemCountOrSubtype();
					int newToCount = std::min(100, oldToCount + count);
					toItem->setItemCountOrSubtype(newToCount);

					if(oldToCount != newToCount) {
						autoCloseTrade(toItem);
					}

					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					int surplusCount = oldToCount + count  - 100;
					if(surplusCount > 0) {
						Item *surplusItem = Item::CreateItem(fromItem->getID(), surplusCount);
						if(onPrepareMoveThing(player, fromPos, fromContainer, surplusItem, toPos, toContainer, NULL, count)) {
							autoCloseTrade(toContainer);
							toContainer->addItem(surplusItem);
						}
						else {
							delete surplusItem;
							count -= surplusCount; //re-define the actual amount we move.
							fromItem->setItemCountOrSubtype(fromItem->getItemCountOrSubtype() + surplusCount);
						}
					}
				}
				else if(count < oldFromCount) {
					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					Item* moveItem = Item::CreateItem(fromItem->getID(), count);
					toContainer->addItem(moveItem);
					autoCloseTrade(toContainer);
				}
				else {
					if(fromContainer == toContainer) {
						fromContainer->moveItem(from_slotid, 0);
					}
					else if(fromContainer->removeItem(fromItem)) {
						autoCloseTrade(toContainer);
						toContainer->addItem(fromItem);
					}
				}

				if(fromItem->getItemCountOrSubtype() == 0) {
					fromContainer->removeItem(fromItem);
					this->FreeThing(fromItem);
				}
			}
			else {
				if(fromContainer == toContainer) {
					fromContainer->moveItem(from_slotid, 0);
				}
				else if(fromContainer->removeItem(fromItem)) {
					autoCloseTrade(toContainer);
					toContainer->addItem(fromItem);
				}
			}

			if(player->isHoldingContainer(fromContainer) != player->isHoldingContainer(toContainer)) {
				player->updateInventoryWeigth();
			}

			SpectatorVec list;
			SpectatorVec::iterator it;

			if(fromPos == toPos) {
				getSpectators(Range(fromPos, false), list);
			}
			else {
				getSpectators(Range(fromPos, toPos), list);
			}

			if(!list.empty()) {
				//players
				for(it = list.begin(); it != list.end(); ++it) {
					if(dynamic_cast<Player*>(*it)) {
						(*it)->onThingMove(player, fromContainer, from_slotid, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
					}
				}

				//none-players
				for(it = list.begin(); it != list.end(); ++it) {
					if(!dynamic_cast<Player*>(*it)) {
						(*it)->onThingMove(player, fromContainer, from_slotid, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
					}
				}
			}
			else
				player->onThingMove(player, fromContainer, from_slotid, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
		}
	}
	else {
		//inventory to inventory
		if(fromInventory && toInventory && !toContainer) {
			Position fromPos = player->pos;
			Position toPos = player->pos;
			if(onPrepareMoveThing(player, fromItem, (slots_t)to_cid, count) && onPrepareMoveThing(player, (slots_t)from_cid, fromItem, (slots_t)to_cid, toItem, count)) {

				autoCloseTrade(fromItem, true);
				int oldFromCount = fromItem->getItemCountOrSubtype();
				int oldToCount = 0;

				if(fromItem->isStackable()) {
					if(toItem && toItem != fromItem && toItem->getID() == fromItem->getID())
					{
						oldToCount = toItem->getItemCountOrSubtype();
						int newToCount = std::min(100, oldToCount + count);
						toItem->setItemCountOrSubtype(newToCount);

						if(oldToCount != newToCount) {
							autoCloseTrade(toItem);
						}

						int subcount = oldFromCount - count;
						fromItem->setItemCountOrSubtype(subcount);

						int surplusCount = oldToCount + count  - 100;
						if(surplusCount > 0) {
							fromItem->setItemCountOrSubtype(fromItem->getItemCountOrSubtype() + surplusCount);
							player->sendCancel("Sorry not enough room.");
						}

						if(fromItem->getItemCountOrSubtype() == 0) {
							player->removeItemInventory(from_cid, true);
							this->FreeThing(fromItem);
						}
					}
					else if(count < oldFromCount) {
						int subcount = oldFromCount - count;
						fromItem->setItemCountOrSubtype(subcount);

						autoCloseTrade(toItem);
						player->removeItemInventory(to_cid, true);
						player->addItemInventory(Item::CreateItem(fromItem->getID(), count), to_cid, true);

						if(fromItem->getItemCountOrSubtype() == 0) {
							player->removeItemInventory(from_cid, true);
							this->FreeThing(fromItem);
						}
					}
					else {
						if(player->removeItemInventory(from_cid, true)) {
							player->removeItemInventory(to_cid, true);
							player->addItemInventory(fromItem, to_cid, true);
						}
					}
				}
				else if(player->removeItemInventory(from_cid, true)) {
					player->removeItemInventory(to_cid, true);
					player->addItemInventory(fromItem, to_cid, true);
				}

				player->onThingMove(player, (slots_t)from_cid, fromItem, oldFromCount, (slots_t)to_cid, toItem, oldToCount, count);
			}
		}
		//container to inventory
		else if(!fromInventory && fromContainer && toInventory) {
			if(onPrepareMoveThing(player, fromItem, (slots_t)to_cid, count) && onPrepareMoveThing(player, fromContainer, fromItem, (slots_t)to_cid, toItem, count)) {
				autoCloseTrade(fromItem, true);
				int oldFromCount = fromItem->getItemCountOrSubtype();
				int oldToCount = 0;

				if(fromItem->isStackable()) {
					if(toItem && toItem != fromItem && toItem->getID() == fromItem->getID())
					{
						oldToCount = toItem->getItemCountOrSubtype();
						int newToCount = std::min(100, oldToCount + count);
						toItem->setItemCountOrSubtype(newToCount);

						if(oldToCount != newToCount) {
							autoCloseTrade(toItem);
						}

						int subcount = oldFromCount - count;
						fromItem->setItemCountOrSubtype(subcount);

						int surplusCount = oldToCount + count  - 100;
						if(surplusCount > 0) {
							fromItem->setItemCountOrSubtype(fromItem->getItemCountOrSubtype() + surplusCount);
							player->sendCancel("Sorry not enough room.");
						}

						if(fromItem->getItemCountOrSubtype() == 0) {
							fromContainer->removeItem(fromItem);
							this->FreeThing(fromItem);
						}
					}
					else if(count < oldFromCount) {
						int subcount = oldFromCount - count;
						fromItem->setItemCountOrSubtype(subcount);

						player->removeItemInventory(to_cid, true);
						player->addItemInventory(Item::CreateItem(fromItem->getID(), count), to_cid, true);

						if(toItem) {
							fromContainer->addItem(toItem);
						}

						if(fromItem->getItemCountOrSubtype() == 0) {
							fromContainer->removeItem(fromItem);
							this->FreeThing(fromItem);
						}
					}
					else {
						if(fromContainer->removeItem(fromItem)) {
							player->removeItemInventory(to_cid, true);
							player->addItemInventory(fromItem, to_cid, true);

							if(toItem) {
								fromContainer->addItem(toItem);
							}
						}
					}
				}
				else if(fromContainer->removeItem(fromItem)) {
					player->removeItemInventory(to_cid, true);
					player->addItemInventory(fromItem, to_cid, true);

					if(toItem) {
						fromContainer->addItem(toItem);
					}
				}

				if(!player->isHoldingContainer(fromContainer)) {
					player->updateInventoryWeigth();
				}

				if(fromContainer->getTopParent()->pos.x != 0xFFFF) {
					SpectatorVec list;
					SpectatorVec::iterator it;

					getSpectators(Range(fromContainer->getTopParent()->pos, false), list);

					//players
					for(it = list.begin(); it != list.end(); ++it) {
						if(dynamic_cast<Player*>(*it)) {
							(*it)->onThingMove(player, fromContainer, from_slotid, fromItem, oldFromCount, (slots_t)to_cid, toItem, oldToCount, count);
						}
					}

					//none-players
					for(it = list.begin(); it != list.end(); ++it) {
						if(!dynamic_cast<Player*>(*it)) {
							(*it)->onThingMove(player, fromContainer, from_slotid, fromItem, oldFromCount, (slots_t)to_cid, toItem, oldToCount, count);
						}
					}
				}
				else
					player->onThingMove(player, fromContainer, from_slotid, fromItem, oldFromCount, (slots_t)to_cid, toItem, oldToCount, count);
			}
		}
		//inventory to container
		else if(fromInventory && toContainer) {
			Position fromPos = player->pos;
			Position toPos = (toContainer->pos.x == 0xFFFF ? player->pos : toContainer->pos);

			int oldFromCount = fromItem->getItemCountOrSubtype();
			int oldToCount = 0;

			if(onPrepareMoveThing(player, fromItem, (slots_t)from_cid, toContainer, toItem, count)) {
				autoCloseTrade(fromItem, true);
				if(fromItem->isStackable()) {
					if(toItem && toItem != fromItem && toItem->getID() == fromItem->getID())
					{
						oldToCount = toItem->getItemCountOrSubtype();
						int newToCount = std::min(100, oldToCount + count);
						toItem->setItemCountOrSubtype(newToCount);

						if(oldToCount != newToCount) {
							autoCloseTrade(toItem);
						}

						int subcount = oldFromCount - count;
						fromItem->setItemCountOrSubtype(subcount);

						int surplusCount = oldToCount + count  - 100;
						if(surplusCount > 0) {
							Item *surplusItem = Item::CreateItem(fromItem->getID(), surplusCount);

							if(onPrepareMoveThing(player, fromPos, NULL, surplusItem, toPos, toContainer, NULL, count)) {
								autoCloseTrade(toContainer);
								toContainer->addItem(surplusItem);
							}
							else {
								delete surplusItem;
								count -= surplusCount; //re-define the actual amount we move.
								fromItem->setItemCountOrSubtype(fromItem->getItemCountOrSubtype() + surplusCount);
							}
						}
					}
					else if(count < oldFromCount) {
						int subcount = oldFromCount - count;
						fromItem->setItemCountOrSubtype(subcount);
						autoCloseTrade(toContainer);
						toContainer->addItem(Item::CreateItem(fromItem->getID(), count));
					}
					else {
						if(player->removeItemInventory((slots_t)from_cid, true)) {
							autoCloseTrade(toContainer);
							toContainer->addItem(fromItem);

							if(player->isHoldingContainer(toContainer)) {
								player->updateInventoryWeigth();
							}
						}
					}

					if(fromItem->getItemCountOrSubtype() == 0) {
						player->removeItemInventory(from_cid, true);
						this->FreeThing(fromItem);
					}
				}
				else if(player->removeItemInventory(from_cid, true)) {
					autoCloseTrade(toContainer);
					toContainer->addItem(fromItem);

					if(player->isHoldingContainer(toContainer)) {
						player->updateInventoryWeigth();
					}
				}

				if(!player->isHoldingContainer(toContainer)) {
					player->updateInventoryWeigth();
				}

				if(toContainer->getTopParent()->pos.x != 0xFFFF) {
					SpectatorVec list;
					SpectatorVec::iterator it;

					getSpectators(Range(toContainer->getTopParent()->pos, false), list);

					//players
					for(it = list.begin(); it != list.end(); ++it) {
						if(dynamic_cast<Player*>(*it)) {
							(*it)->onThingMove(player, (slots_t)from_cid, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
						}
					}

					//none-players
					for(it = list.begin(); it != list.end(); ++it) {
						if(!dynamic_cast<Player*>(*it)) {
							(*it)->onThingMove(player, (slots_t)from_cid, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
						}
					}
				}
				else
					player->onThingMove(player, (slots_t)from_cid, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
			}
		}
	}
}

//container/inventory to ground
void Game::thingMoveInternal(Player *player,
	unsigned char from_cid, unsigned char from_slotid, unsigned short itemid, bool fromInventory,
	const Position& toPos, unsigned char count)
{
	Container *fromContainer = NULL;
	Tile *toTile = map->getTile(toPos);
	if(!toTile)
		return;

	/*container to ground*/
	if(!fromInventory) {
		fromContainer = player->getContainer(from_cid);
		if(!fromContainer)
			return;

		Position fromPos = (fromContainer->pos.x == 0xFFFF ? player->pos : fromContainer->pos);
		Item *fromItem = dynamic_cast<Item*>(fromContainer->getItem(from_slotid));
		Item* toItem = dynamic_cast<Item*>(toTile->getTopDownItem());

		if(!fromItem || (toItem == fromItem) || (fromItem->isStackable() && count > fromItem->getItemCountOrSubtype()) || !Item::items.sameClientItem(fromItem->getID(), itemid))
			return;

		if(onPrepareMoveThing(player, fromItem, fromPos, toPos, count) && onPrepareMoveThing(player, fromItem, NULL, toTile, count)) {
			autoCloseTrade(fromItem, true);
			int oldFromCount = fromItem->getItemCountOrSubtype();
			int oldToCount = 0;

			//Do action...
			if(fromItem->isStackable()) {
				if(toItem && toItem->getID() == fromItem->getID())
				{
					oldToCount = toItem->getItemCountOrSubtype();
					int newToCount = std::min(100, oldToCount + count);
					toItem->setItemCountOrSubtype(newToCount);

					if(oldToCount != newToCount) {
						autoCloseTrade(toItem);
					}

					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					int surplusCount = oldToCount + count  - 100;
					if(surplusCount > 0) {
						Item *surplusItem = Item::CreateItem(fromItem->getID(), surplusCount);
						surplusItem->pos = toPos;

						toTile->addThing(surplusItem);
					}

					if(fromItem->getItemCountOrSubtype() == 0) {
						fromContainer->removeItem(fromItem);
						this->FreeThing(fromItem);
					}
				}
				else if(count < oldFromCount) {
					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					Item *moveItem = Item::CreateItem(fromItem->getID(), count);
					moveItem->pos = toPos;
					toTile->addThing(moveItem);

					if(fromItem->getItemCountOrSubtype() == 0) {
						fromContainer->removeItem(fromItem);
						this->FreeThing(fromItem);
					}
				}
				else if(fromContainer->removeItem(fromItem)) {
					fromItem->pos = toPos;
					toTile->addThing(fromItem);
				}
			}
			else if(fromContainer->removeItem(fromItem)) {
				fromItem->pos = toPos;
				toTile->addThing(fromItem);
			}

			if(player->isHoldingContainer(fromContainer)) {
				player->updateInventoryWeigth();
			}

			SpectatorVec list;
			SpectatorVec::iterator it;

			getSpectators(Range(fromPos, false), list);

			SpectatorVec tolist;
			getSpectators(Range(toPos, true), tolist);

			for(it = tolist.begin(); it != tolist.end(); ++it) {
				if(std::find(list.begin(), list.end(), *it) == list.end()) {
					list.push_back(*it);
				}
			}

			//players
			for(it = list.begin(); it != list.end(); ++it) {
				if(dynamic_cast<Player*>(*it)) {
					(*it)->onThingMove(player, fromContainer, from_slotid, fromItem, oldFromCount, toPos, toItem, oldToCount, count);
				}
			}

			//none-players
			for(it = list.begin(); it != list.end(); ++it) {
				if(!dynamic_cast<Player*>(*it)) {
					(*it)->onThingMove(player, fromContainer, from_slotid, fromItem, oldFromCount, toPos, toItem, oldToCount, count);
				}
			}
		}
	}
	else /*inventory to ground*/{
		Item *fromItem = player->getItem(from_cid);
		if(!fromItem || (fromItem->isStackable() && count > fromItem->getItemCountOrSubtype()) || !Item::items.sameClientItem(fromItem->getID(), itemid))
			return;

		if(onPrepareMoveThing(player, fromItem, player->pos, toPos, count) && onPrepareMoveThing(player, fromItem, NULL, toTile, count)) {
			autoCloseTrade(fromItem, true);
			Item* toItem = dynamic_cast<Item*>(toTile->getTopDownItem());
			int oldFromCount = fromItem->getItemCountOrSubtype();
			int oldToCount = 0;

			//Do action...
			if(fromItem->isStackable()) {
				if(toItem && toItem->getID() == fromItem->getID())
				{
					oldToCount = toItem->getItemCountOrSubtype();
					int newToCount = std::min(100, oldToCount + count);
					toItem->setItemCountOrSubtype(newToCount);

					if(oldToCount != newToCount) {
						autoCloseTrade(toItem);
					}

					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					int surplusCount = oldToCount + count  - 100;
					if(surplusCount > 0) {
						Item *surplusItem = Item::CreateItem(fromItem->getID(), surplusCount);
						surplusItem->pos = toPos;

						toTile->addThing(surplusItem);
					}

					if(fromItem->getItemCountOrSubtype() == 0) {
						player->removeItemInventory(from_cid, true);
						this->FreeThing(fromItem);
					}
				}
				else if(count < oldFromCount) {
					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					Item *moveItem = Item::CreateItem(fromItem->getID(), count);
					moveItem->pos = toPos;
					toTile->addThing(moveItem);

					if(fromItem->getItemCountOrSubtype() == 0) {
						player->removeItemInventory(from_cid, true);
						this->FreeThing(fromItem);
					}
				}
				else if(player->removeItemInventory(from_cid, true)) {
					fromItem->pos = toPos;
					toTile->addThing(fromItem);
				}
			}
			else if(player->removeItemInventory(from_cid, true)) {
				fromItem->pos = toPos;
				toTile->addThing(fromItem);
			}

			player->updateInventoryWeigth();

			SpectatorVec list;
			SpectatorVec::iterator it;

			getSpectators(Range(player->pos, false), list);

			SpectatorVec tolist;
			getSpectators(Range(toPos, true), tolist);

			for(it = tolist.begin(); it != tolist.end(); ++it) {
				if(std::find(list.begin(), list.end(), *it) == list.end()) {
					list.push_back(*it);
				}
			}

			//players
			for(it = list.begin(); it != list.end(); ++it) {
				if(dynamic_cast<Player*>(*it)) {
					(*it)->onThingMove(player, (slots_t)from_cid, fromItem, oldFromCount, toPos, toItem, oldToCount, count);
				}
			}

			//none-players
			for(it = list.begin(); it != list.end(); ++it) {
				if(!dynamic_cast<Player*>(*it)) {
					(*it)->onThingMove(player, (slots_t)from_cid, fromItem, oldFromCount, toPos, toItem, oldToCount, count);
				}
			}
		}
	}

}

//ground to container/inventory
void Game::thingMoveInternal(Player *player, const Position& fromPos, unsigned char stackPos,
	unsigned short itemid, unsigned char to_cid, unsigned char to_slotid, bool toInventory, unsigned char count)
{
	Tile *fromTile = map->getTile(fromPos);
	if(!fromTile)
		return;

	Container *toContainer = NULL;

	Item* fromItem = dynamic_cast<Item*>(fromTile->getTopDownItem());
	Item *toItem = NULL;

	if(!fromItem || !Item::items.sameClientItem(fromItem->getID(), itemid) || (fromItem != fromTile->getTopDownItem()))
		return;

	if(toInventory) {
		toItem = player->getItem(to_cid);
		toContainer = dynamic_cast<Container*>(toItem);
	}
	else {
		toContainer = player->getContainer(to_cid);
		if(!toContainer)
			return;

		toItem = toContainer->getItem(to_slotid);
		Container *toSlotContainer = dynamic_cast<Container*>(toItem);

		if(toSlotContainer) {
			toContainer = toSlotContainer;
			toItem = NULL;
		}
	}

	if((toItem == fromItem) || (fromItem->isStackable() && count > fromItem->getItemCountOrSubtype()))
		return;

	/*ground to container*/
	if(toContainer) {
		/*if(onPrepareMoveThing(player, fromItem, fromPos, player->pos, count) &&
				onPrepareMoveThing(player, fromItem, NULL, toContainer, toItem, count))*/

		Position toPos = (toContainer->pos.x == 0xFFFF ? player->pos : toContainer->pos);
		if(onPrepareMoveThing(player, fromPos, NULL, fromItem, toPos, toContainer, toItem, count)) {
			autoCloseTrade(fromItem, true);
			int oldFromCount = fromItem->getItemCountOrSubtype();
			int oldToCount = 0;
			int stackpos = fromTile->getThingStackPos(fromItem);

			if(fromItem->isStackable()) {
				if(toItem && toItem->getID() == fromItem->getID()) {
					oldToCount = toItem->getItemCountOrSubtype();
					int newToCount = std::min(100, oldToCount + count);
					toItem->setItemCountOrSubtype(newToCount);

					if(oldToCount != newToCount) {
						autoCloseTrade(toItem);
					}

					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					int surplusCount = oldToCount + count  - 100;
					if(surplusCount > 0) {
						Item *surplusItem = Item::CreateItem(fromItem->getID(), surplusCount);

						if(onPrepareMoveThing(player, fromPos, NULL, surplusItem, toPos, toContainer, NULL, count)) {
							autoCloseTrade(toContainer);
							toContainer->addItem(surplusItem);
						}
						else {
							delete surplusItem;
							count -= surplusCount; //re-define the actual amount we move.
							fromItem->setItemCountOrSubtype(fromItem->getItemCountOrSubtype() + surplusCount);
						}
					}

					if(fromItem->getItemCountOrSubtype() == 0) {
						if(fromTile->removeThing(fromItem)){
							this->FreeThing(fromItem);
						}
					}
				}
				else if(count < oldFromCount) {
					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					autoCloseTrade(toContainer);
					toContainer->addItem(Item::CreateItem(fromItem->getID(), count));

					if(fromItem->getItemCountOrSubtype() == 0) {
						if(fromTile->removeThing(fromItem)){
							this->FreeThing(fromItem);
						}
					}
				}
				else if(fromTile->removeThing(fromItem)) {
					autoCloseTrade(toContainer);
					toContainer->addItem(fromItem);
				}
			}
			else {
				if(fromTile->removeThing(fromItem)) {
					autoCloseTrade(toContainer);
					toContainer->addItem(fromItem);
				}
			}

			if(player->isHoldingContainer(toContainer)) {
				player->updateInventoryWeigth();
			}

			SpectatorVec list;
			SpectatorVec::iterator it;

			getSpectators(Range(fromPos, true), list);

			//players
			for(it = list.begin(); it != list.end(); ++it) {
				if(dynamic_cast<Player*>(*it)) {
					(*it)->onThingMove(player, fromPos, stackpos, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
				}
			}

			//none-players
			for(it = list.begin(); it != list.end(); ++it) {
				if(!dynamic_cast<Player*>(*it)) {
					(*it)->onThingMove(player, fromPos, stackpos, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
				}
			}
		}
	}
	//ground to inventory
	else if(toInventory) {
		if(onPrepareMoveThing(player, fromPos, fromItem, (slots_t)to_cid, count) && onPrepareMoveThing(player, fromItem, (slots_t)to_cid, count)) {
			autoCloseTrade(fromItem, true);
			int oldFromCount = fromItem->getItemCountOrSubtype();
			int oldToCount = 0;
			int stackpos = fromTile->getThingStackPos(fromItem);

			if(fromItem->isStackable()) {
				if(toItem && toItem->getID() == fromItem->getID()) {
					oldToCount = toItem->getItemCountOrSubtype();
					int newToCount = std::min(100, oldToCount + count);
					toItem->setItemCountOrSubtype(newToCount);

					if(oldToCount != newToCount) {
						autoCloseTrade(toItem);
					}

					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					int surplusCount = oldToCount + count  - 100;
					if(surplusCount > 0) {
						fromItem->setItemCountOrSubtype(fromItem->getItemCountOrSubtype() + surplusCount);
						player->sendCancel("Sorry not enough room.");
					}

					if(fromItem->getItemCountOrSubtype() == 0) {
						if(fromTile->removeThing(fromItem)){
							this->FreeThing(fromItem);
						}
					}
				}
				else if(count < oldFromCount) {
					int subcount = oldFromCount - count;
					fromItem->setItemCountOrSubtype(subcount);

					player->removeItemInventory(to_cid, true);
					player->addItemInventory(Item::CreateItem(fromItem->getID(), count), to_cid, true);

					if(toItem) {
						autoCloseTrade(toItem);
						fromTile->addThing(toItem);
						toItem->pos = fromPos;
					}

					if(fromItem->getItemCountOrSubtype() == 0) {
						if(fromTile->removeThing(fromItem)){
							this->FreeThing(fromItem);
						}
					}
				}
				else {
					if(fromTile->removeThing(fromItem)) {
						player->removeItemInventory(to_cid, true);
						player->addItemInventory(fromItem, to_cid, true);

						if(toItem) {
							autoCloseTrade(toItem);
							fromTile->addThing(toItem);
							toItem->pos = fromPos;
						}
					}
				}
			}
			else {
				if(fromTile->removeThing(fromItem)) {
					player->removeItemInventory(to_cid, true);
					player->addItemInventory(fromItem, to_cid, true);

					if(toItem) {
						autoCloseTrade(toItem);
						fromTile->addThing(toItem);
						toItem->pos = fromPos;
					}
				}
			}

			player->updateInventoryWeigth();

			SpectatorVec list;
			SpectatorVec::iterator it;

			getSpectators(Range(fromPos, true), list);

			//players
			for(it = list.begin(); it != list.end(); ++it) {
				if(dynamic_cast<Player*>(*it)) {
					(*it)->onThingMove(player, fromPos, stackpos, fromItem, oldFromCount, (slots_t)to_cid, toItem, oldToCount, count);
				}
			}

			//none-players
			for(it = list.begin(); it != list.end(); ++it) {
				if(!dynamic_cast<Player*>(*it)) {
					(*it)->onThingMove(player, fromPos, stackpos, fromItem, oldFromCount, (slots_t)to_cid, toItem, oldToCount, count);
				}
			}
		}
	}
}

//ground to ground
void Game::thingMoveInternal(Creature *creature, unsigned short from_x, unsigned short from_y, unsigned char from_z,
	unsigned char stackPos, unsigned short itemid, unsigned short to_x, unsigned short to_y, unsigned char to_z, unsigned char count)
{
	Tile *fromTile = getTile(from_x, from_y, from_z);
	if(!fromTile)
		return;

	Tile *toTile   = getTile(to_x, to_y, to_z);

	Thing *thing = fromTile->getThingByStackPos(stackPos);

#ifdef __DEBUG__
				//				std::cout << "moving"
				/*
				<< ": from_x: "<< (int)from_x << ", from_y: "<< (int)from_y << ", from_z: "<< (int)from_z
				<< ", stackpos: "<< (int)stackPos
				<< ", to_x: "<< (int)to_x << ", to_y: "<< (int)to_y << ", to_z: "<< (int)to_z
				*/

#endif

	if (!thing)
		return;

	Item* item = dynamic_cast<Item*>(thing);
	Creature* creatureMoving = dynamic_cast<Creature*>(thing);
	Player* playerMoving = dynamic_cast<Player*>(creatureMoving);
	Player* player = dynamic_cast<Player*>(creature);

	Position oldPos;
	oldPos.x = from_x;
	oldPos.y = from_y;
	oldPos.z = from_z;

	// *** Creature moving itself to a non-tile
	if(!toTile && creatureMoving && creatureMoving == creature){
		//change level begin
		Tile* downTile = getTile(to_x, to_y, to_z+1);
		//diagonal begin
		if(!downTile)
		{

			if(player) {
				player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
				player->sendCancelWalk();
			}

			return;
		}

		if(downTile->floorChange(NORTH) && downTile->floorChange(EAST)){
			teleport(creatureMoving, Position(creatureMoving->pos.x-2, creatureMoving->pos.y+2, creatureMoving->pos.z+1));
		}
		else if(downTile->floorChange(NORTH) && downTile->floorChange(WEST)){
			teleport(creatureMoving, Position(creatureMoving->pos.x+2, creatureMoving->pos.y+2, creatureMoving->pos.z+1));
		}
		else if(downTile->floorChange(SOUTH) && downTile->floorChange(EAST)){
			teleport(creatureMoving, Position(creatureMoving->pos.x-2, creatureMoving->pos.y-2, creatureMoving->pos.z+1));
		}
		else if(downTile->floorChange(SOUTH) && downTile->floorChange(WEST)){
			teleport(creatureMoving, Position(creatureMoving->pos.x+2, creatureMoving->pos.y-2, creatureMoving->pos.z+1));
		}
		//diagonal end
		else if(downTile->floorChange(NORTH)){
			teleport(creatureMoving, Position(to_x, to_y + 1, creatureMoving->pos.z+1));
		}
		else if(downTile->floorChange(SOUTH)){
			teleport(creatureMoving, Position(to_x, to_y - 1, creatureMoving->pos.z+1));
		}
		else if(downTile->floorChange(EAST)){
			teleport(creatureMoving, Position(to_x - 1, to_y, creatureMoving->pos.z+1));
		}
		else if(downTile->floorChange(WEST)){
			teleport(creatureMoving, Position(to_x + 1, to_y, creatureMoving->pos.z+1));
		}
		else
			if(player) {
				player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
				player->sendCancelWalk();
			}

		//change level end
		return;
	}

	// *** Checking if the thing can be moved around

	if(!toTile)
		return;

	// Summons del jugador (docs/gameplay/SUMMONS.md): van siempre a un paso detras, asi que al darse vuelta el
	// dueno se chocaria con el suyo. Si camina hacia la casilla de su propio summon, cambian de lugar (fuera de PZ).
	if(playerMoving && playerMoving == creature && toTile->creatures.size() == 1 && to_z == oldPos.z &&
		std::abs(to_x - oldPos.x) <= 1 && std::abs(to_y - oldPos.y) <= 1 && !fromTile->isPz()) {
		Monster* own = dynamic_cast<Monster*>(toTile->creatures.front());
		if(own && own->getMaster() == playerMoving) {
			teleport(own, oldPos);
			own->resumeFollowing();
		}
	}

	if(!onPrepareMoveThing(creature, thing, oldPos, Position(to_x, to_y, to_z), count))
		return;

	if(creatureMoving && !onPrepareMoveCreature(creature, creatureMoving, fromTile, toTile))
		return;

	if(!onPrepareMoveThing(creature, thing, fromTile, toTile, count))
		return;

	// *** If the destiny is a teleport item, teleport the thing

	const Teleport *teleportitem = toTile->getTeleportItem();
	if(teleportitem) {
		teleport(thing, teleportitem->getDestPos());
		return;
	}

	if (playerMoving && toTile->getHouse() &&
		(fromTile->getHouse() != toTile->getHouse() || playerMoving->houseRightsChanged))
	{
		if (playerMoving->access < g_config.ACCESS_HOUSE &&
			toTile->getHouse()->getPlayerRights(playerMoving->getName()) == HOUSE_NONE)
		{
			playerMoving->sendTextMessage(MSG_SMALLINFO, "You are not invited.");
			playerMoving->sendCancelWalk();
			return;
		}
		else
			playerMoving->houseRightsChanged = false;	// if we are invited stop checking rights
	}

	// *** Normal moving

	if(creatureMoving)
	{
		// we need to update the direction the player is facing to...
		// otherwise we are facing some problems in turning into the
		// direction we were facing before the movement
		// check y first cuz after a diagonal move we lock to east or west
		if (to_y < oldPos.y) creatureMoving->direction = NORTH;
		if (to_y > oldPos.y) creatureMoving->direction = SOUTH;
		if (to_x > oldPos.x) creatureMoving->direction = EAST;
		if (to_x < oldPos.x) creatureMoving->direction = WEST;
	}

	int oldstackpos = fromTile->getThingStackPos(thing);
	if (fromTile->removeThing(thing))
	{
		toTile->addThing(thing);

		thing->pos.x = to_x;
		thing->pos.y = to_y;
		thing->pos.z = to_z;

		SpectatorVec list;
		SpectatorVec::iterator it;

		getSpectators(Range(oldPos, Position(to_x, to_y, to_z)), list);

		if(playerMoving && playerMoving->gmInvisible)
		{
			for(it = list.begin(); it != list.end(); ++it)
			{
				if(playerMoving == (*it) || (*it)->access >= playerMoving->access)
				{
					if(Player* p = dynamic_cast<Player*>(*it))
					{
						if(p->attackedCreature == creature->getID())
						{
							autoCloseAttack(p, creature);
						}
						(*it)->onThingMove(creature, thing, &oldPos, oldstackpos, 1, 1);
					}
				}
			}
			// Si entro a una casilla con otras criaturas, el servidor lo deja debajo de ellas (Tile::addThing) y su
			// cliente lo puso arriba: se le manda la casilla entera para que los dos tengan el mismo orden.
			if(toTile->creatures.size() > 1)
				playerMoving->onTileUpdated(Position(to_x, to_y, to_z));
		}
		else if(playerMoving && !playerMoving->gmInvisible)
		{
			for(it = list.begin(); it != list.end(); ++it)
			{
				if(Player* p = dynamic_cast<Player*>(*it))
				{
					if(p->attackedCreature == creature->getID())
					{
						autoCloseAttack(p, creature);
					}
					(*it)->onThingMove(creature, thing, &oldPos, oldstackpos, 1, 1);
				}
			}
		}
		else
		{
			for(it = list.begin(); it != list.end(); ++it)
			{
				if(Player* p = dynamic_cast<Player*>(*it))
				{
					if(p->attackedCreature == creature->getID())
					{
						autoCloseAttack(p, creature);
					}
					(*it)->onThingMove(creature, thing, &oldPos, oldstackpos, 1, 1);
				}
			}
		}

		//none-players
		for(it = list.begin(); it != list.end(); ++it)
		{
			if(!dynamic_cast<Player*>(*it)) {
				(*it)->onThingMove(creature, thing, &oldPos, oldstackpos, 1, 1);
			}
		}

		autoCloseTrade(item, true);

		if (playerMoving)
		{
			if(playerMoving->attackedCreature != 0) {
				Creature* attackedCreature = getCreatureByID(creatureMoving->attackedCreature);
				if(attackedCreature){
          autoCloseAttack(playerMoving, attackedCreature);
				}
			}

			if(playerMoving->tradePartner != 0) {
				Player* tradePartner = getPlayerByID(playerMoving->tradePartner);
				if(tradePartner) {
					if((std::abs(playerMoving->pos.x - tradePartner->pos.x) > 2) ||
					(std::abs(playerMoving->pos.y - tradePartner->pos.y) > 2) || (playerMoving->pos.z != tradePartner->pos.z)){
						playerCloseTrade(playerMoving);
					}
				}
			}

			//change level begin
			if(toTile->floorChangeDown())
			{
				Tile* downTile = getTile(to_x, to_y, to_z+1);
				if(downTile){
					//diagonal begin
					if(downTile->floorChange(NORTH) && downTile->floorChange(EAST)){
						teleport(playerMoving, Position(playerMoving->pos.x-1, playerMoving->pos.y+1, playerMoving->pos.z+1));
					}
					else if(downTile->floorChange(NORTH) && downTile->floorChange(WEST)){
						teleport(playerMoving, Position(playerMoving->pos.x+1, playerMoving->pos.y+1, playerMoving->pos.z+1));
					}
					else if(downTile->floorChange(SOUTH) && downTile->floorChange(EAST)){
						teleport(playerMoving, Position(playerMoving->pos.x-1, playerMoving->pos.y-1, playerMoving->pos.z+1));
					}
					else if(downTile->floorChange(SOUTH) && downTile->floorChange(WEST)){
						teleport(playerMoving, Position(playerMoving->pos.x+1, playerMoving->pos.y-1, playerMoving->pos.z+1));
					}
					//diagonal end
					else if(downTile->floorChange(NORTH)){
						teleport(playerMoving, Position(playerMoving->pos.x, playerMoving->pos.y+1, playerMoving->pos.z+1));
					}
					else if(downTile->floorChange(SOUTH)){
						teleport(playerMoving, Position(playerMoving->pos.x, playerMoving->pos.y-1, playerMoving->pos.z+1));
					}
					else if(downTile->floorChange(EAST)){
						teleport(playerMoving, Position(playerMoving->pos.x-1, playerMoving->pos.y, playerMoving->pos.z+1));
					}
					else if(downTile->floorChange(WEST)){
						teleport(playerMoving, Position(playerMoving->pos.x+1, playerMoving->pos.y, playerMoving->pos.z+1));
					}
					else { //allow just real tiles to be hole'like
                        // TODO: later can be changed to check for piled items like chairs, boxes
						teleport(playerMoving, Position(playerMoving->pos.x, playerMoving->pos.y, playerMoving->pos.z+1));
					}
				}
			}
			//diagonal begin
			else if(toTile->floorChange(NORTH) && toTile->floorChange(EAST)){
				teleport(playerMoving, Position(playerMoving->pos.x+1, playerMoving->pos.y-1, playerMoving->pos.z-1));
			}
			else if(toTile->floorChange(NORTH) && toTile->floorChange(WEST)){
				teleport(playerMoving, Position(playerMoving->pos.x-1, playerMoving->pos.y-1, playerMoving->pos.z-1));
			}
			else if(toTile->floorChange(SOUTH) && toTile->floorChange(EAST)){
				teleport(playerMoving, Position(playerMoving->pos.x+1, playerMoving->pos.y+1, playerMoving->pos.z-1));
			}
			else if(toTile->floorChange(SOUTH) && toTile->floorChange(WEST)){
				teleport(playerMoving, Position(playerMoving->pos.x-1, playerMoving->pos.y+1, playerMoving->pos.z-1));
			}
			//diagonal end
			else if(toTile->floorChange(NORTH)){
				teleport(playerMoving, Position(playerMoving->pos.x, playerMoving->pos.y-1, playerMoving->pos.z-1));
			}
			else if(toTile->floorChange(SOUTH)){
				teleport(playerMoving, Position(playerMoving->pos.x, playerMoving->pos.y+1, playerMoving->pos.z-1));
			}
			else if(toTile->floorChange(EAST)){
				teleport(playerMoving, Position(playerMoving->pos.x+1, playerMoving->pos.y, playerMoving->pos.z-1));
			}
			else if(toTile->floorChange(WEST)){
				teleport(playerMoving, Position(playerMoving->pos.x-1, playerMoving->pos.y, playerMoving->pos.z-1));
			}
			//change level end
		}

		// Magic Field in destiny field
		if(creatureMoving)
		{
			const MagicEffectItem* fieldItem = toTile->getFieldItem();

			if(fieldItem) {
				const MagicEffectTargetCreatureCondition *magicTargetCondition = fieldItem->getCondition();

				// FIX: angry/furious/enraged monsters son inmunes a magic fields.
				// No les aplica damage de energy/fire/poison fields ni de ning√∫n MagicEffectItem.
				bool rageVariantImmune = false;
				if(!playerMoving) {
					Monster* rageMon = dynamic_cast<Monster*>(creatureMoving);
					if(rageMon && isRageMonsterName(rageMon->getName())) {
						rageVariantImmune = true;
					}
				}

				const bool fieldBlocked = rageVariantImmune ||
					(getWorldType() == WORLD_TYPE_NO_PVP && playerMoving && magicTargetCondition && magicTargetCondition->getOwnerID() != 0);
				if(!fieldBlocked) {
					fieldItem->getDamage(creatureMoving);

					if(magicTargetCondition && ((magicTargetCondition->attackType == ATTACK_FIRE) ||
							(magicTargetCondition->attackType == ATTACK_POISON) ||
							(magicTargetCondition->attackType == ATTACK_ENERGY))) {
						Creature *c = getCreatureByID(magicTargetCondition->getOwnerID());
						creatureMakeMagic(c, thing->pos, magicTargetCondition);
					}
				}
			}
		}

		triggerFrostMine(this, creatureMoving);

		// Summons del jugador: dan el paso detras de el (docs/gameplay/SUMMONS.md). Si cambio de piso, ya los
		// llevo teleport().
		if(playerMoving && playerMoving->pos.z == oldPos.z && !playerMoving->summons.empty()) {
			std::list<Creature*> summonsCopy = playerMoving->summons;
			for(std::list<Creature*>::iterator sit = summonsCopy.begin(); sit != summonsCopy.end(); ++sit) {
				Monster* summon = dynamic_cast<Monster*>(*sit);
				if(summon && !summon->isRemoved)
					summon->followMasterStep(oldPos);
			}
		}
	}
}

void Game::getSpectators(const Range& range, SpectatorVec& list)
{
	map->getSpectators(range, list);
}

void Game::creatureTurn(Creature *creature, Direction dir)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureTurn()");

	if (creature->direction != dir) {
		creature->direction = dir;

		int stackpos = map->getTile(creature->pos)->getThingStackPos(creature);

		SpectatorVec list;
		SpectatorVec::iterator it;

		map->getSpectators(Range(creature->pos, true), list);

		//players
		for(it = list.begin(); it != list.end(); ++it) {
			if(dynamic_cast<Player*>(*it)) {
				(*it)->onCreatureTurn(creature, stackpos);
			}
		}

		//none-players
		for(it = list.begin(); it != list.end(); ++it) {
			if(!dynamic_cast<Player*>(*it)) {
				(*it)->onCreatureTurn(creature, stackpos);
			}
		}
	}
}

void Game::addCommandTag(std::string tag){
	bool found = false;
	for(size_t i=0;i< commandTags.size() ;i++){
		if(commandTags[i] == tag){
			found = true;
			break;
		}
	}
	if(!found){
		commandTags.push_back(tag);
	}
}

void Game::resetCommandTag(){
	commandTags.clear();
}

void Game::creatureSay(Creature *creature, SpeakClasses type, const std::string &text)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureSay()");

	bool GMcommand = false;
	// First, check if this was a GM command
	for(size_t i=0;i< commandTags.size() ;i++){
		if(commandTags[i] == text.substr(0,1)){
			if(commands.exeCommand(creature,text)){
				GMcommand = true;
			}
			break;
		}
	}
	if(!GMcommand){
		if(Player* speaker = dynamic_cast<Player*>(creature))
			playlogChat(speaker, 0);   // PRIMEROS_PASOS.md
		Player* player = dynamic_cast<Player*>(creature);
		if (player)
			checkSpell(player, type, text);

		// It was no command, or it was just a player
		SpectatorVec list;
		SpectatorVec::iterator it;

		getSpectators(Range(creature->pos), list);

		//players
		for(it = list.begin(); it != list.end(); ++it) {
			if(dynamic_cast<Player*>(*it)) {
				(*it)->onCreatureSay(creature, type, text);
			}
		}

		//none-players
		for(it = list.begin(); it != list.end(); ++it) {
			if(!dynamic_cast<Player*>(*it)) {
				(*it)->onCreatureSay(creature, type, text);
			}
		}
	}
}

void Game::teleport(Thing *thing, const Position& newPos) {

	if(newPos == thing->pos)
		return;

	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::teleport()");

	Tile *toTile = map->getTile(newPos);
	if(toTile){
		Creature *creature = dynamic_cast<Creature*>(thing);
		if(creature){

			Tile *fromTile = map->getTile(thing->pos);
			if(!fromTile)
				return;

			int osp = fromTile->getThingStackPos(thing);
			if(!fromTile->removeThing(thing))
				return;

			if(Player* player = dynamic_cast<Player*>(creature)) {
				stopPlayerAutoWalk(player);
				player->pendingUseActive = false;
			}

			toTile->addThing(thing);
			Position oldPos = thing->pos;

			SpectatorVec list;
			SpectatorVec::iterator it;

			getSpectators(Range(thing->pos, true), list);

			//players
			for(it = list.begin(); it != list.end(); ++it) {
				if(Player* p = dynamic_cast<Player*>(*it)) {
          if(p->attackedCreature == creature->getID()) {
            autoCloseAttack(p, creature);
          }

					(*it)->onCreatureDisappear(creature, osp, true);
				}
			}

			//none-players
			for(it = list.begin(); it != list.end(); ++it) {
				if(!dynamic_cast<Player*>(*it)) {
					(*it)->onCreatureDisappear(creature, osp, true);
				}
			}

			if(newPos.y < oldPos.y)
				creature->direction = NORTH;
			if(newPos.y > oldPos.y)
				creature->direction = SOUTH;
			if(newPos.x > oldPos.x && (std::abs(newPos.x - oldPos.x) >= std::abs(newPos.y - oldPos.y)) )
				creature->direction = EAST;
			if(newPos.x < oldPos.x && (std::abs(newPos.x - oldPos.x) >= std::abs(newPos.y - oldPos.y)))
				creature->direction = WEST;

			thing->pos = newPos;

			Player *player = dynamic_cast<Player*>(creature);
			if(player && player->attackedCreature != 0){
				Creature* attackedCreature = getCreatureByID(player->attackedCreature);
				if(attackedCreature){
          autoCloseAttack(player, attackedCreature);
				}
			}

			list.clear();
			getSpectators(Range(thing->pos, true), list);

			//players
			for(it = list.begin(); it != list.end(); ++it)
			{
				if(player)
				{
					if (player->gmInvisible && player == (*it))
					{
						if(Player* p = dynamic_cast<Player*>(*it))
						{
							if(p->attackedCreature == creature->getID())
							{
								autoCloseAttack(p, creature);
							}
							(*it)->onTeleport(creature, &oldPos, osp);
						}
					}
					else if (player->gmInvisible && player != (*it) && (*it)->access < player->access)
					{
						// Nothing Because he is invisible...
					}
					else
					{
						if(Player* p = dynamic_cast<Player*>(*it))
						{
							if(p->attackedCreature == creature->getID())
							{
								autoCloseAttack(p, creature);
							}
							(*it)->onTeleport(creature, &oldPos, osp);
						}
					}
				}
				else
				creatureBroadcastTileUpdated(newPos);
			}

			//none-players
			for(it = list.begin(); it != list.end(); ++it)
			{
				if(!dynamic_cast<Player*>(*it)) {
					(*it)->onTeleport(creature, &oldPos, osp);
				}
			}

			triggerFrostMine(this, creature);

			// Summons del jugador: si cambio de piso o salto lejos (escaleras, escalera de mano, agujero,
			// teleport), aparecen a su lado (docs/gameplay/SUMMONS.md).
			if(player && !player->summons.empty() &&
				(newPos.z != oldPos.z || std::abs(newPos.x - oldPos.x) > 1 || std::abs(newPos.y - oldPos.y) > 1)) {
				std::list<Creature*> summonsCopy = player->summons;
				for(std::list<Creature*>::iterator sit = summonsCopy.begin(); sit != summonsCopy.end(); ++sit) {
					Monster* summon = dynamic_cast<Monster*>(*sit);
					if(summon && !summon->isRemoved)
						summon->followMasterTeleport();
				}
			}
		}
		else{
			if(removeThing(NULL, thing->pos, thing, false)){
				addThing(NULL,newPos,thing);
			}
		}
	}

}

void Game::creatureChangeOutfit(Creature *creature)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureChangeOutfit()");

	SpectatorVec list;
	SpectatorVec::iterator it;

	getSpectators(Range(creature->pos, true), list);

	//players
	for(it = list.begin(); it != list.end(); ++it) {
		if(dynamic_cast<Player*>(*it)) {
			(*it)->onCreatureChangeOutfit(creature);
		}
	}

	//none-players
	for(it = list.begin(); it != list.end(); ++it) {
		if(!dynamic_cast<Player*>(*it)) {
			(*it)->onCreatureChangeOutfit(creature);
		}
	}
}

void Game::creatureWhisper(Creature *creature, const std::string &text)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureWhisper()");

	SpectatorVec list;
	SpectatorVec::iterator it;

	getSpectators(Range(creature->pos), list);

	//players
	for(it = list.begin(); it != list.end(); ++it) {
		if(dynamic_cast<Player*>(*it)) {
			if(abs(creature->pos.x - (*it)->pos.x) > 1 || abs(creature->pos.y - (*it)->pos.y) > 1)
				(*it)->onCreatureSay(creature, SPEAK_WHISPER, std::string("pspsps"));
			else
				(*it)->onCreatureSay(creature, SPEAK_WHISPER, text);
		}
	}

	//none-players
	for(it = list.begin(); it != list.end(); ++it) {
		if(!dynamic_cast<Player*>(*it)) {
			if(abs(creature->pos.x - (*it)->pos.x) > 1 || abs(creature->pos.y - (*it)->pos.y) > 1)
				(*it)->onCreatureSay(creature, SPEAK_WHISPER, std::string("pspsps"));
			else
				(*it)->onCreatureSay(creature, SPEAK_WHISPER, text);
		}
	}
}

void Game::creatureYell(Creature *creature, std::string &text)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureYell()");
	Player* player = dynamic_cast<Player*>(creature);

	if (player && player->access < g_config.ACCESS_PROTECT && PlayerExhaust::isExhausted(player))
	{
		PlayerExhaust::add(player, g_config.EXHAUSTED_ADD);
		player->sendTextMessage(MSG_SMALLINFO, "You are exhausted.");
	}
	else {
		if (player)
			PlayerExhaust::set(player, g_config.EXHAUSTED);
		else
			creature->exhaustedTicks = g_config.EXHAUSTED;
		std::transform(text.begin(), text.end(), text.begin(), upchar);

		SpectatorVec list;
		SpectatorVec::iterator it;

		getSpectators(Range(creature->pos, 18, 18, 14, 14), list);

		//players
		for(it = list.begin(); it != list.end(); ++it) {
			if(dynamic_cast<Player*>(*it)) {
				(*it)->onCreatureSay(creature, SPEAK_YELL, text);
			}
		}

		//none-players
		for(it = list.begin(); it != list.end(); ++it) {
			if(!dynamic_cast<Player*>(*it)) {
				(*it)->onCreatureSay(creature, SPEAK_YELL, text);
			}
		}
	}
}

void Game::creatureSpeakTo(Creature *creature, SpeakClasses type,const std::string &receiver, const std::string &text)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureSpeakTo");

	Player* player = dynamic_cast<Player*>(creature);
	if(!player)
		return;
	playlogChat(player, 1);   // PRIMEROS_PASOS.md

	Player* toPlayer = getPlayerByName(receiver);
	if(!toPlayer) {
		player->sendTextMessage(MSG_SMALLINFO, "A player with this name is not online.");
		return;
	}

	if(creature->access < g_config.ACCESS_TALK){
		type = SPEAK_PRIVATE;
	}

	toPlayer->onCreatureSay(creature, type, text);

	std::stringstream ss;
	ss << "Message sent to " << toPlayer->getName() << ".";
	player->sendTextMessage(MSG_SMALLINFO, ss.str().c_str());
}

void Game::creatureTalkToChannel(Player *player, SpeakClasses type, std::string &text, unsigned short channelId)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureTalkToChannel");

	if(player->access < g_config.ACCESS_TALK){
		type = SPEAK_CHANNEL_Y;
	}

	playlogChat(player, 2);   // PRIMEROS_PASOS.md
	g_chat.talkToChannel(player, type, text, channelId);
}

void Game::creatureMonsterYell(Monster* monster, const std::string& text)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureMonsterYell()");

	SpectatorVec list;
	SpectatorVec::iterator it;

	map->getSpectators(Range(monster->pos, 18, 18, 14, 14), list);

	//players
	for(it = list.begin(); it != list.end(); ++it) {
		if(dynamic_cast<Player*>(*it)) {
			(*it)->onCreatureSay(monster, SPEAK_MONSTER1, text);
		}
	}
}

void Game::creatureBroadcastMessage(Creature *creature, const std::string &text)
{
	if(creature->access < g_config.ACCESS_TALK)
		return;

	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureBroadcastMessage()");

	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it)
	{
		(*it).second->onCreatureSay(creature, SPEAK_BROADCAST, text);
	}
}

/** \todo Someone _PLEASE_ clean up this mess */
bool Game::creatureMakeMagic(Creature *creature, const Position& centerpos, const MagicEffectClass* me)
{

	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureMakeMagic()");

#ifdef __DEBUG__
	cout << "creatureMakeMagic: " << (creature ? creature->getName() : "No name") << ", x: " << centerpos.x << ", y: " << centerpos.y << ", z: " << centerpos.z << std::endl;
#endif

	Position frompos;

	if(creature) {
		frompos = creature->pos;

		if(!creatureOnPrepareMagicAttack(creature, centerpos, me))
		{

			return false;
		}
	}
	else {
		frompos = centerpos;
	}

	MagicAreaVec tmpMagicAreaVec;
	me->getArea(centerpos, tmpMagicAreaVec);

	std::vector<Position> poslist;

	Position topLeft(0xFFFF, 0xFFFF, frompos.z), bottomRight(0, 0, frompos.z);

	//Filter out the tiles we actually can work on
	Tile *attackerTile = creature ? map->getTile(creature->pos) : NULL;
	for(MagicAreaVec::iterator maIt = tmpMagicAreaVec.begin(); maIt != tmpMagicAreaVec.end(); ++maIt) {
		Tile *t = map->getTile(maIt->x, maIt->y, maIt->z);
		bool allowPrivateTrainerPz = false;
		if(t && creature && me->offensive && t->isPz()) {
			allowPrivateTrainerPz = canAttackPrivateTrainerInHouse(creature, t->getCreature(), attackerTile, t);
		}
		if(t && (!creature || (creature->access >= g_config.ACCESS_PROTECT || !me->offensive || !t->isPz() || allowPrivateTrainerPz) ) ) {
			if((t->isBlocking(BLOCK_PROJECTILE) == RET_NOERROR) && (me->isIndirect() ||

				((map->canThrowObjectTo(centerpos, (*maIt), BLOCK_PROJECTILE) == RET_NOERROR) && !t->floorChange()))) {

				if(maIt->x < topLeft.x)
					topLeft.x = maIt->x;

				if(maIt->y < topLeft.y)
					topLeft.y = maIt->y;

				if(maIt->x > bottomRight.x)
					bottomRight.x = maIt->x;

				if(maIt->y > bottomRight.y)
					bottomRight.y = maIt->y;

				poslist.push_back(*maIt);
			}
		}
	}

	topLeft.z = frompos.z;
	bottomRight.z = frompos.z;

	if(topLeft.x == 0xFFFF || topLeft.y == 0xFFFF || bottomRight.x == 0 || bottomRight.y == 0){

    return false;
	}

#ifdef __DEBUG__
	printf("top left %d %d %d\n", topLeft.x, topLeft.y, topLeft.z);
	printf("bottom right %d %d %d\n", bottomRight.x, bottomRight.y, bottomRight.z);
#endif

	//We do all changes against a GameState to keep track of the changes,
	//need some more work to work for all situations...
	GameState gamestate(this, Range(topLeft, bottomRight));

	Tile *targettile = map->getTile(centerpos);
	bool bSuccess = false;
	bool hasTarget = false;
	bool isBlocking = true;
	if(targettile){
		hasTarget = !targettile->creatures.empty();
		isBlocking = (targettile->isBlocking(BLOCK_SOLID, true) != RET_NOERROR);
	}

	if(targettile && me->canCast(isBlocking, hasTarget)) {
		bSuccess = true;

		//Apply the permanent effect to the map
		std::vector<Position>::const_iterator tlIt;
		for(tlIt = poslist.begin(); tlIt != poslist.end(); ++tlIt) {
			gamestate.onAttack(creature, Position(*tlIt), me);
		}
	}

	SpectatorVec spectatorlist = gamestate.getSpectators();
	SpectatorVec::iterator it;

	for(it = spectatorlist.begin(); it != spectatorlist.end(); ++it) {
		Player* spectator = dynamic_cast<Player*>(*it);

		if(!spectator)
			continue;

		if(bSuccess) {
			me->getDistanceShoot(spectator, creature, centerpos, hasTarget);

			std::vector<Position>::const_iterator tlIt;
			for(tlIt = poslist.begin(); tlIt != poslist.end(); ++tlIt) {
				Position pos = *tlIt;

				Tile *tile = map->getTile(pos);
				const CreatureStateVec& creatureStateVec = gamestate.getCreatureStateList(tile);

				if(creatureStateVec.empty()) { //no targets
					me->getMagicEffect(spectator, creature, NULL, pos, 0, targettile->isPz(), isBlocking);
				}
				else {
					for(CreatureStateVec::const_iterator csIt = creatureStateVec.begin(); csIt != creatureStateVec.end(); ++csIt) {
						Creature *target = csIt->first;
						const CreatureState& creatureState = csIt->second;

						me->getMagicEffect(spectator, creature, target, target->pos, creatureState.damage, tile->isPz(), false);

						//could be death due to a magic damage with no owner (fire/poison/energy)
						if(creature && target->isRemoved == true) {

							for(std::vector<ExpGainDisplay>::const_iterator cit = creatureState.expGains.begin(); cit != creatureState.expGains.end(); ++cit) {
								Creature* gainExpCreature = cit->creature;
								if(dynamic_cast<Player*>(gainExpCreature))
									dynamic_cast<Player*>(gainExpCreature)->sendStats();

								if(spectator->CanSee(gainExpCreature->pos.x, gainExpCreature->pos.y, gainExpCreature->pos.z)) {
									if(cit->baseExp > 0)
										spectator->sendAnimatedText(gainExpCreature->pos, 0xD7, str(cit->baseExp));
									if(cit->partyBonusExp > 0)
										spectator->sendAnimatedText(gainExpCreature->pos, COLOR_PARTY_EXP, "+" + str(cit->partyBonusExp));
								}
							}

						}

						if(spectator->CanSee(target->pos.x, target->pos.y, target->pos.z))
						{
							if(creatureState.damage > 0) {
								std::stringstream dmg;
								dmg << creatureState.damage;
								if (me->attackType & ATTACK_PHYSICAL)
								    spectator->sendAnimatedText(target->pos, target->bloodcolor, dmg.str());
								else
									spectator->sendAnimatedText(target->pos, me->animationColor, dmg.str());
							}
							else if(creatureState.damage < 0 && (dynamic_cast<Player*>(target) || dynamic_cast<Player*>(creature))) {
								std::stringstream heal;
								heal << "+" << (-creatureState.damage);
								spectator->sendAnimatedText(target->pos, me->animationColor, heal.str());
							}

							if(creatureState.manaDamage > 0){
								spectator->sendMagicEffect(target->pos, NM_ME_LOOSE_ENERGY);
								std::stringstream manaDmg;
								manaDmg << std::abs(creatureState.manaDamage);
								spectator->sendAnimatedText(target->pos, 2, manaDmg.str());
							}

							if (target->health > 0)
								spectator->sendCreatureHealth(target);

							if (spectator == target){
								CreateManaDamageUpdate(target, creature, creatureState.manaDamage);
								CreateDamageUpdate(target, creature, creatureState.damage);
							}
						}
					}
				}
			}
		}
		else {
			me->FailedToCast(spectator, creature, isBlocking, hasTarget);
		}

	}

	if(bSuccess) {
		Player* casterPlayer = dynamic_cast<Player*>(creature);
		if(casterPlayer) {
			for(std::vector<Position>::const_iterator tlIt = poslist.begin(); tlIt != poslist.end(); ++tlIt) {
				Tile *tile = map->getTile(*tlIt);
				if(!tile)
					continue;
				const CreatureStateVec& creatureStateVec = gamestate.getCreatureStateList(tile);
				for(CreatureStateVec::const_iterator csIt = creatureStateVec.begin(); csIt != creatureStateVec.end(); ++csIt) {
					Creature *target = csIt->first;
					const CreatureState& creatureState = csIt->second;
					if(target && target != casterPlayer && creatureState.damage < 0) {
						int64_t healed = -creatureState.damage;
						std::stringstream healmsg;
						healmsg << "You healed " << target->getName() << " for " << healed
						        << (healed == 1 ? " hitpoint." : " hitpoints.");
						casterPlayer->sendTextMessage(MSG_EVENT, healmsg.str().c_str());
					}
				}
			}
		}
	}

	return bSuccess;
}

void Game::creatureApplyDamage(Creature *creature, int64_t damage, int64_t &outDamage, int64_t &outManaDamage
							   , CreatureVector* arenaLosers
							   )
{
	outDamage = damage;
	outManaDamage = 0;

	if (damage > 0)
	{
		if (creature->manaShieldTicks >= 1000 && (damage < creature->mana) ) {
			outManaDamage = damage;
			outDamage = 0;
		}
		else if (creature->manaShieldTicks >= 1000 && (damage > creature->mana) ) {
			outManaDamage = creature->mana;
			outDamage -= outManaDamage;
		}
		else if((creature->manaShieldTicks < 1000) && (damage > creature->health))
			outDamage = creature->health;
		else if (creature->manaShieldTicks >= 1000 && (damage > (creature->health + creature->mana))) {
			outDamage = creature->health;
			outManaDamage = creature->mana;
		}

		if(creature->manaShieldTicks < 1000 || (creature->mana == 0))
			creature->drainHealth(outDamage, arenaLosers);
		else if(outManaDamage > 0)
		{
			creature->drainHealth(outDamage, arenaLosers);
			creature->drainMana(outManaDamage);
		}
		else
			creature->drainMana(outDamage);
	}
	else {
		int64_t oldhealth = creature->health;
		int64_t newhealth = oldhealth - damage;
		if(newhealth > creature->healthmax)
			newhealth = creature->healthmax;

		creature->health = newhealth;

		if(damage < 0 && creature->getConditions().hasCondition(ATTACK_PARALYZE)) {
			clearParalyzeCondition(this, creature);
		}

		int64_t healed = (newhealth > oldhealth) ? (newhealth - oldhealth) : 0;
		outDamage = -healed;
		outManaDamage = 0;
	}
}

bool Game::creatureCastSpell(Creature *creature, const Position& centerpos, const MagicEffectClass& me) {

	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureCastSpell()");

	return creatureMakeMagic(creature, centerpos, &me);
}

bool Game::creatureThrowRune(Creature *creature, const Position& centerpos, const MagicEffectClass& me) {

	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureThrowRune()");

	bool ret = false;
	if(creature->pos.z != centerpos.z) {
		creature->sendCancel("You need to be on the same floor.");
	}

	else if(map->canThrowObjectTo(creature->pos, centerpos, BLOCK_PROJECTILE) != RET_NOERROR) {
		creature->sendCancel("You cannot throw there.");
	}
	else
		ret = creatureMakeMagic(creature, centerpos, &me);

	return ret;
}

bool Game::creatureOnPrepareAttack(Creature *creature, Position pos, const Creature* attackedCreature)
{
  if(creature){
		Player* player = dynamic_cast<Player*>(creature);

		Tile* tile = map->getTile(creature->pos);

		Tile* targettile = map->getTile(pos);
		bool privateTrainerHouseAttack = canAttackPrivateTrainerInHouse(creature, attackedCreature, tile, targettile);

		if(creature->access < g_config.ACCESS_PROTECT) {
			if(tile && tile->isPz() && !privateTrainerHouseAttack) {
				if(player) {
					player->sendTextMessage(MSG_SMALLINFO, "You may not attack a person while you are in a protection zone.");
					playerSetAttackedCreature(player, 0);
				}

				return false;
			}
			else if(targettile && targettile->isPz() && !privateTrainerHouseAttack) {
				if(player) {
					player->sendTextMessage(MSG_SMALLINFO, "You may not attack a person in a protection zone.");
					playerSetAttackedCreature(player, 0);
				}

				return false;
			}
		}

		return true;
	}

	return false;
}

bool Game::creatureOnPrepareMagicAttack(Creature *creature, Position pos, const MagicEffectClass* me)
{
	// Resolve target so house PZ exception for Private Trainer Dummy applies to wands/runes
	// (same rule as melee via creatureOnPrepareAttack(..., attackedCreature)).
	const Creature* magicTarget = NULL;
	Tile* magicTargetTile = map->getTile(pos);
	if(magicTargetTile)
		magicTarget = magicTargetTile->getCreature();

	if(!me->offensive || me->isIndirect() || creatureOnPrepareAttack(creature, pos, magicTarget)) {

		Player* player = dynamic_cast<Player*>(creature);
		if(player) {
			if(player->access < g_config.ACCESS_PROTECT && !SpellScript::echoCast) {   // la repetici√≥n del Eco no cobra ni espera
				if(PlayerExhaust::isExhausted(player) && me->causeExhaustion(true)) {
					// Do not extend the timer on fail (Nostalrius/Cip-style). exhaustedadd is yell-only.
					player->sendTextMessage(MSG_SMALLINFO, "You are exhausted.", player->pos, NM_ME_PUFF);
					return false;
				}
				else if(player->mana < me->manaCost) {
					player->sendTextMessage(MSG_SMALLINFO, "You do not have enough mana.",player->pos, NM_ME_PUFF);
					return false;
				}
				else {
					player->mana -= (int64_t)me->manaCost;
					player->addManaSpent((int64_t)me->manaCost);
				}
			}
		}

		return true;
	}

	return false;
}

void Game::creatureMakeDamage(Creature *creature, Creature *attackedCreature, fight_t damagetype)
{
	if(!creatureOnPrepareAttack(creature, attackedCreature->pos, attackedCreature))
		return;

	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureMakeDamage()");

	Player* player = dynamic_cast<Player*>(creature);
	Player* attackedPlayer = dynamic_cast<Player*>(attackedCreature);

	Item* activeWeapon = player ? player->getActiveWeapon() : NULL;
	if(activeWeapon && isPaladinStar(activeWeapon->getID()) && player->getVocation() != VOCATION_PALADIN &&
		player->access < g_config.ACCESS_PROTECT){   // el GM usa todo
		player->sendCancel("Only paladins and royal paladins can use these stars.");
		playerSetAttackedCreature(player, 0);
		return;
	}

	Tile* targettile = map->getTile(attackedCreature->pos);

	//can the attacker reach the attacked?
	bool inReach = false;

	switch(damagetype){
		case FIGHT_MELEE:
			if((std::abs(creature->pos.x-attackedCreature->pos.x) <= 1) &&
				(std::abs(creature->pos.y-attackedCreature->pos.y) <= 1) &&
				(creature->pos.z == attackedCreature->pos.z))
					inReach = true;
		break;
		case FIGHT_DIST:
			if((std::abs(creature->pos.x-attackedCreature->pos.x) <= 8) &&
				(std::abs(creature->pos.y-attackedCreature->pos.y) <= 5) &&
				(creature->pos.z == attackedCreature->pos.z)) {

					if(map->canThrowObjectTo(creature->pos, attackedCreature->pos, BLOCK_PROJECTILE) == RET_NOERROR)
						inReach = true;
				}
		break;
		case FIGHT_MAGICDIST:
			if((std::abs(creature->pos.x-attackedCreature->pos.x) <= 8) &&
				(std::abs(creature->pos.y-attackedCreature->pos.y) <= 5) &&
				(creature->pos.z == attackedCreature->pos.z)) {

					if(map->canThrowObjectTo(creature->pos, attackedCreature->pos, BLOCK_PROJECTILE) == RET_NOERROR)
						inReach = true;
				}
		break;

	}

	if (player && player->access < g_config.ACCESS_PROTECT)
	{
		player->inFightTicks = std::max(g_config.PZ_LOCKED, player->inFightTicks);

		player->sendIcons();
		if(attackedPlayer)
			player->pzLocked = true;
	}

	if(attackedPlayer && attackedPlayer->access < g_config.ACCESS_PROTECT)
	{
		attackedPlayer->inFightTicks = std::max(g_config.PZ_LOCKED, attackedPlayer->inFightTicks);
	 attackedPlayer->sendIcons();
  }

	if(!inReach){
		return;
	}

	//We do all changes against a GameState to keep track of the changes,
	//need some more work to work for all situations...
	GameState gamestate(this, Range(creature->pos, attackedCreature->pos));

	gamestate.onAttack(creature, attackedCreature->pos, attackedCreature);

	const CreatureStateVec& creatureStateVec = gamestate.getCreatureStateList(targettile);
	const CreatureState& creatureState = creatureStateVec[0].second;

	double skillRate = 1.0;
	if(Monster* targetMonster = dynamic_cast<Monster*>(attackedCreature)){
		MonsterType* mtype = targetMonster->getMonsterType();
		if(mtype && mtype->skillrate > 0.0)
			skillRate = mtype->skillrate;
	}
	const int skillTries = resolveSkillTriesFromRate(skillRate);

	if(player && skillTries > 0 && (creatureState.damage > 0 || creatureState.manaDamage > 0)) {
		player->addSkillTry(skillTries);
	}
	else if(player && skillTries > 0)
		player->addSkillTry(skillTries);

	SpectatorVec spectatorlist = gamestate.getSpectators();
	SpectatorVec::iterator it;

	for(it = spectatorlist.begin(); it != spectatorlist.end(); ++it) {
		Player* spectator = dynamic_cast<Player*>(*it);
		if(!spectator)
			continue;

		if(damagetype != FIGHT_MELEE){
			spectator->sendDistanceShoot(creature->pos, attackedCreature->pos, creature->getSubFightType());
		}
		else if(player && player->wieldsNightglassDagger()){
			spectator->sendDistanceShoot(creature->pos, attackedCreature->pos, NM_ANI_FIRE);
		}
		else if(player){
			const unsigned short crucibleWeapon = player->getCrucibleWeaponId();
			if(crucibleWeapon == ITEM_ASHLORD_EMBERBLADE)
				spectator->sendDistanceShoot(creature->pos, attackedCreature->pos, NM_ANI_FIRE);
			else if(crucibleWeapon == ITEM_STORMCALLER_MAUL)
				spectator->sendDistanceShoot(creature->pos, attackedCreature->pos, NM_ANI_ENERGY);
			else if(crucibleWeapon == ITEM_VENOMQUEEN_FANG)
				spectator->sendDistanceShoot(creature->pos, attackedCreature->pos, NM_ANI_POISONARROW);
		}

		if (attackedCreature->manaShieldTicks < 1000 && (creatureState.damage == 0) &&
			(spectator->CanSee(attackedCreature->pos.x, attackedCreature->pos.y, attackedCreature->pos.z))) {
				spectator->sendMagicEffect(attackedCreature->pos, NM_ME_PUFF);
		}
		else if (attackedCreature->manaShieldTicks < 1000 && (creatureState.damage < 0) &&
			(spectator->CanSee(attackedCreature->pos.x, attackedCreature->pos.y, attackedCreature->pos.z))) {
				spectator->sendMagicEffect(attackedCreature->pos, NM_ME_BLOCKHIT);
		}
		else {
			for(std::vector<ExpGainDisplay>::const_iterator cit = creatureState.expGains.begin(); cit != creatureState.expGains.end(); ++cit) {
				Creature* gainexpCreature = cit->creature;
				if(dynamic_cast<Player*>(gainexpCreature))
					dynamic_cast<Player*>(gainexpCreature)->sendStats();

				if(spectator->CanSee(gainexpCreature->pos.x, gainexpCreature->pos.y, gainexpCreature->pos.z)) {
					if(cit->baseExp > 0)
						spectator->sendAnimatedText(gainexpCreature->pos, 0xD7, str(cit->baseExp));
					if(cit->partyBonusExp > 0)
						spectator->sendAnimatedText(gainexpCreature->pos, COLOR_PARTY_EXP, "+" + str(cit->partyBonusExp));
				}
			}

			if (spectator->CanSee(attackedCreature->pos.x, attackedCreature->pos.y, attackedCreature->pos.z))
			{
				if(creatureState.damage > 0) {
					std::stringstream dmg;
					dmg << std::abs(creatureState.damage);
					if(player && player->wieldsNightglassDagger()){
						spectator->sendAnimatedText(attackedCreature->pos, 0x2A, dmg.str());
						spectator->sendMagicEffect(attackedCreature->pos, NM_ME_HITBY_FIRE);
					}
					else if(player && player->getCrucibleWeaponId() == ITEM_ASHLORD_EMBERBLADE){
						spectator->sendAnimatedText(attackedCreature->pos, 0xC0, dmg.str());
						spectator->sendMagicEffect(attackedCreature->pos, NM_ME_HITBY_FIRE);
					}
					else if(player && player->getCrucibleWeaponId() == ITEM_STORMCALLER_MAUL){
						spectator->sendAnimatedText(attackedCreature->pos, 0x83, dmg.str());
						spectator->sendMagicEffect(attackedCreature->pos, NM_ME_ENERGY_DAMAGE);
					}
					else if(player && player->getCrucibleWeaponId() == ITEM_VENOMQUEEN_FANG){
						spectator->sendAnimatedText(attackedCreature->pos, 0x60, dmg.str());
						spectator->sendMagicEffect(attackedCreature->pos, NM_ME_POISEN);
					}
					else if(player && player->imbueRubyWeapon){
						spectator->sendAnimatedText(attackedCreature->pos, 0xB4, dmg.str());
						spectator->sendMagicEffect(attackedCreature->pos, NM_ME_YELLOW_RINGS);
					}
					else
					{
					spectator->sendAnimatedText(attackedCreature->pos, attackedCreature->bloodcolor, dmg.str());
					spectator->sendMagicEffect(attackedCreature->pos, attackedCreature->bloodeffect);
					}
				}

				if(creatureState.manaDamage >0) {
					std::stringstream manaDmg;
					manaDmg << std::abs(creatureState.manaDamage);
					spectator->sendMagicEffect(attackedCreature->pos, NM_ME_LOOSE_ENERGY);
					spectator->sendAnimatedText(attackedCreature->pos, 2, manaDmg.str());
				}

				if (attackedCreature->health > 0)
					spectator->sendCreatureHealth(attackedCreature);

				if (spectator == attackedCreature) {
					CreateManaDamageUpdate(attackedCreature, creature, creatureState.manaDamage);
					CreateDamageUpdate(attackedCreature, creature, creatureState.damage);
				}
			}
		}
	}

	if(damagetype != FIGHT_MELEE && player) {
		player->removeDistItem();
	}

}

std::list<Position> Game::getPathTo(Creature *creature, Position start, Position to, bool creaturesBlock){
	return map->getPathTo(creature, start, to, creaturesBlock);
}

static Creature* playerFollowTarget(Game* game, const Player* player)
{
	unsigned long targetId = player->followCreatureId;
	if(targetId == 0 && player->isChasing())
		targetId = player->attackedCreature;
	Creature* target = targetId ? game->getCreatureByID(targetId) : NULL;
	if(!target || target->isRemoved || target->pos.z != player->pos.z ||
		std::abs(target->pos.x - player->pos.x) > 8 || std::abs(target->pos.y - player->pos.y) > 6)
		return NULL;
	return target;
}

static bool isNextToPlayer(const Player* player, const Position& pos)
{
	return std::abs(pos.x - player->pos.x) <= 1 && std::abs(pos.y - player->pos.y) <= 1 &&
		pos.z == player->pos.z;
}

void Game::checkPlayerWalk(unsigned long id, unsigned long request)
{
	{
		OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::checkPlayerWalk");

		Player *player = getPlayerByID(id);

		if(!player || player->isRemoved || request != player->walkRequest)
			return;

		player->eventAutoWalk = 0;
		if(player->pathlist.empty()) {
			player->followWalking = false;
			return;
		}
		if(player->followWalking) {
			Creature* target = playerFollowTarget(this, player);
			if(!target || isNextToPlayer(player, target->pos)) {
				stopPlayerAutoWalk(player);
				return;
			}
		}

		Position pos = player->pos;
		Direction dir = player->pathlist.front();
		player->pathlist.pop_front();

		switch (dir) {
			case NORTH:
				pos.y--;
				break;
			case EAST:
				pos.x++;
				break;
			case SOUTH:
				pos.y++;
				break;
			case WEST:
				pos.x--;
				break;
			case NORTHEAST:
				pos.x++;
				pos.y--;
				break;
			case NORTHWEST:
				pos.x--;
				pos.y--;
				break;
			case SOUTHWEST:
				pos.x--;
				pos.y++;
				break;
			case SOUTHEAST:
				pos.x++;
				pos.y++;
				break;
		}

		player->lastmove = OTSYS_TIME();
		this->thingMove(player, player, pos.x, pos.y, pos.z, 1);

		// Si el paso se bloque√≥ o cambi√≥ de piso, la ruta restante parte de otra casilla.
		if(request == player->walkRequest) {
			if(!(player->pos == pos)) {
				player->pathlist.clear();
				player->pendingUseActive = false;
			}

			if(!player->pathlist.empty())
				schedulePlayerWalk(player);
			else {
				player->followWalking = false;
				if(player->pendingUseActive) {
					player->pendingUseActive = false;
					actions.UseItem(player, player->pendingUsePos, player->pendingUseStack, player->pendingUseItem,
						player->pendingUseIndex);
				}
			}
		}
	}

	flushSendBuffers();
}

void Game::checkCreature(unsigned long id)
{
	{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::checkCreature()");

	Creature *creature = getCreatureByID(id);

	if (creature && creature->isRemoved == false)
	{
		int thinkTicks = 0;
		int oldThinkTicks = creature->onThink(thinkTicks);

		if(thinkTicks > 0) {
			creature->eventCheck = addEvent(makeTask(thinkTicks, std::bind2nd(std::mem_fun(&Game::checkCreature), id)));
		}
		else
			creature->eventCheck = 0;

		Player* player = dynamic_cast<Player*>(creature);
		if(player)
		{

			Tile *tile = map->getTile(player->pos);
			if(tile == NULL){
				std::cout << "CheckPlayer NULL tile: " << player->getName() << std::endl;
				return;
			}

			player->sendWorldLightLevel(lightlevel, 0xD7);
			player->checkBoh();
			player->checkRing(thinkTicks);
			player->checkSoftBoots(thinkTicks);
			player->checkTraining(thinkTicks, tile);
			playlogTick(player, thinkTicks, tile->isTrainingArea(), tile->isPz());   // PRIMEROS_PASOS.md
			player->checkLightItem(thinkTicks);
			if (player->checkSkull(thinkTicks))
				Skull(player);
			player->checkPremium(thinkTicks);
			if (player->checkInvisible(thinkTicks))
				creatureChangeOutfit(player);

			player->checkSoulRegen(thinkTicks);

			if(!tile->isPz()){
				// Hasta `lowlevelnofood` (15) regenera sin comer (docs/gameplay/NIVELES_BAJOS.md).
				const bool fed = player->food > 1000;
				if(fed || player->level <= g_config.LOWLEVEL_NOFOOD_LEVEL){

					player->gainManaTick();
					if(fed)
						player->food -= thinkTicks;
					if(player->healthmax - player->health > 0){

						if(player->gainHealthTick()){
							SpectatorVec list;
							SpectatorVec::iterator it;
							getSpectators(Range(creature->pos), list);
							for(it = list.begin(); it != list.end(); ++it) {
								Player* p = dynamic_cast<Player*>(*it);
								if(p)
									p->sendCreatureHealth(player);
							}
						}
					}
				}
			}

			//send stast only if have changed
			if(player->NeedUpdateStats()){
				player->sendStats();
			}

			player->sendPing();
			player->checkCast();   // transmision en vivo (cast.h)

			if(player->inFightTicks >= 1000) {
				player->inFightTicks -= thinkTicks;

				if(player->inFightTicks < 1000)
					player->pzLocked = false;
				player->sendIcons();
			}

			// Exhausted m√°gico: hora exacta en PlayerExhaust (exhaust.cpp), no se descuenta ac√°.

			if(player->manaShieldTicks >=1000){
				player->manaShieldTicks -= thinkTicks;

				if(player->manaShieldTicks  < 1000)
					player->sendIcons();
			}

			if(player->silenceTicks >= 1000){
				player->silenceTicks -= thinkTicks;
				if(player->silenceTicks < 0)
					player->silenceTicks = 0;
			}
			else if(player->silenceTicks > 0){
				player->silenceTicks = 0;
			}

			if(player->drunkTicks >= 1000){
				player->drunkTicks -= thinkTicks;
				if(player->drunkTicks < 1000)
					player->sendIcons();
				if(player->drunkTicks < 0)
					player->drunkTicks = 0;
			}
			else if(player->drunkTicks > 0){
				player->drunkTicks = 0;
			}

			if(player->chillTicks >= 1000){
				player->chillTicks -= thinkTicks;
				if(player->chillTicks < 0)
					player->chillTicks = 0;
			}
			else if(player->chillTicks > 0){
				player->chillTicks = 0;
			}

			if(player->rootTicks >= 1000){
				player->rootTicks -= thinkTicks;
				if(player->rootTicks < 0)
					player->rootTicks = 0;
			}
			else if(player->rootTicks > 0){
				player->rootTicks = 0;
			}

			if(player->hasteTicks >=1000){
				player->hasteTicks -= thinkTicks;
			}

			if(player->attackSpeedUntil > 0 && OTSYS_TIME() >= player->attackSpeedUntil){
				player->attackSpeedUntil = 0;
				player->attackSpeedPercent = 0;
				player->attackSpeedEffect = -1;
				player->sendTextMessage(MSG_SMALLINFO, "Your attacks slow down.");
			}
			else if(player->hasAttackSpeedBuff() && player->attackSpeedEffect >= 0){
				// efecto constante mientras dura (lo ven todos los que tienen al jugador en pantalla)
				sendMagicEffect(player->pos, (unsigned char)player->attackSpeedEffect);
			}

			if(player->tempoBuffTicks > 0){
				player->tempoBuffTicks -= thinkTicks;
				if(player->tempoBuffTicks <= 0){
					player->tempoBuffTicks = 0;
					player->tempoBuffBonus = 0;
					// Drop the +skills from the client UI so the next cast is obvious.
					player->sendSkills();
					player->sendTextMessage(MSG_SMALLINFO, "Your skills return to normal.");
				}
			}
		}
		else {
			if(creature->manaShieldTicks >=1000){
				creature->manaShieldTicks -= thinkTicks;
			}

			if(creature->rootTicks >= 1000){
				creature->rootTicks -= thinkTicks;
				if(creature->rootTicks < 0)
					creature->rootTicks = 0;
			}
			else if(creature->rootTicks > 0){
				creature->rootTicks = 0;
			}

			if(creature->hasteTicks >=1000){
				creature->hasteTicks -= thinkTicks;
			}

			if(creature->tempoBuffTicks > 0){
				creature->tempoBuffTicks -= thinkTicks;
				if(creature->tempoBuffTicks <= 0){
					creature->tempoBuffTicks = 0;
					creature->tempoBuffBonus = 0;
				}
			}

			if(creature->challengeTicks > 0){
				creature->challengeTicks -= thinkTicks;
				if(creature->challengeTicks <= 0){
					creature->challengeTicks = 0;
					creature->challengedBy = 0;
				}
			}

			if (creature->checkInvisible(thinkTicks))
				creatureChangeOutfit(creature);
		}

		Conditions& conditions = creature->getConditions();
		for(Conditions::iterator condIt = conditions.begin(); condIt != conditions.end(); ++condIt) {
			if(condIt->first == ATTACK_FIRE || condIt->first == ATTACK_ENERGY || condIt->first == ATTACK_POISON) {
				ConditionVec &condVec = condIt->second;

				if(condVec.empty())
					continue;

				CreatureCondition& condition = condVec[0];

				if(condition.onTick(oldThinkTicks)) {
					const MagicEffectTargetCreatureCondition* magicTargetCondition =  condition.getCondition();
					Creature* c = getCreatureByID(magicTargetCondition->getOwnerID());
					creatureMakeMagic(c, creature->pos, magicTargetCondition);

					if(condition.getCount() <= 0) {
						condVec.erase(condVec.begin());
					}
				}
			}
		}
	}
	}

	flushSendBuffers();
}

void Game::changeOutfit(unsigned long id, int looktype){

	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::changeOutfit()");

	Creature *creature = getCreatureByID(id);
	if(creature){
		creature->looktype = looktype;
		creatureChangeOutfit(creature);
	}
}

void Game::changeOutfitAfter(unsigned long id, int looktype, long time)
{
	addEvent(makeTask(time, boost::bind(&Game::changeOutfit, this,id, looktype)));
}

void Game::changeSpeed(unsigned long id, unsigned short speed)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::changeSpeed()");

	Creature *creature = getCreatureByID(id);
	if(creature && creature->hasteTicks < 1000 && creature->speed != speed)
	{
		creature->speed = speed;
		Player* player = dynamic_cast<Player*>(creature);
		if(player){
			player->sendChangeSpeed(creature);
			player->sendIcons();
		}

		SpectatorVec list;
		SpectatorVec::iterator it;

		getSpectators(Range(creature->pos), list);

		for(it = list.begin(); it != list.end(); ++it) {
			Player* p = dynamic_cast<Player*>(*it);
			if(p)
				p->sendChangeSpeed(creature);
		}
	}
}

void Game::checkCreatureAttacking(unsigned long id)
{
	{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::checkCreatureAttacking()");

	Creature *creature = getCreatureByID(id);
	if (creature != NULL && creature->isRemoved == false)
	{
		creature->eventCheckAttacking = 0;
		Monster *monster = dynamic_cast<Monster*>(creature);
		if (monster) {
			monster->onAttack();
		}
		else {
			if (creature->attackedCreature != 0)
			{
				Creature *attackedCreature = getCreatureByID(creature->attackedCreature);
				if (attackedCreature)
				{

					Tile* fromtile = map->getTile(creature->pos);
					if(fromtile == NULL)
					{
						std::cout << "checkCreatureAttacking NULL tile: " << creature->getName() << std::endl;

					}
					Tile* targettile = map->getTile(attackedCreature->pos);
					bool privateTrainerHouseAttack = canAttackPrivateTrainerInHouse(creature, attackedCreature, fromtile, targettile);
					if (attackedCreature->isAttackable() && fromtile && fromtile->isPz() &&
						!privateTrainerHouseAttack && creature->access < g_config.ACCESS_PROTECT)
					{
						Player* player = dynamic_cast<Player*>(creature);
						if (player) {
							player->sendTextMessage(MSG_SMALLINFO, "You may not attack a person in a protection zone.");

							playerSetAttackedCreature(player, 0);
							return;
						}
					}
					else
					{
						if (attackedCreature->isInvisible())
						{
							Player* player = dynamic_cast<Player*>(creature);
							Player* attackedPlayer = dynamic_cast<Player*>(attackedCreature);

							if (player && !attackedPlayer) {
								player->sendTextMessage(MSG_SMALLINFO, "Target lost.");
								playerSetAttackedCreature(player, 0);
								return;
							}
						}
						Player* fastPlayer = dynamic_cast<Player*>(creature);
						if (fastPlayer && !attackedCreature->isRemoved && fastPlayer->fastFirstHitTarget(attackedCreature))
						{
							// Primer golpe r·pido (docs/gameplay/PRIMER_GOLPE.md): nunca antes de la espera normal desde
							// el ˙ltimo golpe, y cuerpo a cuerpo sin estar al lado se vuelve a mirar en un rato corto
							// para pegar apenas llega (antes esperaba la vuelta entera, ~1,3 s).
							const int64_t left = fastPlayer->attackCooldownLeft(attackedCreature);
							const bool melee = fastPlayer->getFightType() == FIGHT_MELEE && fastPlayer->getWandId() == 0;
							const bool adjacent = std::abs(creature->pos.x - attackedCreature->pos.x) <= 1 &&
								std::abs(creature->pos.y - attackedCreature->pos.y) <= 1 &&
								creature->pos.z == attackedCreature->pos.z;
							int retry = 0;
							if (left > 0)
								retry = (int)left;
							else if (melee && !adjacent)
								retry = FIRST_HIT_RETRY_MS;
							if (retry > 0) {
								creature->eventCheckAttacking = addEvent(makeTask(retry, std::bind2nd(std::mem_fun(&Game::checkCreatureAttacking), id)));
								return;
							}
							fastPlayer->lastAttackAt = OTSYS_TIME();
						}
						else if (fastPlayer && !attackedCreature->isRemoved)
							fastPlayer->lastAttackAt = OTSYS_TIME();
						if (!attackedCreature->isRemoved)
						{
							Player* player = dynamic_cast<Player*>(creature);
							bool usedWand = false;
							if (player)
							{
								if (player->isUsingBurstArrows())
									burstArrow(player, attackedCreature->pos);
								int wandid = player->getWandId();
								if (wandid > 0) {
									useWand(player, attackedCreature, wandid);
									usedWand = true;
								}
							}

							if(!usedWand)
								this->creatureMakeDamage(creature, attackedCreature, creature->getFightType());
						}
					}

					int attackDelay = PLAYER_ATTACK_DELAY_MS;
					Player* atkPlayer = dynamic_cast<Player*>(creature);
					if(atkPlayer)
						attackDelay = atkPlayer->getAttackDelayMsAgainst(attackedCreature);
					creature->eventCheckAttacking = addEvent(makeTask(attackDelay, std::bind2nd(std::mem_fun(&Game::checkCreatureAttacking), id)));
				}
			}
		}
	}
	}

	flushSendBuffers();

}

void Game::checkDecay(int t)
{
	{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::checkDecay()");

	addEvent(makeTask(DECAY_INTERVAL, boost::bind(&Game::checkDecay,this,DECAY_INTERVAL)));

	list<decayBlock*>::iterator it;
	for(it = decayVector.begin();it != decayVector.end();){
		(*it)->decayTime -= t;
		if((*it)->decayTime <= 0){
			list<Item*>::iterator it2;
			for(it2 = (*it)->decayItems.begin(); it2 != (*it)->decayItems.end(); it2++){
				/*todo: Decaying item could be in a  container carried by a player,
				should all items have a pointer to their parent (like containers)?*/
				Item* item = *it2;
				item->isDecaying = false;
				if(item->canDecay()){
					if(item->pos.x != 0xFFFF){
						Tile *tile = map->getTile(item->pos);
						if(tile){
							Position pos = item->pos;
							Item* newitem = item->decay();

							if(newitem){
								int stackpos = tile->getThingStackPos(item);
								if(newitem == item){
									sendUpdateThing(NULL,pos,newitem,stackpos);
								}
								else{
									if(tile->removeThing(item)){
										//autoclose containers
										if(dynamic_cast<Container*>(item)){
											SpectatorVec list;
											SpectatorVec::iterator it;

											getSpectators(Range(pos, true), list);

											for(it = list.begin(); it != list.end(); ++it) {
												Player* spectator = dynamic_cast<Player*>(*it);
												if(spectator)
													spectator->onThingRemove(item);
											}
										}

										tile->insertThing(newitem, stackpos);
										sendUpdateThing(NULL,pos,newitem,stackpos);
										FreeThing(item);
									}
								}
								startDecay(newitem);
							}
							else{
								if(removeThing(NULL,pos,item)){
									FreeThing(item);
								}
							}//newitem
						}//tile
					}//pos != 0xFFFF
				}//item->canDecay()
				FreeThing(item);
			}//for it2
			delete *it;
			it = decayVector.erase(it);
		}//(*it)->decayTime <= 0
		else{
			it++;
		}
	}//for it

	}

	flushSendBuffers();
}

void Game::startDecay(Item* item){
	if(item->isDecaying)
		return;//dont add 2 times the same item
	//get decay time
	item->isDecaying = true;
	unsigned long dtime = item->getDecayTime();
	if(dtime == 0)
		return;
	//round time
	if(dtime < DECAY_INTERVAL)
		dtime = DECAY_INTERVAL;
	dtime = (dtime/DECAY_INTERVAL)*DECAY_INTERVAL;
	item->useThing();
	//search if there are any block with this time
	list<decayBlock*>::iterator it;
	for(it = decayVector.begin();it != decayVector.end();it++){
		if((*it)->decayTime == dtime){
			(*it)->decayItems.push_back(item);
			return;
		}
	}
	//we need a new decayBlock
	decayBlock* db = new decayBlock;
	db->decayTime = dtime;
	db->decayItems.clear();
	db->decayItems.push_back(item);
	decayVector.push_back(db);
}

void Game::checkSpawns(int t)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::checkSpawns()");

	SpawnManager::instance()->checkSpawns(t);
	this->addEvent(makeTask(t, std::bind2nd(std::mem_fun(&Game::checkSpawns), t)));
}

void Game::CreateDamageUpdate(Creature* creature, Creature* attackCreature, int64_t damage)
{
	Player* player = dynamic_cast<Player*>(creature);
	Player* attackPlayer = dynamic_cast<Player*>(attackCreature);
	if(!player)
		return;

	if (damage > 0) {
		std::stringstream dmgmesg;

		if(damage == 1) {
			dmgmesg << "You lose 1 hitpoint";
		}
		else
			dmgmesg << "You lose " << damage << " hitpoints";

		if(attackPlayer) {
			dmgmesg << " due to an attack by " << attackCreature->getName();
		}
		else if(attackCreature) {
			std::string strname = attackCreature->getName();
			std::transform(strname.begin(), strname.end(), strname.begin(), (int(*)(int))tolower);
			dmgmesg << " due to an attack by a " << strname;
		}
		dmgmesg <<".";

		player->sendTextMessage(MSG_EVENT, dmgmesg.str().c_str());

	}
	else if (damage < 0) {
		int64_t healed = -damage;
		std::stringstream healmesg;
		if(attackCreature && attackCreature != creature) {
			healmesg << "You were healed by " << attackCreature->getName() << " for " << healed
			         << (healed == 1 ? " hitpoint." : " hitpoints.");
		}
		else {
			healmesg << "You healed yourself for " << healed
			         << (healed == 1 ? " hitpoint." : " hitpoints.");
		}
		player->sendTextMessage(MSG_EVENT, healmesg.str().c_str());
	}
	if (player->isRemoved == true){
		player->sendTextMessage(MSG_ADVANCE, "You are dead.");
	}
}

void Game::CreateManaDamageUpdate(Creature* creature, Creature* attackCreature, int64_t damage)
{
	Player* player = dynamic_cast<Player*>(creature);
	if(!player)
		return;

	if (damage > 0) {
		std::stringstream dmgmesg;
		dmgmesg << "You lose " << damage << " mana";
		if(attackCreature) {
			dmgmesg << " blocking an attack by " << attackCreature->getName();
		}
		dmgmesg <<".";

		player->sendTextMessage(MSG_EVENT, dmgmesg.str().c_str());

	}
}

SpellCastResult Game::creatureSaySpell(Creature *creature, const std::string &text)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureSaySpell()");

	bool ret = false;
	bool recognized = false;

	Player* player = dynamic_cast<Player*>(creature);
	std::string temp, var;
	std::string lowerText = text;
	std::transform(lowerText.begin(), lowerText.end(), lowerText.begin(), (int(*)(int))tolower);
	trimSpellText(lowerText);
	unsigned int loc = (uint32_t)text.find( "\"", 0 );
	if( loc != string::npos && loc >= 0){
		temp = std::string(text, 0, loc-1);
		var = std::string(text, (loc+1), text.size()-loc-1);
	}
	else {
		temp = text;
		var = std::string("");
	}

	std::transform(temp.begin(), temp.end(), temp.begin(), (int(*)(int))tolower);
	trimSpellText(temp);

	if(temp == lowerText && lowerText.substr(0, 10) == "exani hur "){
		temp = "exani hur";
		var = lowerText.substr(10);
	}

	if(player && !player->isRookie() && temp == "exani hur" &&
		(!g_config.LEARN_SPELLS || player->knowsSpell("exani hur")))
	{
		recognized = true;
		const int REQ_MANA = 50;
		Position dest;

		if(player->silenceTicks >= 1000 && player->access < g_config.ACCESS_PROTECT){
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "You are silenced.");
		}
		else if(!getLevitateDestination(this, player, var, dest)){
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
		}
		else if(player->access < g_config.ACCESS_PROTECT && player->mana < REQ_MANA){
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "Not enough mana.");
		}
		else if(PlayerExhaust::isExhausted(player) && player->access < g_config.ACCESS_PROTECT){
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "You are exhausted.");
		}
		else{
			teleport(player, dest);
			player->sendMagicEffect(player->pos, NM_ME_ENERGY_AREA);

			if(player->access < g_config.ACCESS_PROTECT){
				player->mana -= REQ_MANA;
				player->addManaSpent(REQ_MANA);
				PlayerExhaust::set(player, g_config.EXHAUSTED_HEAL);  // support, como haste
			}

			ret = true;
		}

		return ret ? SPELL_CAST_SUCCESS : SPELL_CAST_BLOCKED;
	}

	if(creature->access >= g_config.ACCESS_PROTECT || !player){
		std::map<std::string, Spell*>::iterator sit = spells.getAllSpells()->find(temp);
		if( sit != spells.getAllSpells()->end() ) {
			recognized = true;
			ret = SpellScript::safeCast(sit->second, creature, creature->pos, var);
		}
	}
	else if(player){
		std::map<std::string, Spell*>* tmp = spells.getVocSpells(player->vocation);
		if(tmp){
			std::map<std::string, Spell*>::iterator sit = tmp->find(temp);
			if( sit != tmp->end() ) {
				recognized = true;
				if(player->silenceTicks >= 1000){
					player->sendMagicEffect(player->pos, NM_ME_PUFF);
					player->sendTextMessage(MSG_SMALLINFO, "You are silenced.");
					ret = false;
				}
				else if(player->getEffectiveMagLevel() >= sit->second->getMagLv()){
					if (g_config.LEARN_SPELLS && !player->knowsSpell(temp))
						ret = false;
					else
					{
						const int64_t manaBefore = player->mana;
						const unsigned short soulBefore = player->getSoul();
						ret = SpellScript::safeCast(sit->second, creature, creature->pos, var);
						if(!ret && didPlayerSpendSpellResources(player, manaBefore, soulBefore))
							ret = true;
						if(ret)
							SpellScript::onPlayerSpellCast(this, player, sit->second, var);
					}
				}
				else {
					std::stringstream msg;
					msg << "You need magic level " << sit->second->getMagLv() << " to cast this spell.";
					player->sendTextMessage(MSG_RED_INFO, msg.str().c_str());
				}
			}
			else {
				std::map<std::string, Spell*>::iterator ait = spells.getAllSpells()->find(temp);
				if(ait != spells.getAllSpells()->end()) {
					recognized = true;
					static const char* vocName[] = {"none", "sorcerer", "druid", "paladin", "knight"};
					std::string needed;
					for(int v = 1; v <= 4; v++) {
						std::map<std::string, Spell*>* vm = spells.getVocSpells((playervoc_t)v);
						if(vm && vm->find(temp) != vm->end()) {
							if(!needed.empty()) needed += ", ";
							needed += vocName[v];
						}
					}
					std::stringstream msg;
					if(needed.empty())
						msg << "You cannot cast this spell.";
					else
						msg << "You need to be a " << needed << " to cast this spell.";
					player->sendTextMessage(MSG_RED_INFO, msg.str().c_str());
				}
			}
		}
	}

	if(recognized)
		return ret ? SPELL_CAST_SUCCESS : SPELL_CAST_BLOCKED;

	return SPELL_NOT_RECOGNIZED;
}

void Game::schedulePlayerWalk(Player* player)
{
	const unsigned long id = player->getID();
	const unsigned long request = ++player->walkRequest;
	const long long ticks = std::max(0LL, player->getSleepTicks());
	player->eventAutoWalk = addEvent(makeTask(ticks, [id, request](Game* game) {
		game->checkPlayerWalk(id, request);
	}));
}

void Game::playerStep(Player* player, Direction dir)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerStep()");
	if(player->isRemoved)
		return;
	if(player->followCreatureId != 0)
		stopPlayerFollow(player, false);
	player->pendingUseActive = false;
	// Un solo paso pendiente: si se cambia de direcci√≥n, se toma la √∫ltima.
	player->pathlist.assign(1, dir);
	player->followWalking = false;
	if(player->eventAutoWalk == 0)
		schedulePlayerWalk(player);
}

void Game::playerAutoWalk(Player* player, const std::list<Direction>& path, bool following)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerAutoWalk()");
	if(player->isRemoved)
		return;
	if(path.empty()) {
		stopPlayerAutoWalk(player);
		return;
	}

	player->pathlist = path;
	player->followWalking = following;
	if(player->eventAutoWalk == 0)
		schedulePlayerWalk(player);
}

bool Game::stopPlayerAutoWalk(Player* player)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::stopPlayerAutoWalk()");
	const bool walking = player->eventAutoWalk != 0;
	if(walking) {
		stopEvent(player->eventAutoWalk);
		player->eventAutoWalk = 0;
	}
	++player->walkRequest;
	player->pathlist.clear();
	player->followWalking = false;
	return walking;
}

// ---------------------------------------------------------------------------------------------- follow
// "Follow" del cliente (0xA2) y modo perseguir del ataque (byte de chase de 0xA0). El server camina al jugador
// hasta la casilla libre m√°s cercana pegada al blanco y lo vuelve a calcular cada FOLLOW_TICK si el blanco se
// movi√≥. Seguir y atacar se excluyen, como en Tibia. Doc: docs/gameplay/FOLLOW.md
static const int FOLLOW_TICK = 200;

void Game::stopPlayerFollow(Player* player, bool notifyClient)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::stopPlayerFollow()");
	bool wasFollowing = player->followCreatureId != 0;
	player->followCreatureId = 0;
	player->followNoWayShown = false;
	if(player->followWalking)
		stopPlayerAutoWalk(player);
	if(player->eventFollow) {
		stopEvent(player->eventFollow);
		player->eventFollow = 0;
	}
	++player->followRequest;
	if(wasFollowing && notifyClient)
		player->sendCancelAttacking();                 // 0xA3: el cliente saca el cuadrado del blanco
}

void Game::ensurePlayerFollowEvent(Player* player)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::ensurePlayerFollowEvent()");
	if(player->eventFollow == 0) {
		const unsigned long id = player->getID();
		const unsigned long request = ++player->followRequest;
		player->eventFollow = addEvent(makeTask(50, [id, request](Game* game) {
			game->checkPlayerFollow(id, request);
		}));
	}
}

void Game::playerFollowCreature(Player* player, unsigned long creatureid)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerFollowCreature()");
	if(player->isRemoved)
		return;
	Creature* target = creatureid ? getCreatureByID(creatureid) : NULL;
	if(!target || target == player || target->isRemoved || target->pos.z != player->pos.z) {
		stopPlayerFollow(player, creatureid != 0);
		return;
	}
	if(player->attackedCreature != 0)
		playerSetAttackedCreature(player, 0, false);
	stopPlayerAutoWalk(player);
	player->pendingUseActive = false;
	player->followCreatureId = creatureid;
	player->followLastTarget = Position(0xFFFF, 0xFFFF, 0xFF);
	player->followNoWayShown = false;
	ensurePlayerFollowEvent(player);
}

bool Game::pathNextTo(Player* player, const Position& target, std::list<Direction>& dirs)
{
	// la casilla del blanco suele estar ocupada (criatura, escalera, mueble): se busca el camino m√°s corto a una de
	// las 8 de alrededor que est√© libre
	std::list<Position> best;
	for(int ox = -1; ox <= 1; ox++) {
		for(int oy = -1; oy <= 1; oy++) {
			if(ox == 0 && oy == 0)
				continue;
			Position p(target.x + ox, target.y + oy, target.z);
			if(p == player->pos)
				return false;                          // ya est√° al lado
			Tile* t = map->getTile(p);
			if(!t || t->isBlocking(BLOCK_SOLID | BLOCK_PATHFIND) != RET_NOERROR)
				continue;
			std::list<Position> path = map->getPathTo(player, player->pos, p, true, false, 400);
			if(!path.empty() && (best.empty() || path.size() < best.size()))
				best = path;
		}
	}
	dirs.clear();
	if(best.size() < 2)
		return false;
	std::list<Position>::iterator it = best.begin();
	Position prev = *it;
	for(++it; it != best.end(); ++it) {
		int sx = it->x - prev.x, sy = it->y - prev.y;
		dirs.push_back(sy < 0 ? NORTH : sy > 0 ? SOUTH : sx > 0 ? EAST : WEST);
		prev = *it;
	}
	return true;
}

void Game::cancelPendingUse(Player* player)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::cancelPendingUse()");
	player->pendingUseActive = false;
}

void Game::checkPlayerFollow(unsigned long id, unsigned long request)
{
	{
		OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::checkPlayerFollow()");
		Player* player = getPlayerByID(id);
		if(!player || player->isRemoved || request != player->followRequest)
			return;
		player->eventFollow = 0;

		Creature* target = playerFollowTarget(this, player);
		if(!target)
			stopPlayerFollow(player, true);
		else {
			// Una ruta de clic o usar de lejos y los pasos manuales tienen prioridad.
			const bool manualWalk = !player->followWalking && (player->eventAutoWalk != 0 || player->getSleepTicks() > 0);
			if(!manualWalk) {
				if(isNextToPlayer(player, target->pos)) {
					if(player->followWalking)
						stopPlayerAutoWalk(player);
					player->followNoWayShown = false;
				}
				else if(!(target->pos == player->followLastTarget) || !player->followWalking) {
					std::list<Direction> dirs;
					const bool found = pathNextTo(player, target->pos, dirs);
					player->followLastTarget = target->pos;
					if(found)
						playerAutoWalk(player, dirs, true);
					else {
						if(player->followWalking)
							stopPlayerAutoWalk(player);
						if(!player->followNoWayShown)
							player->sendCancel("There is no way.");
					}
					player->followNoWayShown = !found;
				}
			}
			player->eventFollow = addEvent(makeTask(FOLLOW_TICK, [id, request](Game* game) {
				game->checkPlayerFollow(id, request);
			}));
		}
	}
	flushSendBuffers();
}

bool Game::playerUseItemEx(Player *player, const Position& posFrom,const unsigned char  stack_from,
		const Position &posTo,const unsigned char stack_to, const unsigned short itemid)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerUseItemEx()");

	if(player->isRemoved)
		return false;

	bool ret = false;

	Position thingpos = getThingMapPos(player, posFrom);
	Item *item = dynamic_cast<Item*>(getThing(posFrom, stack_from, player));

	if(item) {
		//Runes
		std::map<unsigned short, Spell*>::iterator sit = spells.getAllRuneSpells()->find(item->getID());
		if(sit != spells.getAllRuneSpells()->end()) {
			if( (abs(thingpos.x - player->pos.x) > 1) || (abs(thingpos.y - player->pos.y) > 1) ) {
				player->sendCancel("To far away...");
				ret = false;
			}
			else {
				std::string var = std::string("");
				if(player->access >= g_config.ACCESS_PROTECT || sit->second->getMagLv() <= player->getEffectiveMagLevel())
				{
					bool success = SpellScript::safeCast(sit->second, player, posTo, var);
					ret = success;
					if(success) {
						autoCloseTrade(item);
						item->setItemCharge(std::max((int)item->getItemCharge() - 1, 0) );
						if(item->getItemCharge() == 0) {
							if(removeThing(player,posFrom,item)){
								FreeThing(item);
							}
						}
					}
				}
				else
				{
					player->sendCancel("You don't have the required magic level to use that rune.");
				}
			}
		}
		else{
			actions.UseItemEx(player,posFrom,stack_from,posTo,stack_to,itemid);
			ret = true;
		}
	}

	return ret;
}

bool Game::playerUseItem(Player *player, const Position& pos, const unsigned char stackpos, const unsigned short itemid, unsigned char index)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerUseItem()");

	if(player->isRemoved)
		return false;

	// de lejos, en el mismo piso y a la vista: camina hasta el lado y usa al llegar (como en Tibia)
	player->pendingUseActive = false;
	if(pos.x != 0xFFFF && pos.z == player->pos.z &&
	   (std::abs(pos.x - player->pos.x) > 1 || std::abs(pos.y - player->pos.y) > 1) &&
	   std::abs(pos.x - player->pos.x) <= 8 && std::abs(pos.y - player->pos.y) <= 6) {
		std::list<Direction> dirs;
		if(pathNextTo(player, pos, dirs)) {
			if(player->followCreatureId != 0)
				stopPlayerFollow(player, false);
			player->pendingUseActive = true;
			player->pendingUsePos = pos;
			player->pendingUseStack = stackpos;
			player->pendingUseItem = itemid;
			player->pendingUseIndex = index;
			playerAutoWalk(player, dirs);
			return true;
		}
	}
	actions.UseItem(player,pos,stackpos,itemid,index);
	return true;
}

bool Game::playerUseBattleWindow(Player *player, Position &posFrom, unsigned char stackpos, unsigned short itemid, unsigned long creatureid)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerUseBattleWindow");

	if(player->isRemoved)
		return false;

	Creature *creature = getCreatureByID(creatureid);
	if(!creature || dynamic_cast<Player*>(creature))
		return false;

	if(std::abs(creature->pos.x - player->pos.x) > 7 || std::abs(creature->pos.y - player->pos.y) > 5 || creature->pos.z != player->pos.z)
		return false;

	bool ret = false;

	Position thingpos = getThingMapPos(player, posFrom);
	Item *item = dynamic_cast<Item*>(getThing(posFrom, stackpos, player));
	if(item) {
		//Runes
		std::map<unsigned short, Spell*>::iterator sit = spells.getAllRuneSpells()->find(item->getID());
		if(sit != spells.getAllRuneSpells()->end()) {
			if((abs(thingpos.x - player->pos.x) > 1) || (abs(thingpos.y - player->pos.y) > 1)) {
				player->sendCancel("To far away...");
			}
			else {
				std::string var = std::string("");
				if(player->access >= g_config.ACCESS_PROTECT || sit->second->getMagLv() <= player->getEffectiveMagLevel()) {
					bool success = SpellScript::safeCast(sit->second, player, creature->pos, var);
					ret = success;
					if(success) {
						autoCloseTrade(item);
						item->setItemCharge(std::max((int)item->getItemCharge() - 1, 0));
						if(item->getItemCharge() == 0) {
							if(removeThing(player, posFrom, item)) {
								FreeThing(item);
							}
						}
					}
				}
				else {
					player->sendCancel("You don't have the required magic level to use that rune.");
				}
			}
		}
	}
	return ret;
}

bool Game::playerRotateItem(Player *player, const Position& pos, const unsigned char stackpos, const unsigned short itemid)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerRotateItem()");

	if(player->isRemoved)
		return false;

	if(std::abs(player->pos.x - pos.x) > 1 || std::abs(player->pos.y - pos.y) > 1 || player->pos.z != pos.z){
		player->sendCancel("Too far away.");
		return false;
	}

	Item *item = dynamic_cast<Item*>(getThing(pos, stackpos, player));
	if(item && item->rotate()){
		sendUpdateThing(player, pos, item, stackpos);
	}

	return false;
}

void Game::playerRequestTrade(Player* player, const Position& pos,
	const unsigned char stackpos, const unsigned short itemid, unsigned long playerid)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerRequestTrade()");

	if(player->isRemoved)
		return;

	Player *tradePartner = getPlayerByID(playerid);
	if(!tradePartner || tradePartner == player) {
		player->sendTextMessage(MSG_INFO, "Sorry, not possible.");
		return;
	}

	if((std::abs(player->pos.x - tradePartner->pos.x) > 2) ||
		(std::abs(player->pos.y - tradePartner->pos.y) > 2) ||
		(player->pos.z != tradePartner->pos.z)) {
		player->sendCancel("Too far away.");
		return;
	}

	if(player->tradeState != TRADE_NONE && !(player->tradeState == TRADE_ACKNOWLEDGE && player->tradePartner == playerid)) {
		player->sendCancel("You are already trading.");
		return;
	}
	else if(tradePartner->tradeState != TRADE_NONE && tradePartner->tradePartner != player->getID()) {
		player->sendCancel("This player is already trading.");
		return;
	}

	Item *tradeItem = dynamic_cast<Item*>(getThing(pos, stackpos, player));
	if(!tradeItem || !Item::items.sameClientItem(tradeItem->getID(), itemid) || !tradeItem->isPickupable()) {
		player->sendCancel("Sorry, not possible.");
		return;
	}

	if(!player->removeItem(tradeItem, true)) {

		player->sendCancel("Sorry, not possible.");
		return;
	}

	std::map<Item*, unsigned long>::const_iterator it;
	const Container* container = NULL;
	for(it = tradeItems.begin(); it != tradeItems.end(); it++) {
		if(tradeItem == it->first ||
			((container = dynamic_cast<const Container*>(tradeItem)) && container->isHoldingItem(it->first)) ||
			((container = dynamic_cast<const Container*>(it->first)) && container->isHoldingItem(tradeItem)))
		{
			player->sendTextMessage(MSG_INFO, "This item is already beeing traded.");
			return;
		}
	}

	Container* tradeContainer = dynamic_cast<Container*>(tradeItem);
	if(tradeContainer && tradeContainer->getItemHoldingCount() + 1 > 100){
		player->sendTextMessage(MSG_INFO, "You can not trade more than 100 items.");
		return;
	}

	player->tradePartner = playerid;
	player->tradeItem = tradeItem;
	player->tradeState = TRADE_INITIATED;
	tradeItem->useThing();
	tradeItems[tradeItem] = player->getID();

	player->sendTradeItemRequest(player, tradeItem, true);

	if(tradePartner->tradeState == TRADE_NONE){
		std::stringstream trademsg;
		trademsg << player->getName() <<" wants to trade with you.";
		tradePartner->sendTextMessage(MSG_INFO, trademsg.str().c_str());
		tradePartner->tradeState = TRADE_ACKNOWLEDGE;
		tradePartner->tradePartner = player->getID();
	}
	else {
		Item* counterOfferItem = tradePartner->tradeItem;
		player->sendTradeItemRequest(tradePartner, counterOfferItem, false);
		tradePartner->sendTradeItemRequest(player, tradeItem, false);
	}
}

void Game::playerAcceptTrade(Player* player)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerAcceptTrade()");

	if(player->isRemoved)
		return;

	Player *tradePartner = getPlayerByID(player->tradePartner);
	if(player->tradePartner == 0 || !player->getTradeItem() || !tradePartner || tradePartner == player ||
		tradePartner->tradePartner != player->getID() || !tradePartner->getTradeItem()) {
		if(tradePartner && tradePartner->tradePartner == player->getID()) {
			playerCloseTrade(player);
		}
		else {
			player->setAcceptTrade(false);
			player->sendTextMessage(MSG_SMALLINFO, "Trade cancelled.");
			player->sendCloseTrade();
		}
		return;
	}

	if((std::abs(player->pos.x - tradePartner->pos.x) > 2) ||
		(std::abs(player->pos.y - tradePartner->pos.y) > 2) ||
		(player->pos.z != tradePartner->pos.z)) {
		playerCloseTrade(player);
		return;
	}

	player->setAcceptTrade(true);
	if(tradePartner && tradePartner->getAcceptTrade()) {
		Item *tradeItem1 = player->tradeItem;
		Item *tradeItem2 = tradePartner->tradeItem;

		player->sendCloseTrade();
		tradePartner->sendCloseTrade();

		if(player->addItem(tradeItem2, true) && tradePartner->addItem(tradeItem1, true) &&
			player->removeItem(tradeItem1, true) && tradePartner->removeItem(tradeItem2, true)){

			player->removeItem(tradeItem1);
			tradePartner->removeItem(tradeItem2);

			player->onThingRemove(tradeItem1);
			tradePartner->onThingRemove(tradeItem2);

			player->addItem(tradeItem2);
			tradePartner->addItem(tradeItem1);
		}
		else{
			player->sendTextMessage(MSG_SMALLINFO, "Sorry not possible.");
			tradePartner->sendTextMessage(MSG_SMALLINFO, "Sorry not possible.");
		}

		std::map<Item*, unsigned long>::iterator it;

		it = tradeItems.find(tradeItem1);
		if(it != tradeItems.end()) {
			FreeThing(it->first);
			tradeItems.erase(it);
		}

		it = tradeItems.find(tradeItem2);
		if(it != tradeItems.end()) {
			FreeThing(it->first);
			tradeItems.erase(it);
		}

		player->setAcceptTrade(false);
		tradePartner->setAcceptTrade(false);
	}
}

void Game::playerLookInTrade(Player* player, bool lookAtCounterOffer, int index)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerLookInTrade()");

	Player *tradePartner = getPlayerByID(player->tradePartner);
	if(!tradePartner)
		return;

	Item *tradeItem = NULL;

	if(lookAtCounterOffer)
		tradeItem = tradePartner->getTradeItem();
	else
		tradeItem = player->getTradeItem();

	if(!tradeItem)
		return;

	if(index == 0) {
		stringstream ss;
		ss << "You see " << tradeItem->getDescription(true);
		player->sendTextMessage(MSG_INFO, ss.str().c_str());
		return;
	}

	Container *tradeContainer = dynamic_cast<Container*>(tradeItem);
	if(!tradeContainer || index > tradeContainer->getItemHoldingCount())
		return;

	bool foundItem = false;
	std::list<const Container*> stack;
	stack.push_back(tradeContainer);

	ContainerList::const_iterator it;

	while(!foundItem && stack.size() > 0) {
		const Container *container = stack.front();
		stack.pop_front();

		for (it = container->getItems(); it != container->getEnd(); ++it) {
			Container *container = dynamic_cast<Container*>(*it);
			if(container) {
				stack.push_back(container);
			}

			--index;
			if(index == 0) {
				tradeItem = *it;
				foundItem = true;
				break;
			}
		}
	}

	if(foundItem) {
		stringstream ss;
		ss << "You see " << tradeItem->getDescription(true);
		player->sendTextMessage(MSG_INFO, ss.str().c_str());
	}
}

void Game::playerCloseTrade(Player* player)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerCloseTrade()");

	Player* tradePartner = getPlayerByID(player->tradePartner);

	std::vector<Item*>::iterator it;
	if(player->getTradeItem()) {
		std::map<Item*, unsigned long>::iterator it = tradeItems.find(player->getTradeItem());
		if(it != tradeItems.end()) {
			FreeThing(it->first);
			tradeItems.erase(it);
		}
	}

	player->setAcceptTrade(false);
	player->sendTextMessage(MSG_SMALLINFO, "Trade cancelled.");
	player->sendCloseTrade();

	if(tradePartner) {
		if(tradePartner->getTradeItem()) {
			std::map<Item*, unsigned long>::iterator it = tradeItems.find(tradePartner->getTradeItem());
			if(it != tradeItems.end()) {
				FreeThing(it->first);
				tradeItems.erase(it);
			}
		}

		tradePartner->setAcceptTrade(false);
		tradePartner->sendTextMessage(MSG_SMALLINFO, "Trade cancelled.");
		tradePartner->sendCloseTrade();
	}
}

void Game::autoCloseTrade(const Item* item, bool itemMoved /*= false*/)
{
	if(!item)
		return;

	std::map<Item*, unsigned long>::const_iterator it;
	const Container* container = NULL;
	for(it = tradeItems.begin(); it != tradeItems.end(); it++) {
		if(item == it->first ||
			(itemMoved && (container = dynamic_cast<const Container*>(item)) && container->isHoldingItem(it->first)) ||
			((container = dynamic_cast<const Container*>(it->first)) && container->isHoldingItem(item)))
		{
			Player* player = getPlayerByID(it->second);
			if(player){
				playerCloseTrade(player);
			}

			break;
		}
	}
}

void Game::autoCloseAttack(Player* player, Creature* target)
{
  if((std::abs(player->pos.x - target->pos.x) > 7) ||
  (std::abs(player->pos.y - target->pos.y) > 5) || (player->pos.z != target->pos.z)){
	  player->sendTextMessage(MSG_SMALLINFO, "Target lost.");
	  playerSetAttackedCreature(player, 0);
  }
}

void Game::playerSetAttackedCreature(Player* player, unsigned long creatureid, bool notifyClient)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::playerSetAttackedCreature()");

	if(player->isRemoved)
		return;

	if(player->attackedCreature != creatureid) {
		player->riftCombo.reset();
		stopPlayerFollow(player, false);
	}

	Creature* attackedCreature = NULL;
	if(creatureid != 0) {
		attackedCreature = getCreatureByID(creatureid);
	}

	Player* attackedPlayer = dynamic_cast<Player*>(attackedCreature);
	bool pvpArena = false, rook = false, attackedIsSummon = false, trainingNoPvp = false;

	if (player && attackedCreature)
	{
		Tile *t1 = map->getTile(player->pos), *t2 = map->getTile(attackedCreature->pos);
		pvpArena = t1 && t2 && t1->isPvpArena() && t2->isPvpArena();
	}

	if (player && attackedCreature)
	{
		Tile *t1 = map->getTile(player->pos), *t2 = map->getTile(attackedCreature->pos);
		trainingNoPvp = isTrainingNoPvpTilePair(t1, t2);
	}

	rook = player && player->isRookie() && attackedPlayer && attackedPlayer->isRookie();

	attackedIsSummon = (attackedCreature && attackedCreature->isPlayersSummon() && attackedCreature->getMaster() != player);

	if(!attackedCreature || (attackedCreature->isGmProtected() || ((getWorldType() == WORLD_TYPE_NO_PVP || rook || trainingNoPvp) &&
		!pvpArena && player->access < g_config.ACCESS_PROTECT && (dynamic_cast<Player*>(attackedCreature) || attackedIsSummon)))) {
	if(attackedCreature) {
		  if(trainingNoPvp)
			  player->sendCancel("Players cannot PvP inside the training zone.");
		  else
			  player->sendTextMessage(MSG_SMALLINFO, "You may not attack this player.");
    }
		if(notifyClient)
			player->sendCancelAttacking();
		player->setAttackedCreature(NULL);
		stopPlayerFollow(player, false);
		stopEvent(player->eventCheckAttacking);
		player->eventCheckAttacking = 0;
	}
	else if(attackedCreature) {
		player->setAttackedCreature(attackedCreature);
		if(player->isChasing())
			ensurePlayerFollowEvent(player);
		stopEvent(player->eventCheckAttacking);
		player->eventCheckAttacking = addEvent(makeTask(player->getInitialAttackDelayMs(attackedCreature), std::bind2nd(std::mem_fun(&Game::checkCreatureAttacking), player->getID())));
	}

}

bool Game::requestAddVip(Player* player, const std::string &vip_name)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::requestAddVip");
	std::string real_name;
	real_name = vip_name;
	unsigned long guid;
	unsigned long access_lvl;

	if(!IOPlayer::instance()->getGuidByName(guid, access_lvl, real_name)){
		player->sendTextMessage(MSG_SMALLINFO, "A player with that name doesn't exist.");
		return false;
	}
	if(access_lvl > (unsigned long)player->access){
		player->sendTextMessage(MSG_SMALLINFO, "You can not add this player.");
		return false;
	}
	bool online = (getPlayerByName(real_name) != NULL);
	return player->addVIP(guid, real_name, online);
}

void Game::flushSendBuffers()
{
	std::vector<Player*> bufferedPlayers;
	std::vector<Thing*> toReleaseThings;

	{
		OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::flushSendBuffers()");

		bufferedPlayers.swap(BufferedPlayers);
		for(std::vector<Player*>::iterator it = bufferedPlayers.begin(); it != bufferedPlayers.end(); ++it) {
			(*it)->SendBuffer = false;
		}

		toReleaseThings.swap(ToReleaseThings);
	}

	for(std::vector<Player*>::iterator it = bufferedPlayers.begin(); it != bufferedPlayers.end(); ++it) {
		(*it)->flushMsg();
		(*it)->releaseThing();
	}

	for(std::vector<Thing*>::iterator it = toReleaseThings.begin(); it != toReleaseThings.end(); ++it){
		(*it)->releaseThing();
	}
}

void Game::addPlayerBuffer(Player* p)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::addPlayerBuffer()");

/*
#ifdef __DEBUG__
	std::cout << "addPlayerBuffer() - useThing()" << std::endl;
#endif
*/
	if(p->SendBuffer == false){
		p->useThing();
		BufferedPlayers.push_back(p);
		p->SendBuffer = true;
	}

	return;
}

void Game::FreeThing(Thing* thing){

	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::FreeThing()");

	ToReleaseThings.push_back(thing);

	return;
}
/*
ADD
container(player,pos-cid,thing)
inventory(player,pos-i,[ignored])
ground([ignored],postion,thing)

REMOVE
container(player,pos-cid,thing,autoclose?)
inventory(player,pos-i,thing,autoclose?)
ground([ignored],postion,thing,autoclose?,stackpos)

UPDATE
container(player,pos-cid,thing)
inventory(player,pos-i,[ignored])
ground([ignored],postion,thing,stackpos)
*/
void Game::sendAddThing(Player* player,const Position &pos,const Thing* thing){
	if(pos.x == 0xFFFF) {
		if(!player)
			return;
		if(pos.y & 0x40) { //container
			if(!thing)
				return;

			const Item *item = dynamic_cast<const Item*>(thing);
			if(!item)
				return;

			unsigned char containerid = pos.y & 0x0F;
			Container* container = player->getContainer(containerid);
			if(!container)
				return;

			SpectatorVec list;
			SpectatorVec::iterator it;

			Position centerpos = (container->pos.x == 0xFFFF ? player->pos : container->pos);
			getSpectators(Range(centerpos,2,2,2,2,false), list);

			if(!list.empty()) {
				for(it = list.begin(); it != list.end(); ++it) {
					Player *spectator = dynamic_cast<Player*>(*it);
					if(spectator)
						spectator->onItemAddContainer(container,item);
				}
			}
			else
				player->onItemAddContainer(container,item);

		}
		else //inventory
		{
			player->sendInventory(pos.y);
		}
	}
	else //ground
	{
		if(!thing)
			return;

		SpectatorVec list;
		SpectatorVec::iterator it;

		getSpectators(Range(pos,true), list);

		//players
		for(it = list.begin(); it != list.end(); ++it) {
			if(dynamic_cast<Player*>(*it)) {
				(*it)->onThingAppear(thing);
			}
		}

		//none-players
		for(it = list.begin(); it != list.end(); ++it) {
			if(!dynamic_cast<Player*>(*it)) {
				(*it)->onThingAppear(thing);
			}
		}
	}
}

void Game::sendRemoveThing(Player* player,const Position &pos,const Thing* thing,const unsigned char stackpos /*=1*/ ,const bool autoclose/* =false*/){
	if(!thing)
		return;

	const Item *item = dynamic_cast<const Item*>(thing);
	bool perform_autoclose = false;
	if(autoclose && item){
		const Container *container = dynamic_cast<const Container*>(item);
		if(container)
			perform_autoclose = true;
	}

	if(pos.x == 0xFFFF) {
		if(!player)
			return;
		if(pos.y & 0x40) { //container
			if(!item)
				return;

			unsigned char containerid = pos.y & 0x0F;
			Container* container = player->getContainer(containerid);
			if(!container)
				return;

			//check that item is in the container
			unsigned char slot = container->getSlotNumberByItem(item);

			SpectatorVec list;
			SpectatorVec::iterator it;

			Position centerpos = (container->pos.x == 0xFFFF ? player->pos : container->pos);
			getSpectators(Range(centerpos,2,2,2,2,false), list);

			if(!list.empty()) {
				for(it = list.begin(); it != list.end(); ++it) {
					Player *spectator = dynamic_cast<Player*>(*it);
					if(spectator){
						spectator->onItemRemoveContainer(container,slot);
						if(perform_autoclose){
							spectator->onThingRemove(thing);
						}
					}
				}
			}
			else{
				player->onItemRemoveContainer(container,slot);
				if(perform_autoclose){
					player->onThingRemove(thing);
				}
			}

		}
		else //inventory
		{
			player->removeItemInventory(pos.y);
			if(perform_autoclose){
				player->onThingRemove(thing);
			}
		}
	}
	else //ground
	{
		SpectatorVec list;
		SpectatorVec::iterator it;

		getSpectators(Range(pos,true), list);

		//players
		for(it = list.begin(); it != list.end(); ++it) {
			Player *spectator = dynamic_cast<Player*>(*it);
			if(spectator) {
				spectator->onThingDisappear(thing,stackpos);

				if(perform_autoclose){
					spectator->onThingRemove(thing);
				}
			}
		}

		//none-players
		for(it = list.begin(); it != list.end(); ++it) {
			if(!dynamic_cast<Player*>(*it)) {
				(*it)->onThingDisappear(thing,stackpos);
			}
		}
	}
}

void Game::sendUpdateThing(Player* player,const Position &pos,const Thing* thing,const unsigned char stackpos/*=1*/){

	if(pos.x == 0xFFFF) {
		if(!player)
			return;
		if(pos.y & 0x40) { //container
			if(!thing)
				return;

			const Item *item = dynamic_cast<const Item*>(thing);
			if(!item)
				return;

			unsigned char containerid = pos.y & 0x0F;
			Container* container = player->getContainer(containerid);
			if(!container)
				return;
			//check that item is in the container
			unsigned char slot = container->getSlotNumberByItem(item);

			SpectatorVec list;
			SpectatorVec::iterator it;

			Position centerpos = (container->pos.x == 0xFFFF ? player->pos : container->pos);
			getSpectators(Range(centerpos,2,2,2,2,false), list);

			if(!list.empty()) {
				for(it = list.begin(); it != list.end(); ++it) {
					Player *spectator = dynamic_cast<Player*>(*it);
					if(spectator)
						spectator->onItemUpdateContainer(container,item,slot);
				}
			}
			else{
				//never should be here
				std::cout << "Error: sendUpdateThing" << std::endl;

			}

		}
		else //inventory
		{
			player->sendInventory(pos.y);
		}
	}
	else //ground
	{
		if(!thing)
			return;

		SpectatorVec list;
		SpectatorVec::iterator it;

		getSpectators(Range(pos,true), list);

		//players
		for(it = list.begin(); it != list.end(); ++it) {
			if(dynamic_cast<Player*>(*it)) {
				(*it)->onThingTransform(thing,stackpos);
			}
		}

		//none-players
		for(it = list.begin(); it != list.end(); ++it) {
			if(!dynamic_cast<Player*>(*it)) {
				(*it)->onThingTransform(thing,stackpos);
			}
		}
	}
}

void Game::addThing(Player* player,const Position &pos,Thing* thing)
{
	if(!thing)
		return;
	Item *item = dynamic_cast<Item*>(thing);

	if(pos.x == 0xFFFF) {
		if(!player || !item)
			return;

		if(pos.y & 0x40) { //container
			unsigned char containerid = pos.y & 0x0F;
			Container* container = player->getContainer(containerid);
			if(!container)
				return;

			container->addItem(item);
			sendAddThing(player,pos,thing);
		}
		else //inventory
		{
			player->addItemInventory(item,pos.y,true);
			sendAddThing(player,pos,thing);
		}
	}
	else //ground
	{
		if(!thing)
			return;

		Tile *tile = map->getTile(pos);
		if(tile){
			thing->pos = pos;
			if(item && item->isSplash()){
				if(tile->splash){
					int oldstackpos = tile->getThingStackPos(tile->splash);
					Item *oldsplash = tile->splash;

					oldsplash->isRemoved = true;
					FreeThing(oldsplash);

					tile->splash = item;

					sendUpdateThing(NULL, pos, item, oldstackpos);
				}
				else{
					tile->splash = item;
					sendAddThing(NULL,pos,tile->splash);
				}
			}
			else if(item && item->isGroundTile()){
				tile->ground = item;

				SpectatorVec list;
				SpectatorVec::iterator it;

				getSpectators(Range(thing->pos, true), list);

				//players
				for(it = list.begin(); it != list.end(); ++it) {
					if(dynamic_cast<Player*>(*it)) {
						(*it)->onTileUpdated(pos);
					}
				}

				//none-players
				for(it = list.begin(); it != list.end(); ++it) {
					if(!dynamic_cast<Player*>(*it)) {
						(*it)->onTileUpdated(pos);
					}
				}

			}
			else if(item && item->isStackable()){
				Item *topitem = tile->getTopDownItem();
				if(topitem && topitem->getID() == item->getID() &&
				  topitem->getItemCountOrSubtype() + item->getItemCountOrSubtype() <= 100){
					topitem->setItemCountOrSubtype(topitem->getItemCountOrSubtype() + item->getItemCountOrSubtype());
					int stackpos = tile->getThingStackPos(topitem);
					sendUpdateThing(NULL,topitem->pos,topitem,stackpos);
					item->pos.x = 0xFFFF;
					FreeThing(item);
				}
				else{
					tile->addThing(thing);
					sendAddThing(player,pos,thing);
				}
			}
			else{
				tile->addThing(thing);
				sendAddThing(player,pos,thing);
			}
		}
	}
}

bool Game::removeThing(Player* player,const Position &pos,Thing* thing,  bool setRemoved /*= true*/)
{
	if(!thing)
		return false;
	Item *item = dynamic_cast<Item*>(thing);

	if(pos.x == 0xFFFF) {
		if(!player || !item)
			return false;

		if(pos.y & 0x40) { //container
			unsigned char containerid = pos.y & 0x0F;
			Container* container = player->getContainer(containerid);
			if(!container)
				return false;

			sendRemoveThing(player,pos,thing,0,true);
			if(!container->removeItem(item))
				return false;

			if(player && player->isHoldingContainer(container)) {
				player->updateInventoryWeigth();
				player->sendStats();
			}
		}
		else //inventory
		{

			if(!player->removeItemInventory(pos.y))
				return false;
			player->onThingRemove(thing);

		}
		if(setRemoved)
			item->isRemoved = true;
		return true;
	}
	else //ground
	{

		Tile *tile = map->getTile(pos);
		if(tile){
			unsigned char stackpos = tile->getThingStackPos(thing);
			if(!tile->removeThing(thing))
				return false;
			sendRemoveThing(NULL,pos,thing,stackpos,true);
		}
		else{
			return false;
		}
		if(item && setRemoved){
			item->isRemoved = true;
		}
		return true;
	}
}

Position Game::getThingMapPos(Player *player, const Position &pos)
{
	if(pos.x == 0xFFFF){
		Position dummyPos(0,0,0);
		if(!player)
			return dummyPos;
		if(pos.y & 0x40) { //from container
			unsigned char containerid = pos.y & 0x0F;
			const Container* container = player->getContainer(containerid);
			if(!container){
				return dummyPos;
			}
			while(container->getParent() != NULL) {
				container = container->getParent();
			}
			if(container->pos.x == 0xFFFF)
				return player->pos;
			else
				return container->pos;
		}
		else //from inventory
		{
			return player->pos;
		}
	}
	else{
		return pos;
	}
}

Thing* Game::getThing(const Position &pos,unsigned char stack, Player* player /*=NULL*/)
{
	if(pos.x == 0xFFFF) {
		if(!player)
			return NULL;
		if(pos.y & 0x40) { //from container
			unsigned char containerid = pos.y & 0x0F;
			Container* container = player->getContainer(containerid);
			if(!container)
				return NULL;

			return container->getItem(pos.z);
		}
		else //from inventory
		{
			return player->getItem(pos.y);
		}
	}
	else //from ground
	{

		Tile *t = map->getTile(pos);
		if(!t)
			return NULL;

		return t->getThingByStackPos(stack);
	}
}

bool Game::loadNpcs()
{
	xmlDocPtr doc;
	doc = xmlParseFile((g_config.DATA_DIR + "world/npc.xml").c_str());
	if (!doc)
		return false;

	xmlNodePtr root, npcNode;
	root = xmlDocGetRootElement(doc);

	if (xmlStrcmp(root->name, (const xmlChar*)"npclist"))
	{
		xmlFreeDoc(doc);
		return false;
	}

	npcNode = root->children;
	while (npcNode)
	{
		if (strcmp((const char*) npcNode->name, "npc") == 0)
		{
			std::string name = (const char*)xmlGetProp(npcNode, (const xmlChar *) "name");
			int x = atoi((const char*) xmlGetProp(npcNode, (const xmlChar*) "x"));
			int y = atoi((const char*) xmlGetProp(npcNode, (const xmlChar*) "y"));
			int z = atoi((const char*) xmlGetProp(npcNode, (const xmlChar*) "z"));

			Npc* mynpc = new Npc(name, this);

			if (mynpc->isLoaded())
			{
				mynpc->pos = Position(x, y, z);

				if (!placeCreature(mynpc->pos, mynpc))
				{
					std::cout << "Could not place " << name << "!" << std::endl;
					xmlFreeDoc(doc);
					return false;
				}

				const char* tmp = (const char*)xmlGetProp(npcNode, (const xmlChar*) "dir");
				if (tmp)
					mynpc->setDirection((Direction)atoi(tmp));
			}
		}
		npcNode = npcNode->next;
	}

	xmlFreeDoc(doc);
	return true;
}

static std::string xmlAttrEscape(const std::string& value)
{
	std::string out;
	out.reserve(value.size());
	for (size_t i = 0; i < value.size(); ++i) {
		const char c = value[i];
		switch (c) {
			case '&': out += "&amp;"; break;
			case '"': out += "&quot;"; break;
			case '<': out += "&lt;"; break;
			case '>': out += "&gt;"; break;
			default: out += c; break;
		}
	}
	return out;
}

void Game::writeOnlineList()
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::writeOnlineList()");

	const std::string file = g_config.DATA_DIR + "online.xml";
	std::ofstream out(file.c_str());
	if (!out)
		return;

	out << "<?xml version=\"1.0\"?>\n<online>\n";
	for (AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it)
	{
		Player* player = it->second;
		if (!player || player->access > 0)
			continue;

		out << "<player name=\"" << xmlAttrEscape(player->getName())
		    << "\" level=\"" << player->getLevel()
		    << "\" voc=\"" << (int)player->getVocation()
		    << "\" exp=\"" << player->getExperience()
		    << "\"/>\n";
	}
	out << "</online>\n";
}

// Set from SIGTERM/SIGINT (otserv.cpp). Polled by checkSaveRequest on game thread.
volatile sig_atomic_t g_yurotsWantShutdown = 0;
static bool g_delayedServerSavePending = false;

static void broadcastServerSaveRed(const char* message)
{
	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin();
	    it != Player::listPlayer.list.end(); ++it)
	{
		Player* player = (*it).second;
		// Default red console line (same as autosave).
		player->sendTextMessage(MSG_RED_TEXT, message);
		// GM-style red broadcast ("Server: ...") so it is hard to miss.
		player->sendServerBroadcast(message);
	}
}

static void writeServerSaveOk(const char* content)
{
	const std::string saveOk = g_config.DATA_DIR + ".server-save-ok";
	FILE* ok = fopen(saveOk.c_str(), "w");
	if(ok) {
		fputs(content, ok);
		fclose(ok);
	}
}

void Game::serverSave()
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::serverSave()");
	std::cout << ":: server save... ";
	timer();

	AutoList<Player>::listiterator it = Player::listPlayer.list.begin();
	while (it != Player::listPlayer.list.end())
	{
		IOPlayer::instance()->savePlayer(it->second);
		++it;
	}

	Guilds::Save();
	Houses::Save(this);
	loginQueue.save();
	writeOnlineList();
	std::cout << "ok (" << timer() << "s)" << std::endl;
}

void Game::autoServerSave()
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::autoServerSave()");

	broadcastServerSaveRed("Server save in progress.");

	serverSave();
	addEvent(makeTask(g_config.getGlobalNumber("autosave", 1)*60000, std::mem_fun(&Game::autoServerSave)));
}

void Game::scheduledServerSave()
{
	g_delayedServerSavePending = false;
	broadcastServerSaveRed("Server save in progress.");
	std::cout << ":: scheduled server save (after 5 min warning)" << std::endl;
	serverSave();
	writeServerSaveOk("ok\n");
}

void Game::checkSaveRequest()
{
	// No outer gameLock: serverSave() takes it. Nested lock would deadlock.
	const std::string dataDir = g_config.DATA_DIR;
	const std::string requestSave = dataDir + ".request-server-save";
	const std::string requestSaveNow = dataDir + ".request-server-save-now";
	const std::string requestShutdown = dataDir + ".request-shutdown";

	bool wantShutdown = (g_yurotsWantShutdown != 0);
	if(!wantShutdown) {
		FILE* rf = fopen(requestShutdown.c_str(), "r");
		if(rf) {
			fclose(rf);
			wantShutdown = true;
			unlink(requestShutdown.c_str());
		}
	}

	// Immediate save (scripts/deploy with --now). No 5-minute delay.
	FILE* sn = fopen(requestSaveNow.c_str(), "r");
	if(sn) {
		fclose(sn);
		unlink(requestSaveNow.c_str());
		broadcastServerSaveRed("Server save in progress.");
		serverSave();
		writeServerSaveOk("ok\n");
	}

	// Delayed save: red warning now, actual save in 5 minutes.
	FILE* sf = fopen(requestSave.c_str(), "r");
	if(sf) {
		fclose(sf);
		unlink(requestSave.c_str());
		if(!g_delayedServerSavePending) {
			g_delayedServerSavePending = true;
			broadcastServerSaveRed("Server save in 5 minutes. Please finish what you are doing!");
			std::cout << ":: server save announced; running in 5 minutes" << std::endl;
			addEvent(makeTask(5 * 60 * 1000, std::mem_fun(&Game::scheduledServerSave)));
		}
		else {
			std::cout << ":: server save already pending; ignoring duplicate request" << std::endl;
		}
	}

	if(wantShutdown) {
		std::cout << ":: graceful shutdown (SIGTERM/request): saving players..." << std::endl;
		g_yurotsWantShutdown = 0;
		g_delayedServerSavePending = false;
		setGameState(GAME_STATE_CLOSED);
		while(!Player::listPlayer.list.empty())
			Player::listPlayer.list.begin()->second->kickPlayer();
		serverSave();
		writeServerSaveOk("shutdown\n");
		std::cout << ":: graceful shutdown complete" << std::endl;
		OTSYS_SLEEP(500);
		exit(0);
	}

	addEvent(makeTask(2000, std::mem_fun(&Game::checkSaveRequest)));
}

void Game::vipLogin(Player* player)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::vipLogin()");
	std::string vipname = player->getName();

	for(AutoList<Creature>::listiterator cit = listCreature.list.begin(); cit != listCreature.list.end(); ++cit)
	{
		Player* player = dynamic_cast<Player*>((*cit).second);
		if (player)
			player->sendVipLogin(vipname);
	}
}

void Game::vipLogout(std::string vipname)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::vipLogout()");

	for(AutoList<Creature>::listiterator cit = listCreature.list.begin(); cit != listCreature.list.end(); ++cit)
	{
		Player* player = dynamic_cast<Player*>((*cit).second);
		if (player)
			player->sendVipLogout(vipname);
	}
}

bool Game::isPlayer(std::string name)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::isPlayer()");
	extern xmlMutexPtr xmlmutex;

	std::string datadir = g_config.getGlobalString("datadir");
	std::string filenamecheck = IOPlayer::playerFilePath(datadir, name);

	xmlDocPtr doc;
	xmlMutexLock(xmlmutex);
	doc = xmlParseFile(filenamecheck.c_str());

	if (doc)
	{
		xmlMutexUnlock(xmlmutex);
		xmlFreeDoc(doc);
		return true;
	}
	else
	{
		xmlMutexUnlock(xmlmutex);
		xmlFreeDoc(doc);
		return false;
	}
}

void Game::checkSpell(Player* player, SpeakClasses& type, std::string text)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::checkSpell()");

	if (player->isRookie())
	{
		return;
	}
	else if (text == "aleta gom")		// edit owner
	{
		Tile* tile = getTile(player->pos);
		House* house = tile? tile->getHouse() : NULL;

		if (house && house->getPlayerRights(player->getName()) == HOUSE_OWNER)
		{
			player->sendHouseWindow(house, player->pos, HOUSE_OWNER);
		}
		else
		{
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
		}
	}
	else if (text == "aleta grav")		// edit door owners
	{
		bool last = false;
		for (int x = player->pos.x-1; x <= player->pos.x+1 && !last; x++)
		{
			for(int y = player->pos.y-1; y <= player->pos.y+1 && !last; y++)
			{
				Position doorPos(x, y, player->pos.z);
				Tile* tile = getTile(doorPos);
				House* house = tile? tile->getHouse() : NULL;

				if (house && house->getPlayerRights(doorPos, player->getName()) == HOUSE_OWNER)
				{
					Item *item = dynamic_cast<Item*>(tile->getThingByStackPos(tile->getThingCount()-1));
					if (item && Item::items[item->getID()].isDoor)
					{
						player->sendHouseWindow(house, doorPos, HOUSE_DOOROWNER);
						last = true;
					}
				}
			}
		}
	}
	else if (text == "aleta sio")		// edit guests
	{
		Tile* tile = getTile(player->pos);
		House* house = tile? tile->getHouse() : NULL;

		if (house && house->getPlayerRights(player->getName()) >= HOUSE_SUBOWNER)
		{
			player->sendHouseWindow(house, player->pos, HOUSE_GUEST);
		}
		else
		{
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
		}
	}
	else if (text == "aleta som")		// edit subowners
	{
		Tile* tile = getTile(player->pos);
		House* house = tile? tile->getHouse() : NULL;

		if (house && house->getPlayerRights(player->getName()) == HOUSE_OWNER)
		{
			player->sendHouseWindow(house, player->pos, HOUSE_SUBOWNER);
		}
		else
		{
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
		}
	}
	else if (text == "alana sio")	// kick me
	{
		Tile* tile = getTile(player->pos);
		House* house = tile? tile->getHouse() : NULL;

		if (house)
		{
			teleport(player, house->getFrontDoor());
			player->sendMagicEffect(player->pos, NM_ME_ENERGY_AREA);
		}
		else
		{
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "You are not in a house.");
		}
	}
	else if (text.substr(0, 11) == "alana sio \"")	// kick someone
	{
		Creature* c = getCreatureByName(text.substr(11).c_str());
		Player *target = c? dynamic_cast<Player*>(c) : NULL;

		if (target)
		{
			Tile* tile = getTile(player->pos);
			Tile* targetTile = getTile(target->pos);
			House* house = tile? tile->getHouse() : NULL;
			House* targetHouse = targetTile? targetTile->getHouse() : NULL;

			if (house && targetHouse && house == targetHouse &&
				house->getPlayerRights(player->getName()) >= HOUSE_SUBOWNER)
			{
				Position pos = house->getFrontDoor();
				if (pos.x != 0xFFFF && pos.y != 0xFFFF && pos.z != 0xFF)
				{
					teleport(target, pos);
					player->sendMagicEffect(target->pos, NM_ME_ENERGY_AREA);
				}
				else
				{
					player->sendMagicEffect(player->pos, NM_ME_PUFF);
					player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
				}
			}
			else
				player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
		}
		else
		{
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "This player does not exist.");
		}
	}

	else if (text.substr(0, 11) == "utevo res \"" &&
		(!g_config.LEARN_SPELLS || player->knowsSpell("utevo res")))
	{
		const bool gm = player->access >= g_config.ACCESS_PROTECT;   // GM: cualquier vocacion y sin mana
		if (gm || player->vocation == VOCATION_DRUID || player->vocation == VOCATION_SORCERER ||
			(g_config.SUMMONS_ALL_VOC && player->vocation != VOCATION_NONE))
		{
			std::string name = text.substr(11);
			int64_t reqMana = Summons::getRequiredMana(name);
			Tile* tile = getTile(player->pos);

			if (!tile)
			{
				player->sendMagicEffect(player->pos, NM_ME_PUFF);
				player->sendCancel("Sorry, not possible.");
			}
			else if (reqMana < 0)
			{
				player->sendMagicEffect(player->pos, NM_ME_PUFF);
				player->sendCancel("You cannot summon this creature.");
			}
			else if (tile->isPz())
			{
				player->sendMagicEffect(player->pos, NM_ME_PUFF);
				player->sendCancel("You cannot summon creatures in protection zone.");
			}
			else if (tile->isPvpArena())
			{
				player->sendMagicEffect(player->pos, NM_ME_PUFF);
				player->sendCancel("You cannot summon creatures on arena.");
			}
			else if (player->getSummonCount() >= g_config.MAX_SUMMONS)
			{
				player->sendMagicEffect(player->pos, NM_ME_PUFF);
				player->sendCancel("You cannot have more summons.");
			}
			else if (!gm && player->getMana() < reqMana)
			{
				player->sendMagicEffect(player->pos, NM_ME_PUFF);
				player->sendCancel("Not enough mana.");
			}
			else if (!placeSummon(player, name))
			{
				player->sendMagicEffect(player->pos, NM_ME_PUFF);
				player->sendCancel("Not enough room");
			}
			else if (!gm)
			{
				player->mana -= reqMana;
				player->addManaSpent(reqMana);
			}
		}
	}
	else if (text.substr(0,7) == "exiva \"" &&
		(!g_config.LEARN_SPELLS || player->knowsSpell("exiva")))
	{
		std::string name = text.substr(7);
		Creature *c = getCreatureByName(name);
		if (dynamic_cast<Player*>(c))
		{
			if(player->access >= g_config.ACCESS_PROTECT)
				;   // GM: sin mana
			else if(player->mana >= 20)
			{
				player->mana -= 20;
				player->addManaSpent(20);
			}
			else
			{
				player->sendMagicEffect(player->pos, NM_ME_PUFF);
				player->sendTextMessage(MSG_SMALLINFO, "Not enough mana.");
				return;
			}

			int x = c->pos.x - player->pos.x;
			int y = c->pos.y - player->pos.y;
			int z = c->pos.z - player->pos.z;
			std::stringstream position;
			position << name;

			if((x > 48 && y > 24) || (x > 24 && y > 48) || (x > 36 && y > 36))
				position << " is far to the south-east.";
			else if((x > 48 && y < -24) || (x > 24 && y < -48) || (x > 36 && y < -36))
				position << " is far to the north-east.";
			else if((x < -48 && y > 24) || (x < -24 && y > 48) || (x < -36 && y > 36))
				position << " is far to the south-west.";
			else if((x < -48 && y < -24) || (x < -24 && y < -48) || (x < -36 && y < -36))
				position << " is far to the north-west.";

			else if((x > 6 && y > 12 && z > 0) || (x > 12 && y > 6 && z > 0) || (x > 9 && y > 9 && z > 0))
				position << " is on a lower lvl to the south-east.";
			else if((x > 6 && y < -12 && z > 0) || (x > 12 && y < -6 && z > 0) || (x > 9 && y < -9 && z > 0))
				position << " is on a lower lvl to the north-east.";
			else if((x < -6 && y > 12 && z > 0) || (x < -12 && y > 6 && z > 0) || (x < -9 && y > 9 && z > 0))
				position << " is on a lower lvl to the south-west.";
			else if((x < -6 && y < -12 && z > 0) || (x < -12 && y < -6 && z > 0) || (x < -9 && y < -9 && z > 0))
				position << " is on a lower lvl to the north-west.";

			else if((x > 6 && y > 12 && z < 0) || (x > 12 && y > 6 && z < 0) || (x > 9 && y > 9 && z < 0))
				position << " is on a higher lvl to the south-east.";
			else if((x > 6 && y < -12 && z < 0) || (x > 12 && y < -6 && z < 0) || (x > 9 && y < -9 && z < 0))
				position << " is on a higher lvl to the north-east.";
			else if((x < -6 && y > 12 && z < 0) || (x < -12 && y > 6 && z < 0) || (x < -9 && y > 9 && z < 0))
				position << " is on a higher lvl to the south-west.";
			else if((x < -6 && y < -12 && z < 0) || (x < -12 && y < -6 && z < 0) || (x < -9 && y < -9 && z < 0))
				position << " is on a higher lvl to the north-west.";

			else if((x > 6 && y > 12 && z == 0) || (x > 12 && y > 6 && z == 0) || (x > 9 && y > 9 && z == 0))
				position << " is to the south-east.";
			else if((x > 6 && y < -12 && z == 0) || (x > 12 && y < -6 && z == 0) || (x > 9 && y < -9 && z == 0))
				position << " is to the north-east.";
			else if((x < -6 && y > 12 && z == 0) || (x < -12 && y > 6 && z == 0) || (x < -9 && y > 9 && z == 0))
				position << " is to the south-west.";
			else if((x < -6 && y < -12 && z == 0) || (x < -12 && y < -6 && z == 0) || (x < -9 && y < -9 && z == 0))
				position << " is to the north-west.";

			else if(x > 36)
				position << " is far to the east.";
			else if(x < -36)
				position << " is far to the west.";
			else if(y > 36)
				position << " is far to the south.";
			else if(y < -36)
				position << " is far to the north.";

			else if(x > 3 && z < 0)
				position << " is on a higher lvl to the east.";
			else if(x < -3 && z < 0)
				position << " is on a higher lvl to the west.";
			else if(y > 3 && z < 0)
				position << " is on a higher lvl to the south.";
			else if(y < -3 && z < 0)
				position << " is on a higher lvl to the north.";

			else if(x > 3 && z > 0)
				position << " is on a lower lvl to the east.";
			else if(x < -3 && z > 0)
				position << " is on a lower lvl to the west.";
			else if(y > 3 && z > 0)
				position << " is on a lower lvl to the south.";
			else if(y < -3 && z > 0)
				position << " is on a lower lvl to the north.";

			else if(x > 3 && z == 0)
				position << " is to the east.";
			else if(x < -3 && z == 0)
				position << " is to the west.";
			else if(y > 3 && z == 0)
				position << " is to the south.";
			else if(y < -3 && z == 0)
				position << " is to the north.";

			else if(x < 4 && y < 4 && z > 0)
				position << " is below you.";
			else if(x < 4 && y < 4 && z < 0)
				position << " is above you.";
			else
				position << " is just beside you.";

			player->sendTextMessage(MSG_INFO, position.str().c_str());
			player->sendMagicEffect(player->pos, NM_ME_MAGIC_ENERGIE);
		}
		else
			player->sendTextMessage(MSG_SMALLINFO, "This player is not online.");
	}

	else if (text == "exani tera" &&
		(!g_config.LEARN_SPELLS || player->knowsSpell("exani tera")))
	{
		const int REQ_MANA = 20;
		Tile* tile = getTile(player->pos);

		if (!(tile && tile->ground && (tile->ground->getID() == ITEM_ROPE_SPOT1 || tile->ground->getID() == ITEM_ROPE_SPOT2)))
		{
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "Sorry, not possible.");
		}
		else if (player->access < g_config.ACCESS_PROTECT && player->mana < REQ_MANA)
		{
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "Not enough mana.");
		}
		else if (player->maglevel < 0)
		{
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "You don't have the required magic level.");
		}
		else if (PlayerExhaust::isExhausted(player) && player->access < g_config.ACCESS_PROTECT)
		{
			player->sendMagicEffect(player->pos, NM_ME_PUFF);
			player->sendTextMessage(MSG_SMALLINFO, "You are exhausted.");
		}
		else
		{
			teleport(player, Position(player->pos.x, player->pos.y+1, player->pos.z-1));
			player->sendMagicEffect(player->pos, NM_ME_ENERGY_AREA);

			if (player->access < g_config.ACCESS_PROTECT)
			{
				player->mana -= REQ_MANA;
				player->addManaSpent(REQ_MANA);
				PlayerExhaust::set(player, g_config.EXHAUSTED_HEAL);  // support, como haste
			}
		}
	}
}

bool Game::placeSummon(Player* p, const std::string& name)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::placeSummon()");
	Monster* monster = Monster::createMonster(name, this);

	if(!monster)
		return false;

	Position pos = p->pos;
	switch (p->direction)
	{
		case NORTH: pos.y--; break;
		case SOUTH: pos.y++; break;
		case EAST: pos.x++; break;
		case WEST: pos.x--; break;
	}

	Tile* tile = getTile(pos);
	if (!tile || tile->isPz() || tile->isPvpArena() || !placeCreature(pos, monster))
	{
		delete monster;
		return false;
	}
	else
	{
		p->addSummon(monster);
		return true;
	}
}

enum RageVariantStage {
	RAGE_VARIANT_NONE = 0,
	RAGE_VARIANT_ANGRY,
	RAGE_VARIANT_FURIOUS,
	RAGE_VARIANT_ENRAGED
};

static bool isRageMonsterName(const std::string& name)
{
	return (name.size() >= 6 && name.compare(0, 6, "Angry ") == 0) ||
		(name.size() >= 8 && name.compare(0, 8, "Furious ") == 0) ||
		(name.size() >= 9 && name.compare(0, 9, "Enraged ") == 0);
}

static RageVariantStage getRageVariantStage(const std::string& name)
{
	if(name.size() >= 9 && name.compare(0, 9, "Enraged ") == 0) {
		return RAGE_VARIANT_ENRAGED;
	}
	if(name.size() >= 8 && name.compare(0, 8, "Furious ") == 0) {
		return RAGE_VARIANT_FURIOUS;
	}
	if(name.size() >= 6 && name.compare(0, 6, "Angry ") == 0) {
		return RAGE_VARIANT_ANGRY;
	}
	return RAGE_VARIANT_NONE;
}

static bool hasRageVariant(const std::string& prefix, const std::string& slainName)
{
	return g_monsters.getIdByName(prefix + slainName) != 0;
}

static std::string chooseRageVariantName(const std::string& slainName)
{
	// Roll exclusivo (sobre 1000):
	// 1-3    => Enraged (0.3%)
	// 4-13   => Furious (1%)
	// 14-53  => Angry (4%)
	// Total rage: 5.3% (antes: 13% ‚Äî 1% / 2% / 10%)
	const int roll = random_range(1, 1000);

	if(roll <= 3) {
		if(hasRageVariant("Enraged ", slainName)) {
			return "Enraged " + slainName;
		}
		if(hasRageVariant("Furious ", slainName)) {
			return "Furious " + slainName;
		}
		if(hasRageVariant("Angry ", slainName)) {
			return "Angry " + slainName;
		}
		return "";
	}

	if(roll <= 13) {
		if(hasRageVariant("Furious ", slainName)) {
			return "Furious " + slainName;
		}
		if(hasRageVariant("Angry ", slainName)) {
			return "Angry " + slainName;
		}
		return "";
	}

	if(roll <= 53 && hasRageVariant("Angry ", slainName)) {
		return "Angry " + slainName;
	}

	return "";
}

static void sendRageSpawnEffects(Player* spectator, const Position& spawnPos, RageVariantStage stage)
{
	switch(stage) {
		case RAGE_VARIANT_ENRAGED:
			spectator->sendMagicEffect(spawnPos, NM_ME_EXPLOSION_DAMAGE);
			spectator->sendMagicEffect(spawnPos, NM_ME_ENERGY_AREA);
			spectator->sendMagicEffect(spawnPos, NM_ME_SOUND_PURPLE);
			break;
		case RAGE_VARIANT_FURIOUS:
			spectator->sendMagicEffect(spawnPos, NM_ME_EXPLOSION_AREA);
			spectator->sendMagicEffect(spawnPos, NM_ME_FIRE_AREA);
			spectator->sendMagicEffect(spawnPos, NM_ME_SOUND_YELLOW);
			break;
		case RAGE_VARIANT_ANGRY:
			spectator->sendMagicEffect(spawnPos, NM_ME_MORT_AREA);
			spectator->sendMagicEffect(spawnPos, NM_ME_SOUND_RED);
			spectator->sendMagicEffect(spawnPos, NM_ME_HIT_AREA);
			break;
		default:
			break;
	}
}

static const char* getRageSpawnYell(RageVariantStage stage)
{
	switch(stage) {
		case RAGE_VARIANT_ENRAGED:
			return "MI FURIA NO TIENE LIMITE!";
		case RAGE_VARIANT_FURIOUS:
			return "RAAAH! AHORA SI ESTOY FURIOSO!";
		case RAGE_VARIANT_ANGRY:
			return "GRAAAH! VOLVI MAS ENOJADO!";
		default:
			return "GRAAAH!";
	}
}

bool Game::trySpawnRageMonster(const Monster* slainMonster, const Position& deathPos)
{
	if(!slainMonster) {
		return false;
	}

	const std::string& slainName = slainMonster->getName();
	if(isRageMonsterName(slainName)) {
		return false;
	}

	const std::string rageMonsterName = chooseRageVariantName(slainName);
	if(rageMonsterName.empty()) {
		return false;
	}

	Monster* monster = Monster::createMonster(rageMonsterName, this);
	if(!monster) {
		return false;
	}

	const RageVariantStage stage = getRageVariantStage(rageMonsterName);

	Position spawnPos = deathPos;
	Tile* tile = getTile(spawnPos);
	if(!tile || tile->isPz() || tile->isPvpArena()) {
		delete monster;
		return false;
	}

	SpectatorVec spectators;
	getSpectators(Range(spawnPos), spectators);
	for(SpectatorVec::iterator it = spectators.begin(); it != spectators.end(); ++it) {
		Player* spectator = dynamic_cast<Player*>(*it);
		if(!spectator) {
			continue;
		}
		sendRageSpawnEffects(spectator, spawnPos, stage);
	}

	if(!placeCreature(spawnPos, monster)) {
		delete monster;
		return false;
	}

	creatureMonsterYell(monster, getRageSpawnYell(stage));
	return true;
}

void Game::creatureBroadcastTileUpdated(const Position& pos)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureBroadcastTileUpdated()");
	SpectatorVec list;
	SpectatorVec::iterator it;
	getSpectators(Range(pos, true), list);

	//players
	for(it = list.begin(); it != list.end(); ++it) {
		if(dynamic_cast<Player*>(*it)) {
			(*it)->onTileUpdated(pos);
		}
	}

	//none-players
	for(it = list.begin(); it != list.end(); ++it) {
		if(!dynamic_cast<Player*>(*it)) {
			(*it)->onTileUpdated(pos);
		}
	}
}

void Game::Skull(Player* player)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::Skull()");
	if (player)
	{
		SpectatorVec list;
		SpectatorVec::iterator it;
		getSpectators(Range(player->pos, true), list);

		for(it = list.begin(); it != list.end(); ++it)
		{
			Player* spectator = dynamic_cast<Player*>(*it);
			if(spectator)
				spectator->onSkull(player);
		}
	}
}

void Game::onPvP(Creature* creature, Creature* attacked, bool murder)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::onPvP()");
	if (creature && creature->getMaster())
		creature = creature->getMaster();	// pk-ing with summons fix

	Player* player = dynamic_cast<Player*>(creature);
	Player* attackedPlayer = dynamic_cast<Player*>(attacked);

	if (player == attackedPlayer)
		return;
	if(!player || !attackedPlayer)
		return;
	if (player && player->access >= g_config.ACCESS_PROTECT || attackedPlayer && attackedPlayer->access >= g_config.ACCESS_PROTECT)
		return;
	if (player->party != 0 && attackedPlayer->party != 0 && player->party == attackedPlayer->party)
		return;

	player->pzLocked = true;

	if (!murder)
	{
		attackedPlayer->addYellowSkull(player, g_config.HIT_TIME);

		if (attackedPlayer->skullType == SKULL_NONE)
		{
			if (player->skullType == SKULL_NONE)
			{
				player->skullType = SKULL_WHITE;
				player->skullTicks = g_config.HIT_TIME;
				player->inFightTicks = g_config.HIT_TIME;
				Skull(player);
			}
		}
	}
	else	// attacked died
	{
		player->inFightTicks = g_config.WHITE_TIME;

		if (attackedPlayer->skullType == SKULL_NONE && !player->hasYellowSkull(attackedPlayer))
		{
			player->skullKills++;
			std::string justice(std::string("Warning! The murder of ") + attackedPlayer->getName() + " was not justified!");
			player->sendTextMessage(MSG_RED_INFO, justice.c_str());

			if (player->skullKills >= g_config.BAN_UNJUST)
			{
				player->banned = true;
			}
			else if (player->skullType == SKULL_PINK)
			{
				// la Pink la pone y la saca un GM: una muerte injusta suma el frag pero no la cambia
			}
			else if (player->skullKills >= g_config.RED_UNJUST)
			{
				player->skullType = SKULL_RED;
				player->skullTicks = g_config.RED_TIME;
				Skull(player);
			}
			else
			{
				player->skullType = SKULL_WHITE;
				player->skullTicks = g_config.WHITE_TIME;
				Skull(player);
			}
		}
	}
}

void Game::LeaveParty(Player *player)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::LeaveParty()");
	int members = 0;
	std::stringstream bericht1;
	bericht1 << player->getName() << " has left the party";
	unsigned long oldParty = player->party;

	if(player->getID() == oldParty)
	{
		disbandParty(oldParty);
		return;
	}
	player->party = 0;
	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it)
	{
		if((*it).second->party == oldParty)
		{
			members++;
			if((*it).second->getID() != player->getID())
				(*it).second->sendTextMessage(MSG_INFO, bericht1.str().c_str());
			(*it).second->onPartyIcons(player, 0, false, true);
			player->onPartyIcons((*it).second, 0, false, true);
		}
	}
	if(members <= 1)
	{
		disbandParty(oldParty);
		return;
	}
	player->sendTextMessage(MSG_INFO, "You have left the party.");
}

void Game::disbandParty(unsigned long partyID)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::disbandParty()");

	for(AutoList<Player>::listiterator cit = Player::listPlayer.list.begin(); cit != Player::listPlayer.list.end(); ++cit)
	{
		if((*cit).second->party == partyID)
		{
			(*cit).second->party = 0;
			for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it)
			{
				(*cit).second->onPartyIcons((*it).second, 0, false, true);
				(*cit).second->onSkull((*it).second);
			}
			(*cit).second->sendTextMessage(MSG_INFO, "Your party has been disbanded.");
		}
	}
}

class MagicEffectAreaNoExhaustionClass: public MagicEffectAreaClass {
public:
	bool causeExhaustion(bool hasTarget) const { return false; }
};

void Game::burstArrow(Creature* c, const Position& pos)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::burstArrow()");
	std::vector<unsigned char> col;
	MagicEffectAreaNoExhaustionClass runeAreaSpell;

	runeAreaSpell.attackType = ATTACK_PHYSICAL;
	runeAreaSpell.animationEffect = NM_ANI_BURSTARROW;
	runeAreaSpell.hitEffect = NM_ME_EXPLOSION_DAMAGE;
	runeAreaSpell.areaEffect = NM_ME_EXPLOSION_AREA;
	runeAreaSpell.animationColor = 198; //DAMAGE_FIRE;
	runeAreaSpell.drawblood = true;
	runeAreaSpell.offensive = true;

	/* Area of Spell */
	col.push_back(1);
	col.push_back(1);
	col.push_back(1);
	runeAreaSpell.areaVec.push_back(col);
	col.clear();
	col.push_back(1);
	col.push_back(1);
	col.push_back(1);
	runeAreaSpell.areaVec.push_back(col);
	col.clear();
	col.push_back(1);
	col.push_back(1);
	col.push_back(1);
	runeAreaSpell.areaVec.push_back(col);

	/* hard no ? */
	runeAreaSpell.direction = 1;
	double burstBase = (c->level * g_config.BURST_DMG_LVL) + (c->maglevel * g_config.BURST_DMG_MLVL);
	const Player* burstPlayer = dynamic_cast<const Player*>(c);
	if(burstPlayer && (burstPlayer->vocation == VOCATION_SORCERER || burstPlayer->vocation == VOCATION_DRUID))
		burstBase *= 0.5;
	runeAreaSpell.minDamage = int(burstBase * g_config.BURST_DMG_LO);
	runeAreaSpell.maxDamage = int(burstBase * g_config.BURST_DMG_HI);
	creatureThrowRune(c, pos, runeAreaSpell);
}

void Game::sheduleShutdown(int minutes)
{
	if (minutes > 0)
		checkShutdown(minutes);
}

void Game::checkShutdown(int minutes)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::checkShutdown()");
	if (minutes == 0)
	{
		setGameState(GAME_STATE_CLOSED);
		while (!Player::listPlayer.list.empty())
			Player::listPlayer.list.begin()->second->kickPlayer();

		serverSave();
		std::cout << ":: shutdown..." << std::endl;

		OTSYS_SLEEP(1000);
		exit(1);
	}
	else
	{
		std::stringstream msg;
		msg << "SERVER SHUTDOWN IN " << minutes << (minutes>1? " MINUTES" : " MINUTE") << std::ends;

		AutoList<Player>::listiterator it = Player::listPlayer.list.begin();
		while (it != Player::listPlayer.list.end())
		{
			(*it).second->sendTextMessage(MSG_RED_INFO, msg.str().c_str());
			++it;
		}

		addEvent(makeTask(60000, boost::bind(&Game::checkShutdown, this, minutes - 1)));
	}
}

void Game::setMaxPlayers(uint32_t newmax)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::setMaxPlayers()");
	max_players = newmax;
	Status::instance()->playersmax = newmax;
}

long Game::cleanMap()
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::cleanMap()");
	return map->clean();
}

void Game::creatureChangeLight(Player* player, int time, unsigned char lightlevel, unsigned char lightcolor)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::creatureChangeLight()");

	player->setLightLevel(lightlevel, lightcolor);
	SpectatorVec list;
	getSpectators(Range(player->pos), list);

	for (SpectatorVec::iterator iter = list.begin(); iter != list.end(); ++iter)
	{
		Player* spectator = dynamic_cast<Player*>(*iter);
		if (spectator)
			 spectator->sendPlayerLightLevel(player);
	}
}

void Game::checkLight(int t)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::checkLight()");
	addEvent(makeTask(10000, boost::bind(&Game::checkLight, this, 10000)));

	light_hour = light_hour + light_hour_delta;
	if(light_hour > 1440)
		light_hour = light_hour - 1440;

	if(std::abs(light_hour - SUNRISE) < 2*light_hour_delta){
		light_state = LIGHT_STATE_SUNRISE;
	}
	else if(std::abs(light_hour - SUNSET) < 2*light_hour_delta){
		light_state = LIGHT_STATE_SUNSET;
	}

	int newlightlevel = lightlevel;
	switch(light_state){
	case LIGHT_STATE_SUNRISE:
		newlightlevel += (LIGHT_LEVEL_DAY - LIGHT_LEVEL_NIGHT)/30;
		break;
	case LIGHT_STATE_SUNSET:
		newlightlevel -= (LIGHT_LEVEL_DAY - LIGHT_LEVEL_NIGHT)/30;
		break;
	}

	if(newlightlevel <= LIGHT_LEVEL_NIGHT){
		lightlevel = LIGHT_LEVEL_NIGHT;
		light_state = LIGHT_STATE_NIGHT;
	}
	else if(newlightlevel >= LIGHT_LEVEL_DAY){
		lightlevel = LIGHT_LEVEL_DAY;
		light_state = LIGHT_STATE_DAY;
	}
	else{
		lightlevel = newlightlevel;
	}
}

unsigned char Game::getLightLevel(){
	return lightlevel;
}

static bool isSorcererOrDruidFamily(playervoc_t vocation)
{
	// Promotion is stored as Player::promoted; master sorcerers and elder druids
	// keep VOCATION_SORCERER/VOCATION_DRUID as their base vocation ids here.
	return vocation == VOCATION_SORCERER || vocation == VOCATION_DRUID;
}

void Game::useWand(Creature *creature, Creature *attackedCreature, int wandid)
{
	OTSYS_THREAD_LOCK_CLASS lockClass(gameLock, "Game::useWand()");

	Player *player = dynamic_cast<Player*>(creature);
	if(!player || !attackedCreature || player->pos.z != attackedCreature->pos.z)
		return;

	int64_t dist, mana = 0;
	bool trainWand = false;
	MagicEffectAreaNoExhaustionClass runeAreaSpell;
	runeAreaSpell.drawblood = true;
	runeAreaSpell.offensive = true;
	runeAreaSpell.direction = 1;

	// GM (access >= accessprotect): todas las wands y rods, sin vocacion, nivel ni mana (como los hechizos).
	const bool gm = player->access >= g_config.ACCESS_PROTECT;
	const bool druid = gm || player->vocation == VOCATION_DRUID;
	const bool sorcerer = gm || player->vocation == VOCATION_SORCERER;
	const bool mage = gm || isSorcererOrDruidFamily(player->vocation);

	if (wandid == ITEM_QUAGMIRE_ROD && druid &&
		(gm || (player->mana >= g_config.MANA_QUAGMIRE && player->getLevel() >= 26)))
	{
		dist = g_config.RANGE_QUAGMIRE;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_POISON;
		runeAreaSpell.animationEffect = NM_ANI_FLYPOISONFIELD;
		runeAreaSpell.hitEffect = NM_ME_POISEN_RINGS;
		runeAreaSpell.areaEffect = NM_ME_POISEN_RINGS;
		runeAreaSpell.animationColor = 0x60;

		runeAreaSpell.minDamage = 40;
		runeAreaSpell.maxDamage = 50;
		mana = g_config.MANA_QUAGMIRE;
	}
	else if (wandid == ITEM_SNAKEBITE_ROD && druid &&
		(gm || (player->mana >= g_config.MANA_SNAKEBITE && player->getLevel() >= 7)))
	{
		dist = g_config.RANGE_SNAKEBITE;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_POISON;
		runeAreaSpell.animationEffect = NM_ANI_FLYPOISONFIELD;
		runeAreaSpell.hitEffect = NM_ME_POISEN_RINGS;
		runeAreaSpell.areaEffect = NM_ME_POISEN_RINGS;
		runeAreaSpell.animationColor = 0x60;

		runeAreaSpell.minDamage = 8;
		runeAreaSpell.maxDamage = 18;
		mana = g_config.MANA_SNAKEBITE;
	}
	else if (wandid == ITEM_TEMPEST_ROD && druid &&
		(gm || (player->mana >= g_config.MANA_TEMPEST && player->getLevel() >= 33)))
	{
		dist = g_config.RANGE_TEMPEST;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_ENERGY;
		runeAreaSpell.animationEffect = NM_ANI_ENERGY;
		runeAreaSpell.hitEffect = NM_ME_ENERGY_DAMAGE;
		runeAreaSpell.areaEffect = NM_ME_ENERGY_AREA;
		runeAreaSpell.animationColor = 0x49;

		runeAreaSpell.minDamage = 60;
		runeAreaSpell.maxDamage = 70;
		mana = g_config.MANA_TEMPEST;
	}
	else if (wandid == ITEM_VOLCANIC_ROD && druid &&
		(gm || (player->mana >= g_config.MANA_VOLCANIC && player->getLevel() >= 19)))
	{
		dist = g_config.RANGE_VOLCANIC;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_FIRE;
		runeAreaSpell.animationEffect = NM_ANI_FIRE;
		runeAreaSpell.hitEffect = NM_ME_FIRE_AREA;
		runeAreaSpell.areaEffect = NM_ME_FIRE_AREA;
		runeAreaSpell.animationColor = 0xC7;

		runeAreaSpell.minDamage = 25;
		runeAreaSpell.maxDamage = 35;
		mana = g_config.MANA_VOLCANIC;
	}
	if (wandid == ITEM_MOONLIGHT_ROD && druid &&
		(gm || (player->mana >= g_config.MANA_MOONLIGHT && player->getLevel() >= 13)))
	{
		dist = g_config.RANGE_MOONLIGHT;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_ENERGY;
		runeAreaSpell.animationEffect = NM_ANI_ENERGY;
		runeAreaSpell.hitEffect = NM_ME_ENERGY_DAMAGE;
		runeAreaSpell.areaEffect = NM_ME_ENERGY_AREA;
		runeAreaSpell.animationColor = 0x47;

		runeAreaSpell.minDamage = 14;
		runeAreaSpell.maxDamage = 24;
		mana = g_config.MANA_MOONLIGHT;
	}
	else if (wandid == ITEM_WAND_OF_INFERNO && sorcerer &&
		(gm || (player->mana >= g_config.MANA_INFERNO && player->getLevel() >= 33)))
	{
		dist = g_config.RANGE_INFERNO;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_FIRE;
		runeAreaSpell.animationEffect = NM_ANI_FIRE;
		runeAreaSpell.hitEffect = NM_ME_FIRE_AREA;
		runeAreaSpell.areaEffect = NM_ME_FIRE_AREA;
		runeAreaSpell.animationColor = 0xC7;

		runeAreaSpell.minDamage = 60;
		runeAreaSpell.maxDamage = 70;
		mana = g_config.MANA_INFERNO;
	}
	else if (wandid == ITEM_WAND_OF_PLAGUE && sorcerer &&
		(gm || (player->mana >= g_config.MANA_PLAGUE && player->getLevel() >= 19)))
	{
		dist = g_config.RANGE_PLAGUE;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_POISON;
		runeAreaSpell.animationEffect = NM_ANI_FLYPOISONFIELD;
		runeAreaSpell.hitEffect = NM_ME_POISEN_RINGS;
		runeAreaSpell.areaEffect = NM_ME_POISEN_RINGS;
		runeAreaSpell.animationColor = 0x60;

		runeAreaSpell.minDamage = 25;
		runeAreaSpell.maxDamage = 35;
		mana = g_config.MANA_PLAGUE;
	}
	else if (wandid == ITEM_WAND_OF_COSMIC_ENERGY && sorcerer &&
		(gm || (player->mana >= g_config.MANA_COSMIC && player->getLevel() >= 26)))
	{
		dist = g_config.RANGE_COSMIC;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_ENERGY;
		runeAreaSpell.animationEffect = NM_ANI_ENERGY;
		runeAreaSpell.hitEffect = NM_ME_ENERGY_DAMAGE;
		runeAreaSpell.areaEffect = NM_ME_ENERGY_AREA;
		runeAreaSpell.animationColor = 0x47;

		runeAreaSpell.minDamage = 40;
		runeAreaSpell.maxDamage = 50;
		mana = g_config.MANA_COSMIC;
	}
	else if (wandid == ITEM_WAND_OF_VORTEX && sorcerer &&
		(gm || (player->mana >= g_config.MANA_VORTEX && player->getLevel() >= 7)))
	{
		dist = g_config.RANGE_VORTEX;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_ENERGY;
		runeAreaSpell.animationEffect = NM_ANI_ENERGY;
		runeAreaSpell.hitEffect = NM_ME_ENERGY_DAMAGE;
		runeAreaSpell.areaEffect = NM_ME_ENERGY_AREA;
		runeAreaSpell.animationColor = 0x47;

		runeAreaSpell.minDamage = 8;
		runeAreaSpell.maxDamage = 18;
		mana = g_config.MANA_VORTEX;
	}
	else if (wandid == ITEM_WAND_OF_DRAGONBREATH && sorcerer &&
		(gm || (player->mana >= g_config.MANA_DRAGONBREATH && player->getLevel() >= 13)))
	{
		dist = g_config.RANGE_DRAGONBREATH;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_FIRE;
		runeAreaSpell.animationEffect = NM_ANI_FIRE;
		runeAreaSpell.hitEffect = NM_ME_FIRE_AREA;
		runeAreaSpell.areaEffect = NM_ME_FIRE_AREA;
		runeAreaSpell.animationColor = 0xC7;

		runeAreaSpell.minDamage = 14;
		runeAreaSpell.maxDamage = 24;
		mana = g_config.MANA_DRAGONBREATH;
	}
	else if (wandid == ITEM_CRIMSON_WAND && mage &&
		(gm || (player->mana >= 13 && player->getLevel() >= 33)))
	{
		dist = 5;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_ENERGY;
		runeAreaSpell.animationEffect = NM_ANI_FIRE;
		runeAreaSpell.hitEffect = NM_ME_EXPLOSION_DAMAGE;
		runeAreaSpell.areaEffect = NM_ME_ENERGY_DAMAGE;
		runeAreaSpell.animationColor = 0x47;

		runeAreaSpell.minDamage = 55;
		runeAreaSpell.maxDamage = 65;
		mana = 13;
	}
	else if (wandid == ITEM_TRAIN_WAND && mage)
	{
		Monster* targetMonster = dynamic_cast<Monster*>(attackedCreature);
		MonsterType* mtype = targetMonster ? targetMonster->getMonsterType() : NULL;
		if(!mtype || !mtype->trainer){
			player->sendCancel("You can only use a train wand on a training dummy.");
			return;
		}

		dist = 5;
		if (abs(player->pos.x - attackedCreature->pos.x) > dist ||
			abs(player->pos.y - attackedCreature->pos.y) > dist)
			return;

		runeAreaSpell.attackType = ATTACK_ENERGY;
		runeAreaSpell.animationEffect = NM_ANI_ENERGY;
		runeAreaSpell.hitEffect = NM_ME_ENERGY_DAMAGE;
		runeAreaSpell.areaEffect = NM_ME_ENERGY_AREA;
		runeAreaSpell.animationColor = 0x47;

		runeAreaSpell.minDamage = 1;
		runeAreaSpell.maxDamage = 1;
		mana = 1; // ML credit only; mana is not consumed
		trainWand = true;
	}

	if (mana > 0)
	{
		std::vector<unsigned char> col;

		col.push_back(0);
		col.push_back(0);
		col.push_back(0);
		runeAreaSpell.areaVec.push_back(col);
		col.clear();
		col.push_back(0);
		col.push_back(1);
		col.push_back(0);
		runeAreaSpell.areaVec.push_back(col);
		col.clear();
		col.push_back(0);
		col.push_back(0);
		col.push_back(0);
		runeAreaSpell.areaVec.push_back(col);

		if(!trainWand && g_config.WAND_ML_FACTOR > 0.0){
			const int64_t mlBonus = (int64_t)(player->getEffectiveMagLevel() * g_config.WAND_ML_FACTOR);
			if(mlBonus > 0){
				runeAreaSpell.minDamage += (int)mlBonus;
				runeAreaSpell.maxDamage += (int)mlBonus;
			}
		}

		creatureThrowRune(player, attackedCreature->pos, runeAreaSpell);
		player->addManaSpent(mana);
		if(!trainWand && !gm)
			player->mana -= mana;
	}
}
