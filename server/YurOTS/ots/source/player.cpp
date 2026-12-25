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

#include "definitions.h"
#include "paladin_stars.h"

#include <string>
#include <sstream>
#include <iostream>
#include <fstream>
#include <algorithm>
#include <boost/tokenizer.hpp>

using namespace std;

#include <stdlib.h>
#include <time.h>       /* time_t, struct tm, difftime, time, mktime */
#include <cctype>
#include <cstring>

#include "protocol.h"
#include "player.h"
#include "playlog.h"
#include "monster.h"
#include "luascript.h"
#include "ioaccount.h"
#include "ioplayer.h"
#include "const76.h"
#include "tools.h"
#include "sponsor.h"
#include "chat.h"

static const unsigned long STORAGE_LAST_DEATH_LOST_EXP = 9110;

#include "tile.h"

#include "networkmessage.h"

extern LuaScript g_config;
extern Game g_game;
extern Chat g_chat;

AutoList<Player> Player::listPlayer;

// Regen [voc 0..4] = [NONE, SORCERER, DRUID, PALADIN, KNIGHT]
// {thinkTicks_entre_regens, mana_por_pulso} â€” con manatickmul=1 el pulso es lo que ve el cliente.
// Referencia sorcerer: free +5, premium +8, promoted+premium +10; promotion sin premium = +5 mÃ¡s rÃ¡pido.
// Knight tope mana: 7/10 del sorcerer (ratio histÃ³rico advanced). Ver docs/REGEN_FOOD.md
const int64_t Player::promotedGainManaVector[5][2]   = {{6,5},{2,5},{2,5},{3,5},{5,5}};
const int64_t Player::promotedGainHealthVector[5][2] = {{6,1},{5,1},{5,1},{3,1},{2,1}};
const int64_t Player::premiumGainManaVector[5][2]   = {{6,8},{3,8},{3,8},{3,8},{5,8}};
const int64_t Player::premiumGainHealthVector[5][2] = {{6,2},{5,2},{5,2},{3,2},{2,2}};
const int64_t Player::advancedGainManaVector[5][2]  = {{4,10},{3,10},{3,10},{3,10},{5,7}};
const int64_t Player::advancedGainHealthVector[5][2]= {{4,2},{4,2},{4,2},{2,2},{2,3}};

static void setBasicOutfit(Player* player)
{
	if (!player)
		return;

	const int baseLookType = (player->getSex() == PLAYERSEX_FEMALE)
		? PLAYER_FEMALE_1
		: PLAYER_MALE_1;

	CREATURE_SET_OUTFIT(player, baseLookType, 20, 30, 40, 50);
	player->lookmaster = player->looktype;
}

const int64_t Player::gainManaVector[5][2] = {{6,5},{3,5},{3,5},{4,5},{6,5}};
const int64_t Player::gainHealthVector[5][2] = {{6,1},{6,1},{6,1},{4,1},{3,1}};

static bool isKnightOrPaladinFamily(playervoc_t vocation)
{
	// Promotion is stored in Player::promoted; royal paladins and elite knights
	// keep VOCATION_PALADIN/VOCATION_KNIGHT as their base vocation ids here.
	return vocation == VOCATION_PALADIN || vocation == VOCATION_KNIGHT;
}

Player::Player(const std::string& name, Protocol *p) :
Creature()
{
	client     = p;
	if (client)
		client->setPlayer(this);

	looktype   = PLAYER_MALE_1;
	vocation   = VOCATION_NONE;
	capacity = 300.00;
	attackSpeedUntil = 0;
	attackSpeedPercent = 0;
	attackSpeedReadyAt = 0;
	attackSpeedEffect = -1;
	mana       = 0;
	manamax    = 0;
	manaspent  = 0;
	soul       = 100;
	soulRegenTicks = 0;
	this->name = name;
	food       = 0;
	guildId    = 0;

	lightlevel = 0;
	last_worldlightlevel = -1;
	guildStatus = GUILD_NONE;
	editedHouse = NULL;
	editedHouseRights = HOUSE_NONE;
	houseRightsChanged = true;
	trainingWarned = false;
	trainingInArea = false;
	softBootsTick = 0;
	gmInvisible = false;
	oldlookhead = 0;
	oldlookbody = 0;
	oldlooklegs = 0;
	oldlookfeet = 0;
	oldlookmaster = 0;
	oldlooktype = PLAYER_MALE_1;
	oldlookcorpse = ITEM_HUMAN_CORPSE;
	party = 0;
	banned = false;
	skullTicks = 0;
	skullKills = 0;
	absolveTicks = 0;
	energyRing = false;
	ringRegenTick = 0;
	stealthRing = false;
	premiumTicks = 0;
	promoted = false;
	lightItem = 0;

	eventAutoWalk = 0;
	walkRequest = 0;
	followWalking = false;
	lastAttackAt = 0;
	followCreatureId = 0;
	eventFollow = 0;
	followRequest = 0;
	followNoWayShown = false;
	pendingUseActive = false;
	pendingUseStack = pendingUseIndex = 0;
	pendingUseItem = 0;
	lastGoldenRingBonus = 0;
	level      = 1;
	experience = 180;

	maglevel   = 20;

	access     = 0;
	lastlogin  = 0;
	lastLoginSaved = 0;
	SendBuffer = false;
	npings = 0;
	internal_ping = 0;
	fightMode = followMode = 0;

	tradePartner = 0;
	tradeState = TRADE_NONE;
	tradeItem = NULL;

	for(int i = 0; i < 7; i++)
	{
		skills[i][SKILL_LEVEL] = 1;
		skills[i][SKILL_TRIES] = 0;
		skills[i][SKILL_PERCENT] = 0;

		for(int j = 0; j < 2; j++){
			SkillAdvanceCache[i][j].level = 0;
			SkillAdvanceCache[i][j].vocation = VOCATION_NONE;
			SkillAdvanceCache[i][j].tries = 0;
		}
	}

	lastSentStats.health = 0;
	lastSentStats.healthmax = 0;
	lastSentStats.freeCapacity = 0;
	lastSentStats.experience = 0;
	lastSentStats.level = 0;
	lastSentStats.mana = 0;
	lastSentStats.manamax = 0;
	lastSentStats.manaspent = 0;
	lastSentStats.maglevel = 0;
	lastSentStats.soul = 0;
	level_percent = 0;
	maglevel_percent = 0;

  //set item pointers to NULL
	for(int i = 0; i < 11; i++)
		items[i] = NULL;

 	useCount = 0;

	max_depot_items = g_config.MAX_DEPOT_ITEMS;

 	manaTick = 0;
 	healthTick = 0;
	lowLevelManaRest = 0;
	lowLevelHealthRest = 0;
}

Player::~Player()
{
	for (int i = 0; i < 11; i++) {
		if (items[i]) {
			items[i]->releaseThing();
		}
	}

	DepotMap::iterator it;
	for(it = depots.begin();it != depots.end(); it++){
		it->second->releaseThing();
	}

  delete client;
}

bool Player::isPushable() const {
	return ((getSleepTicks() <= 0) && access < g_config.ACCESS_PROTECT);
}

std::string Player::getDescription(bool self) const
{
	std::stringstream s;
	std::string str;

	if(self){
		s << "yourself.";

		if(vocation != VOCATION_NONE) {
			if (isPromoted())
				s << " You are " << g_config.PROMOTED_VOCATIONS[(int)vocation] << ".";
			else
				s << " You are " << g_config.VOCATIONS[(int)vocation] << ".";
		}
	}
	else {
		s << name << " (Level " << level <<").";

		if(vocation != VOCATION_NONE){
			if(sex == PLAYERSEX_FEMALE)
				s << " She";
			else
				s << " He";

			if (isPromoted())
				s << " is "<< g_config.PROMOTED_VOCATIONS[(int)vocation] << ".";
			else
				s << " is "<< g_config.VOCATIONS[(int)vocation] << ".";
		}
	}

	if (guildStatus >= GUILD_MEMBER)
	{
		if(self)
			s << " You are ";
		else
		{
			if(sex == PLAYERSEX_FEMALE)
				s << " She is ";
			else
				s << " He is ";
		}

		if(guildRank.length())
			s << guildRank;
		else
			s << "a member";

		s << " of " << guildName;

		if(guildNick.length())
			s << " (" << guildNick << ")";

		s << ".";
	}

	str = s.str();
	return str;
}

Item* Player::getItem(int pos) const
{
	if(pos>0 && pos <11)
		return items[pos];
	return NULL;
}

int64_t Player::getWeaponDamage() const
{
	double mul = 1.0;
	mul = (fightMode==1? 2.0 : (fightMode==2? 1.5 : 1.0));

	double damagemax = 0;
	//TODO:what happens with 2 weapons?
  for (int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++)
	  if (items[slot]){
			if ((items[slot]->isWeapon())){
				// check which kind of skill we use...
				// and calculate the damage dealt
				Item *distitem;
				switch (items[slot]->getWeaponType()){
					case SWORD:

						damagemax = mul*getSkill(SKILL_SWORD,SKILL_LEVEL)*Item::items[items[slot]->getID()].attack/20 + Item::items[items[slot]->getID()].attack;
						break;
					case CLUB:

						damagemax = mul*getSkill(SKILL_CLUB,SKILL_LEVEL)*Item::items[items[slot]->getID()].attack/20 + Item::items[items[slot]->getID()].attack;
						break;
					case AXE:

						damagemax = mul*getSkill(SKILL_AXE,SKILL_LEVEL)*Item::items[items[slot]->getID()].attack/20 + Item::items[items[slot]->getID()].attack;
						break;
					case DIST:
						distitem = GetDistWeapon();
						if(distitem){
							// El ataque del arco o ballesta de la mano se suma al de la municiÃ³n, como en las versiones
							// nuevas. Los de 7.6 tienen ataque 0; la Arbalest (20160) suma +2. Ver IMPORTAR_ITEM_DE_OTRA_VERSION.md.
							int64_t distAttack = Item::items[distitem->getID()].attack;
							if(distitem != items[slot])
								distAttack += Item::items[items[slot]->getID()].attack;

							damagemax = mul*getSkill(SKILL_DIST,SKILL_LEVEL)*distAttack/20 + distAttack;

							//hit or miss
							int hitchance;
							if(distitem->getWeaponType() == AMO){//projectile
								hitchance = 90;
							}
							else if(isPaladinStar(distitem->getID())){
								hitchance = PALADIN_STAR_HIT_CHANCE;
							}
							else if(distitem->getID() == ITEM_CRYSTAL_ARROW){
								hitchance = CRYSTAL_ARROW_HIT_CHANCE;
							}
							else if(distitem->getID() == ITEM_SPEAR){
								hitchance = SPEAR_HIT_CHANCE;
							}
							else if(distitem->getID() == ITEM_ENCHANTED_SPEAR){
								hitchance = ENCHANTED_SPEAR_HIT_CHANCE;
							}
							else{//other thrown weapons (stars, knives, stones)
								hitchance = 50;
							}
							if(rand()%100 < hitchance){ //hit
								return 1+(int)(damagemax*rand()/(RAND_MAX+1.0));
							}
							else{	//miss
								return 0;
							}
						}
						break;
					case MAGIC:
						damagemax = (level*2+maglevel*3) * 1.25;
						break;
					case AMO:
					case NONE:
					case SHIELD:
						// nothing to do
						break;
			  }
		  }
		  if(damagemax != 0)
		  	break;
    }

	// no weapon found -> fist fighting
	if (damagemax == 0)
		damagemax = 2*mul*getSkill(SKILL_FIST,SKILL_LEVEL) + 5;

	// return it
	return 1+(int64_t)(damagemax*rand()/(RAND_MAX+1.0));
}

int Player::getArmor() const
{
	int armor=0;

	if(items[SLOT_HEAD])
		armor += items[SLOT_HEAD]->getArmor();
	if(items[SLOT_NECKLACE])
		armor += items[SLOT_NECKLACE]->getArmor();
	if(items[SLOT_ARMOR])
		armor += items[SLOT_ARMOR]->getArmor();
	if(items[SLOT_LEGS])
		armor += items[SLOT_LEGS]->getArmor();
	if(items[SLOT_FEET])
		armor += items[SLOT_FEET]->getArmor();
	if(items[SLOT_RING])
		armor += items[SLOT_RING]->getArmor();

	return armor;
}

int Player::getDefense() const
{
	int defense=0;

	if(items[SLOT_LEFT]){
		if(items[SLOT_LEFT]->getWeaponType() == SHIELD)
			defense += skills[SKILL_SHIELD][SKILL_LEVEL] + items[SLOT_LEFT]->getDefense();
		else
			defense += items[SLOT_LEFT]->getDefense();
	}
	if(items[SLOT_RIGHT]){
		if(items[SLOT_RIGHT]->getWeaponType() == SHIELD)
			defense += skills[SKILL_SHIELD][SKILL_LEVEL] + items[SLOT_RIGHT]->getDefense();
		else
			defense += items[SLOT_RIGHT]->getDefense();
	}
	//////////
	if(defense == 0)
		defense = (int)random_range(0,(int)skills[SKILL_SHIELD][SKILL_LEVEL]);
	else
		defense += (int)random_range(0,(int)skills[SKILL_SHIELD][SKILL_LEVEL]);

	defense = int(double(defense) * (fightMode==1? 1.0 : (fightMode==2? 1.5 : 2.0)));

	// OJO: defense*rand() desborda el int, asi que el tope da 0 o 1 y la tirada sale entre 0 y
	// defense/4 (no entre defense/4 y defense, que era la idea). Antes era un overflow; ahora es la
	// misma cuenta pero definida. Corregirlo cambia el juego (los escudos bloquearian ~5 veces mas):
	// ver docs/systems/SANITIZER_TESTS.md.
	// Con fixshielddefense = 1 en config.lua la tirada va de defense/4 a defense.
	if(g_config.FIX_SHIELD_DEFENSE)
		return random_range(int(defense*0.25), defense);
	int wrapped = (int)((unsigned int)defense * (unsigned int)rand());
	return random_range(int(defense*0.25), int(1+wrapped/(RAND_MAX+1.0)));
  	///////////

}

unsigned long Player::getMoney()
{
	unsigned long money = 0;
	std::list<const Container*> stack;
	ContainerList::const_iterator cit;
	for(int i=0; i< 11;i++){
		if(items[i]){
			if(Container *tmpcontainer = dynamic_cast<Container*>(items[i])){
				stack.push_back(tmpcontainer);
			}
			else{
				money = money + items[i]->getWorth();
			}
		}
	}

	while(stack.size() > 0) {
		const Container *container = stack.front();
		stack.pop_front();
		for(cit = container->getItems(); cit != container->getEnd(); ++cit) {
			money = money + (*cit)->getWorth();
			Container *container = dynamic_cast<Container*>(*cit);
			if(container) {
				stack.push_back(container);
			}
		}
	}
	return money;
}

bool Player::substractMoney(unsigned long money)
{
	if(getMoney() < money)
		return false;

	std::list<Container*> stack;
	MoneyMap moneyMap;
	MoneyItem* tmp;

	ContainerList::iterator it;
	for(int i = 0; i < 11 && money > 0 ;i++){
		if(items[i]){
			if(Container *tmpcontainer = dynamic_cast<Container*>(items[i])){
				stack.push_back(tmpcontainer);
			}
			else{
				if(items[i]->getWorth() != 0){
					tmp = new MoneyItem;
					tmp->item = items[i];
					tmp->slot = i;
					tmp->location = SLOT_TYPE_INVENTORY;
					tmp->parent = NULL;
					moneyMap.insert(moneymap_pair(items[i]->getWorth(),tmp));
				}
			}
		}
	}

	while(stack.size() > 0 && money > 0){
		Container *container = stack.front();
		stack.pop_front();
		for(int i = 0; i < container->size() && money > 0; i++){
			Item *item = container->getItem(i);
			if(item && item->getWorth() != 0){
				tmp = new MoneyItem;
				tmp->item = item;
				tmp->slot = 0;
				tmp->location = SLOT_TYPE_CONTAINER;
				tmp->parent = container;
				moneyMap.insert(moneymap_pair(item->getWorth(),tmp));
			}
			Container *containerItem = dynamic_cast<Container*>(item);
			if(containerItem){
				stack.push_back(containerItem);
			}
		}
	}

	MoneyMap::iterator it2;
	for(it2 = moneyMap.begin(); it2 != moneyMap.end() && money > 0; it2++){
		Item *item = it2->second->item;

		if(it2->second->location == SLOT_TYPE_INVENTORY){
			removeItemInventory(it2->second->slot);
		}
		else if(it2->second->location == SLOT_TYPE_CONTAINER){
			Container *container = it2->second->parent;
			unsigned char slot = container->getSlotNumberByItem(item);
			onItemRemoveContainer(container,slot);
			container->removeItem(item);
		}

		if((unsigned long)it2->first <= money){
			money = money - it2->first;
		}
		else{
			substractMoneyItem(item, money);
			money = 0;
		}
		g_game.FreeThing(item);
		item = NULL;
		delete it2->second;
		it2->second = NULL;
	}
	for(; it2 != moneyMap.end(); it2++){
		delete it2->second;
		it2->second = NULL;
	}

	moneyMap.clear();

	if(money != 0)
		return false;

	return true;
}

bool Player::substractMoneyItem(Item *item, unsigned long money)
{
	if(money >= (unsigned long)item->getWorth())
		return false;

	int remaind = item->getWorth() - money;
	int crys = remaind / 10000;
	remaind = remaind - crys * 10000;
	int plat = remaind / 100;
	remaind = remaind - plat * 100;
	int gold = remaind;
	if(crys != 0){
		Item *remaindItem = Item::CreateItem(ITEM_COINS_CRYSTAL, crys);
		if(!this->addItem(remaindItem))
			g_game.addThing(NULL,this->pos,remaindItem);

	}

	if(plat != 0){
		Item *remaindItem = Item::CreateItem(ITEM_COINS_PLATINUM, plat);
		if(!this->addItem(remaindItem))
			g_game.addThing(NULL,this->pos,remaindItem);
	}

	if(gold != 0){
		Item *remaindItem = Item::CreateItem(ITEM_COINS_GOLD, gold);
		if(!this->addItem(remaindItem))
			g_game.addThing(NULL,this->pos,remaindItem);
	}

	return true;
}

