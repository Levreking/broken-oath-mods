#pragma once
// Broken Oath Plus: changes to the game's loaded rule tables (BOScalingDef in BOItemDatabase,
// BOFeelDef in BOGameDataSubsystem). These live in game-instance subsystems that outlive
// maps and are shared with online play in the same process, so every value we change is
// remembered and written back as soon as the mod stops applying (menu, online hero, switched
// off). Game thread only.
#include <string>

namespace tables {

struct Factors {
    float gemXp = 1.f;        // gem experience: per-kill cap and duplicate-gem XP x factor
    bool gemsOffBar = false;  // gems level even when not on the skill bar
    bool noXpPenalty = false;  // no experience penalty for out-levelling monsters
    float lootQty = 1.f;      // item drop chances x factor
    float lootRarity = 1.f;   // magic/rare/unique weights x factor (normal stays)
    float dodgeCd = 1.f;      // dodge cooldown x factor (< 1 = shorter, never under 0.5 s)
    bool freeRespec = false;  // passive tree refunds cost no gold
    bool noSlowMo = false;    // no slow motion on boss kills and big loot
    float rupture = 1.f;      // rupture progress: points needed to open the boss / factor
    float density = 1.f;      // rupture monsters and packs x factor (0.5 - 2)
    float monLife = 1.f;      // monster and guardian life x factor
    float monDamage = 1.f;    // monster damage x factor
    float orbMagnet = 1.f;    // essence orb pickup radius x factor
    float gemDrops = 1.f;     // skill/support gem drop chance x factor
    float wagonPrice = 1.f;   // Settler Wagon item prices x factor (0.1 - 1)
    bool keepSigils = false;  // slotted sigils don't shatter when you die
    float gold = 1.f;         // gold pile size in ruptures x factor (the game counts it as earned)
    // v0.6
    float runeDrops = 1.f;    // rune/jewel drops and socket chances x factor
    float runeCost = 1.f;     // rune fuse/unbind/carve gold x factor (0 - 1)
    float lifeRegen = 0.f;    // + life regeneration, % of life per second
    float manaRegen = 1.f;    // mana regeneration x factor
    float esRecharge = 1.f;   // energy shield: recharge x factor, delay / factor
    float leech = 1.f;        // leech rate x factor
    float resistPenalty = 1.f;  // act/rupture resistance penalty x factor (0 - 1)
    float resistCap = 0.f;    // + maximum resistance (both caps, never above 90)
    float manaCost = 1.f;     // skill mana costs x factor
    float manaOnHit = 1.f;    // basic attack mana on hit x factor
    float primal = 1.f;       // primal unique chances x factor
    float pity = 1.f;         // dry-spell pity timers x factor (< 1 = sooner)
    float shake = 1.f;        // screen shake and camera kick x factor (0 - 1)
    float hitStop = 1.f;      // hit-stop (freeze on hit) x factor (0 - 1)
    float enrage = 1.f;       // boss enrage timers x factor
    bool noEnrage = false;    // bosses never enrage
    float windUp = 1.f;       // boss attack wind-up x factor (> 1 = more time to dodge)
    bool noDeathless = false; // riven atlas fast steps and ladder unlock don't need a deathless clear
    float gemReq = 1.f;       // gem attribute requirements x factor (0 - 1)
    float sigilDrops = 1.f;   // sigil drop chances x factor
    float cooldown = 1.f;     // skill cooldowns x factor (0.25 - 1)
    float channelMove = 1.f;  // move speed while channelling x factor (never above full speed)
    float critChance = 1.f;   // hero base crit chance (attack and spell) x factor
    float skillArea = 1.f;    // every skill's radius (area of effect) x factor
    float skillSpeed = 1.f;   // skill speed: cast time / hop and strike intervals / channel ticks / animation speed
};

// Applies the factors (on = true) or restores every original value (on = false).
void Tick(const Factors& f, bool on);
void RestoreAll();
std::string Status();  // short text for the panel / dev command

}  // namespace tables
