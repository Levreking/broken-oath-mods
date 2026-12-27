#include "bo_tables.h"
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <vector>
#include "common.h"
#include "ue.h"

namespace tables {
namespace {

// ---------------------------------------------------------------------------
// Original values: the first time we touch a value it is remembered; every later write is
// computed from that original, and RestoreAll() puts all of them back.
// ---------------------------------------------------------------------------
std::unordered_map<float*, float> g_origF;
std::unordered_map<uint8_t*, uint8_t> g_origB;

void SetF(float* p, float v) {
    auto it = g_origF.find(p);
    if (it == g_origF.end()) g_origF.emplace(p, *p);
    if (*p != v) *p = v;
}
std::unordered_map<int32_t*, int32_t> g_origI;
void SetI(int32_t* p, int32_t v) {
    if (!g_origI.count(p)) g_origI.emplace(p, *p);
    *p = v;
}
int32_t OrigI(int32_t* p) {
    auto it = g_origI.find(p);
    return it == g_origI.end() ? *p : it->second;
}
float OrigF(float* p) {
    auto it = g_origF.find(p);
    return it == g_origF.end() ? *p : it->second;
}
void SetB(uint8_t* p, uint8_t v) {
    if (!g_origB.count(p)) g_origB.emplace(p, *p);
    if (*p != v) *p = v;
}
uint8_t OrigB(uint8_t* p) {
    auto it = g_origB.find(p);
    return it == g_origB.end() ? *p : it->second;
}

// ---------------------------------------------------------------------------
// Locating the tables
// ---------------------------------------------------------------------------
struct Off {
    bool ok = false;
    // BOScalingDef
    int rarity = -1, loot = -1, xpPenalty = -1, gem = -1;
    // BOLootScale
    int itemChanceScale = -1, rarityWeights = -1, riftItemChanceScale = -1, riftMagicItemChance = -1, eliteSureChance = -1;
    int eliteRareChance = -1, eliteUniqueChance = -1, namedUniqueChance = -1, bossRareChance = -1, bossUniqueChance = -1,
        guardianUniqueChance = -1;
    // BOScalingDef.Economy (BOEconomyScale)
    int economy = -1, refundGoldPerLevel = -1;
    // BOFeelDef slow motion
    int bossKillSlowMo = -1, lootSlowMo = -1;
    int duplicateGemXp = -1, xpFloor = -1;
    // BORarityWeightsAt
    int rwMagic = -1, rwRare = -1, rwUnique = -1, rwSize = 0;
    // BOLevelValue
    int lvV = -1, lvSize = 0;
    // BOXpPenalty / BOGemScale
    int perLevel = -1, xpGrantCap = -1, xpOnlyInUse = -1;
    // BOFeelDef
    int dodgeCd = -1;
    int riftGoldScale = -1;  // BOLootScale
    // BOScalingDef.Rift.Progress.ThresholdShare (offset inside BOScalingDef), size of
    // BORiftProgressScale and ThresholdShare inside it
    int riftProgress = -1, progSize = 0, thresholdShare = -1;
} g_o;

// A field reached through nested struct properties ("Rift.EssenceOrbs.Magnet"): offset from
// the outer struct and whether it is an int. Missing -> off -1 (that feature stays off).
struct Field {
    int off = -1;
    bool isInt = false;
    uint8_t mask = 0xFF;  // BoolProperty: the bit(s) of the byte at `off`
    explicit operator bool() const { return off >= 0; }
};
Field Path(void* strct, const char* path) {
    Field f;
    int off = 0;
    std::string rest = path;
    while (strct && !rest.empty()) {
        size_t dot = rest.find('.');
        std::string part = rest.substr(0, dot);
        auto p = ue::FindProperty(strct, part.c_str());
        if (!p) return f;
        off += p.offset;
        if (dot == std::string::npos) {
            f.off = off;
            f.isInt = p.type == "IntProperty";
            if (p.type == "BoolProperty") {  // FBoolProperty: FieldSize, ByteOffset, ByteMask, FieldMask
                int ps = ue::FPropertySize();
                if (ps > 0) {
                    f.off += ReadOr<uint8_t>((uint8_t*)p.field + ps + 1, 0);
                    f.mask = ReadOr<uint8_t>((uint8_t*)p.field + ps + 3, 0xFF);
                    if (!f.mask) f.mask = 0xFF;
                }
            }
            return f;
        }
        rest = rest.substr(dot + 1);
        strct = ue::PropertyStruct(p.field);
    }
    return f;
}

struct Extra {
    bool ok = false;
    // BOScalingDef
    Field content, magicBase, magicMax, rareBase, rareMax, bigPackMax;
    Field lifeBase, dmgBase, gLifeBase, gLifeMax, gLifeGate, gLifePin, magnet, gemChanceScale;
    // BORiftContentBand
    Field bandMonsters, bandPacks;
    int bandSize = 0;
    // BOWagonPrices / BOSigilsDef (inside BORiftData)
    Field wGBase, wGPerML, wCurio;
    std::vector<Field> wItems;
    Field sBand, sGuardian, sPerSlot, sRare, sStrongbox, sShatter;
    // v0.6 - BOScalingDef
    Field bAps, bCrit, wAps, wCrit;
    int bSize = 0, wSize = 0;
    Field actMax, actMin, critBase, spellCrit, manaRegen, lifeRegen, esDelay, esPct, leech, resCap, resHard, resPerAct, resMax, resPerStep;
    Field manaCostAt, primal[5], dryPity, notablePity, enrFrom, enrRift, enrGate, enrPin, wuMl1, wuMl80, wuFloor;
    Field ladderDeathless, reqBase, reqPerLevel, reqOffClass, reqOffMove;
    // BOFeelDef
    std::vector<Field> shakeF, hitStopF;
    Field manaOnHit;
    // BORuneRules
    Field rSockFromML, rSock, rJewFromML, rJew, rJewWeapon, rDrop, rJewDrop, rFuse, rUnbind, rCarve;
    // BORivenAtlasDef
    Field aOpens, aFirst, aBand, aFastSec, aFast, aDeathless;
    // BOSkillDef
    Field kId, kMana, kCd, kCdLate, kMinCd, kChanCost, kChanMove;
    std::vector<Field> kArea;           // every radius float in BOSkillDef (and the structs inside it)
    Field kCast, kAct, kMirInt, kMirHop, kStrInt, kDashSpd, kChanTick;  // skill speed
    std::vector<std::string> kAreaName;
    int skillSize = 0;
} g_x;

// Radius-like floats of a skill: Radius, HitRadius, BlastRadius, RadiusMin ... (not lights, glows, outlines)
bool IsAreaName(const std::string& n) {
    if (n == "RadiusMin") return true;
    if (n.size() < 6 || n.compare(n.size() - 6, 6, "Radius") != 0) return false;
    for (const char* bad : {"Light", "Glow", "Outline", "Mist", "Retarget", "NoMark", "Fit", "Capsule", "Aggro", "Arena", "AO", "Cursor", "Corpse"})
        if (n.find(bad) != std::string::npos) return false;
    return true;
}
void CollectArea(void* strct, int base, int depth, std::vector<Field>& out, std::vector<std::string>& names, const std::string& prefix) {
    if (!strct || depth > 3) return;
    std::vector<void*> props;
    ue::ForEachProperty(strct, [](void* field, void* user) { static_cast<std::vector<void*>*>(user)->push_back(field); }, &props);
    for (void* fp : props) {
        ue::PropInfo pi = ue::DescribeProperty(fp);
        std::string n = ue::FieldName(fp);
        if (pi.offset < 0) continue;
        if (pi.type == "FloatProperty" && IsAreaName(n)) {
            Field f;
            f.off = base + pi.offset;
            out.push_back(f);
            names.push_back(prefix + n);
        } else if (pi.type == "StructProperty") {
            if (void* inner = ue::PropertyStruct(fp)) CollectArea(inner, base + pi.offset, depth + 1, out, names, prefix + n + ".");
        }
    }
}

void ResolveExtra() {
    if (g_x.ok) return;
    void* ss = ue::FindClass("ScriptStruct");
    auto S = [&](const char* n) { return ue::FindObject(n, ss); };
    void *sc = S("BOScalingDef"), *band = S("BORiftContentBand"), *wp = S("BOWagonPrices"), *sg = S("BOSigilsDef");
    if (!sc) return;
    Extra x;
    x.content = Path(sc, "Rift.Content");
    x.magicBase = Path(sc, "Rift.MagicPerRift.base"), x.magicMax = Path(sc, "Rift.MagicPerRift.max");
    x.rareBase = Path(sc, "Rift.RaresPerRift.base"), x.rareMax = Path(sc, "Rift.RaresPerRift.max");
    x.bigPackMax = Path(sc, "Rift.BigPackMax");
    x.lifeBase = Path(sc, "MonsterLife.base"), x.dmgBase = Path(sc, "MonsterDamage.base");
    x.gLifeBase = Path(sc, "Rift.GuardianLife.base"), x.gLifeMax = Path(sc, "Rift.GuardianLife.max");
    x.gLifeGate = Path(sc, "Rift.GuardianLife.Gate"), x.gLifePin = Path(sc, "Rift.GuardianLife.Pinnacle");
    x.magnet = Path(sc, "Rift.EssenceOrbs.Magnet");
    x.gemChanceScale = Path(sc, "Loot.GemChanceScale");
    if (band) {
        x.bandMonsters = Path(band, "Monsters"), x.bandPacks = Path(band, "Packs"), x.bandSize = ue::StructSize(band);
    }
    if (wp) {
        x.wGBase = Path(wp, "GBase"), x.wGPerML = Path(wp, "GPerML"), x.wCurio = Path(wp, "Curio");
        for (const char* n : {"Magic", "Rare", "SupportGem", "SkillGem", "Sigil", "Curio", "CommissionSkill", "CommissionSupport"})
            if (Field f = Path(wp, n)) x.wItems.push_back(f);
    }
    if (sg) {
        x.sBand = Path(sg, "BandOneDownsideScale");
        x.sGuardian = Path(sg, "Drops.Guardian"), x.sPerSlot = Path(sg, "Drops.GuardianPerSlotted");
        x.sRare = Path(sg, "Drops.Rare"), x.sStrongbox = Path(sg, "Drops.Strongbox");
        x.sShatter = Path(sg, "Flags.bShatterOnDeath");
    }
    {
        void* fl = S("BOFeelDef");
        x.manaRegen = Path(sc, "Hero.ManaRegenPct"), x.lifeRegen = Path(sc, "Hero.LifeRegenPct");
        x.esDelay = Path(sc, "Hero.EsRechargeDelay"), x.esPct = Path(sc, "Hero.EsRechargePct");
        x.leech = Path(sc, "Hero.LeechRatePct");
        {   // item bases and weapon types: per-weapon attacks per second and crit chance
            void* ib = S("BOItemBaseDef");
            void* wd = S("BOWeaponDef");
            if (ib) x.bAps = Path(ib, "AttacksPerSecond"), x.bCrit = Path(ib, "Crit"), x.bSize = ue::StructSize(ib);
            if (wd) x.wAps = Path(wd, "AttacksPerSecond"), x.wCrit = Path(wd, "Crit"), x.wSize = ue::StructSize(wd);
            Log("tables: weapon fields - bases aps %d crit %d size 0x%X, weapons aps %d crit %d size 0x%X", x.bAps.off, x.bCrit.off,
                x.bSize, x.wAps.off, x.wCrit.off, x.wSize);
        }
        x.actMax = Path(sc, "Hero.ActionRateMax"), x.actMin = Path(sc, "Hero.ActionRateMin");
        x.critBase = Path(sc, "Hero.CritBase"), x.spellCrit = Path(sc, "Hero.SpellCritBase");
        Log("tables: crit fields base %d spell %d", x.critBase.off, x.spellCrit.off);
        x.resCap = Path(sc, "Hero.ResistCap"), x.resHard = Path(sc, "Hero.ResistHardCap");
        x.resPerAct = Path(sc, "Hero.ResistPenaltyPerAct"), x.resMax = Path(sc, "Hero.ResistPenaltyMax");
        x.resPerStep = Path(sc, "Rift.ResistPenaltyPerStep");
        x.manaCostAt = Path(sc, "Gem.ManaCostAtGemLevel");
        const char* pr[5] = {"Loot.PrimalChance", "Loot.PinnaclePrimalChance", "Loot.CorePrimalChance", "Loot.LordPrimalChance",
                             "Loot.PrimalChance71"};
        for (int i = 0; i < 5; ++i) x.primal[i] = Path(sc, pr[i]);
        x.dryPity = Path(sc, "Loot.DryPitySeconds"), x.notablePity = Path(sc, "Loot.NotablePitySeconds");
        x.enrFrom = Path(sc, "Rift.Enrage.FromML"), x.enrRift = Path(sc, "Rift.Enrage.Rift");
        x.enrGate = Path(sc, "Rift.Enrage.Gate"), x.enrPin = Path(sc, "Rift.Enrage.Pinnacle");
        x.wuMl1 = Path(sc, "Rift.WindUp.AtML1"), x.wuMl80 = Path(sc, "Rift.WindUp.AtML80"), x.wuFloor = Path(sc, "Rift.WindUp.floor");
        x.ladderDeathless = Path(sc, "Rift.LadderUnlockNeedsDeathless");
        x.reqBase = Path(sc, "Gem.ReqBase"), x.reqPerLevel = Path(sc, "Gem.ReqPerCharLevel");
        x.reqOffClass = Path(sc, "Gem.OffClassReqFloor"), x.reqOffMove = Path(sc, "Gem.OffClassMoveReqFloor");
        if (fl) {
            for (const char* n : {"ShakeTranslate", "ShakeRotate", "ShakeRoll", "KickMelee", "KickSlam", "KickLeap", "KickHurt",
                                  "HurtShakeScale"})
                if (Field f = Path(fl, n)) x.shakeF.push_back(f);
            for (const char* n : {"HeroHitStopMax", "MonsterHitStopMax"})
                if (Field f = Path(fl, n)) x.hitStopF.push_back(f);
            x.manaOnHit = Path(fl, "BasicManaOnHit");
        }
        if (void* rr = S("BORuneRules")) {
            x.rSockFromML = Path(rr, "SocketFromML"), x.rSock = Path(rr, "SocketChance");
            x.rJewFromML = Path(rr, "JewelSocketFromML"), x.rJew = Path(rr, "JewelSocketChance");
            x.rJewWeapon = Path(rr, "JewelSocketChanceWeapon"), x.rDrop = Path(rr, "DropChance");
            x.rJewDrop = Path(rr, "JewelDropChance"), x.rFuse = Path(rr, "FuseGold"), x.rUnbind = Path(rr, "UnbindGold");
            x.rCarve = Path(rr, "CarveGoldPerLevel");
        }
        if (void* at = S("BORivenAtlasDef")) {
            x.aOpens = Path(at, "OpensAtBestML"), x.aFirst = Path(at, "FirstLevel"), x.aBand = Path(at, "RivenBand");
            x.aFastSec = Path(at, "StepFastSeconds"), x.aFast = Path(at, "StepFast"), x.aDeathless = Path(at, "StepFastNeedsDeathless");
        }
        if (void* sk = S("BOSkillDef")) {
            x.kId = Path(sk, "ID"), x.kMana = Path(sk, "ManaCost"), x.kCd = Path(sk, "Cooldown");
            x.kCdLate = Path(sk, "CooldownLate"), x.kMinCd = Path(sk, "MinCooldown");
            x.kChanCost = Path(sk, "Channel.CostPerSec"), x.kChanMove = Path(sk, "Channel.MoveMult");
            x.skillSize = ue::StructSize(sk);
            x.kCast = Path(sk, "CastTime"), x.kAct = Path(sk, "ActionSpeed"), x.kMirInt = Path(sk, "Mirage.Interval");
            x.kMirHop = Path(sk, "Mirage.HopTime"), x.kStrInt = Path(sk, "Strikes.Interval"), x.kDashSpd = Path(sk, "Dash.Speed");
            x.kChanTick = Path(sk, "Channel.Tick");
            CollectArea(sk, 0, 0, x.kArea, x.kAreaName, "");
            Log("tables: %zu skill radius fields", x.kArea.size());
        }
    }
    x.ok = true;
    g_x = x;
    Log("tables: extra fields - content %d, life %d, magnet %d, gem %d, wagon %zu, sigil flag %d", x.content.off,
        x.lifeBase.off, x.magnet.off, x.gemChanceScale.off, x.wItems.size(), x.sShatter.off);
}

int P(void* s, const char* n) {
    auto p = s ? ue::FindProperty(s, n) : ue::PropInfo{};
    return p ? p.offset : -1;
}

bool ResolveOffsets() {
    if (g_o.ok) return true;
    void* ss = ue::FindClass("ScriptStruct");
    auto S = [&](const char* n) { return ue::FindObject(n, ss); };
    void *sc = S("BOScalingDef"), *ls = S("BOLootScale"), *rs = S("BORarityScale"), *rw = S("BORarityWeightsAt"),
         *lv = S("BOLevelValue"), *xp = S("BOXpPenalty"), *gm = S("BOGemScale"), *fl = S("BOFeelDef");
    if (!sc || !ls || !rs || !rw || !lv || !xp || !gm || !fl) return false;
    Off o;
    o.rarity = P(sc, "Rarity"), o.loot = P(sc, "Loot"), o.xpPenalty = P(sc, "XpLevelPenalty"), o.gem = P(sc, "Gem");
    o.itemChanceScale = P(ls, "ItemChanceScale"), o.rarityWeights = P(ls, "RarityWeights");
    o.riftItemChanceScale = P(ls, "RiftItemChanceScale");
    o.riftMagicItemChance = P(ls, "RiftMagicItemChance"), o.eliteSureChance = P(ls, "EliteSureChance");
    o.eliteRareChance = P(ls, "EliteRareChance"), o.eliteUniqueChance = P(ls, "EliteUniqueChance");
    o.namedUniqueChance = P(ls, "NamedUniqueChance"), o.bossRareChance = P(ls, "BossRareChance");
    o.bossUniqueChance = P(ls, "BossUniqueChance"), o.guardianUniqueChance = P(ls, "GuardianUniqueChance");
    void* ec = S("BOEconomyScale");
    o.economy = P(sc, "Economy"), o.refundGoldPerLevel = P(ec, "RefundGoldPerLevel");
    o.bossKillSlowMo = P(fl, "BossKillSlowMo"), o.lootSlowMo = P(fl, "LootSlowMo");
    o.duplicateGemXp = P(gm, "DuplicateGemXp"), o.xpFloor = P(xp, "floor");
    (void)rs;
    o.rwMagic = P(rw, "Magic"), o.rwRare = P(rw, "Rare"), o.rwUnique = P(rw, "Unique"), o.rwSize = ue::StructSize(rw);
    o.lvV = P(lv, "V"), o.lvSize = ue::StructSize(lv);
    o.perLevel = P(xp, "PerLevel");
    o.xpGrantCap = P(gm, "XpGrantCap"), o.xpOnlyInUse = P(gm, "bXpOnlyInUse");
    o.dodgeCd = P(fl, "DodgeCooldown");
    o.riftGoldScale = P(ls, "RiftGoldScale");
    {
        void *rsc = S("BORiftScale"), *ps = S("BORiftProgressScale");
        int rift = P(sc, "Rift"), prog = P(rsc, "Progress");
        o.thresholdShare = P(ps, "ThresholdShare"), o.progSize = ps ? ue::StructSize(ps) : 0;
        if (rift >= 0 && prog >= 0) o.riftProgress = rift + prog;
    }
    int all[] = {o.loot, o.xpPenalty, o.gem, o.itemChanceScale, o.rarityWeights, o.riftItemChanceScale,
                 o.riftMagicItemChance, o.eliteSureChance, o.eliteRareChance, o.eliteUniqueChance, o.namedUniqueChance,
                 o.bossRareChance, o.bossUniqueChance, o.guardianUniqueChance, o.economy, o.refundGoldPerLevel,
                 o.bossKillSlowMo, o.lootSlowMo, o.duplicateGemXp, o.xpFloor,
                 o.rwMagic, o.rwRare, o.rwUnique, o.lvV, o.perLevel, o.xpGrantCap, o.xpOnlyInUse, o.dodgeCd};
    for (int v : all)
        if (v < 0) return false;
    if (o.rwSize <= 0 || o.lvSize <= 0) return false;
    if (o.riftProgress < 0 || o.thresholdShare < 0 || o.progSize < o.thresholdShare + 4) o.riftProgress = -1;  // optional
    o.ok = true;
    g_o = o;
    Log("tables: offsets resolved (Loot +0x%X, Gem +0x%X, XpLevelPenalty +0x%X)", o.loot, o.gem, o.xpPenalty);
    return true;
}

void* LiveInstance(const char* cls) {
    void* c = ue::FindClass(cls);
    if (!c) return nullptr;
    int n = ue::NumObjects();
    for (int i = 0; i < n; ++i) {
        void* o = ue::ObjectAt(i);
        if (o && !ue::IsCDO(o) && ue::ClassOf(o) == c) return o;
    }
    return nullptr;
}

bool Float(uint8_t* p, float want, float tol = 0.0005f) {
    float v = 0;
    return Read(p, v) && std::fabs(v - want) < tol;
}

struct Located {
    void* itemDb = nullptr;
    int itemDbIdx = -1;
    uint8_t* scaling = nullptr;
    void* gameData = nullptr;
    int gameDataIdx = -1;
    std::vector<uint8_t*> feel;
    // rupture progress rules: the BOScalingDef copy plus the BORiftRulesDef copy in BORiftData
    void* riftData = nullptr;
    int riftDataIdx = -1;
    std::vector<uint8_t*> progress;
    uint8_t* wagon = nullptr;   // BOWagonPrices in BORiftData
    uint8_t* sigils = nullptr;  // BOSigilsDef in BORiftData
    uint8_t* atlas = nullptr;   // BORivenAtlasDef in BORiftData
    uint8_t* runes = nullptr;   // BORuneRules in BOItemDatabase
    int runesIdx = -2;
    uint8_t* skills = nullptr;  // TArray<BOSkillDef> in BOGameDataSubsystem
    int skillsNum = 0, skillsIdx = -2;
    int scannedIdx = -2;        // BORiftData index the wagon/sigil scan ran for
} g_at;

// The objects holding the tables are game-instance subsystems that live as long as the
// game; if one is gone anyway, its memory is not ours to write: forget its values.
bool OwnersAlive() {
    if (g_at.itemDb && !ue::IsLive(g_at.itemDb, g_at.itemDbIdx)) return false;
    if (g_at.gameData && !ue::IsLive(g_at.gameData, g_at.gameDataIdx)) return false;
    if (g_at.riftData && !ue::IsLive(g_at.riftData, g_at.riftDataIdx)) return false;
    return true;
}


// value of a numeric field as the game had it (original if we changed it)
float OrigNum(uint8_t* p, bool isInt);
bool NumAt(uint8_t* b, const Field& f, float want) {
    if (!f) return false;
    int32_t raw = 0;
    if (!Read(b + f.off, raw)) return false;
    float v = OrigNum(b + f.off, f.isInt);
    return std::fabs(v - want) < 0.0005f * (std::fabs(want) > 1.f ? std::fabs(want) : 1.f);
}
bool FloatAt(uint8_t* b, const Field& f, float want) {
    float v = 0;
    if (!f || !Read(b + f.off, v)) return false;
    // compare with the original if we changed it
    auto it = g_origF.find(reinterpret_cast<float*>(b + f.off));
    if (it != g_origF.end()) v = it->second;
    return std::fabs(v - want) < 0.0005f * (std::fabs(want) > 1.f ? std::fabs(want) : 1.f);
}

// Values from Data/Rifts/wagon.json (GBase 20, GPerML 0.35, Curio 200) and sigils.json
// (BandOneDownsideScale 0.5, Drops Guardian 0.3 / GuardianPerSlotted 0.06 / Rare 0.012 /
// Strongbox 0.2) find the two blocks once; the changed values come from reflection.
void ScanRiftData() {
    if (!g_at.riftData || g_at.scannedIdx == g_at.riftDataIdx) return;
    g_at.scannedIdx = g_at.riftDataIdx;
    g_at.wagon = g_at.sigils = nullptr;
    uint8_t* b = static_cast<uint8_t*>(g_at.riftData);
    int size = ue::StructSize(ue::ClassOf(g_at.riftData));
    for (int o = 0x30; o + 0x60 <= size; o += 4) {
        uint8_t* p = b + o;
        if (!g_at.wagon && FloatAt(p, g_x.wGBase, 20.f) && FloatAt(p, g_x.wGPerML, 0.35f) && FloatAt(p, g_x.wCurio, 200.f)) {
            g_at.wagon = p;
            Log("tables: wagon prices at BORiftData+0x%X", o);
        }
        if (!g_at.sigils && FloatAt(p, g_x.sBand, 0.5f) && FloatAt(p, g_x.sGuardian, 0.3f) &&
            FloatAt(p, g_x.sPerSlot, 0.06f) && FloatAt(p, g_x.sRare, 0.012f) && FloatAt(p, g_x.sStrongbox, 0.2f)) {
            g_at.sigils = p;
            Log("tables: sigil rules at BORiftData+0x%X", o);
        }
    }
}

// BORiftData holds rift_rules.json's BORiftRulesDef. Its Progress block is found by matching the
// bytes of the BOScalingDef copy (the same values from the same JSON), read before any change.
void LocateProgress() {
    if (g_o.riftProgress < 0 || !g_at.scaling) return;
    if (g_at.riftData && ue::IsLive(g_at.riftData, g_at.riftDataIdx) && !g_at.progress.empty()) return;
    g_at.progress.clear();
    uint8_t* mine = g_at.scaling + g_o.riftProgress;
    g_at.progress.push_back(mine);
    uint8_t want[0x40] = {};
    int n = g_o.progSize > 0x40 ? 0x40 : g_o.progSize;
    if (!SafeRead(mine, want, n)) return;
    // compare with the original ThresholdShare in case we already changed it
    float orig = OrigF(reinterpret_cast<float*>(mine + g_o.thresholdShare));
    memcpy(want + g_o.thresholdShare, &orig, 4);
    if (g_at.riftData && !ue::IsLive(g_at.riftData, g_at.riftDataIdx)) RestoreAll();
    g_at.riftData = LiveInstance("BORiftData");
    g_at.scannedIdx = -2;  // a new BORiftData: scan it again
    g_at.wagon = g_at.sigils = nullptr;
    if (!g_at.riftData) return;
    g_at.riftDataIdx = ue::IndexOf(g_at.riftData);
    ResolveExtra();
    ScanRiftData();
    uint8_t* b = static_cast<uint8_t*>(g_at.riftData);
    int size = ue::StructSize(ue::ClassOf(g_at.riftData));
    for (int o = 0x30; o + n <= size; o += 4) {
        uint8_t got[0x40];
        if (!SafeRead(b + o, got, n)) continue;
        float th = OrigF(reinterpret_cast<float*>(b + o + g_o.thresholdShare));
        memcpy(got + g_o.thresholdShare, &th, 4);
        if (memcmp(got, want, n) == 0) {
            g_at.progress.push_back(b + o);
            Log("tables: rupture progress rules at BORiftData+0x%X", o);
            break;
        }
    }
}

// BOScalingDef inside BOItemDatabase: MonsterXp curve (K 0.475, P 0.46) and
// MonsterResistPerLevel 0.36 from Data/Gameplay/scaling.json. Feel: dodge values of feel.json.
// The signature is only used to find the copy once; the values we change come from
// reflection offsets.
bool Locate() {
    bool dbOk = g_at.itemDb && ue::IsLive(g_at.itemDb, g_at.itemDbIdx) && g_at.scaling;
    bool gdOk = g_at.gameData && ue::IsLive(g_at.gameData, g_at.gameDataIdx) && !g_at.feel.empty();
    if (dbOk && gdOk) {
        LocateProgress();
        return true;
    }
    static DWORD lastTry = 0;
    if (GetTickCount() - lastTry < 3000) return false;
    lastTry = GetTickCount();
    if (!OwnersAlive()) RestoreAll();  // drops the values of objects that are gone
    if (!dbOk) g_at.runesIdx = -2, g_at.runes = nullptr;
    if (!gdOk) g_at.skillsIdx = -2, g_at.skills = nullptr;
    if (!dbOk) {
        g_at.itemDb = LiveInstance("BOItemDatabase");
        g_at.scaling = nullptr;
        if (g_at.itemDb) {
            g_at.itemDbIdx = ue::IndexOf(g_at.itemDb);
            uint8_t* b = static_cast<uint8_t*>(g_at.itemDb);
            int size = ue::StructSize(ue::ClassOf(g_at.itemDb));
            for (int o = 0x30; o + 0x40 <= size; o += 8)
                if (Float(b + o + 0x28, 0.475f) && Float(b + o + 0x2C, 0.46f) && Float(b + o + 0x30, 0.36f)) {
                    g_at.scaling = b + o;
                    Log("tables: BOScalingDef at BOItemDatabase+0x%X", o);
                    break;
                }
        }
    }
    if (!gdOk) {
        g_at.gameData = LiveInstance("BOGameDataSubsystem");
        g_at.feel.clear();
        if (g_at.gameData) {
            g_at.gameDataIdx = ue::IndexOf(g_at.gameData);
            uint8_t* b = static_cast<uint8_t*>(g_at.gameData);
            int size = ue::StructSize(ue::ClassOf(g_at.gameData));
            for (int o = 0x30; o + 0x40 <= size; o += 8)
                if (Float(b + o + 0x18, 0.08f) && Float(b + o + 0x24, 0.36f, 0.001f) && Float(b + o + 0x28, 1900.f, 0.5f)) {
                    g_at.feel.push_back(b + o);
                    Log("tables: BOFeelDef at BOGameDataSubsystem+0x%X", o);
                }
        }
    }
    if (g_at.scaling && !g_at.feel.empty()) LocateProgress();
    return g_at.scaling && !g_at.feel.empty();
}

struct Arr {
    uint8_t* data;
    int32_t num, max;
};

template <class F>
void ForEachIn(uint8_t* arrAddr, int elemSize, F f) {
    Arr a{};
    if (!Read(arrAddr, a) || a.num <= 0 || a.num > 4096 || !LooksLikePtr(a.data)) return;
    for (int i = 0; i < a.num; ++i) f(a.data + (size_t)i * elemSize);
}

int g_weightRows = 0, g_chanceRows = 0;

float Clamp01(float v) { return v > 1.f ? 1.f : v; }

void Scale(uint8_t* p, float factor, bool chance) {
    float* v = reinterpret_cast<float*>(p);
    float want = OrigF(v) * factor;
    SetF(v, chance ? Clamp01(want) : want);
}

// every V of a TArray<BOLevelValue> (level -> value curve)
void ScaleCurve(uint8_t* arr, float factor, bool chance, int* rows = nullptr) {
    int n = 0;
    ForEachIn(arr, g_o.lvSize, [&](uint8_t* e) {
        Scale(e + g_o.lvV, factor, chance);
        ++n;
    });
    if (rows) *rows = n;
}

// int or float field scaled from its original value; ints stay >= 1 when they started above 0
void ScaleN(uint8_t* p, bool isInt, float factor, float maxV = 0.f) {
    if (isInt) {
        int32_t* v = reinterpret_cast<int32_t*>(p);
        int32_t o = OrigI(v);
        float want = std::round(o * factor);
        if (maxV > 0.f && want > maxV) want = (o > maxV ? (float)o : maxV);
        if (o > 0 && want < 1.f) want = 1.f;
        SetI(v, (int32_t)want);
    } else {
        float* v = reinterpret_cast<float*>(p);
        float want = OrigF(v) * factor;
        if (maxV > 0.f && want > maxV) want = (OrigF(v) > maxV ? OrigF(v) : maxV);
        SetF(v, want);
    }
}
void ScaleField(uint8_t* base, const Field& fl, float factor, float maxV = 0.f) {
    if (fl) ScaleN(base + fl.off, fl.isInt, factor, maxV);
}

float OrigNum(uint8_t* p, bool isInt) {
    return isInt ? (float)OrigI(reinterpret_cast<int32_t*>(p)) : OrigF(reinterpret_cast<float*>(p));
}
void SetNum(uint8_t* p, bool isInt, float v) {
    if (isInt) SetI(reinterpret_cast<int32_t*>(p), (int32_t)std::lround(v));
    else SetF(reinterpret_cast<float*>(p), v);
}
float Clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
// probability field x factor, never above 1 (or the original if that was already higher)
void ScaleChance(uint8_t* b, const Field& fl, float m) {
    if (!fl) return;
    float o = OrigNum(b + fl.off, fl.isInt);
    float want = o * m;
    SetNum(b + fl.off, fl.isInt, want > 1.f ? (o > 1.f ? o : 1.f) : want);
}
// only the field's own bit(s) change; the other bits of the byte stay as they are
void SetBool(uint8_t* b, const Field& fl, bool on, uint8_t v) {
    if (!fl) return;
    uint8_t* p = b + fl.off;
    uint8_t now = 0;
    if (!Read(p, now)) return;
    uint8_t bits = on ? (v ? fl.mask : 0) : (OrigB(p) & fl.mask);
    SetB(p, (uint8_t)((now & ~fl.mask) | bits));
}
// every element of a TArray<float> (chance = clamp to 1) or TArray<int32>
void ScaleArray(uint8_t* b, const Field& fl, bool ints, float m, bool chance) {
    if (!fl) return;
    ForEachIn(b + fl.off, 4, [&](uint8_t* e) {
        if (ints) {
            ScaleN(e, true, m);
        } else {
            float o = OrigF(reinterpret_cast<float*>(e)), want = o * m;
            SetF(reinterpret_cast<float*>(e), chance && want > 1.f ? (o > 1.f ? o : 1.f) : want);
        }
    });
}

// BORuneRules in BOItemDatabase: runes.json SocketFromML 30, SocketChance 0.45,
// JewelSocketFromML 16, JewelSocketChance 0.2, JewelSocketChanceWeapon 0.4
void LocateRunes() {
    if (!g_at.itemDb || g_at.runesIdx == g_at.itemDbIdx) return;
    g_at.runesIdx = g_at.itemDbIdx;
    g_at.runes = nullptr;
    uint8_t* b = static_cast<uint8_t*>(g_at.itemDb);
    int size = ue::StructSize(ue::ClassOf(g_at.itemDb));
    for (int o = 0x30; o + 0x160 <= size; o += 4) {
        uint8_t* p = b + o;
        if (NumAt(p, g_x.rSockFromML, 30.f) && NumAt(p, g_x.rSock, 0.45f) && NumAt(p, g_x.rJewFromML, 16.f) &&
            NumAt(p, g_x.rJew, 0.2f) && NumAt(p, g_x.rJewWeapon, 0.4f)) {
            g_at.runes = p;
            Log("tables: rune rules at BOItemDatabase+0x%X", o);
            break;
        }
    }
}

bool LooksLikeId(uint8_t* fstr) {
    struct {
        const wchar_t* data;
        int32_t num, max;
    } s{};
    if (!Read(fstr, s) || !LooksLikePtr(s.data) || s.num < 2 || s.num > 64) return false;
    wchar_t buf[65] = {};
    if (!SafeRead(s.data, buf, sizeof(wchar_t) * s.num)) return false;
    for (int i = 0; i < s.num - 1; ++i)
        if (!((buf[i] >= L'a' && buf[i] <= L'z') || (buf[i] >= L'0' && buf[i] <= L'9') || buf[i] == L'_')) return false;
    return buf[s.num - 1] == 0;
}

std::string FStringAscii(uint8_t* fstr) {
    struct {
        const wchar_t* data;
        int32_t num, max;
    } s{};
    if (!Read(fstr, s) || !LooksLikePtr(s.data) || s.num < 2 || s.num > 64) return std::string("?");
    wchar_t buf[65] = {};
    if (!SafeRead(s.data, buf, sizeof(wchar_t) * s.num)) return std::string("?");
    std::string out;
    for (int i = 0; i < s.num - 1; ++i) out.push_back(buf[i] < 128 ? (char)buf[i] : '?');
    return out;
}

// TArray<BOSkillDef> in BOGameDataSubsystem (hero skills: punch, slash, ...): the array whose
// element size is BOSkillDef's and whose first entries have skill ids and sane cooldowns
void LocateSkills() {
    if (!g_at.gameData || g_at.skillsIdx == g_at.gameDataIdx || g_x.skillSize <= 0 || !g_x.kId || !g_x.kCd) return;
    g_at.skillsIdx = g_at.gameDataIdx;
    g_at.skills = nullptr;
    uint8_t* b = static_cast<uint8_t*>(g_at.gameData);
    int size = ue::StructSize(ue::ClassOf(g_at.gameData));
    for (int o = 0x30; o + 16 <= size; o += 8) {
        Arr a{};
        if (!Read(b + o, a) || a.num < 10 || a.num > 4000 || a.max < a.num || !LooksLikePtr(a.data)) continue;
        bool ok = true;
        for (int i = 0; i < 3 && ok; ++i) {
            uint8_t* e = a.data + (size_t)i * g_x.skillSize;
            float cd = -1;
            ok = LooksLikeId(e + g_x.kId.off) && Read(e + g_x.kCd.off, cd) && cd >= 0.f && cd < 600.f;
        }
        if (ok) {
            g_at.skills = b + o;
            g_at.skillsNum = a.num;
            Log("tables: %d skill definitions at BOGameDataSubsystem+0x%X", a.num, o);
            break;
        }
    }
}

// The riven atlas rules (riven_atlas.json) are a global in the game's .data section:
// OpensAtBestML 78, FirstLevel 80, RivenBand 8, StepFastSeconds 300, StepFast 2.
void LocateAtlas() {
    static bool tried = false;
    if (tried || g_at.atlas || !g_x.aOpens || !g_x.aFastSec) return;
    tried = true;
    auto* mod = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(mod + reinterpret_cast<IMAGE_DOS_HEADER*>(mod)->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (strncmp(reinterpret_cast<const char*>(sec[i].Name), ".data", 8) != 0) continue;
        uint8_t* b = mod + sec[i].VirtualAddress;
        size_t n = sec[i].Misc.VirtualSize;
        for (size_t o = 0; o + 0x40 <= n; o += 4) {
            uint8_t* p = b + o;
            if (NumAt(p, g_x.aOpens, 78.f) && NumAt(p, g_x.aFirst, 80.f) && NumAt(p, g_x.aBand, 8.f) &&
                NumAt(p, g_x.aFastSec, 300.f) && NumAt(p, g_x.aFast, 2.f)) {
                g_at.atlas = p;
                Log("tables: riven atlas rules at .data+0x%zX", o);
                return;
            }
        }
    }
    Log("tables: riven atlas rules not found");
}

// Weapon item bases (BOItemBaseDef) and weapon types (BOWeaponDef): the arrays are found by
// scanning BOItemDatabase and BOGameDataSubsystem for a TArray whose first elements look right.
struct WArr { uint8_t* arr = nullptr; int num = 0; int idx = -2; };
WArr g_baseArr, g_weapArr;

uint8_t* ScanWeaponArray(void* owner, int elemSize, const Field& aps, const Field& crit, bool isBase, int* num) {
    if (!owner || elemSize <= 0 || !aps || !crit) return nullptr;
    uint8_t* b = static_cast<uint8_t*>(owner);
    int size = ue::StructSize(ue::ClassOf(owner));
    for (int o = 0x30; o + 16 <= size; o += 8) {
        Arr a{};
        if (!Read(b + o, a) || a.num < 10 || a.num > 5000 || a.max < a.num || !LooksLikePtr(a.data)) continue;
        bool ok = true;
        for (int i = 0; i < 3 && ok; ++i) {
            uint8_t* e = a.data + (size_t)i * elemSize;
            float ap = -1, cr = -1;
            ok = Read(e + aps.off, ap) && Read(e + crit.off, cr) && ap >= 0.f && ap < 6.f && cr >= 0.f && cr < 30.f;
            if (ok && isBase) {
                int32_t lv = -1, w = -1, h = -1;
                ok = Read(e + 0x38, lv) && Read(e + 0x48, w) && Read(e + 0x4C, h) && lv >= 0 && lv < 300 && w >= 1 && w <= 4 && h >= 1 && h <= 6;
            }
        }
        if (ok) {
            *num = a.num;
            Log("tables: %s array (%d entries) at +0x%X", isBase ? "item base" : "weapon", a.num, o);
            return b + o;
        }
    }
    return nullptr;
}

// Weapon attacks per second x speed and weapon crit chance x factor (skill speed / crit chance)
void ApplyWeapons(const Factors& f) {
    float spd = Clampf(f.skillSpeed, 1.f, 10.f), cr = Clampf(f.critChance, 1.f, 20.f);
    if (g_at.itemDb && g_baseArr.idx != g_at.itemDbIdx) {
        g_baseArr.idx = g_at.itemDbIdx;
        g_baseArr.arr = ScanWeaponArray(g_at.itemDb, g_x.bSize, g_x.bAps, g_x.bCrit, true, &g_baseArr.num);
        if (!g_baseArr.arr) Log("tables: item base array not found");
    }
    if (g_at.gameData && g_weapArr.idx != g_at.gameDataIdx) {
        g_weapArr.idx = g_at.gameDataIdx;
        g_weapArr.arr = ScanWeaponArray(g_at.gameData, g_x.wSize, g_x.wAps, g_x.wCrit, false, &g_weapArr.num);
        if (!g_weapArr.arr) Log("tables: weapon array not found");
    }
    if (g_baseArr.arr) ForEachIn(g_baseArr.arr, g_x.bSize, [&](uint8_t* e) {
        ScaleField(e, g_x.bAps, spd);
        ScaleField(e, g_x.bCrit, cr);
    });
    if (g_weapArr.arr) ForEachIn(g_weapArr.arr, g_x.wSize, [&](uint8_t* e) {
        ScaleField(e, g_x.wAps, spd);
        ScaleField(e, g_x.wCrit, cr);
    });
}

void ApplyV6(const Factors& f) {
    ApplyWeapons(f);
    LocateAtlas();
    uint8_t* sc = g_at.scaling;
    // regeneration, energy shield, leech
    ScaleField(sc, g_x.manaRegen, f.manaRegen);
    {   // the game caps every action rate (attack, cast) at ActionRateMax: lift the cap with Skill speed
        static bool rateLogged = false;
        if (!rateLogged && g_x.actMax) {
            rateLogged = true;
            Log("speed: Hero.ActionRateMin %.3f, ActionRateMax %.3f", (double)OrigF(reinterpret_cast<float*>(sc + g_x.actMin.off)), (double)OrigF(reinterpret_cast<float*>(sc + g_x.actMax.off)));
        }
        ScaleField(sc, g_x.actMax, Clampf(f.skillSpeed, 1.f, 10.f));
    }
    ScaleField(sc, g_x.critBase, Clampf(f.critChance, 1.f, 20.f));
    ScaleField(sc, g_x.spellCrit, Clampf(f.critChance, 1.f, 20.f));
    if (g_x.lifeRegen) SetNum(sc + g_x.lifeRegen.off, g_x.lifeRegen.isInt, OrigNum(sc + g_x.lifeRegen.off, false) + Clampf(f.lifeRegen, 0.f, 5.f));
    ScaleField(sc, g_x.esPct, f.esRecharge);
    if (g_x.esDelay) {
        float o = OrigNum(sc + g_x.esDelay.off, false), want = o / (f.esRecharge < 1.f ? 1.f : f.esRecharge);
        SetNum(sc + g_x.esDelay.off, false, want < 0.5f ? (o < 0.5f ? o : 0.5f) : want);
    }
    ScaleField(sc, g_x.leech, f.leech);
    // resistances: penalty x factor, caps + bonus (never above 90)
    for (const Field* fl : {&g_x.resPerAct, &g_x.resMax, &g_x.resPerStep}) ScaleField(sc, *fl, Clampf(f.resistPenalty, 0.f, 1.f));
    for (const Field* fl : {&g_x.resCap, &g_x.resHard})
        if (*fl) {
            float o = OrigNum(sc + fl->off, fl->isInt), want = o + Clampf(f.resistCap, 0.f, 15.f);
            SetNum(sc + fl->off, fl->isInt, want > 90.f ? (o > 90.f ? o : 90.f) : want);
        }
    // mana cost by gem level (the game clamps each entry to 0.5 - 2)
    if (g_x.manaCostAt) ScaleArray(sc, g_x.manaCostAt, false, Clampf(f.manaCost, 0.25f, 1.f), false);
    // primal uniques and pity timers (never under 30 s)
    for (const Field& fl : g_x.primal) {
        if (!fl) continue;
        float o = OrigNum(sc + fl.off, fl.isInt), want = o * Clampf(f.primal, 1.f, 10.f);
        SetNum(sc + fl.off, fl.isInt, want > 0.5f ? (o > 0.5f ? o : 0.5f) : want);
    }
    for (const Field* fl : {&g_x.dryPity, &g_x.notablePity})
        if (*fl) {
            float o = OrigNum(sc + fl->off, fl->isInt), want = o * Clampf(f.pity, 0.25f, 1.f);
            SetNum(sc + fl->off, fl->isInt, want < 30.f ? (o < 30.f ? o : 30.f) : want);
        }
    // bosses: enrage timers (or never), attack wind-up
    for (const Field* fl : {&g_x.enrRift, &g_x.enrGate, &g_x.enrPin}) ScaleField(sc, *fl, Clampf(f.enrage, 1.f, 3.f));
    if (g_x.enrFrom) SetNum(sc + g_x.enrFrom.off, g_x.enrFrom.isInt, f.noEnrage ? 9999.f : OrigNum(sc + g_x.enrFrom.off, g_x.enrFrom.isInt));
    for (const Field* fl : {&g_x.wuMl1, &g_x.wuMl80, &g_x.wuFloor}) ScaleField(sc, *fl, Clampf(f.windUp, 0.7f, 1.5f));
    // riven ladder and atlas: no deathless clear needed
    SetBool(sc, g_x.ladderDeathless, f.noDeathless, 0);
    if (g_at.atlas) SetBool(g_at.atlas, g_x.aDeathless, f.noDeathless, 0);
    // gem attribute requirements
    for (const Field* fl : {&g_x.reqBase, &g_x.reqPerLevel, &g_x.reqOffClass, &g_x.reqOffMove}) ScaleField(sc, *fl, Clampf(f.gemReq, 0.f, 1.f));
    // sigil drops
    if (g_at.sigils)
        for (const Field* fl : {&g_x.sGuardian, &g_x.sPerSlot, &g_x.sRare, &g_x.sStrongbox}) ScaleChance(g_at.sigils, *fl, Clampf(f.sigilDrops, 1.f, 5.f));
    // feel: screen shake / camera kick, hit-stop, basic attack mana on hit
    for (uint8_t* fd : g_at.feel) {
        for (const Field& fl : g_x.shakeF) ScaleField(fd, fl, Clampf(f.shake, 0.f, 1.f));
        for (const Field& fl : g_x.hitStopF) ScaleField(fd, fl, Clampf(f.hitStop, 0.f, 1.f));
        ScaleField(fd, g_x.manaOnHit, Clampf(f.manaOnHit, 1.f, 5.f));
    }
    // runes and jewels: drops and sockets x factor, crafting gold x factor (at least 1 gold)
    LocateRunes();
    if (g_at.runes) {
        uint8_t* r = g_at.runes;
        float d = Clampf(f.runeDrops, 1.f, 5.f), c = Clampf(f.runeCost, 0.f, 1.f);
        for (const Field* fl : {&g_x.rSock, &g_x.rJew, &g_x.rJewWeapon}) ScaleChance(r, *fl, d);
        ScaleArray(r, g_x.rDrop, false, d, true);
        ScaleArray(r, g_x.rJewDrop, false, d, true);
        ScaleArray(r, g_x.rFuse, true, c, false);
        ScaleArray(r, g_x.rUnbind, true, c, false);
        ScaleField(r, g_x.rCarve, c);
    }
    // skills: cooldowns (never under the skill's own minimum or 0.25 s), mana cost, channel move
    LocateSkills();
    if (g_at.skills) {
        float cdm = Clampf(f.cooldown, 0.25f, 1.f), mm = Clampf(f.manaCost, 0.25f, 1.f), cm = Clampf(f.channelMove, 1.f, 1.75f);
        float area = Clampf(f.skillArea, 1.f, 20.f), spd = Clampf(f.skillSpeed, 1.f, 10.f);
        static bool areaProbed = false;
        if (!areaProbed) {  // once: skill ids, and the radius values of spin-like skills
            areaProbed = true;
            std::string line;
            int n = 0;
            ForEachIn(g_at.skills, g_x.skillSize, [&](uint8_t* e) {
                std::string id = FStringAscii(e + g_x.kId.off);
                std::string lo = id;
                for (char& ch : lo)
                    if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
                line += " " + id;
                if (++n % 16 == 0) Log("skills:%s", line.c_str()), line.clear();
                if (lo.find("thousand") != std::string::npos || lo.find("cut") != std::string::npos || lo.find("flick") != std::string::npos ||
                    lo.find("mirage") != std::string::npos || lo.find("strike") != std::string::npos || lo.find("chain") != std::string::npos ||
                    lo.find("cyc") != std::string::npos) {
                    char b[400];
                    auto v = [&](const Field& fl) { return fl ? OrigNum(e + fl.off, false) : -1.f; };
                    snprintf(b, sizeof(b), "cast %g action %g mirageInt %g mirageHop %g strikeInt %g dashSpd %g chanTick %g", v(g_x.kCast),
                             v(g_x.kAct), v(g_x.kMirInt), v(g_x.kMirHop), v(g_x.kStrInt), v(g_x.kDashSpd), v(g_x.kChanTick));
                    Log("skills: speed fields of %s: %s", id.c_str(), b);
                }
                if (lo.find("cyc") != std::string::npos || lo.find("spin") != std::string::npos || lo.find("whirl") != std::string::npos ||
                    lo.find("twister") != std::string::npos || lo.find("tornado") != std::string::npos) {
                    std::string vals;
                    for (size_t i = 0; i < g_x.kArea.size(); ++i) {
                        float v = OrigNum(e + g_x.kArea[i].off, false);
                        if (v != 0.f) vals += " " + g_x.kAreaName[i] + "=" + std::to_string(v);
                    }
                    Log("skills: radius fields of %s:%s", id.c_str(), vals.c_str());
                }
            });
            if (!line.empty()) Log("skills:%s", line.c_str());
        }
        ForEachIn(g_at.skills, g_x.skillSize, [&](uint8_t* e) {
            float minCd = g_x.kMinCd ? OrigNum(e + g_x.kMinCd.off, false) : 0.f;
            float floor = minCd > 0.25f ? minCd : 0.25f;
            for (const Field* fl : {&g_x.kCd, &g_x.kCdLate}) {
                if (!*fl) continue;
                float o = OrigNum(e + fl->off, false), want = o * cdm;
                SetNum(e + fl->off, false, want < floor ? (o < floor ? o : floor) : want);
            }
            for (const Field& fl : g_x.kArea) ScaleField(e, fl, area);
            // skill speed: shorter cast time, hop and strike intervals and channel ticks, faster animation and dash
            ScaleField(e, g_x.kCast, 1.f / spd);
            ScaleField(e, g_x.kAct, spd);
            ScaleField(e, g_x.kMirInt, 1.f / spd);
            ScaleField(e, g_x.kMirHop, 1.f / spd);
            ScaleField(e, g_x.kStrInt, 1.f / spd);
            ScaleField(e, g_x.kDashSpd, spd);
            ScaleField(e, g_x.kChanTick, 1.f / spd);
            ScaleField(e, g_x.kMana, mm);
            ScaleField(e, g_x.kChanCost, mm);
            if (g_x.kChanMove) {
                float o = OrigNum(e + g_x.kChanMove.off, false), want = o * cm;
                SetNum(e + g_x.kChanMove.off, false, want > 1.f ? (o > 1.f ? o : 1.f) : want);
            }
        });
    }
}

void ApplyExtra(const Factors& f) {
    ResolveExtra();
    uint8_t* sc = g_at.scaling;
    // Monster density of ruptures (read when a rupture is built): monsters and packs per
    // level band, magic and rare counts, the biggest pack. Never the band levels.
    float d = f.density < 0.5f ? 0.5f : (f.density > 2.f ? 2.f : f.density);
    if (g_x.content && g_x.bandSize > 0)
        ForEachIn(sc + g_x.content.off, g_x.bandSize, [&](uint8_t* e) {
            ScaleField(e, g_x.bandMonsters, d);
            ScaleField(e, g_x.bandPacks, d);
        });
    for (const Field* fl : {&g_x.magicBase, &g_x.magicMax, &g_x.rareBase, &g_x.rareMax}) ScaleField(sc, *fl, d);
    ScaleField(sc, g_x.bigPackMax, d, 20.f);
    // Monster life and damage (base of the level curves; K/P untouched) and guardian life
    ScaleField(sc, g_x.lifeBase, f.monLife);
    ScaleField(sc, g_x.dmgBase, f.monDamage);
    for (const Field* fl : {&g_x.gLifeBase, &g_x.gLifeMax, &g_x.gLifeGate, &g_x.gLifePin}) ScaleField(sc, *fl, f.monLife);
    // Essence orb pickup radius
    ScaleField(sc, g_x.magnet, f.orbMagnet);
    // Gem drops: the level curve only (like ItemChanceScale)
    if (g_x.gemChanceScale) ScaleCurve(sc + g_x.gemChanceScale.off, f.gemDrops, false);
    // Settler Wagon item prices (not the gold base, which also sizes world-event gold)
    if (g_at.wagon) {
        float w = f.wagonPrice < 0.1f ? 0.1f : (f.wagonPrice > 1.f ? 1.f : f.wagonPrice);
        for (const Field& fl : g_x.wItems) ScaleField(g_at.wagon, fl, w);
    }
    // Sigils survive death
    if (g_at.sigils && g_x.sShatter) SetBool(g_at.sigils, g_x.sShatter, f.keepSigils, 0);
}

// ---------------------------------------------------------------------------
// v0.7.1 - more drop levers, found in the game's own struct dump (BOMod_dump.txt) and not
// touched by 0.7.0: the per-monster-type Rarity map (ItemRolls / ItemChance), the rupture's
// TrashItemChanceScale and guardian/gate rolls, named-monster rolls, reward rare chances and
// the white-to-gold conversion. A one-time "drops:" probe in the log lists their game values.
// ---------------------------------------------------------------------------
struct MapRef {
    int off = -1, stride = 0, valOff = 0;
    bool strKey = false;
    void* valStruct = nullptr;
    explicit operator bool() const { return off >= 0; }
};
MapRef ResolveMapRef(void* strct, const char* name) {
    MapRef m;
    auto p = strct ? ue::FindProperty(strct, name) : ue::PropInfo{};
    if (!p || p.type != "MapProperty") return m;
    void* key = ue::PropertySlot(p.field, 0);
    void* val = ue::PropertySlot(p.field, 1);
    if (!key || !val) return m;
    auto ki = ue::DescribeProperty(key);
    ue::SetLayout L = ue::MapLayout(key, val);
    if (L.stride <= 8 || L.valOff <= 0) return m;
    m.off = p.offset, m.stride = L.stride, m.valOff = L.valOff;
    m.strKey = ki.type == "StrProperty";
    m.valStruct = ue::PropertyStruct(val);
    return m;
}
std::string MapKey(uint8_t* e, bool strKey) {
    if (!strKey) return ue::NameFromFName(e);
    struct {
        const wchar_t* data;
        int32_t num, max;
    } s{};
    if (!Read(e, s) || !LooksLikePtr(s.data) || s.num <= 0 || s.num > 128) return std::string();
    std::wstring w(s.num, L'\0');
    if (!SafeRead(s.data, &w[0], sizeof(wchar_t) * s.num)) return std::string();
    std::string out;
    for (wchar_t c : w)
        if (c) out.push_back(c < 128 ? (char)c : '?');
    return out;
}

struct DropX {
    bool tried = false, probed = false;
    Field trash, guardRolls, gateRolls, guardUnique, whiteShare, namedRolls, namedRares, uniqueShare, bossUnique;
    Field rewardRare, firstClear, supportScale;  // the two rare chances are TArray<BOLevelValue>
    // gold sources besides RiftGoldScale (all multipliers of a pile / reward)
    Field gNamed, gLord, gWarden, gGate, gCatacomb, gGuardian, gBreakable, gStops;
    // rune tiers (BORuneRules, offsets from its start)
    Field tierWeight, tierFromML, tierLean;
    bool runeProbed = false;
    MapRef rarity, dropRarity;                   // TMap<FString, BORarityScale> / TMap<FString, float>
    int rRolls = -1, rChance = -1;
    float lastQty = -1.f, lastRar = -1.f;
} g_dx;

void ResolveDrops() {
    if (g_dx.tried) return;
    g_dx.tried = true;
    void* ss = ue::FindClass("ScriptStruct");
    void* sc = ue::FindObject("BOScalingDef", ss);
    if (!sc) return;
    g_dx.trash = Path(sc, "Rift.TrashItemChanceScale");
    g_dx.guardRolls = Path(sc, "Rift.GuardianRolls");
    g_dx.gateRolls = Path(sc, "Rift.GateExtraRolls");
    g_dx.guardUnique = Path(sc, "Rift.GuardianUniqueChance");
    g_dx.whiteShare = Path(sc, "Rift.WhiteToGoldShare");
    g_dx.namedRolls = Path(sc, "Loot.NamedRolls");
    g_dx.namedRares = Path(sc, "Loot.NamedRares");
    g_dx.uniqueShare = Path(sc, "Loot.RarityUniqueShare");
    g_dx.bossUnique = Path(sc, "BossDrop.UniqueChance");
    g_dx.rewardRare = Path(sc, "Loot.RewardRareChance");
    g_dx.firstClear = Path(sc, "Loot.FirstClearRareChance");
    g_dx.gNamed = Path(sc, "Loot.NamedGoldMult"), g_dx.gLord = Path(sc, "Loot.LordGoldMult113");
    g_dx.gWarden = Path(sc, "Loot.WardenGoldMult113"), g_dx.gGate = Path(sc, "Loot.GateGoldMult113");
    g_dx.gCatacomb = Path(sc, "Loot.CatacombGoldMult113"), g_dx.gGuardian = Path(sc, "Loot.GuardianGoldMult");
    g_dx.gBreakable = Path(sc, "Loot.BreakableGoldScale"), g_dx.gStops = Path(sc, "Loot.StopsGoldFromRL113");
    if (void* rr = ue::FindObject("BORuneRules", ss)) {
        auto arr = [&](const char* n) {
            Field f;
            auto p = ue::FindProperty(rr, n);
            void* in = p && p.type == "ArrayProperty" ? ue::ArrayInner(p.field) : nullptr;
            if (!in) return f;
            std::string t = ue::DescribeProperty(in).type;
            if (t == "IntProperty") f.isInt = true;
            else if (t != "FloatProperty") return f;
            f.off = p.offset;
            return f;
        };
        g_dx.tierWeight = arr("TierWeight"), g_dx.tierFromML = arr("TierFromML"), g_dx.tierLean = arr("TierLeanMult");
        Log("drops: rune tier arrays - weight %d (int %d), fromML %d (int %d), lean %d", g_dx.tierWeight.off,
            (int)g_dx.tierWeight.isInt, g_dx.tierFromML.off, (int)g_dx.tierFromML.isInt, g_dx.tierLean.off);
    }
    g_dx.rarity = ResolveMapRef(sc, "Rarity");
    g_dx.dropRarity = ResolveMapRef(sc, "DropRarityWeights");
    if (g_dx.rarity && g_dx.rarity.valStruct) {
        g_dx.rRolls = P(g_dx.rarity.valStruct, "ItemRolls");
        g_dx.rChance = P(g_dx.rarity.valStruct, "ItemChance");
    }
    Log("drops: fields - trash %d, guardRolls %d, gateRolls %d, guardUnique %d, white %d, namedRolls %d, namedRares %d, "
        "uniqueShare %d, bossUnique %d, rewardRare %d, firstClear %d",
        g_dx.trash.off, g_dx.guardRolls.off, g_dx.gateRolls.off, g_dx.guardUnique.off, g_dx.whiteShare.off,
        g_dx.namedRolls.off, g_dx.namedRares.off, g_dx.uniqueShare.off, g_dx.bossUnique.off, g_dx.rewardRare.off,
        g_dx.firstClear.off);
    Log("drops: Rarity map at +%d (stride %d, val +%d, rolls %d, chance %d), DropRarityWeights map at +%d (stride %d)",
        g_dx.rarity.off, g_dx.rarity.stride, g_dx.rarity.valOff, g_dx.rRolls, g_dx.rChance, g_dx.dropRarity.off,
        g_dx.dropRarity.stride);
}

void ProbeDrops(uint8_t* sc, uint8_t* loot) {
    if (g_dx.probed) return;
    g_dx.probed = true;
    Log("drops: probe (values as the game had them) - ItemChanceScale rows %d, RarityWeights rows %d", g_chanceRows,
        g_weightRows);
    auto num = [&](const char* n, const Field& fl) {
        if (fl) Log("drops:   %s = %g", n, OrigNum(sc + fl.off, fl.isInt));
        else Log("drops:   %s - not found", n);
    };
    num("Rift.TrashItemChanceScale", g_dx.trash);
    num("Rift.GuardianRolls", g_dx.guardRolls);
    num("Rift.GateExtraRolls", g_dx.gateRolls);
    num("Rift.GuardianUniqueChance", g_dx.guardUnique);
    num("Rift.WhiteToGoldShare", g_dx.whiteShare);
    num("Loot.NamedRolls", g_dx.namedRolls);
    num("Loot.NamedRares", g_dx.namedRares);
    num("Loot.RarityUniqueShare", g_dx.uniqueShare);
    num("BossDrop.UniqueChance", g_dx.bossUnique);
    num("Loot.NamedGoldMult", g_dx.gNamed);
    num("Loot.LordGoldMult113", g_dx.gLord);
    num("Loot.WardenGoldMult113", g_dx.gWarden);
    num("Loot.GateGoldMult113", g_dx.gGate);
    num("Loot.CatacombGoldMult113", g_dx.gCatacomb);
    num("Loot.GuardianGoldMult", g_dx.gGuardian);
    num("Loot.BreakableGoldScale", g_dx.gBreakable);
    num("Loot.StopsGoldFromRL113", g_dx.gStops);
    if (g_o.riftGoldScale >= 0) Log("drops:   Loot.RiftGoldScale = %g", OrigF(reinterpret_cast<float*>(loot + g_o.riftGoldScale)));
    {
        int n = 0;
        ForEachIn(loot + g_o.itemChanceScale, g_o.lvSize, [&](uint8_t* e) {
            if (n++ < 4 || n == g_chanceRows)
                Log("drops:   ItemChanceScale[%d] ML %d V %g", n - 1, ReadOr<int32_t>(e, -1), OrigF(reinterpret_cast<float*>(e + g_o.lvV)));
        });
        n = 0;
        ForEachIn(loot + g_o.rarityWeights, g_o.rwSize, [&](uint8_t* e) {
            if (n++ < 4 || n == g_weightRows)
                Log("drops:   RarityWeights[%d] ML %d normal %g magic %g rare %g unique %g", n - 1, ReadOr<int32_t>(e, -1),
                    ReadOr<float>(e + 4, -1.f), OrigF(reinterpret_cast<float*>(e + g_o.rwMagic)),
                    OrigF(reinterpret_cast<float*>(e + g_o.rwRare)), OrigF(reinterpret_cast<float*>(e + g_o.rwUnique)));
        });
    }
    if (g_dx.rarity && g_dx.rRolls >= 0 && g_dx.rChance >= 0) {
        struct Ctx {
            int rolls, chance, valOff;
            bool strKey;
        } c{g_dx.rRolls, g_dx.rChance, g_dx.rarity.valOff, g_dx.rarity.strKey};
        int n = ue::ForEachSparseElement(
            sc + g_dx.rarity.off, g_dx.rarity.stride,
            [](uint8_t* e, void* u) {
                auto* c = static_cast<Ctx*>(u);
                uint8_t* v = e + c->valOff;
                Log("drops:   Rarity[%s] ItemRolls %d ItemChance %g", MapKey(e, c->strKey).c_str(),
                    (int)OrigNum(v + c->rolls, true), OrigNum(v + c->chance, false));
            },
            &c);
        Log("drops:   Rarity map has %d entries", n);
    }
    if (g_dx.dropRarity) {
        struct Ctx {
            int valOff;
            bool strKey;
        } c{g_dx.dropRarity.valOff, g_dx.dropRarity.strKey};
        int n = ue::ForEachSparseElement(
            sc + g_dx.dropRarity.off, g_dx.dropRarity.stride,
            [](uint8_t* e, void* u) {
                auto* c = static_cast<Ctx*>(u);
                Log("drops:   DropRarityWeights[%s] = %g", MapKey(e, c->strKey).c_str(), ReadOr<float>(e + c->valOff, -1.f));
            },
            &c);
        Log("drops:   DropRarityWeights map has %d entries", n);
    }
}

void ApplyDrops(const Factors& f) {
    ResolveDrops();
    uint8_t* sc = g_at.scaling;
    uint8_t* loot = sc + g_o.loot;
    ProbeDrops(sc, loot);
    if (f.lootQty != g_dx.lastQty || f.lootRarity != g_dx.lastRar) {
        g_dx.lastQty = f.lootQty, g_dx.lastRar = f.lootRarity;
        Log("drops: applying quantity x%.2f, rarity x%.2f (ItemChanceScale rows %d, RarityWeights rows %d)", f.lootQty,
            f.lootRarity, g_chanceRows, g_weightRows);
    }
    float qty = f.lootQty < 1.f ? 1.f : f.lootQty, rar = Clampf(f.lootRarity, 1.f, 100.f), uniq = rar * rar;
    float gold = Clampf(f.gold, 1.f, 100.f);
    // Quantity: the monster-type table (chance per kill, then extra rolls once a chance would pass 1),
    // the rupture's normal-monster scale and the guardian / gate / named roll counts.
    if (g_dx.rarity && g_dx.rRolls >= 0 && g_dx.rChance >= 0) {
        struct Ctx {
            int rolls, chance, valOff;
            float f;
        } c{g_dx.rRolls, g_dx.rChance, g_dx.rarity.valOff, qty};
        ue::ForEachSparseElement(
            sc + g_dx.rarity.off, g_dx.rarity.stride,
            [](uint8_t* e, void* u) {
                auto* c = static_cast<Ctx*>(u);
                uint8_t* v = e + c->valOff;
                float oc = OrigNum(v + c->chance, false);
                int oi = (int)OrigNum(v + c->rolls, true);
                if (oc <= 0.f) return;
                float want = oc * c->f;
                float eff = want > 1.f ? (oc > 1.f ? oc : 1.f) : want;  // a chance never passes 1
                float rollMult = want / eff;                            // what the chance could not take
                SetNum(v + c->chance, false, eff);
                if (oi > 0) {
                    float r = std::round(oi * (rollMult < 1.f ? 1.f : rollMult));
                    SetNum(v + c->rolls, true, r < (float)oi ? (float)oi : r);
                }
            },
            &c);
    }
    ScaleField(sc, g_dx.trash, qty);
    ScaleField(sc, g_dx.guardRolls, qty);
    ScaleField(sc, g_dx.gateRolls, qty);
    ScaleField(sc, g_dx.namedRolls, qty);
    // white items turn into gold: fewer of them with a higher quantity
    ScaleField(sc, g_dx.whiteShare, 1.f / qty);
    // Rarity: direct rare/red chances of guardians, bosses, quest rewards and first clears
    ScaleChance(sc, g_dx.guardUnique, uniq);
    ScaleChance(sc, g_dx.bossUnique, uniq);
    ScaleChance(sc, g_dx.uniqueShare, uniq);
    ScaleField(sc, g_dx.namedRares, rar);
    if (g_dx.rewardRare) ScaleCurve(sc + g_dx.rewardRare.off, rar, true);
    if (g_dx.firstClear) ScaleCurve(sc + g_dx.firstClear.off, rar, true);
    // Gold: the other pile / reward multipliers follow the Gold setting (RiftGoldScale is done in Apply)
    for (const Field* fl : {&g_dx.gNamed, &g_dx.gLord, &g_dx.gWarden, &g_dx.gGate, &g_dx.gCatacomb, &g_dx.gGuardian,
                            &g_dx.gBreakable})
        ScaleField(sc, *fl, gold);
    // Rune tiers: the item level each tier starts at comes down by the factor and the weight of
    // higher tiers rises (top tier x factor, lowest x1, in between by position).
    if (g_at.runes) {
        uint8_t* r = g_at.runes;
        if (!g_dx.runeProbed) {
            g_dx.runeProbed = true;
            for (auto nf : {std::make_pair("TierFromML", &g_dx.tierFromML), std::make_pair("TierWeight", &g_dx.tierWeight),
                            std::make_pair("TierLeanMult", &g_dx.tierLean)}) {
                if (!*nf.second) {
                    Log("drops:   rune %s - not found", nf.first);
                    continue;
                }
                std::string line;
                int n = 0;
                bool isInt = nf.second->isInt;
                ForEachIn(r + nf.second->off, 4, [&](uint8_t* e) {
                    char b[32];
                    snprintf(b, sizeof(b), " %g", OrigNum(e, isInt));
                    if (n++ < 16) line += b;
                });
                Log("drops:   rune %s (%d):%s", nf.first, n, line.c_str());
            }
            Log("drops:   rune TierLeanFromRL %d ToRL %d", ReadOr<int32_t>(r + 0x138, -1), ReadOr<int32_t>(r + 0x13C, -1));
        }
        if (g_dx.tierFromML) ScaleArray(r, g_dx.tierFromML, g_dx.tierFromML.isInt, 1.f / rar, false);
        if (g_dx.tierWeight) {
            Arr a{};
            if (Read(r + g_dx.tierWeight.off, a) && a.num >= 2 && a.num <= 64 && LooksLikePtr(a.data)) {
                bool isInt = g_dx.tierWeight.isInt;
                float first = OrigNum(a.data, isInt), last = OrigNum(a.data + 4 * (a.num - 1), isInt);
                bool commonFirst = first >= last;  // low tiers are the common ones
                for (int i = 0; i < a.num; ++i) {
                    float t = (float)i / (float)(a.num - 1);
                    if (!commonFirst) t = 1.f - t;
                    ScaleN(a.data + 4 * i, isInt, std::pow(rar, t));
                }
            }
        }
    }
}

void Apply(const Factors& f) {
    uint8_t* sc = g_at.scaling;
    uint8_t* loot = sc + g_o.loot;
    // Item quantity. A drop rolls ItemChance(monster rank) x ItemChanceScale(level): only the
    // level curve is scaled (scaling both would square the factor). Rift, magic-monster and
    // elite chances are probabilities and stay <= 1.
    ScaleCurve(loot + g_o.itemChanceScale, f.lootQty, false, &g_chanceRows);
    Scale(loot + g_o.riftItemChanceScale, f.lootQty, true);
    Scale(loot + g_o.riftMagicItemChance, f.lootQty, true);
    Scale(loot + g_o.eliteSureChance, f.lootQty, true);
    // Item rarity. Normal weights stay (scaling them too would cancel out); magic rises gently
    // (sqrt) so it does not crowd out rare and red; direct rare/red chances of elites, named
    // monsters, bosses and guardians rise with the factor.
    g_weightRows = 0;
    // Unique (red) weights start tiny (0.02 against ~10 for rare at high levels), so scaling them like
    // rare changes nothing you can see: red items get the factor squared, rare the factor, magic its root.
    const float rarC = Clampf(f.lootRarity, 1.f, 100.f), uniq = rarC * rarC;
    float magic = std::sqrt(rarC);
    ForEachIn(loot + g_o.rarityWeights, g_o.rwSize, [&](uint8_t* e) {
        Scale(e + g_o.rwMagic, magic, false);
        Scale(e + g_o.rwRare, rarC, false);
        Scale(e + g_o.rwUnique, uniq, false);
        ++g_weightRows;
    });
    ScaleCurve(loot + g_o.eliteRareChance, rarC, true);
    ScaleCurve(loot + g_o.bossRareChance, rarC, true);
    ScaleCurve(loot + g_o.bossUniqueChance, uniq, true);
    ScaleCurve(loot + g_o.guardianUniqueChance, uniq, true);
    Scale(loot + g_o.eliteUniqueChance, uniq, true);
    Scale(loot + g_o.namedUniqueChance, uniq, true);
    // Experience penalty for out-levelling monsters: no loss per level and a floor of 100 %.
    {
        float* per = reinterpret_cast<float*>(sc + g_o.xpPenalty + g_o.perLevel);
        float* floor = reinterpret_cast<float*>(sc + g_o.xpPenalty + g_o.xpFloor);
        SetF(per, f.noXpPenalty ? 0.f : OrigF(per));
        SetF(floor, f.noXpPenalty ? 1.f : OrigF(floor));
    }
    // Gems: the per-kill cap (a share of a level) and duplicate-gem XP rise with the factor
    // (both <= 1 level); the rest of the gem multiplier is a top-up in bo_plus.cpp.
    {
        Scale(sc + g_o.gem + g_o.xpGrantCap, f.gemXp, true);
        Scale(sc + g_o.gem + g_o.duplicateGemXp, f.gemXp, true);
        static Field inUseF;
        if (!inUseF) inUseF = Path(ue::FindObject("BOScalingDef", ue::FindClass("ScriptStruct")), "Gem.bXpOnlyInUse");
        if (inUseF) SetBool(sc, inUseF, f.gemsOffBar, 0);
    }
    // Passive tree refund cost
    {
        float* v = reinterpret_cast<float*>(sc + g_o.economy + g_o.refundGoldPerLevel);
        SetF(v, f.freeRespec ? 0.f : OrigF(v));
    }
    ApplyExtra(f);
    ApplyV6(f);
    ApplyDrops(f);
    // Gold: every gold pile in a rupture is RiftGoldScale x its amount (scaling.json). Bigger piles
    // are picked up and counted by the game itself, so its wallet audit stays right.
    if (g_o.riftGoldScale >= 0) Scale(loot + g_o.riftGoldScale, f.gold, false);
    // Rupture progress: the share of the rupture's monster points needed to open the boss is
    // divided by the factor (never under 0.05). Rifts read it when they are built.
    for (uint8_t* pg : g_at.progress) {
        float* th = reinterpret_cast<float*>(pg + g_o.thresholdShare);
        float want = OrigF(th) / (f.rupture < 1.f ? 1.f : f.rupture);
        SetF(th, want < 0.05f ? 0.05f : want);
    }
    // Dodge cooldown, never below 0.5 s (shorter than the roll itself would chain i-frames);
    // slow motion on boss kills / loot
    for (uint8_t* fd : g_at.feel) {
        float* cd = reinterpret_cast<float*>(fd + g_o.dodgeCd);
        float want = OrigF(cd) * f.dodgeCd;
        SetF(cd, want < 0.5f ? (OrigF(cd) < 0.5f ? OrigF(cd) : 0.5f) : want);
        for (int off : {g_o.bossKillSlowMo, g_o.lootSlowMo}) {
            float* v = reinterpret_cast<float*>(fd + off);
            SetF(v, f.noSlowMo ? 0.f : OrigF(v));
        }
    }
}

}  // namespace

void RestoreAll() {
    if (!OwnersAlive()) {
        if (!g_origF.empty() || !g_origB.empty() || !g_origI.empty())
            Log("tables: a table owner is gone - %zu remembered values dropped", g_origF.size() + g_origB.size() + g_origI.size());
        g_origF.clear();
        g_origB.clear();
        g_origI.clear();
        return;
    }
    // each write on its own: one bad address never stops the others
    for (auto& kv : g_origF) SafeWrite(kv.first, &kv.second, sizeof(float));
    for (auto& kv : g_origB) SafeWrite(kv.first, &kv.second, 1);
    for (auto& kv : g_origI) SafeWrite(kv.first, &kv.second, sizeof(int32_t));
    if (!g_origF.empty() || !g_origB.empty() || !g_origI.empty())
        Log("tables: restored %zu values", g_origF.size() + g_origB.size() + g_origI.size());
    g_origF.clear();
    g_origB.clear();
    g_origI.clear();
}

void Tick(const Factors& f, bool on) {
    if (!on) {
        RestoreAll();
        return;
    }
    if (!ResolveOffsets() || !Locate()) return;
    Apply(f);
}

std::string Status() {
    char buf[256];
    snprintf(buf, sizeof(buf), "scaling %s, feel %d, progress %d, wagon %s, sigils %s, atlas %s, runes %s, skills %d, changed %zu",
             g_at.scaling ? "found" : "-", (int)g_at.feel.size(), (int)g_at.progress.size(), g_at.wagon ? "found" : "-",
             g_at.sigils ? "found" : "-", g_at.atlas ? "found" : "-", g_at.runes ? "found" : "-", g_at.skills ? g_at.skillsNum : 0,
             g_origF.size() + g_origB.size() + g_origI.size());
    return buf;
}

}  // namespace tables