bool Player::removeItem(unsigned short id,long count)
{
	if(getItemCount(id) < count)
		return false;

	std::list<Container*> stack;

	ContainerList::iterator it;
	for(int i = 0; i < 11 && count > 0 ;i++){
		if(items[i]){
			if(items[i]->getID() == id){
				if(items[i]->isStackable()){
					if(items[i]->getItemCountOrSubtype() > count){
						items[i]->setItemCountOrSubtype((unsigned char)(items[i]->getItemCountOrSubtype() - count));
						sendInventory(i);
						count = 0;
					}
					else{
						count = count - items[i]->getItemCountOrSubtype();
						g_game.FreeThing(items[i]);
						removeItemInventory(i);
					}
				}
				else{
					count--;
					g_game.FreeThing(items[i]);
					removeItemInventory(i);
				}
			}
			else if(Container *tmpcontainer = dynamic_cast<Container*>(items[i])){
				stack.push_back(tmpcontainer);
			}
		}
	}

	while(stack.size() > 0 && count > 0){
		Container *container = stack.front();
		stack.pop_front();
		for(int i = 0; i < container->size() && count > 0; i++){
			Item *item = container->getItem(i);
			if(item->getID() == id){
				if(item->isStackable()){
					if(item->getItemCountOrSubtype() > count){
						item->setItemCountOrSubtype((unsigned char)(item->getItemCountOrSubtype() - count));
						onItemUpdateContainer(container,item, i);
						count = 0;
					}
					else{
						count = count - item->getItemCountOrSubtype();
						g_game.FreeThing(item);
						onItemRemoveContainer(container,i);
						container->removeItem(item);
					}
				}
				else{
					count--;
					g_game.FreeThing(item);
					onItemRemoveContainer(container,i);
					container->removeItem(item);
				}
			}
			else if(dynamic_cast<Container*>(item)){
				stack.push_back(dynamic_cast<Container*>(item));
			}
		}
	}
	if(count == 0)
		return true;
	else
		return false;
}

int Player::getItemCount(unsigned short id)
{
	unsigned long counter = 0;
	std::list<const Container*> stack;
	ContainerList::const_iterator cit;
	for(int i=0; i< 11;i++){
		if(items[i]){
			if(items[i]->getID() == id){
				if(items[i]->isStackable()){
					counter = counter + items[i]->getItemCountOrSubtype();
				}
				else{
					counter++;
				}
			}
			if(Container *tmpcontainer = dynamic_cast<Container*>(items[i])){
				stack.push_back(tmpcontainer);
			}
		}
	}

	while(stack.size() > 0) {
		const Container *container = stack.front();
		stack.pop_front();
		for(cit = container->getItems(); cit != container->getEnd(); ++cit){
			if((*cit)->getID() == id){
				if((*cit)->isStackable()){
					counter = counter + (*cit)->getItemCountOrSubtype();
				}
				else{
					counter++;
				}
			}
			Container *container = dynamic_cast<Container*>(*cit);
			if(container) {
				stack.push_back(container);
			}
		}
	}
	return counter;
}

void Player::sendIcons()
{
	int icons = 0;
	if(inFightTicks >= 6000 || inFightTicks ==4000 || inFightTicks == 2000){
		icons |= ICON_SWORDS;
	}
	if(manaShieldTicks >= 1000){
		icons |= ICON_MANASHIELD;
	}
	if(speed > getNormalSpeed()){
		icons |= ICON_HASTE;
	}
	if(conditions.hasCondition(ATTACK_FIRE) /*burningTicks >= 1000*/){
		icons |= ICON_BURN | ICON_SWORDS;
	}
	if(conditions.hasCondition(ATTACK_ENERGY) /*energizedTicks >= 1000*/){
		icons |= ICON_ENERGY | ICON_SWORDS;
	}
	if(conditions.hasCondition(ATTACK_POISON)/*poisonedTicks >= 1000*/){
		icons |= ICON_POISON | ICON_SWORDS;
	}
	if(conditions.hasCondition(ATTACK_PARALYZE) /*speed < getNormalSpeed()*/ /*paralyzeTicks >= 1000*/) {
		icons |= ICON_PARALYZE | ICON_SWORDS;
	}
	if(drunkTicks >= 1000){
		icons |= ICON_DRUNK;
	}

	client->sendIcons(icons);
}

bool Player::hasGoldenRingEquipped() const
{
	return items[SLOT_RING] && items[SLOT_RING]->getID() == ITEM_GOLDEN_RING;
}

void Player::addGoldenRingBonus(unsigned long bonusGp)
{
	if(bonusGp > 0)
		lastGoldenRingBonus += bonusGp;
}

unsigned long Player::takeGoldenRingBonus()
{
	const unsigned long bonus = lastGoldenRingBonus;
	lastGoldenRingBonus = 0;
	return bonus;
}

void Player::updateInventoryWeigth()
{
	inventoryWeight = 0.00;
	if(access < g_config.ACCESS_PROTECT) {
		for(int slotid = 0; slotid < 11; ++slotid){
			if(getItem(slotid)) {
				inventoryWeight += getItem(slotid)->getWeight();
			}
		}
	}
}

void Player::reconcileCapacity()
{
	if(access >= g_config.ACCESS_PROTECT)
		return;

	int voc = (int)vocation;
	if(voc < 0 || voc > 4)
		voc = 0;

	int levelsAbove = level - g_config.START_CAP_LEVEL;
	if(levelsAbove < 0)
		levelsAbove = 0;

	capacity = g_config.START_CAP + levelsAbove * g_config.CAP_GAIN[voc];
}

int Player::sendInventory(unsigned char sl_id){
	client->sendInventory(sl_id);
	return true;
}

int Player::addItemInventory(Item* item, int pos, bool internal /*= false*/) {
#ifdef __DEBUG__
	std::cout << "Should add item at " << pos <<std::endl;
#endif
	if(pos > 0 && pos < 11)
  {
		if (items[pos]) {
			items[pos]->releaseThing();
		}

		items[pos] = item;
		if(items[pos]) {
			items[pos]->pos.x = 0xFFFF;
		}

		if (pos == SLOT_RING && items[pos]) {
			items[pos]->setGlimmer();
			checkRing(0);
		}
		if (pos == SLOT_FEET && items[pos] && items[pos]->getID() == ITEM_SOFT_BOOTS)
			items[pos]->setGlimmer();	// Soft Boots puestas: brillan (ITEM_SOFT_BOOTS_IN_USE)

		updateInventoryWeigth();

		if(pos == SLOT_HEAD)
			refreshHeadSkillBonus(SLOT_HEAD);
		else if(pos == SLOT_FEET || pos == SLOT_ARMOR || pos == SLOT_LEGS)
			checkBoh();
		if(!internal) {
			client->sendStats();
			client->sendInventory(pos);
		}
  }
	else
		return false;

	return true;
}

bool Player::addItem(Item *item, bool test /*=false*/){
	if(!item)
		return false;

	if(access < g_config.ACCESS_PROTECT && getFreeCapacity() < item->getWeight()) {
		return false;
	}

	Container *container;
	unsigned char slot;

	switch(getFreeSlot(&container,slot, item)){
	case SLOT_TYPE_NONE:
		return false;
		break;
	case SLOT_TYPE_INVENTORY:
		if(!test){
			addItemInventory(item,slot);
		}
		return true;
		break;
	case SLOT_TYPE_CONTAINER:
		if(container->isHoldingItem(item) == true){
			return false;
		}
		if(!test){
			//add the item
			container->addItem(item);
			updateInventoryWeigth();
			client->sendStats();

			//update container
			client->sendItemAddContainer(container,item);
		}
		return true;
		break;
	}
	return false;
}

freeslot_t Player::getFreeSlot(Container **container,unsigned char &slot, const Item* item)
{
	*container = NULL;
	if(!(item->getSlotPosition() & SLOTP_TWO_HAND) || (!items[SLOT_RIGHT] && !items[SLOT_LEFT])) {
		//first look free slot in inventory
		if(!items[SLOT_RIGHT]){
			if(!(items[SLOT_LEFT] && (items[SLOT_LEFT]->getSlotPosition() & SLOTP_TWO_HAND))){
				slot = SLOT_RIGHT;
				return SLOT_TYPE_INVENTORY;
			}
		}

		if(!items[SLOT_LEFT]){
			if(!(items[SLOT_RIGHT] && (items[SLOT_RIGHT]->getSlotPosition() & SLOTP_TWO_HAND))){
				slot = SLOT_LEFT;
				return SLOT_TYPE_INVENTORY;
			}
		}
	}

	if(!items[SLOT_AMMO]){
		slot = SLOT_AMMO;
		return SLOT_TYPE_INVENTORY;
	}

	//look in containers
	for(int i=0; i< 11;i++){
		Container *tmpcontainer = dynamic_cast<Container*>(items[i]);
		if(tmpcontainer){
			Container *container_freeslot = getFreeContainerSlot(tmpcontainer);
			if(container_freeslot){
				*container = container_freeslot;
				return SLOT_TYPE_CONTAINER;
			}
		}
	}
	return SLOT_TYPE_NONE;
}

Container* Player::getFreeContainerSlot(Container *parent)
{
	if(parent == getTradeItem()){
		return NULL;
	}
	//check if it is full
	if(parent->size() < parent->capacity()){
		return parent;
	}
	else{ //look for more containers inside
		for(ContainerList::const_iterator cit = parent->getItems(); cit != parent->getEnd(); ++cit){
			Container * temp_container = dynamic_cast<Container*>(*cit);
			if(temp_container){
				return getFreeContainerSlot(temp_container);
			}
		}
	}
	return NULL;
}

bool Player::removeItem(Item* item, bool test /*=false*/)
{
	Container *tmpcontainer;
	//look for the item
	for(int i=0; i< 11;i++){
		if(item == items[i]){
			if(!test){
				removeItemInventory(i);
			}
			return true;
		}
		else if(tmpcontainer = dynamic_cast<Container*>(items[i])){
			if(internalRemoveItemContainer(tmpcontainer,item, test) == true){
				return true;
			}
		}
	}
	return false;
}

bool Player::internalRemoveItemContainer(Container *parent, Item* item, bool test /*=false*/)
{
	Container * temp_container;
	for(ContainerList::const_iterator cit = parent->getItems();
		cit != parent->getEnd(); ++cit){
		if(*cit == item){
			unsigned char slot =  parent->getSlotNumberByItem(item);
			if(slot != 0xFF){
				if(!test){
					parent->removeItem(item);
					updateInventoryWeigth();
					client->sendStats();
					client->sendItemRemoveContainer(parent,slot);
				}
				return true;
			}
			else{
				return false;
			}
		}
		else if(temp_container = dynamic_cast<Container*>(*cit)){
			if(internalRemoveItemContainer(temp_container, item, test))
				return true;
		}
	}
	return false;
}

int Player::removeItemInventory(int pos, bool internal /*= false*/)
{
	if(pos > 0 && pos < 11) {

		if(items[pos]) {
			items[pos] = NULL;
		}

		updateInventoryWeigth();

		if(pos == SLOT_HEAD)
			refreshHeadSkillBonus(SLOT_HEAD);
		else if(pos == SLOT_FEET || pos == SLOT_ARMOR || pos == SLOT_LEGS)
			checkBoh();
		if(!internal) {
			client->sendStats();
			client->sendInventory(pos);
		}
	}
	else
		return false;

	return true;
}

unsigned int Player::getReqSkillTries (int skill, int level, playervoc_t voc) {
	//first find on cache
	for(int i=0;i<2;i++){
		if(SkillAdvanceCache[skill][i].level == level && SkillAdvanceCache[skill][i].vocation == voc){
#ifdef __DEBUG__
	std::cout << "Skill cache hit: " << this->name << " " << skill << " " << level << " " << voc <<std::endl;
#endif
			return SkillAdvanceCache[skill][i].tries;
		}
	}
	// follows the order of enum skills_t
	unsigned short int SkillBases[7] = { 50, 50, 50, 50, 30, 100, 20 };
	float SkillMultipliers[7][5] = {
                                   {1.5f, 1.5f, 1.5f, 1.2f, 1.1f},     // Fist
                                   {2.0f, 2.0f, 1.8f, 1.2f, 1.1f},     // Club
                                   {2.0f, 2.0f, 1.8f, 1.2f, 1.1f},     // Sword
                                   {2.0f, 2.0f, 1.8f, 1.2f, 1.1f},     // Axe
                                   {2.0f, 2.0f, 1.8f, 1.1f, 1.4f},     // Distance
                                   {1.5f, 1.5f, 1.5f, 1.1f, 1.1f},     // Shielding
                                   {1.1f, 1.1f, 1.1f, 1.1f, 1.1f}      // Fishing
	                           };
#ifdef __DEBUG__
	std::cout << "Skill cache miss: " << this->name << " "<< skill << " " << level << " " << voc <<std::endl;
#endif
	//update cache
	//remove minor level
	int j;
	if(SkillAdvanceCache[skill][0].level > SkillAdvanceCache[skill][1].level){
		j = 1;
	}
	else{
		j = 0;
	}
	SkillAdvanceCache[skill][j].level = level;
	SkillAdvanceCache[skill][j].vocation = voc;
	SkillAdvanceCache[skill][j].tries = (unsigned int) ( SkillBases[skill] * pow((float) SkillMultipliers[skill][voc], (float) ( level - 11) ) );
    return SkillAdvanceCache[skill][j].tries;
}

void Player::addSkillTry(int skilltry)
{
	int skill;
	bool foundSkill;
	foundSkill = false;
	std::string skillname;

	for (int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++) {
		if (items[slot]) {
			if (items[slot]->isWeapon()) {
				switch (items[slot]->getWeaponType()) {
					case SWORD: skill = 2; break;
					case CLUB: skill = 1; break;
					case AXE: skill = 3; break;
					case DIST:
						if(GetDistWeapon())
							skill = 4;
						else
							skill = 0;
						break;
                    case SHIELD: continue; break;
                    case MAGIC: return; break;//TODO: should add skill try?
					default: skill = 0; break;
			 	}//switch

				{
					int mul = (skill==4? g_config.DIST_MUL[vocation] : g_config.WEAPON_MUL[vocation]);
					if (isPremium() && g_config.PREMMY_SKILL_MUL > 1)
						mul *= g_config.PREMMY_SKILL_MUL;
					addSkillTryInternal(skilltry * mul, skill);
				}
			 	foundSkill = true;
			 	break;
			}
		}
	}
	if(foundSkill == false)
	{
		int mul = g_config.WEAPON_MUL[vocation];
		if (isPremium() && g_config.PREMMY_SKILL_MUL > 1)
			mul *= g_config.PREMMY_SKILL_MUL;
		addSkillTryInternal(skilltry * mul, 0);//add fist try
	}
}

void Player::addSkillShieldTry(int skilltry){

	skilltry *= g_config.SHIELD_MUL[vocation];
	if (isPremium() && g_config.PREMMY_SKILL_MUL > 1)
		skilltry *= g_config.PREMMY_SKILL_MUL;

	//look for a shield

	for (int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++) {
		if (items[slot]) {
			if (items[slot]->isWeapon()) {
				if (items[slot]->getWeaponType() == SHIELD) {
					addSkillTryInternal(skilltry,5);
					break;
			 	}
			}
		}
	}
}

int64_t Player::getPlayerInfo(playerinfo_t playerinfo) const
{
	switch(playerinfo) {
		case PLAYERINFO_LEVEL: return level; break;
		case PLAYERINFO_LEVELPERCENT: return level_percent; break;
		case PLAYERINFO_MAGICLEVEL: return maglevel; break;
		case PLAYERINFO_MAGICLEVELPERCENT: return maglevel_percent; break;
		case PLAYERINFO_HEALTH: return health; break;
		case PLAYERINFO_MAXHEALTH: return healthmax; break;
		case PLAYERINFO_MANA: return mana; break;
		case PLAYERINFO_MAXMANA: return manamax; break;
		case PLAYERINFO_MANAPERCENT: return maglevel_percent; break;
		case PLAYERINFO_SOUL: return soul; break;
		default:
			return 0; break;
	}

	return 0;
}

bool Player::spendSoul(unsigned short amount)
{
	if(amount > soul)
		return false;

	soul -= amount;
	sendStats();
	return true;
}

void Player::setSoul(unsigned short value)
{
	soul = std::min<unsigned short>(value, 255);
}

void Player::checkSoulRegen(int thinkTicks)
{
	if(soul >= g_config.SOUL_MAX)
		return;

	soulRegenTicks += thinkTicks;
	if(soulRegenTicks < g_config.SOUL_REGEN_TICKS)
		return;

	soulRegenTicks -= g_config.SOUL_REGEN_TICKS;
	if(soul >= g_config.SOUL_MAX)
		return;

	soul = std::min<unsigned short>(soul + 1, (unsigned short)g_config.SOUL_MAX);
	sendStats();
}

int64_t Player::getSkill(skills_t skilltype, skillsid_t skillinfo) const
{
	int64_t value = skills[skilltype][skillinfo];
	if(skillinfo != SKILL_LEVEL)
		return value;

	if(items[SLOT_RING])
	{
		int id = items[SLOT_RING]->getID();

		if(skilltype == SKILL_FIST && id == ITEM_POWER_RING_IN_USE)
			value += 6;
		else if((skilltype == SKILL_SWORD && id == ITEM_SWORD_RING_IN_USE) ||
			(skilltype == SKILL_AXE && id == ITEM_AXE_RING_IN_USE) ||
			(skilltype == SKILL_CLUB && id == ITEM_CLUB_RING_IN_USE))
			value += 4;
	}
	if(isKnightOrPaladinFamily(vocation) &&
		(skilltype == SKILL_SWORD || skilltype == SKILL_AXE ||
		 skilltype == SKILL_CLUB || skilltype == SKILL_DIST))
	{
		if(imbueEmeraldArmor > 0)
			value += imbueEmeraldArmor;
		if(items[SLOT_HEAD] && items[SLOT_HEAD]->getID() == ITEM_CRIMSON_HELMET)
			value += 1;
	}
	if(tempoBuffTicks > 0 &&
		(skilltype == SKILL_SWORD || skilltype == SKILL_AXE ||
		 skilltype == SKILL_CLUB || skilltype == SKILL_DIST))
		value += tempoBuffBonus;
	return value;
}

std::string Player::getSkillName(int skillid){
	std::string skillname;
	switch(skillid){
	case 0:
		skillname = "fist fighting";
		break;
	case 1:
		skillname = "club fighting";
		break;
	case 2:
		skillname = "sword fighting";
		break;
	case 3:
		skillname = "axe fighting";
		break;
	case 4:
		skillname = "distance fighting";
		break;
	case 5:
		skillname = "shielding";
		break;
	case 6:
		skillname = "fishing";
		break;
	default:
		skillname = "unknown";
		break;
	}
	return skillname;
}

// Primeros skills rápidos (docs/gameplay/NIVELES_BAJOS.md): +`fastskillboost` % hasta `full`, baja de a
// poco y vuelve a lo normal en `end`. Va por nivel del skill (o del ML), no por nivel del personaje.
static int64_t applyFastSkill(int64_t amount, int64_t current, int full, int end)
{
	const int boost = g_config.FAST_SKILL_BOOST;
	if (amount <= 0 || boost <= 0 || end <= full || current >= end)
		return amount;
	const int64_t help = current <= full ? 100 : (int64_t)(end - current) * 100 / (end - full);
	return amount + amount * boost * help / 10000;
}

void Player::addSkillTryInternal(int skilltry,int skill){

	skilltry = (int)applyFastSkill(skilltry, skills[skill][SKILL_LEVEL], g_config.FAST_SKILL_FULL, g_config.FAST_SKILL_END);
	skills[skill][SKILL_TRIES] += skilltry;
	//for skill level advances

#if __DEBUG__
	//for debug
	cout << Creature::getName() << ", has the vocation: " << (int)vocation << " and is training his " << getSkillName(skill) << "(" << skill << "). Tries: " << skills[skill][SKILL_TRIES] << "(" << getReqSkillTries(skill, (skills[skill][SKILL_LEVEL] + 1), vocation) << ")" << std::endl;
	cout << "Current skill: " << skills[skill][SKILL_LEVEL] << std::endl;
#endif
	//Need skill up?
	if (skills[skill][SKILL_TRIES] >= getReqSkillTries(skill, (skills[skill][SKILL_LEVEL] + 1), vocation)) {
	 	skills[skill][SKILL_LEVEL]++;
	 	skills[skill][SKILL_TRIES] = 0;
		skills[skill][SKILL_PERCENT] = 0;
		std::stringstream advMsg;
		advMsg << "You advanced in " << getSkillName(skill) << ".";
		client->sendTextMessage(MSG_ADVANCE, advMsg.str().c_str());
		client->sendSkills();
	}
	else{
	 //update percent
	 int new_percent = (unsigned int)(100*(skills[skill][SKILL_TRIES])/(1.*getReqSkillTries(skill, (skills[skill][SKILL_LEVEL]+1), vocation)));

	 	if(skills[skill][SKILL_PERCENT] != new_percent){
			skills[skill][SKILL_PERCENT] = new_percent;
			client->sendSkills();
	 	}
	}
}

uint64_t Player::getReqMana(int64_t maglevel, playervoc_t voc) {
  //ATTENTION: MAKE SURE THAT CHARS HAVE REASONABLE MAGIC LEVELS. ESPECIALY KNIGHTS!!!!!!!!!!!
  double ManaMultiplier[5] = { 1.0, 1.1, 1.1, 1.4, 3.0};

	//will calculate required mana for a magic level
  uint64_t reqMana = (uint64_t)( 400 * std::pow(double(ManaMultiplier[voc]), double(maglevel-1)));
	if (reqMana % 20 < 10) //CIP must have been bored when they invented this odd rounding
    reqMana = reqMana - (reqMana % 20);
  else
    reqMana = reqMana - (reqMana % 20) + 20;

  return reqMana;
}

Container* Player::getContainer(unsigned char containerid)
{
  for(containerLayout::iterator cl = vcontainers.begin(); cl != vcontainers.end(); ++cl)
  {
	  if(cl->first == containerid)
			return cl->second;
	}

	return NULL;
}

bool Player::isHoldingContainer(const Container* container) const
{
	const Container* topContainer = container->getTopParent();

	for(int i = 0; i < 11; i++){
		Container *container = dynamic_cast<Container*>(items[i]);
		if(container && topContainer == container){
			return true;
		}
	}

	return false;
}

unsigned char Player::getContainerID(const Container* container) const
{
  for(containerLayout::const_iterator cl = vcontainers.begin(); cl != vcontainers.end(); ++cl)
  {
	  if(cl->second == container)
			return cl->first;
	}

	return 0xFF;
}

void Player::addContainer(unsigned char containerid, Container *container)
{
#ifdef __DEBUG__
	cout << Creature::getName() << ", addContainer: " << (int)containerid << std::endl;
#endif
	if(containerid > 0xF)
		return;

	for(containerLayout::iterator cl = vcontainers.begin(); cl != vcontainers.end(); ++cl) {
		if(cl->first == containerid) {
			cl->second = container;
			return;
		}
	}

	//id doesnt exist, create it
	containerItem vItem;
	vItem.first = containerid;
	vItem.second = container;

	vcontainers.push_back(vItem);
}

containerLayout::const_iterator Player::closeContainer(unsigned char containerid)
{
	for (containerLayout::iterator cl = vcontainers.begin(); cl != vcontainers.end(); ++cl)
		if (cl->first == containerid)
			return vcontainers.erase(cl);

	return vcontainers.end();
}

int Player::getLookCorpse(){
	if(sex != 0)
		return ITEM_MALE_CORPSE;
	else
		return ITEM_FEMALE_CORPSE;
}

// Armas rare que no se pueden llevar junto con un Amulet of Loss (docs/gameplay/AOL_RARES.md): las del Crisol,
// las de 8.x, las del Root Colossus, los rares Zagan, la black fire sword y la crimson wand.
bool Player::isAolRestrictedRare(unsigned short id)
{
	switch (id)
	{
	case ITEM_VENOMQUEEN_FANG: case ITEM_STORMCALLER_MAUL: case ITEM_ASHLORD_EMBERBLADE:
	case ITEM_IRONHIDE_CRUSHER: case ITEM_BLOODREAVER_SABER: case ITEM_FROSTWARDEN_CHILLBLADE:
	case ITEM_BONEPRIEST_REAVER:                                        // Crisol
	case 20157: case 20158: case 20159: case 20160:                     // emerald sword, avenger, arcane staff, arbalest
	case 20163: case 20164:                                             // rootcleaver, heartwood maul
	case ITEM_MEDUSA_SWORD: case ITEM_SWORD_OF_SILENCE: case ITEM_WINDSTING_AXE:
	case ITEM_NIGHTGLASS_DAGGER:                                        // rares Zagan
	case 20193:                                                         // black fire sword
	case ITEM_CRIMSON_WAND:
		return true;
	default:
		return false;
	}
}

static void scanAolRare(const Item* item, bool& aol, bool& rare)
{
	if (!item)
		return;
	if (item->getID() == ITEM_AOL)
		aol = true;
	else if (Player::isAolRestrictedRare(item->getID()))
		rare = true;
	if (const Container* c = dynamic_cast<const Container*>(item))
		for (ContainerList::const_iterator it = c->getItems(); it != c->getEnd(); ++it)
			scanAolRare(*it, aol, rare);
}

bool Player::hasAolItem() const
{
	bool aol = false, rare = false;
	for (int slot = 0; slot < 11; slot++)
		scanAolRare(items[slot], aol, rare);
	return aol;
}

bool Player::hasAolRestrictedRare() const
{
	bool aol = false, rare = false;
	for (int slot = 0; slot < 11; slot++)
		scanAolRare(items[slot], aol, rare);
	return rare;
}

bool Player::aolRareConflict(const Item* incoming)
{
	bool inAol = false, inRare = false;
	scanAolRare(incoming, inAol, inRare);
	if (!inAol && !inRare)
		return false;
	bool hasAol = false, hasRare = false;
	for (int slot = 0; slot < 11; slot++)
		scanAolRare(items[slot], hasAol, hasRare);
	if ((inAol || hasAol) && (inRare || hasRare))
	{
		sendCancel(inAol ? "You cannot equip an Amulet of Loss while carrying a rare weapon."
		                 : "You cannot equip a rare weapon while wearing an Amulet of Loss.");
		return true;
	}
	return false;
}

void Player::dropLoot(Container *corpse, Player* /*killer*/)
{
	// Red y Pink (castigo de GM, docs/gameplay/PINK_SKULL.md): cae todo, tambiÃ©n la mochila y el AOL.
	if (skullType == SKULL_RED || skullType == SKULL_PINK)
	{
		for (int slot = 0; slot < 11; slot++)
		{
			if (items[slot])
			{
				corpse->addItem(items[slot]);
				items[slot] = NULL;
			}
		}
		return;
	}

	// Protección de novato: hasta el nivel 15 no cae nada y el AOL no se gasta (NEWBIE_PROTECTION.md).
	if (isNewbieProtected())
		return;

	// Con un arma rare encima el AOL no protege (no deberían poder llevarse juntos; red por si llegó por trade).
	if (items[SLOT_NECKLACE] && items[SLOT_NECKLACE]->getID() == ITEM_AOL && !hasAolRestrictedRare())
	{
		removeItemInventory(SLOT_NECKLACE);
		return;
	}

	for (int slot = 0; slot < 11; slot++)
	{
		Item *item = items[slot];
		if (!item)
			continue;

		if (dynamic_cast<Container*>(item))
		{
			if (random_range(1, 100) <= g_config.DIE_PERCENT_BP)
			{
				corpse->addItem(item);
				items[slot] = NULL;
			}
		}
		else if (random_range(1, 100) <= g_config.DIE_PERCENT_EQ)
		{
			corpse->addItem(item);
			items[slot] = NULL;
		}
	}
	checkBoh();
}

fight_t Player::getFightType()
{
  for (int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++)
  {
    if (items[slot])
    {
		if ((items[slot]->isWeapon())) {
			Item *DistItem;
			switch (items[slot]->getWeaponType()){
			case DIST:
				DistItem = GetDistWeapon();
				if(DistItem){
					return FIGHT_DIST;
				}
				else{
					return FIGHT_MELEE;
				}
				break;
			case MAGIC:
				return FIGHT_MAGICDIST;
			default:
				break;
			}
		}
    }
  }
  return FIGHT_MELEE;
}

void Player::removeDistItem(){
	Item *DistItem = GetDistWeapon();
	unsigned char sl_id;
	if(!DistItem)
		return;

	// Only ammo (arrows, bolts, etc.) is consumed. Spears and stones are reusable.
	if(DistItem->getWeaponType() != AMO)
		return;

	if(DistItem == getTradeItem())
		g_game.playerCloseTrade(this);

	if(DistItem == items[SLOT_RIGHT]){
		sl_id = SLOT_RIGHT;
	}
	else if(DistItem == items[SLOT_LEFT]){
		sl_id = SLOT_LEFT;
	}
	else if(DistItem == items[SLOT_AMMO]){
		sl_id = SLOT_AMMO;
	}
	else
		return;

	unsigned char n = (unsigned char)DistItem->getItemCountOrSubtype();
	if(DistItem->isStackable() && n > 1){
		DistItem->setItemCountOrSubtype(n-1);
	}
	else{
		items[sl_id] = NULL;
		DistItem->releaseThing();
	}

	updateInventoryWeigth();
	client->sendStats();
	client->sendInventory(sl_id);
}

subfight_t Player::getSubFightType()
{
	fight_t type = getFightType();
	if(type == FIGHT_DIST) {
		Item *DistItem = GetDistWeapon();
		if(DistItem){
			return DistItem->getSubfightType();
		}
	}
    if(type == FIGHT_MAGICDIST) {
		Item *DistItem = GetDistWeapon();
		if(DistItem){
			return DistItem->getSubfightType();
		}
	}
	return DIST_NONE;
}

Item * Player::GetDistWeapon() const{
	for (int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++){
	    if (items[slot]){
			if ((items[slot]->isWeapon())) {
				switch (items[slot]->getWeaponType()){
				case DIST:
					//find ammunition
					if(items[slot]->getAmuType() == AMU_NONE){
						return items[slot];
					}
					if(items[SLOT_AMMO]){
						//compare ammo types
						if(items[SLOT_AMMO]->getWeaponType() == AMO &&
							items[slot]->getAmuType() == items[SLOT_AMMO]->getAmuType()){
								return items[SLOT_AMMO];
						}
						else{
							return NULL;
						}

					}
					else{
						return NULL;
					}
				break;

				case MAGIC:
					return items[slot];
				default:
					break;
				}//switch
			}//isweapon
    	}//item[slot]
  	}//for
  	return NULL;
}

void Player::addStorageValue(const unsigned long key, const long value){
	storageMap[key] = value;
}

bool Player::getStorageValue(unsigned long key, long &value) const{
	StorageMap::const_iterator it;
	it = storageMap.find(key);
	if(it != storageMap.end()){
		value = it->second;
		return true;
	}
	else{
		value = 0;
		return false;
	}
}

bool Player::CanSee(int x, int y, int z) const
{
  return client->CanSee(x, y, z);
}

void Player::setAcceptTrade(bool b)
{
	if(b) {
		tradeState = TRADE_ACCEPT;

	}
	else {
		tradeItem = NULL;
		tradePartner = 0;
		tradeState = TRADE_NONE;

	}
}

Container* Player::getDepot(unsigned long depotId){
	DepotMap::iterator it = depots.find(depotId);
	if (it != depots.end()){
      return it->second;
	}
	return NULL;
}

bool Player::addDepot(Container* depot,unsigned long depotId){
	Container *bdep = getDepot(depotId);
	if(bdep)
		return false;

	depot->pos.x = 0xFFFF;
	depot->depot = depotId;

	depots[depotId] = depot;
	return true;
}

void Player::sendCancel(const char *msg) const
{
  client->sendCancel(msg);
}
void Player::sendChangeSpeed(Creature* creature){
     client->sendChangeSpeed(creature);
}

void Player::sendToChannel(Creature *creature,SpeakClasses type, const std::string &text, unsigned short channelId){
     client->sendToChannel(creature, type, text, channelId);
}

void Player::sendCancelAttacking()
{
  attackedCreature = 0;
  client->sendCancelAttacking();
}

void Player::sendCancelWalk() const
{
  client->sendCancelWalk();
}

void Player::sendStats(){
	if (!client)
		return;

	//update level and maglevel percents
	if(lastSentStats.experience != this->experience || lastSentStats.level != this->level)
		level_percent  = (unsigned char)(100*(experience-getExpForLv(level))/(1.*getExpForLv(level+1)-getExpForLv(level)));

	if(lastSentStats.manaspent != this->manaspent || lastSentStats.maglevel != this->maglevel)
		maglevel_percent  = (unsigned char)(100*(manaspent/(1.*getReqMana(maglevel+1,vocation))));

	//save current stats
	lastSentStats.health = this->health;
	lastSentStats.healthmax = this->healthmax;
	lastSentStats.freeCapacity = this->getFreeCapacity();

	lastSentStats.experience = this->experience;
	lastSentStats.level = this->level;
	lastSentStats.mana = this->mana;
	lastSentStats.manamax = this->manamax;
	lastSentStats.manaspent = this->manaspent;
	lastSentStats.maglevel = this->maglevel;
	lastSentStats.soul = this->soul;

	client->sendStats();
}

void Player::sendSkills()
{
	if(client)
		client->sendSkills();
}

void Player::sendTextMessage(MessageClasses mclass, const char* message) const
{
	client->sendTextMessage(mclass,message);
}

void Player::sendServerBroadcast(const char* message) const
{
	if(!client || !message)
		return;
	client->sendServerBroadcast(message);
}

void Player::flushMsg(){
	client->flushOutputBuffer();
}
void Player::sendTextMessage(MessageClasses mclass, const char* message,const Position &pos, unsigned char type) const
{
	client->sendTextMessage(mclass,message,pos,type);
}

void Player::sendPing(){
	internal_ping++;
	if(internal_ping >= 5){ //1 ping each 5 seconds
		internal_ping = 0;
		npings++;
		client->sendPing();
	}
	if(npings >= 6){

		if(inFightTicks >=1000 && health >0) {
			//logout?

		}
		else{

		}
	}
}

void Player::checkCast(){
	if(client)
		client->checkCast();
}

void Player::receivePing(){
	if(npings > 0)
		npings--;
}

void Player::sendDistanceShoot(const Position &from, const Position &to, unsigned char type){
	client->sendDistanceShoot(from, to,type);
}

void Player::sendMagicEffect(const Position &pos, unsigned char type){
	client->sendMagicEffect(pos,type);
}
void Player::sendAnimatedText(const Position &pos, unsigned char color, std::string text){
	client->sendAnimatedText(pos,color,text);
}

void Player::sendCreatureHealth(const Creature *creature){
	client->sendCreatureHealth(creature);
}

void Player::sendTradeItemRequest(const Player* player, const Item* item, bool ack)
{
	client->sendTradeItemRequest(player, item, ack);
}

void Player::sendCloseTrade()
{
	client->sendCloseTrade();
}

void Player::sendTextWindow(Item* item,const unsigned short maxlen, const bool canWrite){
	client->sendTextWindow(item,maxlen,canWrite);
}

void Player::sendCloseContainer(unsigned char containerid){
	client->sendCloseContainer(containerid);
}

void Player::sendContainer(unsigned char index, Container *container){
	client->sendContainer(index,container);
}

bool Player::NeedUpdateStats(){
	if(lastSentStats.health != this->health ||
		 lastSentStats.healthmax != this->healthmax ||
		 //lastSentStats.cap != this->cap ||
		 //(int)lastSentStats.capacity != (int)this->capacity ||
		 (int)lastSentStats.freeCapacity != (int)this->getFreeCapacity() ||
		 lastSentStats.experience != this->experience ||
		 lastSentStats.level != this->level ||
		 lastSentStats.mana != this->mana ||
		 lastSentStats.manamax != this->manamax ||
		 lastSentStats.manaspent != this->manaspent ||
		 lastSentStats.maglevel != this->maglevel ||
		 lastSentStats.soul != this->soul){
		return true;
	}
	else{
		return false;
	}
}

void Player::onThingMove(const Creature *creature, const Thing *thing, const Position *oldPos,
	unsigned char oldstackpos, unsigned char oldcount, unsigned char count)
{
  client->sendThingMove(creature, thing, oldPos, oldstackpos, oldcount, count);
}

 //container to container
void Player::onThingMove(const Creature *creature, const Container *fromContainer, unsigned char from_slotid,
	const Item* fromItem, int oldFromCount, Container *toContainer, unsigned char to_slotid,
	const Item *toItem, int oldToCount, int count)
{
	client->sendThingMove(creature, fromContainer, from_slotid, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
}

//inventory to container
void Player::onThingMove(const Creature *creature, slots_t fromSlot, const Item* fromItem,
	int oldFromCount, const Container *toContainer, unsigned char to_slotid, const Item *toItem, int oldToCount, int count)
{
	if (fromSlot == SLOT_RING)
	{
		const_cast<Item*>(fromItem)->removeGlimmer();
		client->sendSkills();
		// FIX rings: refrescar flags (timeRing/energyRing/stealthRing) y
		// efectos (velocidad/mana shield/invisible) inmediatamente al desequipar.
		checkRing(0);
	}
	if (fromSlot == SLOT_FEET)
		const_cast<Item*>(fromItem)->removeGlimmer();	// Soft Boots: dejan de brillar al sacarlas
	client->sendThingMove(creature, fromSlot, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
	refreshHeadSkillBonus(fromSlot);
	if (fromSlot == SLOT_FEET || fromSlot == SLOT_ARMOR || fromSlot == SLOT_LEGS ||
		fromSlot == SLOT_LEFT || fromSlot == SLOT_RIGHT)
		checkBoh();
	if (fromSlot == SLOT_FEET)
		softBootsTick = 0;
}

//inventory to inventory
void Player::onThingMove(const Creature *creature, slots_t fromSlot, const Item* fromItem,
	int oldFromCount, slots_t toSlot, const Item* toItem, int oldToCount, int count)
{
	if (fromSlot == SLOT_RING)
	{
		const_cast<Item*>(fromItem)->removeGlimmer();
		client->sendSkills();
		// FIX rings: refrescar flags al desequipar.
		checkRing(0);
	}
	else if (toSlot == SLOT_RING)
	{
		const_cast<Item*>(fromItem)->setGlimmer();
		client->sendSkills();
		// FIX rings: refrescar flags al equipar.
		checkRing(0);
	}
	if (fromSlot == SLOT_FEET)
		const_cast<Item*>(fromItem)->removeGlimmer();	// Soft Boots: dejan de brillar al sacarlas
	else if (toSlot == SLOT_FEET)
		const_cast<Item*>(fromItem)->setGlimmer();	// Soft Boots: brillan puestas
	client->sendThingMove(creature, fromSlot, fromItem, oldFromCount, toSlot, toItem, oldToCount, count);
	refreshHeadSkillBonus(fromSlot, toSlot);
	if (fromSlot == SLOT_FEET || toSlot == SLOT_FEET ||
		fromSlot == SLOT_ARMOR || toSlot == SLOT_ARMOR ||
		fromSlot == SLOT_LEGS || toSlot == SLOT_LEGS ||
		fromSlot == SLOT_LEFT || toSlot == SLOT_LEFT ||
		fromSlot == SLOT_RIGHT || toSlot == SLOT_RIGHT)
		checkBoh();
	if (fromSlot == SLOT_FEET)
		softBootsTick = 0;
	if (toSlot == SLOT_FEET && fromItem && fromItem->getID() == ITEM_SOFT_BOOTS_IN_USE)
		onSoftBootsEquipped(const_cast<Item*>(fromItem));
}

//container to inventory
void Player::onThingMove(const Creature *creature, const Container *fromContainer, unsigned char from_slotid,
	const Item* fromItem, int oldFromCount, slots_t toSlot, const Item *toItem, int oldToCount, int count)
{
	if (toSlot == SLOT_RING)
	{
		const_cast<Item*>(fromItem)->setGlimmer();
		client->sendSkills();
		// FIX rings: refrescar flags al equipar.
		checkRing(0);
	}
	if (toSlot == SLOT_FEET)
		const_cast<Item*>(fromItem)->setGlimmer();	// Soft Boots: brillan puestas
	client->sendThingMove(creature, fromContainer, from_slotid, fromItem, oldFromCount, toSlot, toItem, oldToCount, count);
	refreshHeadSkillBonus(toSlot);
	if (toSlot == SLOT_FEET || toSlot == SLOT_ARMOR || toSlot == SLOT_LEGS ||
		toSlot == SLOT_LEFT || toSlot == SLOT_RIGHT)
		checkBoh();
	if (toSlot == SLOT_FEET && fromItem && fromItem->getID() == ITEM_SOFT_BOOTS_IN_USE)
		onSoftBootsEquipped(const_cast<Item*>(fromItem));
}

//container to ground
void Player::onThingMove(const Creature *creature, const Container *fromContainer, unsigned char from_slotid,
	const Item* fromItem, int oldFromCount, const Position &toPos, const Item *toItem, int oldToCount, int count)
{
	client->sendThingMove(creature, fromContainer, from_slotid, fromItem, oldFromCount, toPos, toItem, oldToCount, count);
}

//inventory to ground
void Player::onThingMove(const Creature *creature, slots_t fromSlot,
	const Item* fromItem, int oldFromCount, const Position &toPos, const Item *toItem, int oldToCount, int count)
{
	if (fromSlot == SLOT_RING)
	{
		const_cast<Item*>(fromItem)->removeGlimmer();
		client->sendSkills();
		// FIX rings: refrescar flags al desequipar.
		checkRing(0);
	}
	if (fromSlot == SLOT_FEET)
		const_cast<Item*>(fromItem)->removeGlimmer();	// Soft Boots: dejan de brillar al sacarlas
	client->sendThingMove(creature, fromSlot, fromItem, oldFromCount, toPos, toItem, oldToCount, count);
	refreshHeadSkillBonus(fromSlot);
	if (fromSlot == SLOT_FEET || fromSlot == SLOT_ARMOR || fromSlot == SLOT_LEGS ||
		fromSlot == SLOT_LEFT || fromSlot == SLOT_RIGHT)
		checkBoh();
	if (fromSlot == SLOT_FEET)
		softBootsTick = 0;
}

//ground to container
void Player::onThingMove(const Creature *creature, const Position &fromPos, int stackpos, const Item* fromItem,
	int oldFromCount, const Container *toContainer, unsigned char to_slotid, const Item *toItem, int oldToCount, int count)
{
	client->sendThingMove(creature, fromPos, stackpos, fromItem, oldFromCount, toContainer, to_slotid, toItem, oldToCount, count);
}

//ground to inventory
void Player::onThingMove(const Creature *creature, const Position &fromPos, int stackpos, const Item* fromItem,
	int oldFromCount, slots_t toSlot, const Item *toItem, int oldToCount, int count)
{
	if (toSlot == SLOT_RING)
	{
		const_cast<Item*>(fromItem)->setGlimmer();
		client->sendSkills();
		// FIX rings: refrescar flags al equipar.
		checkRing(0);
	}
	if (toSlot == SLOT_FEET)
		const_cast<Item*>(fromItem)->setGlimmer();	// Soft Boots: brillan puestas
	client->sendThingMove(creature, fromPos, stackpos, fromItem, oldFromCount, toSlot, toItem, oldToCount, count);
	refreshHeadSkillBonus(toSlot);
	if (toSlot == SLOT_FEET || toSlot == SLOT_ARMOR || toSlot == SLOT_LEGS ||
		toSlot == SLOT_LEFT || toSlot == SLOT_RIGHT)
		checkBoh();
	if (toSlot == SLOT_FEET && fromItem && fromItem->getID() == ITEM_SOFT_BOOTS_IN_USE)
		onSoftBootsEquipped(const_cast<Item*>(fromItem));
}

void Player::onCreatureAppear(const Creature *creature)
{
 	client->sendThingAppear(creature);
}

void Player::onCreatureDisappear(const Creature *creature, unsigned char stackPos, bool tele /*= false*/)
{
  client->sendThingDisappear(creature, stackPos, tele);
}

void Player::onThingAppear(const Thing* thing){
	client->sendThingAppear(thing);
}

void Player::onThingTransform(const Thing* thing,int stackpos){
	client->sendThingTransform(thing,stackpos);
}

void Player::onThingDisappear(const Thing* thing, unsigned char stackPos){
	client->sendThingDisappear(thing, stackPos, false);
}
//auto-close containers
void Player::onThingRemove(const Thing* thing){
	client->sendThingRemove(thing);
}

void Player::onItemAddContainer(const Container* container,const Item* item){
	client->sendItemAddContainer(container,item);
}

void Player::onItemRemoveContainer(const Container* container,const unsigned char slot){
	client->sendItemRemoveContainer(container,slot);
}

void Player::onItemUpdateContainer(const Container* container,const Item* item,const unsigned char slot){
	client->sendItemUpdateContainer(container,item,slot);
}

void Player::onCreatureTurn(const Creature *creature, unsigned char stackPos)
{
  client->sendCreatureTurn(creature, stackPos);
}

void Player::onCreatureSay(const Creature *creature, SpeakClasses type, const std::string &text)
{
  client->sendCreatureSay(creature, type, text);
}

void Player::onCreatureChangeOutfit(const Creature* creature) {
		  client->sendSetOutfit(creature);
}

int Player::onThink(int& newThinkTicks)
{
	newThinkTicks = 1000;
	return 1000;
}

void Player::onTileUpdated(const Position &pos)
{
  client->sendTileUpdated(pos);
}

void Player::onTeleport(const Creature *creature, const Position *oldPos, unsigned char oldstackpos) {
  client->sendThingMove(creature, creature,oldPos, oldstackpos, true, 1, 1);
}

void Player::addManaSpent(uint64_t spent){
	if(spent == 0)
		return;

	spent *= g_config.MANA_MUL[vocation];
	if (isPremium() && g_config.PREMMY_SKILL_MUL > 1)
		spent *= g_config.PREMMY_SKILL_MUL;
	spent = (uint64_t)applyFastSkill((int64_t)spent, maglevel, g_config.FAST_ML_FULL, g_config.FAST_ML_END);

	this->manaspent += spent;
	//Magic Level Advance
	int64_t reqMana = this->getReqMana(this->maglevel+1, this->vocation);
	if (this->access < g_config.ACCESS_PROTECT && this->manaspent >= reqMana) {
		this->manaspent -= reqMana;
		this->maglevel++;
		std::stringstream MaglvMsg;
		MaglvMsg << "You advanced from magic level " << (this->maglevel - 1) << " to magic level " << this->maglevel << ".";
		this->sendTextMessage(MSG_ADVANCE, MaglvMsg.str().c_str());
		this->sendStats();
	}
	//End Magic Level Advance*/
}

void Player::addExp(exp_t exp)
{
	this->experience += exp;
	int lastLv = this->level;
	const bool alive = (this->health > 0);
	while (this->experience >= this->getExpForLv(this->level+1)) {
		this->level++;
		this->healthmax += g_config.HP_GAIN[(int)vocation];
		if(alive)
			this->health += g_config.HP_GAIN[(int)vocation];
		this->manamax += g_config.MANA_GAIN[(int)vocation];
		this->mana += g_config.MANA_GAIN[(int)vocation];
		this->capacity += g_config.CAP_GAIN[(int)vocation];
	}
	if(lastLv != this->level)
	{
		if(this->level > lastLv && alive) {
			if(this->health < this->healthmax)
				this->health = this->healthmax;
			if(this->mana < this->manamax)
				this->mana = this->manamax;
		}
		this->setNormalSpeed();
		g_game.changeSpeed(this->getID(), this->getSpeed());
		std::stringstream lvMsg;
		lvMsg << "You advanced from level " << lastLv << " to level " << level << ".";
		this->sendTextMessage(MSG_ADVANCE,lvMsg.str().c_str());
		this->sendStats();
		if(this->level > lastLv) {
			playlogLevel(this, lastLv);   // PRIMEROS_PASOS.md
			if(lastLv < NEWBIE_PROTECTION_MAX_LEVEL && this->level == NEWBIE_PROTECTION_MAX_LEVEL)
				this->sendTextMessage(MSG_ADVANCE, "Last level with newbie protection. From level 16 on you can lose your backpack, items and experience when you die.");
			else if(lastLv <= NEWBIE_PROTECTION_MAX_LEVEL && this->level > NEWBIE_PROTECTION_MAX_LEVEL)
				this->sendTextMessage(MSG_ADVANCE, "Your newbie protection has ended. From now on you can lose your backpack, items and experience when you die. An Amulet of Loss keeps your items.");
			onLevelAdvance(lastLv);
			Sponsors::onLevel(this);   // padrinazgo: hitos del ahijado (PADRINAZGO.md)
		}
	}
}

// Regalos al subir de nivel (docs/gameplay/LEVEL_UP_REWARDS.md). Una caja por nivel nuevo, del rango
// del nivel alcanzado; se abre con "Use" (data/actions/scripts/level_gift.lua). El storage guarda el
// nivel más alto que ya dio regalo: morir y volver a subir no da otra caja.
static const unsigned long LEVEL_GIFT_STORAGE = 9400;
static const int LEVEL_GIFT_MAX_PER_ADVANCE = 20;

unsigned short levelGiftItemId(int lv)
{
	if(lv >= 100) return 20359;   // legendary gift
	if(lv >= 80)  return 20358;   // heroic gift
	if(lv >= 50)  return 20357;   // champion gift
	if(lv >= 35)  return 20356;   // veteran gift
	if(lv >= 20)  return 20355;   // adventurer gift
	return 20354;                 // novice gift
}

void Player::onLevelAdvance(int fromLevel)
{
	// Lo ven todos los que están cerca: efecto dorado y texto que sube.
	g_game.sendMagicEffect(pos, NM_ME_LEVEL_UP);
	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it) {
		Player* spectator = it->second;
		if(spectator && spectator->CanSee(pos.x, pos.y, pos.z)) {
			spectator->sendCreatureHealth(this);
			spectator->sendAnimatedText(pos, 210, "LEVEL UP");
		}
	}

	if(access > 0)
		return;   // GMs: sin regalos (pueden darse exp con comandos)

	long gifted = 0;
	getStorageValue(LEVEL_GIFT_STORAGE, gifted);
	int from = (int)std::max<long>(fromLevel, gifted) + 1;
	if(from > level)
		return;
	if(level - from + 1 > LEVEL_GIFT_MAX_PER_ADVANCE)
		from = level - LEVEL_GIFT_MAX_PER_ADVANCE + 1;

	for(int lv = from; lv <= level; ++lv) {
		const unsigned short giftId = levelGiftItemId(lv);
		Item* gift = Item::CreateItem(giftId, 1);
		if(!gift)
			continue;
		const bool inBag = addItem(gift);
		if(!inBag)
			g_game.addThing(NULL, pos, gift);
		std::stringstream msg;
		msg << "You received " << article(Item::items[giftId].name) << " for reaching level " << lv << "! Use it to open it.";
		if(!inBag)
			msg << " It is on the ground: you have no room.";
		sendTextMessage(MSG_EVENT, msg.str().c_str());
	}
	addStorageValue(LEVEL_GIFT_STORAGE, level);
}

// Keep in sync with data/npc/scripts/lib/daily_task.lua DAILY_MONSTERS
static const char* DAILY_TASK_MONSTER_NAMES[] = {
	"",
	"Rat",
	"Spider",
	"Troll",
	"Rotworm",
	"Orc",
	"Minotaur",
	"Orc Warrior",
	"Cyclops",
	"Dwarf Guard",
	"Larva",
	"Dragon",
	"Hero",
	"Ancient Scarab",
	"Behemoth",
	"Giant Spider",
	"Dragon Lord",
	"Hydra",
	"Warlock",
	"Demon Skeleton",
	"Demon",
	"Fury"
};
static const int DAILY_TASK_MONSTER_COUNT = 21;

static const unsigned long DAILY_STORAGE_DATE = 9200;
static const unsigned long DAILY_STORAGE_STATE = 9201;
static const unsigned long DAILY_STORAGE_MONSTER = 9202;
static const unsigned long DAILY_STORAGE_REQUIRED = 9203;
static const unsigned long DAILY_STORAGE_KILLS = 9204;
static const long DAILY_STATE_ACTIVE = 2;
static const long DAILY_STATE_DONE = 3;

static long dailyTaskTodayCode()
{
	time_t now = time(NULL);
	struct tm* tmNow = localtime(&now);
	return (tmNow->tm_year + 1900) * 10000L + (tmNow->tm_mon + 1) * 100L + tmNow->tm_mday;
}

static bool dailyTaskNamesEqualIgnoreCase(const std::string& a, const std::string& b)
{
	if(a.size() != b.size())
		return false;
	for(size_t i = 0; i < a.size(); ++i) {
		if(tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
			return false;
	}
	return true;
}

static bool dailyTaskMonsterMatches(const std::string& slainName, const std::string& targetName)
{
	if(dailyTaskNamesEqualIgnoreCase(slainName, targetName))
		return true;

	static const char* prefixes[] = { "Angry ", "Furious ", "Enraged " };
	for(size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
		const size_t prefixLen = strlen(prefixes[i]);
		if(slainName.size() > prefixLen) {
			bool prefixOk = true;
			for(size_t j = 0; j < prefixLen; ++j) {
				if(tolower((unsigned char)slainName[j]) != tolower((unsigned char)prefixes[i][j])) {
					prefixOk = false;
					break;
				}
			}
			if(prefixOk) {
				const std::string rest = slainName.substr(prefixLen);
				if(dailyTaskNamesEqualIgnoreCase(rest, targetName))
					return true;
			}
		}
	}
	return false;
}

void Player::tryProgressDailyTask(const std::string& monsterName)
{
	long date = 0;
	long state = 0;
	long monsterId = 0;
	long required = 0;
	long kills = 0;

	if(!getStorageValue(DAILY_STORAGE_DATE, date) || date != dailyTaskTodayCode())
		return;
	if(!getStorageValue(DAILY_STORAGE_STATE, state) || state != DAILY_STATE_ACTIVE)
		return;
	if(!getStorageValue(DAILY_STORAGE_MONSTER, monsterId) || monsterId < 1 || monsterId > DAILY_TASK_MONSTER_COUNT)
		return;
	if(!getStorageValue(DAILY_STORAGE_REQUIRED, required) || required <= 0)
		return;

	const std::string targetName = DAILY_TASK_MONSTER_NAMES[monsterId];
	if(targetName.empty() || !dailyTaskMonsterMatches(monsterName, targetName))
		return;

	if(!getStorageValue(DAILY_STORAGE_KILLS, kills) || kills < 0)
		kills = 0;

	if(kills >= required)
		return;

	++kills;
	addStorageValue(DAILY_STORAGE_KILLS, kills);

	std::stringstream msg;
	msg << "Daily task: " << kills << "/" << required << " " << targetName << ".";
	sendTextMessage(MSG_INFO, msg.str().c_str());

	if(kills >= required) {
		addStorageValue(DAILY_STORAGE_STATE, DAILY_STATE_DONE);
		sendTextMessage(MSG_ADVANCE, "Daily task complete! Report to the Huntmaster and say \"reward\".");
	}
}

unsigned long Player::getIP() const
{
	return client->getIP();
}

void Player::die()
{
	// Protección de novato: no pierde exp, skills ni magic level. El aviso va al volver a entrar
	// (protocol76.cpp), porque al morir el cliente cierra la pantalla de juego.
	if(isNewbieProtected()) {
		addStorageValue(STORAGE_NEWBIE_PROTECTED_DEATH, 1);
		return;
	}

	exp_t lostExp = getLostExperience();
	if(lostExp > 0) {
		addStorageValue(STORAGE_LAST_DEATH_LOST_EXP, (long)lostExp);
	}

	//Magic Level downgrade
	uint64_t sumMana = 0;
	int64_t lostMana = 0;
	for (int64_t i = 1; i <= maglevel; i++) {              //sum up all the mana
		sumMana += getReqMana(i, vocation);
	}

	sumMana += manaspent;

	lostMana = (int64_t)(sumMana * g_config.DIE_PERCENT_MANA/100.0);   //player loses 10% of all spent mana when he dies

    while(lostMana > manaspent){
		lostMana -= manaspent;
		manaspent = getReqMana(maglevel, vocation);
		maglevel--;
	}
	manaspent -= lostMana;
	//End Magic Level downgrade

	//Skill loss
	long lostSkillTries;
	unsigned long sumSkillTries;
	for (int i = 0; i <= 6; i++) {  //for each skill
		lostSkillTries = 0;         //reset to 0
		sumSkillTries = 0;

		for (unsigned c = 11; c <= skills[i][SKILL_LEVEL]; c++) { //sum up all required tries for all skill levels
			sumSkillTries += getReqSkillTries(i, c, vocation);
		}

		sumSkillTries += skills[i][SKILL_TRIES];

		lostSkillTries = (long) (sumSkillTries * g_config.DIE_PERCENT_SKILL/100.0);           //player loses 10% of his skill tries

		while(lostSkillTries > (long)skills[i][SKILL_TRIES]){
			lostSkillTries -= skills[i][SKILL_TRIES];
			skills[i][SKILL_TRIES] = getReqSkillTries(i, skills[i][SKILL_LEVEL], vocation);
			if(skills[i][SKILL_LEVEL] > 10){
				skills[i][SKILL_LEVEL]--;
			}
			else{
				skills[i][SKILL_LEVEL] = 10;
				skills[i][SKILL_TRIES] = 0;
				lostSkillTries = 0;
				break;
			}
		}
		skills[i][SKILL_TRIES] -= lostSkillTries;
	}
	//End Skill loss

	//Level Downgrade
	long newLevel = level;
	while((experience - getLostExperience()) < getExpForLv(newLevel)) //0.1f is also used in die().. maybe we make a little function for exp-loss?
	{
		if(newLevel > 1)
			newLevel--;
		else
			break;
	}

	if(newLevel != level)
	{
		std::stringstream lvMsg;
		lvMsg << "You were downgraded from level " << level << " to level " << newLevel << ".";
		client->sendTextMessage(MSG_ADVANCE, lvMsg.str().c_str());

	}
}

void Player::preSave()
{
	if (health <= 0)
	{
		health = healthmax;
		pos.x = masterPos.x;
		pos.y = masterPos.y;
		pos.z = masterPos.z;

		exp_t lostExp = getLostExperience();
		if(lostExp > 0) {
			addStorageValue(STORAGE_LAST_DEATH_LOST_EXP, (long)lostExp);
		}
		experience -= lostExp;

		while(experience < getExpForLv(level))
		{
			if(level > 1)
				level--;
			else
				break;

			// This checks (but not the downgrade sentences) aren't really necesary cause if the
			// player has a "normal" hp,mana,etc when he gets level 1 he will not lose more
			// hp,mana,etc... but here they are :P
			if ((healthmax -= g_config.HP_GAIN[(int)vocation]) < 0) //This could be avoided with a proper use of unsigend int
				healthmax = 0;

			health = healthmax;

			if ((manamax -= g_config.MANA_GAIN[(int)vocation]) < 0) //This could be avoided with a proper use of unsigend int
				manamax = 0;

			mana = manamax;

			if ((capacity -= g_config.CAP_GAIN[(int)vocation]) < 0) //This could be avoided with a proper use of unsigend int
				capacity = 0.0;
		}
	}
}

void Player::kickPlayer()
{
	client->logout();
}

bool Player::gainManaTick()
{
	int64_t add;
	manaTick++;
	if(vocation >= 0 && vocation < 5)
	{
		if (promoted)
		{
			if (isPremium())
			{
				if(manaTick < advancedGainManaVector[vocation][0])
					return false;
				manaTick = 0;
				add = advancedGainManaVector[vocation][1];
			}
			else
			{
				if(manaTick < promotedGainManaVector[vocation][0])
					return false;
				manaTick = 0;
				add = promotedGainManaVector[vocation][1];
			}
		}
		else if (isPremium())
		{
			if(manaTick < premiumGainManaVector[vocation][0])
				return false;
			manaTick = 0;
			add = premiumGainManaVector[vocation][1];
		}
		else
		{
			if(manaTick < gainManaVector[vocation][0])
				return false;
			manaTick = 0;
			add = gainManaVector[vocation][1];
		}
	}
	else{
		add = 5;
	}

	add += lowLevelRegenExtra(add, lowLevelManaRest);
	mana += min(add * g_config.MANA_TICK_MUL, manamax - mana);

	return true;
}

bool Player::gainHealthTick()
{
	int add;
	healthTick++;
	if(vocation >= 0 && vocation < 5)
	{
		if (promoted)
		{
			if (isPremium())
			{
				if(healthTick < advancedGainHealthVector[vocation][0])
					return false;
				healthTick = 0;
				add = advancedGainHealthVector[vocation][1];
			}
			else
			{
				if(healthTick < promotedGainHealthVector[vocation][0])
					return false;
				healthTick = 0;
				add = promotedGainHealthVector[vocation][1];
			}
		}
		else if (isPremium())
		{
			if(healthTick < premiumGainHealthVector[vocation][0])
				return false;
			healthTick = 0;
			add = premiumGainHealthVector[vocation][1];
		}
		else
		{
			if(healthTick < gainHealthVector[vocation][0])
				return false;
			healthTick = 0;
			add = gainHealthVector[vocation][1];
		}
	}
	else{
		add = 5;
	}

	add += (int)lowLevelRegenExtra(add, lowLevelHealthRest);
	health += min(add * g_config.HEALTH_TICK_MUL, healthmax - health);

	return true;
}

// Regen extra de nivel bajo: `lowlevelregenbonus` % del pulso, escalado por lowLevelHelp().
// Se acumula en centésimas y suma puntos enteros de a uno, así el pulso casi no cambia a la vista
// y la ayuda se apaga sola, nivel a nivel, hasta el 31.
int64_t Player::lowLevelRegenExtra(int64_t add, int& rest) const
{
	const int help = lowLevelHelp();
	if(help <= 0 || add <= 0 || g_config.LOWLEVEL_REGEN_BONUS <= 0) {
		rest = 0;
		return 0;
	}
	rest += (int)(add * g_config.LOWLEVEL_REGEN_BONUS * help / 100);
	const int64_t extra = rest / 100;
	rest %= 100;
	return extra;
}

void Player::removeList()
{
	listPlayer.removeList(getID());

	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it)
	{
		(*it).second->notifyLogOut(this);
	}

}

void Player::addList()
{
	for(AutoList<Player>::listiterator it = Player::listPlayer.list.begin(); it != Player::listPlayer.list.end(); ++it)
	{
		(*it).second->notifyLogIn(this);
	}

	listPlayer.addList(this);
}

void Player::notifyLogIn(Player* login_player)
{
	VIPListSet::iterator it = VIPList.find(login_player->getGUID());
	if(it != VIPList.end()){
		client->sendVIPLogIn(login_player->getGUID());
		sendTextMessage(MSG_SMALLINFO, (login_player->getName() + " has logged in.").c_str());
	}
}

void Player::notifyLogOut(Player* logout_player)
{
	VIPListSet::iterator it = VIPList.find(logout_player->getGUID());
	if(it != VIPList.end()){
		client->sendVIPLogOut(logout_player->getGUID());
		sendTextMessage(MSG_SMALLINFO, (logout_player->getName() + " has logged out.").c_str());
	}
}

bool Player::removeVIP(unsigned long _guid)
{
	VIPListSet::iterator it = VIPList.find(_guid);
	if(it != VIPList.end()){
		VIPList.erase(it);
		return true;
	}
	return false;
}

bool Player::addVIP(unsigned long _guid, std::string &name, bool isOnline, bool internal /*=false*/)
{
	if(guid == _guid){
		if(!internal)
			sendTextMessage(MSG_SMALLINFO, "You cannot add yourself.");
		return false;
	}

	if(VIPList.size() > 50){
		if(!internal)
			sendTextMessage(MSG_SMALLINFO, "You cannot add more players.");
		return false;
	}

	VIPListSet::iterator it = VIPList.find(_guid);
	if(it != VIPList.end()){
		if(!internal)
			sendTextMessage(MSG_SMALLINFO, "You have already added this player.");
		return false;
	}

	VIPList.insert(_guid);

	if(!internal)
		client->sendVIP(_guid, name, isOnline);

	return true;
}

unsigned long Player::getCarriedCoinValue()
{
   unsigned long coins = 0;
   for(int slot = 1; slot <= 10; slot++){
       Item *item = items[slot];
       if (item){
           Container *container = dynamic_cast<Container*>(item);
           if (item->getID() == ITEM_COINS_GOLD){
               coins += item->getItemCountOrSubtype();
           }
           else if(item->getID() == ITEM_COINS_PLATINUM){
               coins += 100*item->getItemCountOrSubtype();
           }
           else if(item->getID() == ITEM_COINS_CRYSTAL){
               coins += 10000*item->getItemCountOrSubtype();
           }
           else if(container){
               coins = getContainerCoins(container, coins);
           }
       }
   }
   return coins;
}

static unsigned long coinStackGoldValue(unsigned short id, unsigned char count)
{
	if(id == ITEM_COINS_GOLD)
		return count;
	if(id == ITEM_COINS_PLATINUM)
		return (unsigned long)count * 100;
	if(id == ITEM_COINS_CRYSTAL)
		return (unsigned long)count * 10000;
	return 0;
}

static unsigned long countLootCoinsInContainer(Container* container)
{
	unsigned long total = 0;
	if(!container)
		return 0;

	for(ContainerList::const_iterator cit = container->getItems(); cit != container->getEnd(); ++cit) {
		Item* item = *cit;
		if(!item)
			continue;

		Container* sub = dynamic_cast<Container*>(item);
		if(sub) {
			total += countLootCoinsInContainer(sub);
			continue;
		}

		unsigned short id = item->getID();
		if(id == ITEM_COINS_GOLD || id == ITEM_COINS_PLATINUM || id == ITEM_COINS_CRYSTAL)
			total += coinStackGoldValue(id, item->getItemCountOrSubtype());
	}

	return total;
}

static void removeLootCoinsFromContainer(Container* container)
{
	if(!container)
		return;

	std::list<Item*> toRemove;
	for(ContainerList::const_iterator cit = container->getItems(); cit != container->getEnd(); ++cit) {
		Item* item = *cit;
		if(!item)
			continue;

		Container* sub = dynamic_cast<Container*>(item);
		if(sub) {
			removeLootCoinsFromContainer(sub);
			continue;
		}

		unsigned short id = item->getID();
		if(id == ITEM_COINS_GOLD || id == ITEM_COINS_PLATINUM || id == ITEM_COINS_CRYSTAL)
			toRemove.push_back(item);
	}

	for(std::list<Item*>::iterator it = toRemove.begin(); it != toRemove.end(); ++it) {
		container->removeItem(*it);
		g_game.FreeThing(*it);
	}
}

bool Player::hasGoldenAmuletEquipped() const
{
	return items[SLOT_NECKLACE] && items[SLOT_NECKLACE]->getID() == ITEM_GOLDEN_AMULET;
}

bool Player::addGoldToBankBalance(uint64_t amount)
{
	if(amount == 0)
		return true;

	Account account = IOAccount::instance()->loadAccount((unsigned long)getAccount());
	if(account.accnumber != (unsigned long)getAccount())
		return false;

	account.balance += amount;
	return IOAccount::instance()->saveAccount(account);
}

uint64_t Player::bankMonsterLootCoins(Container* container)
{
	if(!hasGoldenAmuletEquipped() || !container)
		return 0;

	unsigned long total = countLootCoinsInContainer(container);
	if(total == 0)
		return 0;

	if(!addGoldToBankBalance((uint64_t)total))
		return 0;

	removeLootCoinsFromContainer(container);
	return (uint64_t)total;
}

bool Player::canPayWithBank(unsigned long cost)
{
   unsigned long hand = getCarriedCoinValue();
   if(hand >= cost)
       return true;

   Account account = IOAccount::instance()->loadAccount((unsigned long)getAccount());
   if(account.accnumber != (unsigned long)getAccount())
       return false;

   return hand + account.balance >= cost;
}

bool Player::removeCoinsWithBank(unsigned long cost)
{
   unsigned long hand = getCarriedCoinValue();

   Account account = IOAccount::instance()->loadAccount((unsigned long)getAccount());
   if(account.accnumber != (unsigned long)getAccount())
       return hand >= cost && removeCoins((signed long)cost);

   if(hand + account.balance < cost)
       return false;

   unsigned long fromHand = hand < cost ? hand : cost;
   unsigned long fromBank = cost - fromHand;

   if(fromHand > 0){
       if(!removeCoins((signed long)fromHand))
           return false;

       if(!IOPlayer::instance()->savePlayer(this)){
           payBack(fromHand);
           IOPlayer::instance()->savePlayer(this);
           return false;
       }
   }

   if(fromBank > 0){
       account.balance -= (uint64_t)fromBank;
       if(!IOAccount::instance()->saveAccount(account)){
           if(fromHand > 0)
               payBack(fromHand);
           if(fromHand > 0)
               IOPlayer::instance()->savePlayer(this);
           return false;
       }

       std::stringstream bankMsg;
       bankMsg << "Paid " << fromBank << " gp from your bank account.";
       if(fromHand > 0)
           bankMsg << " (" << fromHand << " gp from inventory).";
       else
           bankMsg << " Balance: " << account.balance << " gp.";
       sendTextMessage(MSG_EVENT, bankMsg.str().c_str());
   }

   return true;
}

bool Player::getCoins(unsigned long requiredcoins)
{
   return canPayWithBank(requiredcoins);
}

unsigned long Player::getContainerCoins(Container* container, unsigned long coins)
{
   for(int number = container->size()-1; number >= 0; number--){
       Container *subcontainer = dynamic_cast<Container*>(container->getItem(number));
       if (container->getItem(number)->getID() == ITEM_COINS_GOLD){
           coins += container->getItem(number)->getItemCountOrSubtype();
       }
       else if(container->getItem(number)->getID() == ITEM_COINS_PLATINUM){
           coins += 100*container->getItem(number)->getItemCountOrSubtype();
       }
       else if(container->getItem(number)->getID() == ITEM_COINS_CRYSTAL){
           coins += 10000*container->getItem(number)->getItemCountOrSubtype();
       }
       else if(subcontainer){
           coins = getContainerCoins(subcontainer, coins);
       }
   }
   return coins;
}

bool Player::getItem(int itemid, int count)
{
   for(int slot = 1; slot <= 10; slot++){
       if (count <= 0){
           return true;
       }
       Item *item = items[slot];
       if (item){
           Container *container = dynamic_cast<Container*>(item);
           if (item->getID() == itemid){
               if (item->isStackable()){
                   count -= item->getItemCountOrSubtype();
               }
               else{
                   return true;
               }
           }
           else if(container){
               count = getContainerItem(container, itemid, count);
           }
       }
   }
   return false;
}

static void collectExactContainerItems(Container* container, unsigned short itemid, int subtype, std::vector<Item*>& matches)
{
	for(int number = container->size()-1; number >= 0; number--){
		Item* item = container->getItem(number);
		if(!item)
			continue;

		if(item->getID() == itemid && (int)item->getFluidType() == subtype)
			matches.push_back(item);

		Container* subcontainer = dynamic_cast<Container*>(item);
		if(subcontainer)
			collectExactContainerItems(subcontainer, itemid, subtype, matches);
	}
}

int Player::getExactItemCount(unsigned short itemid, int subtype)
{
	std::vector<Item*> matches;

	for(int slot = 1; slot <= 10; slot++){
		Item* item = items[slot];
		if(!item)
			continue;

		if(item->getID() == itemid && (int)item->getFluidType() == subtype)
			matches.push_back(item);

		Container* container = dynamic_cast<Container*>(item);
		if(container)
			collectExactContainerItems(container, itemid, subtype, matches);
	}

	return (int)matches.size();
}

bool Player::removeExactItems(unsigned short itemid, int subtype, int count)
{
	if(count <= 0)
		return false;

	std::vector<Item*> matches;

	for(int slot = 1; slot <= 10; slot++){
		Item* item = items[slot];
		if(!item)
			continue;

		if(item->getID() == itemid && (int)item->getFluidType() == subtype)
			matches.push_back(item);

		Container* container = dynamic_cast<Container*>(item);
		if(container)
			collectExactContainerItems(container, itemid, subtype, matches);
	}

	if((int)matches.size() < count)
		return false;

	for(int i = 0; i < count; i++){
		if(!removeItem(matches[i]))
			return false;
	}

	return true;
}

signed long Player::getContainerItem(Container* container, int itemid, int count)
{
   for(int number = container->size()-1; number >= 0; number--){
       Container *subcontainer = dynamic_cast<Container*>(container->getItem(number));
       if (container->getItem(number)->getID() == itemid){
           if (container->getItem(number)->isStackable()){
               count -= container->getItem(number)->getItemCountOrSubtype();
           }
           else{
               count = 0;
               return count;
           }
       }
       else if(subcontainer){
           Container *subcontainer = dynamic_cast<Container*>(container->getItem(number));
           count = getContainerItem(subcontainer, itemid, count);
       }
   }
   return count;
}

bool Player::removeCoins(signed long cost)
{
   int value;
   for(int slot = 0; slot <= 10; slot++){
       Item *item = items[slot];
       if (item && cost > 0){
           Container *container = dynamic_cast<Container*>(item);
           if (item->getID() == ITEM_COINS_GOLD || item->getID() == ITEM_COINS_PLATINUM || item->getID() == ITEM_COINS_CRYSTAL){
               value = 1;
               if (item->getID() == ITEM_COINS_PLATINUM){
                   value = 100;
               }
               else if(item->getID() == ITEM_COINS_CRYSTAL){
                   value = 10000;
               }
               if (item->getItemCountOrSubtype()*value > cost){
                   int worth = (cost/value);
                   if((double)(cost/value) <= 1){
                       worth = 1;
                   }
                   signed long newcost = -1*(value*(item->getItemCountOrSubtype()-(item->getItemCountOrSubtype()-worth))-cost);
                   if (item->getItemCountOrSubtype()-worth > 0){
                       item->setItemCountOrSubtype(item->getItemCountOrSubtype()-worth);
                   }
                   else{
                       items[slot] = NULL;
                   }
                   cost = newcost;
                   if (cost < 0){
                       payBack(cost*-1);
                       cost = 0;
                   }
               }
               else if(item->getItemCountOrSubtype()*value <= cost){
                   cost -= item->getItemCountOrSubtype()*value;
                   items[slot] = NULL;
               }
               sendInventory(slot);
           }
           else if(container){
               cost = removeContainerCoins(container, cost);
           }
       }
   }
   if (cost > 0){
       if(!removeCoins(cost)){
           return false;
       }
   }
   return true;
}

signed long Player::removeContainerCoins(Container* container, signed long cost)
{
   int value;
   for(int number = 0; number < container->size(); number++){
       if (cost <= 0){
           return cost;
       }
       Item *item = container->getItem(number);
       Container *subcontainer = dynamic_cast<Container*>(item);
       if (item->getID() == ITEM_COINS_GOLD || item->getID() == ITEM_COINS_PLATINUM || item->getID() == ITEM_COINS_CRYSTAL){
           value = 1;
           if (item->getID() == ITEM_COINS_PLATINUM){
               value = 100;
           }
           else if(item->getID() == ITEM_COINS_CRYSTAL){
               value = 10000;
           }
           if (item->getItemCountOrSubtype()*value > cost){
               int worth = (cost/value);
               if((double)(cost/value) <= 1){
                   worth = 1;
               }
               signed long newcost = -1*(value*(item->getItemCountOrSubtype()-(item->getItemCountOrSubtype()-worth))-cost);
               if (item->getItemCountOrSubtype()-worth > 0){
                   item->setItemCountOrSubtype(item->getItemCountOrSubtype()-worth);
                   onItemUpdateContainer(container, item, number);
               }
               else{
                   container->removeItem(item);
                   onItemRemoveContainer(container, number);
                   number--;
               }
               cost = newcost;
               if (cost < 0){
                   payBack(cost*-1);
                   cost = 0;
               }
           }
           else if(item->getItemCountOrSubtype()*value <= cost){
               cost -= item->getItemCountOrSubtype()*value;
               container->removeItem(item);
               onItemRemoveContainer(container, number);
               number--;
           }
       }
       else if(subcontainer){
           cost = removeContainerCoins(subcontainer, cost);
       }
   }
   return cost;
}

bool Player::removeItem(int itemid, int count)
{
	for (int slot = 1; slot <= 10 && count > 0; slot++)
	{
		Item *item = items[slot];
		if (item)
		{
			Container *container = dynamic_cast<Container*>(item);
			if (item->getID() == itemid)
			{
				// Same rules as removeContainerItem: a stack of exactly count+1 used to be removed
				// whole ("> 1"), and a non-stackable counted as the whole amount.
				if (item->isStackable() && item->getItemCountOrSubtype()-count > 0)
				{
					item->setItemCountOrSubtype(item->getItemCountOrSubtype()-count);
					count = 0;
				}
				else if (item->isStackable())
				{
					count -= item->getItemCountOrSubtype();
					items[slot] = NULL;
				}
				else
				{
					items[slot] = NULL;
					count--;
				}
				sendInventory(slot);
			}
			else if (container)
               count = removeContainerItem(container, itemid, count);
		}
	}

	if (count <= 0)
		return true;
	else
		return false;
}

signed long Player::removeContainerItem(Container* container, int itemid, int count)
{
   for(int number = 0; number < container->size(); number++){
       if (count > 0){
           Item *item = container->getItem(number);
           Container *subcontainer = dynamic_cast<Container*>(item);
           if (item->getID() == itemid){
               if (item->isStackable() && item->getItemCountOrSubtype()-count > 0){
                   item->setItemCountOrSubtype(item->getItemCountOrSubtype()-count);
                   onItemUpdateContainer(container, item, number);
                   count = 0;
               }
               else if(item->isStackable() && item->getItemCountOrSubtype()-count <= 0){
                   count -= item->getItemCountOrSubtype();
                   container->removeItem(item);
                   onItemRemoveContainer(container, number);
                   number--;
               }
               else{
                   container->removeItem(item);
                   onItemRemoveContainer(container, number);
                   count = 0;
            }
           }
           else if(subcontainer){
               count = removeContainerItem(subcontainer, itemid, count);
           }
       }
       else{
           return count;
       }
   }
   return count;
}

void Player::payBack(unsigned long cost)
{
   while(cost >= 10000){
       const unsigned long crystals = std::min<unsigned long>(cost / 10000, 100);
       TLMaddItem(ITEM_COINS_CRYSTAL, (unsigned char)crystals, true);
       cost -= 10000 * crystals;
   }
   while(cost >= 100){
       const unsigned long platinums = std::min<unsigned long>(cost / 100, 100);
       TLMaddItem(ITEM_COINS_PLATINUM, (unsigned char)platinums, true);
       cost -= 100 * platinums;
   }
   if(cost > 0){
       TLMaddItem(ITEM_COINS_GOLD, (unsigned char)cost, true);
   }
}

bool Player::TLMaddItem(int itemid, unsigned char count, bool dropIfFull)
{
	Item *item = Item::CreateItem(itemid, count);
	if(!items[1] && item->getSlotPosition() & SLOTP_HEAD)
		{ addItemInventory(item, 1); return true; }
	else if(!items[2] && item->getSlotPosition() & SLOTP_NECKLACE)
		{ addItemInventory(item, 2); return true; }
	else if(!items[3] && item->getSlotPosition() & SLOTP_BACKPACK)
		{ addItemInventory(item, 3); return true; }
	else if(!items[4] && item->getSlotPosition() & SLOTP_ARMOR)
		{ addItemInventory(item, 4); return true; }
	else if(!items[7] && item->getSlotPosition() & SLOTP_LEGS)
		{ addItemInventory(item, 7); return true; }
	else if(!items[8] && item->getSlotPosition() & SLOTP_FEET)
		{ addItemInventory(item, 8); return true; }
	else if(!items[9] && item->getSlotPosition() & SLOTP_RING)
		{ addItemInventory(item, 9); return true; }
	else if((!items[5] && !items[6]) || (!items[5] && items[6] && !(items[6]->getSlotPosition() & SLOTP_TWO_HAND)))
		{ addItemInventory(item, 5); return true; }
	else if((!items[6] && !items[5]) || (!items[6] && items[5] && !(items[5]->getSlotPosition() & SLOTP_TWO_HAND)))
		{ addItemInventory(item, 6); return true; }
	else if(!items[10])
		{ addItemInventory(item, 10); return true; }
	else{
       for(int slot = 1; slot <= 10; slot++){
          Container *container = dynamic_cast<Container*>(items[slot]);
          if (container && container->size() < container->capacity()){
                 container->addItem(item);
                 onItemAddContainer(container,item);
                 return true;
         }
     }
       // No room. Buys pass dropIfFull=false: the item is discarded and false makes the NPC
       // refund (it used to drop the item AND refund = free item). Coins and rewards pass true:
       // they go to the player's feet instead of being lost. The old stack merging on the
       // floor, which lost or duplicated coins, is gone.
       Tile *playerTile = dropIfFull ? g_game.getTile(pos.x, pos.y, pos.z) : NULL;
       if(!playerTile){
           delete item;
           return false;
       }
       playerTile->addThing(item);
       item->pos = pos;
       g_game.sendAddThing(this, pos, item);
       sendTextMessage(MSG_INFO, "You have no room for it. It was placed at your feet.");
       return true;
	}
	return true;
}

void Player::sendHouseWindow(House* house, const Position& pos, rights_t rights)
{
	if (!house)
		return;

	editedHouse = house;
	editedHousePos = pos;
	editedHouseRights = rights;

	std::string members;
	if (rights == HOUSE_OWNER)
		members = house->getOwner();
	else if (rights == HOUSE_SUBOWNER)
		members = house->getSubOwners();
	else if (rights == HOUSE_DOOROWNER)
		members = house->getDoorOwners(pos);
	else if (rights == HOUSE_GUEST)
		members = house->getGuests();
	client->sendHouseWindow(members);
}

void Player::receiveHouseWindow(std::string membersAfter)
{
	if (!editedHouse)
	{
		std::cout << "Player: receiveHouseWindow: house window was never sent!" << std::endl;
		return;
	}

	std::string membersBefore;

	if (editedHouseRights == HOUSE_GUEST)
	{
		membersBefore = editedHouse->getGuests();
		editedHouse->setGuests(membersAfter);
	}
	else if (editedHouseRights == HOUSE_DOOROWNER)
	{
		membersBefore = editedHouse->getDoorOwners(editedHousePos);
		editedHouse->setDoorOwners(membersAfter, editedHousePos);
	}
	else if (editedHouseRights == HOUSE_SUBOWNER)
	{
		membersBefore = editedHouse->getSubOwners();
		editedHouse->setSubOwners(membersAfter);
	}
	else if (editedHouseRights == HOUSE_OWNER)
	{
		membersBefore = editedHouse->getOwner();
		editedHouse->setOwner(membersAfter);
	}

	std::string members = membersBefore + std::string("\n") + membersAfter;
	boost::tokenizer<> tokens(members, boost::char_delimiters_separator<char>(false, NULL, "\n"));

	for (boost::tokenizer<>::iterator tok = tokens.begin(); tok != tokens.end(); ++tok)
	{
		Game* game = client->getGame();
		Creature* creature = game->getCreatureByName(*tok);
		Player* player = creature? dynamic_cast<Player*>(creature) : NULL;

		if (player)
		{
			player->houseRightsChanged = true;

			Tile* tile = game->getTile(player->pos);	// kick player from house if he has no rights
			if (tile && tile->getHouse() && tile->getHouse()->getPlayerRights(*tok) == HOUSE_NONE)
				game->teleport(player, tile->getHouse()->getFrontDoor());
		}
	}

	editedHouse = NULL;
	editedHouseRights = HOUSE_NONE;
}

static int imbueMlFromAid(unsigned short aid)
{
	if(aid >= ITEM_VIOLET_ML_AID && aid <= ITEM_VIOLET_ML_AID_MAX)
		return aid - ITEM_VIOLET_ML_AID + 1;
	return 0;
}

static int hasteStacksFromAid(unsigned short aid)
{
	if(aid >= ITEM_HASTE_ENCHANT_AID && aid <= ITEM_HASTE_ENCHANT_AID_MAX)
		return aid - ITEM_HASTE_ENCHANT_AID + 1;
	return 0;
}

static int emeraldStacksFromAid(unsigned short aid, const Item* item)
{
	if(aid >= ITEM_EMERALD_SKILL_AID && aid <= ITEM_EMERALD_SKILL_AID_MAX)
		return aid - ITEM_EMERALD_SKILL_AID + 1;
	if(aid == ITEM_EMERALD_SKILL_AID_LEGACY && item && item->getArmor() > 0 && !item->isWeapon())
		return 3;
	return 0;
}

static int rubyStacksFromAid(unsigned short aid)
{
	if(aid >= ITEM_RUBY_ATTACK_AID && aid <= ITEM_RUBY_ATTACK_AID_MAX)
		return aid - ITEM_RUBY_ATTACK_AID + 1;
	return 0;
}

static int rubySpeedPercentFromStacks(int stacks)
{
	switch(stacks){
	case 1: return 5;
	case 2: return 9;
	case 3: return 16;
	default: return 0;
	}
}

static int rubyAttackDelayFromStacks(int stacks)
{
	const int percent = rubySpeedPercentFromStacks(stacks);
	if(percent <= 0)
		return PLAYER_ATTACK_DELAY_MS;
	return PLAYER_ATTACK_DELAY_MS * (100 - percent) / 100;
}

static bool isWandItem(int id)
{
	switch(id){
	case ITEM_QUAGMIRE_ROD:
	case ITEM_SNAKEBITE_ROD:
	case ITEM_TEMPEST_ROD:
	case ITEM_VOLCANIC_ROD:
	case ITEM_MOONLIGHT_ROD:
	case ITEM_WAND_OF_INFERNO:
	case ITEM_WAND_OF_PLAGUE:
	case ITEM_WAND_OF_COSMIC_ENERGY:
	case ITEM_WAND_OF_VORTEX:
	case ITEM_WAND_OF_DRAGONBREATH:
	case ITEM_CRIMSON_WAND:
	case ITEM_TRAIN_WAND:
		return true;
	default:
		return false;
	}
}

static int nightglassStacksFromAid(unsigned short aid)
{
	if(aid >= ITEM_NIGHTGLASS_SPEED_AID && aid <= ITEM_NIGHTGLASS_SPEED_AID_MAX)
		return aid - ITEM_NIGHTGLASS_SPEED_AID + 1;
	return 0;
}

static int nightglassSpeedPercentFromStacks(int stacks)
{
	if(stacks <= 0)
		return 0;
	return stacks * 5;
}

static int nightglassAttackDelayFromStacks(int stacks)
{
	const int percent = nightglassSpeedPercentFromStacks(stacks);
	if(percent <= 0)
		return PLAYER_ATTACK_DELAY_MS;
	return PLAYER_ATTACK_DELAY_MS * (100 - percent) / 100;
}

static int crystalArrowStacksFromAid(unsigned short aid)
{
	if(aid >= ITEM_CRYSTAL_ARROW_SPEED_AID && aid <= ITEM_CRYSTAL_ARROW_SPEED_AID_MAX)
		return aid - ITEM_CRYSTAL_ARROW_SPEED_AID + 1;
	return 0;
}

static int crystalArrowSpeedPercentFromStacks(int stacks)
{
	if(stacks <= 0)
		return 0;
	return stacks * 5;
}

static int crystalArrowAttackDelayFromStacks(int stacks)
{
	const int percent = crystalArrowSpeedPercentFromStacks(stacks);
	if(percent <= 0)
		return PLAYER_ATTACK_DELAY_MS;
	return PLAYER_ATTACK_DELAY_MS * (100 - percent) / 100;
}

static bool isNightglassDaggerItem(const Item* item)
{
	return item && item->getID() == ITEM_NIGHTGLASS_DAGGER;
}

static bool isCrystalArrowItem(const Item* item)
{
	return item && item->getID() == ITEM_CRYSTAL_ARROW;
}

static bool isRubyImbueWeaponItem(const Item* item)
{
	return item && item->isWeapon() && item->getWeaponType() != SHIELD &&
		!isWandItem(item->getID()) && !isNightglassDaggerItem(item) &&
		!isCrystalArrowItem(item) && !isPaladinStar(item->getID()) && !isMeleeRelic(item->getID()) &&
		item->getID() != ITEM_QUICKSILVER_KATANA &&
		rubyStacksFromAid(item->getActionId()) > 0;
}

static bool isNightglassImbueWeaponItem(const Item* item)
{
	return isNightglassDaggerItem(item) &&
		nightglassStacksFromAid(item->getActionId()) > 0;
}

static bool isCrystalArrowImbueWeaponItem(const Item* item)
{
	return isCrystalArrowItem(item) &&
		crystalArrowStacksFromAid(item->getActionId()) > 0;
}

Item* Player::getActiveWeapon() const
{
	// Any equipped wand overrides melee/ranged attacks in combat.
	if(getWandId() > 0){
		for(int slot = SLOT_RIGHT; slot <= SLOT_LEFT; ++slot){
			if(items[slot] && isWandItem(items[slot]->getID()))
				return items[slot];
		}
	}

	for(int slot = SLOT_RIGHT; slot <= SLOT_LEFT; ++slot){
		Item* item = items[slot];
		if(!item || !item->isWeapon() || item->getWeaponType() == SHIELD)
			continue;

		// Combat skips a DIST weapon without matching ammo and can fall back
		// to the other hand; only treat it as active if GetDistWeapon resolves.
		if(item->getWeaponType() == DIST && !GetDistWeapon())
			continue;

		return item;
	}

	return NULL;
}

unsigned short Player::getPaladinStarId() const
{
	Item* weapon = getActiveWeapon();
	return (vocation == VOCATION_PALADIN || access >= g_config.ACCESS_PROTECT) && weapon && isPaladinStar(weapon->getID())
		? weapon->getID() : 0;
}

void Player::refreshHeadSkillBonus(slots_t fromSlot, slots_t toSlot)
{
	if(fromSlot != SLOT_HEAD && toSlot != SLOT_HEAD)
		return;
	checkBoh();
	if(client)
		client->sendSkills();
}

void Player::checkBoh()
{
	bool bohNow = (items[SLOT_FEET] && items[SLOT_FEET]->getID() == ITEM_BOH);
	int hasteNow = items[SLOT_FEET] ? hasteStacksFromAid(items[SLOT_FEET]->getActionId()) : 0;
	if(items[SLOT_FEET] && items[SLOT_FEET]->getID() == ITEM_WAYFARER_BOOTS)
		hasteNow += 2;

	int wandMlNow = 0;
	for(int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++){
		if(items[slot] && isWandItem(items[slot]->getID())){
			wandMlNow = imbueMlFromAid(items[slot]->getActionId());
			break;
		}
	}

	int rubyNow = 0;
	int nightglassNow = 0;
	int crystalArrowNow = 0;
	Item* activeWeapon = getActiveWeapon();
	if(!activeWeapon || activeWeapon->getID() != ITEM_RIFTBLADE)
		riftCombo.reset();
	if(activeWeapon){
		if(isRubyImbueWeaponItem(activeWeapon))
			rubyNow = rubyStacksFromAid(activeWeapon->getActionId());
		else if(isNightglassImbueWeaponItem(activeWeapon))
			nightglassNow = nightglassStacksFromAid(activeWeapon->getActionId());
		else if(isCrystalArrowImbueWeaponItem(activeWeapon))
			crystalArrowNow = crystalArrowStacksFromAid(activeWeapon->getActionId());
	}

	const bool isMageVoc = (vocation == VOCATION_SORCERER || vocation == VOCATION_DRUID ||
		access >= g_config.ACCESS_PROTECT);   // el GM recibe también los bonos de mago
	int helmMlNow = (items[SLOT_HEAD] && (items[SLOT_HEAD]->getID() == ITEM_MAGIC_TURBAN ||
		(items[SLOT_HEAD]->getID() == ITEM_STARBINDER_HOOD && isMageVoc))) ? 1 : 0;

	int armorMlNow = (items[SLOT_ARMOR] && items[SLOT_ARMOR]->getID() == ITEM_FURY_CAPE && isMageVoc) ? 1 : 0;
	if(items[SLOT_LEGS] && items[SLOT_LEGS]->getID() == ITEM_KILNFIRE_LEGGINGS && isMageVoc)
		armorMlNow += 1;

	int emeraldNow = items[SLOT_ARMOR] ? emeraldStacksFromAid(items[SLOT_ARMOR]->getActionId(), items[SLOT_ARMOR]) : 0;

	int crimsonHelmNow = (items[SLOT_HEAD] && items[SLOT_HEAD]->getID() == ITEM_CRIMSON_HELMET &&
		isKnightOrPaladinFamily(vocation)) ? 1 : 0;

	if(boh != bohNow || hasteEnchantStacks != hasteNow || imbueWandMl != wandMlNow ||
		imbueRubyWeapon != rubyNow || imbueEmeraldArmor != emeraldNow ||
		imbueCrimsonHelm != crimsonHelmNow ||
		imbueHelmMl != helmMlNow || imbueArmorMl != armorMlNow ||
		imbueNightglassSpeed != nightglassNow ||
		imbueCrystalArrowSpeed != crystalArrowNow)
	{
		int hadRuby = imbueRubyWeapon;
		int hadEmerald = imbueEmeraldArmor;
		int hadCrimsonHelm = imbueCrimsonHelm;
		int hadNightglass = imbueNightglassSpeed;
		int hadCrystalArrow = imbueCrystalArrowSpeed;
		boh = bohNow;
		hasteEnchantStacks = hasteNow;
		imbueWandMl = wandMlNow;
		imbueRubyWeapon = rubyNow;
		imbueEmeraldArmor = emeraldNow;
		imbueCrimsonHelm = crimsonHelmNow;
		imbueHelmMl = helmMlNow;
		imbueArmorMl = armorMlNow;
		imbueNightglassSpeed = nightglassNow;
		imbueCrystalArrowSpeed = crystalArrowNow;
		setNormalSpeed();
		hasteTicks = 0;
		sendChangeSpeed(this);
		sendIcons();
		if(rubyNow && rubyNow != hadRuby){
			char buf[96];
			snprintf(buf, sizeof(buf),
				"Your weapon is powered up: +%d%% attack speed (%dms per hit, was %dms).",
				rubySpeedPercentFromStacks(rubyNow), rubyAttackDelayFromStacks(rubyNow), PLAYER_ATTACK_DELAY_MS);
			sendTextMessage(MSG_INFO, buf);
		}
		if(nightglassNow && nightglassNow != hadNightglass){
			char buf[96];
			snprintf(buf, sizeof(buf),
				"Nightglass dagger surges: +%d%% attack speed (%dms per hit, was %dms).",
				nightglassSpeedPercentFromStacks(nightglassNow), nightglassAttackDelayFromStacks(nightglassNow), PLAYER_ATTACK_DELAY_MS);
			sendTextMessage(MSG_INFO, buf);
		}
		if(crystalArrowNow && crystalArrowNow != hadCrystalArrow){
			char buf[96];
			snprintf(buf, sizeof(buf),
				"Crystal arrow hums: +%d%% attack speed (%dms per hit, was %dms).",
				crystalArrowSpeedPercentFromStacks(crystalArrowNow), crystalArrowAttackDelayFromStacks(crystalArrowNow), PLAYER_ATTACK_DELAY_MS);
			sendTextMessage(MSG_INFO, buf);
		}
		if(client && (hadEmerald != emeraldNow || hadCrimsonHelm != crimsonHelmNow))
			client->sendSkills();
		sendStats();
	}
}

int64_t Player::getEffectiveMagLevel() const
{
	return maglevel + imbueWandMl + imbueHelmMl + imbueArmorMl;
}

bool Player::hasAttackSpeedBuff() const
{
	return attackSpeedUntil > 0 && attackSpeedPercent > 0 && OTSYS_TIME() < attackSpeedUntil;
}

int Player::getAttackDelayMs() const
{
	int delay = getBaseAttackDelayMs();
	if(hasAttackSpeedBuff()){
		delay = delay * (100 - attackSpeedPercent) / 100;
		if(delay < ATTACK_SPEED_BUFF_MIN_DELAY_MS)
			delay = ATTACK_SPEED_BUFF_MIN_DELAY_MS;
	}
	return delay;
}

// Novatos pegan más rápido a los monstruos (docs/gameplay/NEWBIE_PROTECTION.md). No cuenta contra
// trainers (no acelera el entrenamiento), jugadores ni summons de jugadores.
int Player::getNewbieAttackSpeedPercent(const Creature* target) const
{
	if(!target || level >= NEWBIE_ATTACK_SPEED_END_LEVEL || target->isPlayersSummon())
		return 0;
	const Monster* monster = dynamic_cast<const Monster*>(target);
	if(!monster || !monster->getMonsterType() || monster->getMonsterType()->trainer)
		return 0;
	if(level <= NEWBIE_ATTACK_SPEED_FULL_LEVEL)
		return NEWBIE_ATTACK_SPEED_MAX_PERCENT;
	return NEWBIE_ATTACK_SPEED_MAX_PERCENT * (NEWBIE_ATTACK_SPEED_END_LEVEL - level) /
		(NEWBIE_ATTACK_SPEED_END_LEVEL - NEWBIE_ATTACK_SPEED_FULL_LEVEL);
}

int Player::getAttackDelayMsAgainst(const Creature* target) const
{
	int delay = getAttackDelayMs();
	const int percent = getNewbieAttackSpeedPercent(target);
	if(percent > 0){
		int faster = delay * (100 - percent) / 100;
		if(faster < ATTACK_SPEED_BUFF_MIN_DELAY_MS)
			faster = ATTACK_SPEED_BUFF_MIN_DELAY_MS;
		if(faster < delay)
			delay = faster;
	}
	return delay;
}

int Player::getBaseAttackDelayMs() const
{
	Item* weapon = getActiveWeapon();
	if(weapon){
		switch(weapon->getID()){
			case ITEM_QUICKSILVER_KATANA: return QUICKSILVER_KATANA_ATTACK_DELAY_MS;
			case ITEM_RIFTBLADE: return RIFTBLADE_DELAY_MS;
			case ITEM_AETHERCLEAVER: return AETHERCLEAVER_DELAY_MS;
			case ITEM_GRAVITON_MAUL: return GRAVITON_DELAY_MS;
			default: break;
		}
	}
	if(getWandId() == ITEM_CRIMSON_WAND)
		return 667;
	switch(getPaladinStarId()){
		case ITEM_GALE_STAR: return GALE_STAR_DELAY_MS;
		case ITEM_VENOM_STAR: return VENOM_STAR_DELAY_MS;
		case ITEM_STORM_STAR: return STORM_STAR_DELAY_MS;
		default: break;
	}
	switch(getCrucibleWeaponId()){
		case ITEM_VENOMQUEEN_FANG: return VENOMQUEEN_ATTACK_DELAY_MS;
		case ITEM_STORMCALLER_MAUL: return STORMCALLER_ATTACK_DELAY_MS;
		case ITEM_ASHLORD_EMBERBLADE: return ASHLORD_ATTACK_DELAY_MS;
		case ITEM_IRONHIDE_CRUSHER: return IRONHIDE_ATTACK_DELAY_MS;
		case ITEM_BLOODREAVER_SABER: return BLOODREAVER_ATTACK_DELAY_MS;
		case ITEM_FROSTWARDEN_CHILLBLADE: return FROSTWARDEN_ATTACK_DELAY_MS;
		default: break;
	}
	// Aurora Blade/Axe (Zagan custom): base mas rapida que un arma normal; las
	// gemas ruby siguen reduciendo el delay. Se detectan por nombre porque el
	// server id lo asigna build_zagan_test_assets.py al reconstruir el pack.
	const bool auroraBlade = weapon && Item::items[weapon->getID()].name == "aurora blade";
	const bool auroraAxe = weapon && Item::items[weapon->getID()].name == "aurora axe";
	if(auroraBlade || auroraAxe){
		const int baseDelay = auroraBlade ? AURORA_BLADE_ATTACK_DELAY_MS : AURORA_AXE_ATTACK_DELAY_MS;
		const int percent = rubySpeedPercentFromStacks(imbueRubyWeapon);
		if(percent > 0)
			return baseDelay * (100 - percent) / 100;
		return baseDelay;
	}
	if(imbueNightglassSpeed)
		return nightglassAttackDelayFromStacks(imbueNightglassSpeed);
	if(imbueCrystalArrowSpeed)
		return crystalArrowAttackDelayFromStacks(imbueCrystalArrowSpeed);
	if(imbueRubyWeapon)
		return rubyAttackDelayFromStacks(imbueRubyWeapon);
	return PLAYER_ATTACK_DELAY_MS;
}

int Player::getInitialAttackDelayMs(const Creature* target) const
{
	const int delay = getAttackDelayMsAgainst(target);
	// Contra monstruos el primer golpe sale casi al toque, respetando la espera desde el último golpe
	// (cambiar de blanco no hace pegar más seguido). Ver docs/gameplay/PRIMER_GOLPE.md.
	if(fastFirstHitTarget(target)){
		const int64_t left = attackCooldownLeft(target);
		return (int)std::max<int64_t>(FIRST_HIT_MIN_MS, std::min<int64_t>(left, delay));
	}
	if(!wieldsNightglassDagger())
		return delay;
	const int faster = delay * NIGHTGLASS_FIRST_HIT_FASTER_PERCENT / 100;
	return delay - (faster > 0 ? faster : 1);
}

bool Player::fastFirstHitTarget(const Creature* target) const
{
	return target && dynamic_cast<const Monster*>(target) && !target->isPlayersSummon();
}

int64_t Player::attackCooldownLeft(const Creature* target) const
{
	if(lastAttackAt == 0)
		return 0;
	return lastAttackAt + getAttackDelayMsAgainst(target) - OTSYS_TIME();
}

bool Player::wieldsNightglassDagger() const
{
	Item* item = getActiveWeapon();
	return item && item->getID() == ITEM_NIGHTGLASS_DAGGER;
}

unsigned short Player::getCrucibleWeaponId() const
{
	Item* item = getActiveWeapon();
	if(!item)
		return 0;

	switch(item->getID()){
		case ITEM_VENOMQUEEN_FANG:
		case ITEM_STORMCALLER_MAUL:
		case ITEM_ASHLORD_EMBERBLADE:
		case ITEM_IRONHIDE_CRUSHER:
		case ITEM_BLOODREAVER_SABER:
		case ITEM_FROSTWARDEN_CHILLBLADE:
		case ITEM_BONEPRIEST_REAVER:
			return item->getID();
		default:
			break;
	}
	return 0;
}

void Player::onSoftBootsEquipped(Item* boots)
{
	if(!boots || (boots->getID() != ITEM_SOFT_BOOTS && boots->getID() != ITEM_SOFT_BOOTS_IN_USE))
		return;

	if(boots->getTime() <= 0)
		boots->restoreDuration(Item::items[ITEM_SOFT_BOOTS].newTime);

	boots->useTime(SOFT_BOOTS_EQUIP_PENALTY_MS);
	softBootsTick = 0;
}

void Player::checkSoftBoots(int thinkTicks)
{
	Item* feet = items[SLOT_FEET];
	if(feet && feet->getID() == ITEM_SOFT_BOOTS) {
		// Recargadas puestas con la Azure Sunstone (vuelven como 2640): que brillen otra vez.
		feet->setGlimmer();
		sendInventory(SLOT_FEET);
	}
	if(!feet || feet->getID() != ITEM_SOFT_BOOTS_IN_USE) {
		softBootsTick = 0;
		return;
	}

	if(feet->getTime() <= 0) {
		feet->setID(ITEM_WORN_SOFT_BOOTS);
		feet->clearDuration();
		sendInventory(SLOT_FEET);
		softBootsTick = 0;
		return;
	}

	feet->useTime(thinkTicks);
	if(feet->getTime() <= 0) {
		feet->setID(ITEM_WORN_SOFT_BOOTS);
		feet->clearDuration();
		sendInventory(SLOT_FEET);
		softBootsTick = 0;
		return;
	}

	softBootsTick += thinkTicks;
	if(softBootsTick < SOFT_BOOTS_INTERVAL_MS)
		return;

	bool statsChanged = false;
	while(softBootsTick >= SOFT_BOOTS_INTERVAL_MS) {
		softBootsTick -= SOFT_BOOTS_INTERVAL_MS;

		if(mana < manamax) {
			mana += std::min((int64_t)SOFT_BOOTS_MANA_GAIN, manamax - mana);
			statsChanged = true;
		}

		if(health < healthmax) {
			const int add = std::min<int>(SOFT_BOOTS_HP_GAIN, healthmax - health);
			if(add > 0) {
				health += add;
				statsChanged = true;
			}
		}
	}

	if(statsChanged)
		sendStats();
}

void Player::setGuildInfo(gstat_t gstat, unsigned long gid, std::string gname, std::string rank, std::string nick)
{
	guildStatus = gstat;
	guildId = gid;
	guildName = gname;
	guildRank = rank;
	guildNick = nick;
}

static const unsigned long STORAGE_TRAINING_DATE = 9100;
static const unsigned long STORAGE_TRAINING_USED = 9101;
static const unsigned long STORAGE_TRAINING_BONUS_DATE = 9102;
static const unsigned long STORAGE_TRAINING_BONUS_MINUTES = 9103;
// Bolsa de bienvenida (una sola vez por personaje): ms que quedan; -1 = no le tocó o ya la gastó.
static const unsigned long STORAGE_TRAINING_WELCOME_LEFT = 9125;

// La bolsa se entrega la primera vez que entra al training, si todavía es nivel bajo (<= `lowlevel`).
// Se gasta solo después del límite del día: primero las horas normales, después la bolsa.
static long getTrainingWelcomeLeftMs(Player* player)
{
	long left = 0;
	if (!player->getStorageValue(STORAGE_TRAINING_WELCOME_LEFT, left)) {
		const bool eligible = g_config.WELCOME_TRAINING_MINUTES > 0 && player->level <= g_config.LOWLEVEL_LEVEL;
		left = eligible ? (long)g_config.WELCOME_TRAINING_MINUTES * 60L * 1000L : -1;
		player->addStorageValue(STORAGE_TRAINING_WELCOME_LEFT, left);
	}
	return left > 0 ? left : 0;
}

static long getTrainingTodayCode()
{
	time_t now = time(NULL);
	struct tm* tmNow = localtime(&now);
	return (tmNow->tm_year + 1900) * 10000L + (tmNow->tm_mon + 1) * 100L + tmNow->tm_mday;
}

static long getTrainingDailyLimitMs(Player* player, long today)
{
	long limitMinutes = player->isPremium()
		? (long)g_config.TRAINING_PREMIUM_MINUTES
		: (long)g_config.TRAINING_DAILY_MINUTES;
	long bonusDate = 0;
	long bonusMinutes = 0;
	player->getStorageValue(STORAGE_TRAINING_BONUS_DATE, bonusDate);
	player->getStorageValue(STORAGE_TRAINING_BONUS_MINUTES, bonusMinutes);
	if (bonusDate == today && bonusMinutes > 0)
		limitMinutes += bonusMinutes;
	return limitMinutes * 60L * 1000L;
}

static std::string formatTrainingTime(long ms)
{
	if (ms < 0)
		ms = 0;

	const long totalSec = ms / 1000;
	const long min = totalSec / 60;
	const long sec = totalSec % 60;

	std::stringstream ss;
	if (min > 0)
		ss << min << " min " << sec << " s";
	else
		ss << sec << " s";
	return ss.str();
}

static void sendTrainingEnterMessage(Player* player, long usedMs, long limitMs, long welcomeMs)
{
	const long remaining = limitMs - usedMs;
	if (welcomeMs > 0) {
		std::stringstream w;
		w << "Welcome bonus: you have " << formatTrainingTime(welcomeMs)
		  << " of extra training (one time only). It is used after your daily time.";
		player->sendTextMessage(MSG_RED_INFO, w.str().c_str());
	}
	const long limitMinutes = limitMs / (60L * 1000L);
	std::stringstream ss;
	ss << "Training room: each character has "
	   << limitMinutes
	   << " minutes per day. You have used "
	   << formatTrainingTime(usedMs)
	   << " and have "
	   << formatTrainingTime(remaining)
	   << " left. When your time runs out, you will be sent to the temple. The limit resets daily.";
	player->sendTextMessage(MSG_RED_INFO, ss.str().c_str());
}

static void sendTrainingProgressLine(Player* player, long usedMs, long limitMs, long welcomeMs)
{
	const long remaining = limitMs - usedMs;
	std::stringstream ss;
	ss << "Training: remaining "
	   << formatTrainingTime(remaining > 0 ? remaining : 0)
	   << " today | used: "
	   << formatTrainingTime(usedMs);
	if (welcomeMs > 0)
		ss << " | welcome bonus: " << formatTrainingTime(welcomeMs);
	player->sendTextMessage(MSG_SMALLINFO, ss.str().c_str());
}

static void sendTrainingWarningMessage(Player* player, long remaining)
{
	std::stringstream ss;
	ss << "Warning: you have less than 5 minutes of training left today ("
	   << formatTrainingTime(remaining)
	   << " remaining). Prepare to return to the temple.";
	player->sendTextMessage(MSG_RED_INFO, ss.str().c_str());
}

void Player::checkTraining(int thinkTicks, Tile* tile)
{
	if (!tile || !tile->isTrainingArea())
	{
		trainingWarned = false;
		trainingInArea = false;
		return;
	}

	if (access >= g_config.ACCESS_PROTECT)
		return;

	const long today = getTrainingTodayCode();

	long storedDate = 0;
	long usedMs = 0;
	getStorageValue(STORAGE_TRAINING_DATE, storedDate);
	getStorageValue(STORAGE_TRAINING_USED, usedMs);

	if (storedDate != today)
	{
		storedDate = today;
		usedMs = 0;
		addStorageValue(STORAGE_TRAINING_DATE, today);
		addStorageValue(STORAGE_TRAINING_USED, 0);
	}

	const long limitMs = getTrainingDailyLimitMs(this, today);
	long welcomeMs = getTrainingWelcomeLeftMs(this);
	const Position exitPos = tile->getTrainingExit();

	if (usedMs >= limitMs && welcomeMs <= 0)
	{
		g_game.teleport(this, exitPos);
		sendTextMessage(MSG_RED_INFO, "Your training time for today has run out. You have been sent to the temple. Come back tomorrow.");
		trainingWarned = false;
		trainingInArea = false;
		return;
	}

	if (!trainingInArea)
	{
		trainingInArea = true;
		sendTrainingEnterMessage(this, usedMs, limitMs, welcomeMs);
	}

	if (usedMs >= limitMs && welcomeMs > 0) {
		// Ya gastó lo del día: corre la bolsa de bienvenida.
		welcomeMs -= thinkTicks;
		addStorageValue(STORAGE_TRAINING_WELCOME_LEFT, welcomeMs > 0 ? welcomeMs : -1);
		if (welcomeMs < 0)
			welcomeMs = 0;
	} else {
		usedMs += thinkTicks;
		addStorageValue(STORAGE_TRAINING_USED, usedMs);
	}

	const long remaining = (limitMs - usedMs > 0 ? limitMs - usedMs : 0) + welcomeMs;
	sendTrainingProgressLine(this, usedMs, limitMs, welcomeMs);

	if (!trainingWarned && remaining <= 5 * 60 * 1000 && remaining > 0)
	{
		trainingWarned = true;
		sendTrainingWarningMessage(this, remaining);
	}

	if (usedMs >= limitMs && welcomeMs <= 0)
	{
		g_game.teleport(this, exitPos);
		sendTextMessage(MSG_RED_INFO, "Your training time for today has run out. You have been sent to the temple. Come back tomorrow.");
		trainingWarned = false;
		trainingInArea = false;
	}
}

void Player::sendVipLogin(std::string vipname)
{
	for (int i = 0; i < MAX_VIPS; i++)
	{
		if (!vip[i].empty() && vip[i] == vipname)
		{
			NetworkMessage msgs;
			msgs.Reset();
			msgs.AddByte(0xD3);
			msgs.AddU32(i+1);
			client->sendNetworkMessage(&msgs);
		}
	}
}

void Player::sendVipLogout(std::string vipname)
{
	for (int i = 0; i < MAX_VIPS; i++)
	{
		if (!vip[i].empty() && vip[i] == vipname)
		{
			NetworkMessage msgs;
			msgs.Reset();
			msgs.AddByte(0xD4);
			msgs.AddU32(i+1);
			client->sendNetworkMessage(&msgs);
		}
	}
}

exp_t Player::getExpForNextLevel()
{
	return getExpForLv(level + 1) - experience;
}

uint64_t Player::getManaForNextMLevel()
{
	return getReqMana(maglevel+1, vocation) - manaspent;
}

void Player::checkRing(int thinkTics)
{
	if (items[SLOT_RING] && items[SLOT_RING]->getTime() > 0) 	// eat time from ring
	{
		// FIX rings: skill rings nacen con time = 0, asi que en la practica
		// este bloque solo aplica a rings temporales. Mantenemos el chequeo
		// defensivo por si en el futuro se les asigna time.
		int consumedId = items[SLOT_RING]->getID();
		items[SLOT_RING]->useTime(thinkTics);
		if (items[SLOT_RING]->getTime() <= 0)
		{
			removeItemInventory(SLOT_RING);
			// FIX rings: solo enviar skills si el ring expirado era de skill.
			if (consumedId == ITEM_SWORD_RING_IN_USE ||
				consumedId == ITEM_AXE_RING_IN_USE ||
				consumedId == ITEM_CLUB_RING_IN_USE ||
				consumedId == ITEM_POWER_RING_IN_USE)
				client->sendSkills();
		}
	}

	bool timeRingNow = (items[SLOT_RING] && items[SLOT_RING]->getID() == ITEM_TIME_RING_IN_USE);
	if (timeRing != timeRingNow)
	{
		timeRing = timeRingNow;
		setNormalSpeed();
		hasteTicks = 0;
		sendChangeSpeed(this);
		sendIcons();
	}

	bool energyRingNow = (items[SLOT_RING] && items[SLOT_RING]->getID() == ITEM_ENERGY_RING_IN_USE);
	if (energyRingNow)
		manaShieldTicks = items[SLOT_RING]->getTime();

	if (energyRing != energyRingNow)
	{
		energyRing = energyRingNow;
		if (!energyRing)
			manaShieldTicks = 0;
		sendIcons();
	}

	bool stealthRingNow = (items[SLOT_RING] && items[SLOT_RING]->getID() == ITEM_STEALTH_RING_IN_USE);
	if (stealthRingNow)
		invisibleTicks = items[SLOT_RING]->getTime();

	if (stealthRing != stealthRingNow)
	{
		stealthRing = stealthRingNow;
		if (!stealthRing)
			invisibleTicks = 0;
		g_game.creatureChangeOutfit(this);
	}

	if (thinkTics > 0 && items[SLOT_RING])
	{
		int ringId = items[SLOT_RING]->getID();
		if (ringId == ITEM_LIFE_RING_IN_USE || ringId == ITEM_RING_OF_HEALING_IN_USE)
		{
			ringRegenTick += thinkTics;
			if (ringRegenTick >= 4000)
			{
				ringRegenTick -= 4000;
				bool updated = false;
				if (ringId == ITEM_LIFE_RING_IN_USE)
				{
					if (health < healthmax)
					{
						health = std::min(healthmax, health + 10);
						updated = true;
					}
					if (mana < manamax)
					{
						mana = std::min(manamax, mana + 10);
						updated = true;
					}
				}
				else if (ringId == ITEM_RING_OF_HEALING_IN_USE)
				{
					if (health < healthmax)
					{
						health = std::min(healthmax, health + 10);
						updated = true;
					}
					if (mana < manamax)
					{
						mana = std::min(manamax, mana + 10);
						updated = true;
					}
				}
				if (updated)
					sendStats();
			}
		}
		else
			ringRegenTick = 0;
	}
}

void Player::syncEquippedRing()
{
	if (!items[SLOT_RING])
		return;

	switch (items[SLOT_RING]->getID())
	{
		case ITEM_TIME_RING:
		case ITEM_SWORD_RING:
		case ITEM_AXE_RING:
		case ITEM_CLUB_RING:
		case ITEM_POWER_RING:
		case ITEM_ENERGY_RING:
		case ITEM_STEALTH_RING:
		case ITEM_LIFE_RING:
		case ITEM_RING_OF_HEALING:
			items[SLOT_RING]->setGlimmer();
			break;
		default:
			break;
	}

	checkRing(0);
}

bool Player::checkSkull(int thinkTicks)
{
	if (banned)
		kickPlayer();

	bool skullChanged = false;
	if (skullTicks > 0)
	{
		skullTicks -= thinkTicks;
		if (skullTicks <= 0)
		{
			skullTicks = 0;
			skullType = SKULL_NONE;
			skullChanged = true;
		}
	}
	if (skullKills > 0)
	{
		if (absolveTicks > 0)
		{
			absolveTicks -= thinkTicks;
			if (absolveTicks <= 0)
			{
				skullKills--;
				if (skullKills > 0)
					absolveTicks = g_config.FRAG_TIME;
				else
					absolveTicks = 0;
			}
		}
		else
			absolveTicks = g_config.FRAG_TIME;
	}

	for(std::map<unsigned long, int>::iterator it = yellowSkullTicks.begin(); it != yellowSkullTicks.end(); )
	{
		it->second -= thinkTicks;
		if(it->second <= 0)
		{
			Player* yellowPlayer = dynamic_cast<Player*>(g_game.getCreatureByID(it->first));
			if(yellowPlayer && CanSee(yellowPlayer->pos.x, yellowPlayer->pos.y, yellowPlayer->pos.z))
				onSkull(yellowPlayer);
			yellowSkullTicks.erase(it++);
		}
		else
			++it;
	}
	return skullChanged;
}

void Player::addYellowSkull(Player* player, int ticks)
{
	if(!player || player == this || ticks <= 0)
		return;

	const unsigned long id = player->getID();
	std::map<unsigned long, int>::iterator it = yellowSkullTicks.find(id);
	const bool newEntry = (it == yellowSkullTicks.end());

	if(newEntry)
		yellowSkullTicks[id] = ticks;
	else
		it->second = std::max(it->second, ticks);

	if(CanSee(player->pos.x, player->pos.y, player->pos.z))
		onSkull(player);
}

bool Player::hasYellowSkull(const Player* player) const
{
	if(!player)
		return false;

	std::map<unsigned long, int>::const_iterator it = yellowSkullTicks.find(player->getID());
	return it != yellowSkullTicks.end() && it->second > 0;
}

void Player::onSkull(Player* player)
{
	client->sendSkull(player);
}

void Player::onPartyIcons(const Player *playa, int icontype, bool skull, bool removeskull)
{
	client->sendPartyIcons(playa, icontype, skull, removeskull);
}

bool Player::isRookie() const
{
	return access < g_config.ACCESS_PROTECT && vocation == VOCATION_NONE;
}

void Player::setVocation(playervoc_t voc)
{
	if (vocation == VOCATION_NONE)
	{
		if (voc == VOCATION_DRUID || voc == VOCATION_KNIGHT || voc == VOCATION_PALADIN || voc == VOCATION_SORCERER)
			vocation = voc;
		else
			std::cout << "WARNING: invalid vocation for " << name << "!" << std::endl;
	}
	else
		std::cout << "WARNING: " << name << " already has vocation!" << std::endl;
}

void Player::learnSpell(const std::string& words)
{
	learnedSpells.push_back(words);
}

bool Player::knowsSpell(const std::string& words) const
{
	return std::find(learnedSpells.begin(), learnedSpells.end(), words) != learnedSpells.end();
}

bool Player::isUsingSpears() const
{
	return (items[SLOT_LEFT] && items[SLOT_LEFT]->getID() == ITEM_SPEAR) ||
		(items[SLOT_RIGHT] && items[SLOT_RIGHT]->getID() == ITEM_SPEAR);
}

bool Player::isUsingBurstArrows() const
{
	return ((items[SLOT_LEFT] && items[SLOT_LEFT]->getID() == ITEM_BOW) ||
		(items[SLOT_RIGHT] && items[SLOT_RIGHT]->getID() == ITEM_BOW)) &&
		(items[SLOT_AMMO] && items[SLOT_AMMO]->getID() == ITEM_BURST_ARROW);
}

void Player::checkLightItem(int /*thinkTics*/)
{
	int lightItemNow = items[SLOT_AMMO]? items[SLOT_AMMO]->getID() : 0;

	if (lightItemNow != lightItem)
	{
		if (Item::items[lightItem].lightLevel != Item::items[lightItemNow].lightLevel)
			g_game.creatureChangeLight(this, 0,
				Item::items[lightItemNow].lightLevel,
				Item::items[lightItemNow].lightColor);

		lightItem = lightItemNow;
	}
}

void Player::checkPremium(int thinkTics)
{
	if (premiumTicks > 0)
	{
		premiumTicks -= thinkTics;
		if (premiumTicks < 0)
			premiumTicks = 0;

		// Premium expired while the player was online: return to temple and
		// remove any premium-only look expectation in a single transition.
		if (premiumTicks == 0 && access < g_config.ACCESS_PROTECT && !g_config.FREE_PREMMY)
		{
			setBasicOutfit(this);
			g_game.teleport(this, masterPos);
			g_game.creatureChangeOutfit(this);
			sendTextMessage(MSG_RED_INFO, "Your premium time has expired. You have been sent to the temple with a basic outfit.");
		}
	}
}

void Player::addDeath(const std::string& killer, int level, time_t time)
{
	Death death = { killer, level, time };
	deathList.push_back(death);

	while (deathList.size() > g_config.MAX_DEATH_ENTRIES)
		deathList.pop_front();
}

void Player::sendWorldLightLevel(unsigned char lightlevel, unsigned char color)
{
	if(last_worldlightlevel != lightlevel){
		client->sendWorldLightLevel(lightlevel, color);
		last_worldlightlevel = lightlevel;
	}
}

void Player::sendPlayerLightLevel(Player* player)
{
	client->sendPlayerLightLevel(player);
}

int Player::getWandId() const
{
	for (int slot = SLOT_RIGHT; slot <= SLOT_LEFT; slot++)
	{
		int id = items[slot]? items[slot]->getID() : 0;
		switch (id)
		{
		case ITEM_QUAGMIRE_ROD:
		case ITEM_SNAKEBITE_ROD:
		case ITEM_TEMPEST_ROD:
		case ITEM_VOLCANIC_ROD:
		case ITEM_MOONLIGHT_ROD:
		case ITEM_WAND_OF_INFERNO:
		case ITEM_WAND_OF_PLAGUE:
		case ITEM_WAND_OF_COSMIC_ENERGY:
		case ITEM_WAND_OF_VORTEX:
		case ITEM_WAND_OF_DRAGONBREATH:
		case ITEM_CRIMSON_WAND:
		case ITEM_TRAIN_WAND:
			return id;
		}
	}
	return 0;
}
