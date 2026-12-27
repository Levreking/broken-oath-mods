// Broken Oath Plus - a plugin of the Broken Oath Mod Loader (Mods\BrokenOathPlus\BrokenOathPlus.dll).
//
// Offline heroes only (solo or offline co-op). The loader enables this plugin only while the
// local player's hero is a verified offline hero and disables it otherwise; every tick also
// asks the loader again. Online heroes (ladders, market, leagues, the game's anti-cheat) are
// never touched, and no game file is changed: everything is applied in memory.
//
// Threads: OnTick runs on the game thread and is the only place that touches game memory.
// The panel (DrawTab) runs on another thread and only reads a snapshot copied in OnTick.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include "../sdk/dml_plugin.h"
#include "bo_tables.h"
#include "bo_tunes.h"
#include "common.h"
#include "i18n.h"
#include "imgui.h"
#include "ue.h"

namespace {

const DmlHost* g_host = nullptr;
HMODULE g_self = nullptr;
bool g_enabled = false;

// ---------------------------------------------------------------------------
// Settings (BrokenOathPlus.ini next to the DLL). Written by the panel thread, read by the
// game thread: plain floats, a torn read is impossible for aligned 4-byte values.
// ---------------------------------------------------------------------------
struct Settings {
    float xpMult = 1.f, goldMult = 1.f, moveMult = 1.f, camMult = 1.f;
    float gemXp = 1.f, lootQty = 1.f, lootRarity = 1.f, dodgeCd = 1.f, matsMult = 1.f;
    float freeRefresh = 0.f, rupture = 1.f;
    float density = 1.f, monLife = 1.f, monDamage = 1.f, orbMagnet = 1.f, gemDrops = 1.f, wagonPrice = 1.f;
    float keepSigils = 0.f, noDeathXp = 0.f;
    // v0.6
    float forgePotential = 0.f, currencies = 1.f, runeDrops = 1.f, runeCost = 1.f, lifeRegen = 0.f, manaRegen = 1.f;
    float esRecharge = 1.f, leech = 1.f, resistPenalty = 1.f, resistCap = 0.f, manaCost = 1.f, manaOnHit = 1.f;
    float primal = 1.f, pity = 1.f, shake = 1.f, hitStop = 1.f, enrage = 1.f, noEnrage = 0.f, windUp = 1.f;
    float noDeathless = 0.f, gemReq = 1.f, sigilDrops = 1.f, cooldown = 1.f, channelMove = 1.f;
    float gemsOffBar = 0.f, noXpPenalty = 0.f, freeRespec = 0.f, noSlowMo = 0.f;  // toggles (0/1)
    // v0.7
    float rivenstone = 1.f, spinArea = 0.f, dragonPoints = 0.f, atlasPoints = 0.f, rivenAmount = 1.f, coreEmber = 1.f, skillArea = 1.f, critChance = 1.f;
    // v0.7.5
    float castSpeed = 1.f, skillSpeed = 1.f;
} g_cfg;
std::atomic<bool> g_dirty{false};  // set by the panel thread, saved by the game thread

struct SettingDef {
    const wchar_t* key;
    float* value;
    float lo, hi, def;
};
SettingDef g_defs[] = {
    {L"XpMult", &g_cfg.xpMult, 1.f, 10.f, 1.f},
    {L"GoldMult", &g_cfg.goldMult, 1.f, 100.f, 1.f},
    {L"MoveMult", &g_cfg.moveMult, 1.f, 3.f, 1.f},
    {L"CastSpeed", &g_cfg.castSpeed, 1.f, 50.f, 1.f},
    {L"SkillSpeed", &g_cfg.skillSpeed, 1.f, 10.f, 1.f},
    {L"GemXpMult", &g_cfg.gemXp, 1.f, 10.f, 1.f},
    {L"MaterialsMult", &g_cfg.matsMult, 1.f, 100.f, 1.f},
    {L"CoreEmberMult", &g_cfg.coreEmber, 1.f, 100.f, 1.f},
    {L"GemsOffBar", &g_cfg.gemsOffBar, 0.f, 1.f, 0.f},
    {L"NoXpPenalty", &g_cfg.noXpPenalty, 0.f, 1.f, 0.f},
    {L"LootQuantity", &g_cfg.lootQty, 1.f, 5.f, 1.f},
    {L"LootRarity", &g_cfg.lootRarity, 1.f, 100.f, 1.f},
    {L"DodgeCooldown", &g_cfg.dodgeCd, 0.25f, 1.f, 1.f},
    {L"FreeRespec", &g_cfg.freeRespec, 0.f, 1.f, 0.f},
    {L"NoSlowMotion", &g_cfg.noSlowMo, 0.f, 1.f, 0.f},
    {L"FreeWagonRefresh", &g_cfg.freeRefresh, 0.f, 1.f, 0.f},
    {L"RuptureProgress", &g_cfg.rupture, 1.f, 5.f, 1.f},
    {L"MonsterDensity", &g_cfg.density, 0.5f, 2.f, 1.f},
    {L"MonsterLife", &g_cfg.monLife, 0.25f, 5.f, 1.f},
    {L"MonsterDamage", &g_cfg.monDamage, 0.25f, 3.f, 1.f},
    {L"OrbMagnet", &g_cfg.orbMagnet, 1.f, 100.f, 1.f},
    {L"CritChance", &g_cfg.critChance, 1.f, 20.f, 1.f},
    {L"GemDrops", &g_cfg.gemDrops, 1.f, 5.f, 1.f},
    {L"WagonPrices", &g_cfg.wagonPrice, 0.1f, 1.f, 1.f},
    {L"KeepSigils", &g_cfg.keepSigils, 0.f, 1.f, 0.f},
    {L"NoDeathXpLoss", &g_cfg.noDeathXp, 0.f, 1.f, 0.f},
    {L"UnlimitedForgePotential", &g_cfg.forgePotential, 0.f, 1.f, 0.f},
    {L"EndgameCurrencies", &g_cfg.currencies, 1.f, 100.f, 1.f},
    {L"RuneDrops", &g_cfg.runeDrops, 1.f, 5.f, 1.f},
    {L"RuneCraftCost", &g_cfg.runeCost, 0.f, 1.f, 1.f},
    {L"LifeRegenPct", &g_cfg.lifeRegen, 0.f, 5.f, 0.f},
    {L"ManaRegen", &g_cfg.manaRegen, 1.f, 5.f, 1.f},
    {L"EnergyShieldRecharge", &g_cfg.esRecharge, 1.f, 3.f, 1.f},
    {L"Leech", &g_cfg.leech, 1.f, 3.f, 1.f},
    {L"ResistPenalty", &g_cfg.resistPenalty, 0.f, 1.f, 1.f},
    {L"ResistCapBonus", &g_cfg.resistCap, 0.f, 15.f, 0.f},
    {L"ManaCost", &g_cfg.manaCost, 0.25f, 1.f, 1.f},
    {L"ManaOnHit", &g_cfg.manaOnHit, 1.f, 5.f, 1.f},
    {L"PrimalChance", &g_cfg.primal, 1.f, 10.f, 1.f},
    {L"PityTimers", &g_cfg.pity, 0.25f, 1.f, 1.f},
    {L"ScreenShake", &g_cfg.shake, 0.f, 1.f, 1.f},
    {L"HitStop", &g_cfg.hitStop, 0.f, 1.f, 1.f},
    {L"BossEnrageTimer", &g_cfg.enrage, 1.f, 3.f, 1.f},
    {L"NoBossEnrage", &g_cfg.noEnrage, 0.f, 1.f, 0.f},
    {L"BossWindUp", &g_cfg.windUp, 0.7f, 1.5f, 1.f},
    {L"NoDeathlessRequirement", &g_cfg.noDeathless, 0.f, 1.f, 0.f},
    {L"GemRequirements", &g_cfg.gemReq, 0.f, 1.f, 1.f},
    {L"SigilDrops", &g_cfg.sigilDrops, 1.f, 5.f, 1.f},
    {L"SkillCooldowns", &g_cfg.cooldown, 0.25f, 1.f, 1.f},
    {L"SkillArea", &g_cfg.skillArea, 1.f, 20.f, 1.f},
    {L"ChannelMoveSpeed", &g_cfg.channelMove, 1.f, 1.75f, 1.f},
    {L"RivenstoneChance", &g_cfg.rivenstone, 1.f, 1000.f, 1.f},
    {L"UncappedSpinArea", &g_cfg.spinArea, 0.f, 1.f, 0.f},
    {L"DragonlingPoints", &g_cfg.dragonPoints, 0.f, 60.f, 0.f},
    {L"AtlasPoints", &g_cfg.atlasPoints, 0.f, 170.f, 0.f},
    {L"RivenstoneAmount", &g_cfg.rivenAmount, 1.f, 20.f, 1.f},
};

std::wstring IniPath() { return ModDir() + L"BrokenOathPlus.ini"; }

void LoadSettings() {
    for (auto& d : g_defs) {
        wchar_t buf[64], def[32];
        swprintf_s(def, L"%.2f", d.def);
        GetPrivateProfileStringW(L"Plus", d.key, def, buf, 64, IniPath().c_str());
        float v = (float)_wtof(buf);
        *d.value = std::isfinite(v) ? std::clamp(v, d.lo, d.hi) : d.def;
    }
}

void SaveSettings() {
    if (!g_dirty) return;
    g_dirty = false;
    for (auto& d : g_defs) {
        wchar_t buf[64];
        swprintf_s(buf, L"%.2f", *d.value);
        WritePrivateProfileStringW(L"Plus", d.key, buf, IniPath().c_str());
    }
}

// ---------------------------------------------------------------------------
// Reflection lookups (cached; resolved on the game thread)
// ---------------------------------------------------------------------------
struct Layout {
    bool ok = false;
    int summary = -1, xp = -1, gold = -1;
    int id = -1, name = -1, level = -1, league = -1;
    void* stashSaveClass = nullptr;
    int walletGold = -1, stashLeague = -1;
    int wagonRefresh = -1;  // record.RiftMap.WagonRefresh113 (refreshes bought), -1 if missing
    int wagonRun = -1;      // record.RiftMap.WagonRefreshRun113 (the run that count belongs to)
} g_lay;

int Off(void* strct, const char* name) {
    auto p = strct ? ue::FindProperty(strct, name) : ue::PropInfo{};
    return p ? p.offset : -1;
}

bool ResolveLayout() {
    if (g_lay.ok) return true;
    void* ss = ue::FindClass("ScriptStruct");
    void* rec = ue::FindObject("BOCharacterRecord", ss);
    void* sum = ue::FindObject("BOCharacterSummary", ss);
    void* stash = ue::FindClass("BOStashSave");
    if (!rec || !sum || !stash) return false;
    Layout L;
    L.summary = Off(rec, "Summary"), L.xp = Off(rec, "Experience"), L.gold = Off(rec, "gold");
    L.id = Off(sum, "ID"), L.name = Off(sum, "Name"), L.level = Off(sum, "Level"), L.league = Off(sum, "League");
    L.stashSaveClass = stash, L.walletGold = Off(stash, "WalletGold"), L.stashLeague = Off(stash, "League");
    if (L.summary < 0 || L.xp < 0 || L.gold < 0 || L.id < 0 || L.name < 0 || L.level < 0 || L.league < 0 ||
        L.walletGold < 0 || L.stashLeague < 0)
        return false;
    {
        void* rm = ue::FindObject("BORiftMapState", ss);
        int mapOff = Off(rec, "RiftMap"), cnt = Off(rm, "WagonRefresh113");
        int run = Off(rm, "WagonRefreshRun113");
        if (mapOff >= 0 && cnt >= 0) L.wagonRefresh = mapOff + cnt;
        if (mapOff >= 0 && run >= 0) L.wagonRun = mapOff + run;
    }
    L.ok = true;
    g_lay = L;
    return true;
}

// object property of `o` by name, cached per class
void* ObjProp(void* o, const char* name) {
    if (!o) return nullptr;
    auto p = ue::FindProperty(ue::ClassOf(o), name);
    void* v = nullptr;
    if (!p || !Read((uint8_t*)o + p.offset, v) || !LooksLikePtr(v)) return nullptr;
    return v;
}

float* FloatProp(void* o, const char* name) {
    if (!o) return nullptr;
    auto p = ue::FindProperty(ue::ClassOf(o), name);
    return p ? reinterpret_cast<float*>((uint8_t*)o + p.offset) : nullptr;
}

// ---------------------------------------------------------------------------
// Snapshot for the panel
// ---------------------------------------------------------------------------
struct Snapshot {
    bool active = false;
    std::string why, hero;
    int level = 0;
    long long xp = 0, xpAdded = 0, wallet = 0, goldAdded = 0, gemAdded = 0, matsAdded = 0, refreshBack = 0;
    int refreshes = 0;
    long long forgeRefilled = 0, currAdded = 0;
    float walk = 0, walkGame = 0, arm = 0, armGame = 0;
    bool castHave = false;
    float castCur = 0, castGame = 0;
    std::string tables;
} g_snap;
std::mutex g_snapMutex;

// ---------------------------------------------------------------------------
// Experience: every gain the game makes is topped up by (multiplier - 1).
// ---------------------------------------------------------------------------
struct Topup {
    uint8_t owner[16] = {};
    int64_t last = -1;
    double carry = 0;
    long long added = 0;
    // Returns the (possibly topped-up) value; `apply` false only tracks.
    int64_t Step(const uint8_t* id, int64_t now, double mult, bool apply) {
        if (memcmp(id, owner, 16) != 0) {  // another hero / wallet: start over
            memcpy(owner, id, 16);
            last = now;
            carry = 0;
            added = 0;
            return now;
        }
        if (last < 0 || now <= last || now - last > (1ll << 34)) {  // spent, reset, or a load
            last = now;
            return now;
        }
        int64_t gain = now - last;
        if (apply && mult > 1.0001) {
            carry += (double)gain * (mult - 1.0);
            int64_t extra = (int64_t)std::floor(carry);
            carry -= (double)extra;
            now += extra;
            added += extra;
        }
        last = now;
        return now;
    }
} g_xp, g_gold;

// ---------------------------------------------------------------------------
// Free wagon refresh: the Settler Wagon counts paid refreshes in record.RiftMap.WagonRefresh113.
// When that counter goes up, the gold the wallet lost in the same moment (or within a second,
// in case the two land in different frames) is given back. Purchases are not touched.
// ---------------------------------------------------------------------------
struct RefreshRefund {
    uint8_t owner[16] = {};
    int32_t lastCount = -1, lastRun = -1;
    DWORD windowEnd = 0;   // a refresh happened: refund the next drop until then
    long long refunded = 0;
    int count = 0;
    // `before` = wallet now, `last` = wallet last tick; returns the gold to give back
    // The count restarts with every rupture: the first refresh of a new run writes the new run
    // number and count 1, so a run change with a count above 0 is a refresh too.
    int64_t Step(const uint8_t* id, int32_t run, int32_t cnt, int64_t before, int64_t last, bool on) {
        if (memcmp(id, owner, 16) != 0) {
            memcpy(owner, id, 16);
            lastCount = cnt;
            lastRun = run;
            windowEnd = 0;
            return 0;
        }
        bool bumped = lastCount >= 0 && ((run == lastRun && cnt > lastCount && cnt - lastCount < 5) ||
                                         (run != lastRun && cnt > 0 && cnt < 5));
        lastCount = cnt;
        lastRun = run;
        if (!on) {
            windowEnd = 0;
            return 0;
        }
        if (bumped) windowEnd = GetTickCount() + 1000;
        if (windowEnd && last >= 0 && before < last) {
            windowEnd = 0;
            int64_t back = last - before;
            refunded += back;
            ++count;
            return back;
        }
        if (windowEnd && GetTickCount() > windowEnd) windowEnd = 0;
        return 0;
    }
} g_refresh;

// ---------------------------------------------------------------------------
// Map top-ups: every gain of a value in a TMap<Name|String, number> is topped up by
// (multiplier - 1), like hero experience. Used for gem experience (BOCharacterRecord.GemXp)
// and crafting materials (BOStashSave.WalletMats). Key/value types and the element layout
// come from the map property's reflection.
// ---------------------------------------------------------------------------
double ReadNum(uint8_t* a, const std::string& t) {
    if (t == "IntProperty") return *reinterpret_cast<int32_t*>(a);
    if (t == "Int64Property") return (double)*reinterpret_cast<int64_t*>(a);
    if (t == "FloatProperty") return *reinterpret_cast<float*>(a);
    return *reinterpret_cast<double*>(a);
}
void WriteNum(uint8_t* a, const std::string& t, double v) {
    if (t == "IntProperty") *reinterpret_cast<int32_t*>(a) = (int32_t)v;
    else if (t == "Int64Property") *reinterpret_cast<int64_t*>(a) = (int64_t)v;
    else if (t == "FloatProperty") *reinterpret_cast<float*>(a) = (float)v;
    else *reinterpret_cast<double*>(a) = v;
}

struct MapTopup {
    const char* what;  // for the log
    bool tried = false, ok = false;
    int off = -1, valOff = 0, stride = 0;
    bool strKey = false;
    std::string valType;
    uint8_t owner[16] = {};
    std::unordered_map<std::string, double> last, carry;
    long long added = 0;
    bool primed = false;  // the map was read once for this owner: a key that appears later starts at 0
    bool newFromZero = false;  // (materials only: a gem or item key may arrive with a value)
    // a key with its own multiplier instead of the map's (e.g. "rivenstone" in the materials)
    const char* specialKey = nullptr;
    double specialMult = 1.0;
    double emberMult = 0.0;  // materials only: keys with both "core" and "ember" in the name

    explicit MapTopup(const char* w) : what(w) {}

    bool Resolve(void* strct, const char* prop) {
        if (tried) return ok;
        tried = true;
        auto p = strct ? ue::FindProperty(strct, prop) : ue::PropInfo{};
        if (!p || p.type != "MapProperty") return false;
        void* key = ue::PropertySlot(p.field, 0);
        void* val = ue::PropertySlot(p.field, 1);
        if (!key || !val) return false;
        auto ki = ue::DescribeProperty(key), vi = ue::DescribeProperty(val);
        if ((ki.type != "NameProperty" && ki.type != "StrProperty") ||
            (vi.type != "IntProperty" && vi.type != "FloatProperty" && vi.type != "Int64Property" && vi.type != "DoubleProperty")) {
            Log("%s: unexpected map types %s -> %s", what, ki.type.c_str(), vi.type.c_str());
            return false;
        }
        ue::SetLayout L = ue::MapLayout(key, val);
        if (L.stride <= 8 || L.valOff <= 0) return false;
        off = p.offset, valOff = L.valOff, stride = L.stride, strKey = ki.type == "StrProperty";
        valType = vi.type;
        ok = true;
        Log("%s: map at +0x%X, key %s, value %s at +%d, stride %d", what, off, ki.type.c_str(), vi.type.c_str(), valOff, stride);
        return true;
    }

    std::string Key(uint8_t* e) const {
        if (!strKey) return ue::NameFromFName(e);
        struct {
            const wchar_t* data;
            int32_t num, max;
        } s{};
        if (!Read(e, s) || !LooksLikePtr(s.data) || s.num <= 0 || s.num > 256) return std::string();
        std::wstring w(s.num, L'\0');
        if (!SafeRead(s.data, &w[0], sizeof(wchar_t) * s.num)) return std::string();
        return std::string(reinterpret_cast<const char*>(w.data()), w.size() * sizeof(wchar_t));
    }

    // `base` holds the map at `off`; `id` identifies its owner (hero / league)
    void Tick(uint8_t* base, const uint8_t* id, double mult) {
        if (!ok) return;
        if (memcmp(id, owner, 16) != 0) {
            memcpy(owner, id, 16);
            last.clear();
            carry.clear();
            added = 0;
            primed = false;
        }
        struct Ctx {
            MapTopup* self;
            double mult;
        } ctx{this, mult};
        ue::ForEachSparseElement(
            base + off, stride,
            [](uint8_t* e, void* u) {
                auto* c = static_cast<Ctx*>(u);
                MapTopup& m = *c->self;
                std::string key = m.Key(e);
                if (key.empty() || key.rfind("atlas:", 0) == 0) return;  // Riven Atlas counters, not loot
                uint8_t* va = e + m.valOff;
                double now = ReadNum(va, m.valType);
                auto it = m.last.find(key);
                double mult = (m.specialKey && key == m.specialKey) ? m.specialMult : c->mult;
                if (m.emberMult > 1.0001) {
                    std::string lk = key;
                    for (char& ch : lk)
                        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
                    if (lk.find("core") != std::string::npos && lk.find("ember") != std::string::npos) mult = m.emberMult;
                }
                double before = it != m.last.end() ? it->second : (m.primed && m.newFromZero ? 0.0 : now);
                if (now > before && mult > 1.0001) {
                    double& cr = m.carry[key];
                    cr += (now - before) * (mult - 1.0);
                    bool integer = m.valType == "IntProperty" || m.valType == "Int64Property";
                    double extra = integer ? std::floor(cr) : cr;
                    cr -= extra;
                    if (extra > 0) {
                        now += extra;
                        WriteNum(va, m.valType, now);
                        m.added += (long long)extra;
                    }
                }
                m.last[key] = now;
            },
            &ctx);
        primed = true;
    }
};
MapTopup g_gemTrack("gem xp"), g_mats("materials");

// ---------------------------------------------------------------------------
// Riven Atlas points. The league wallet keeps the account's best "atlas:rl" (Rupture Level),
// "atlas:lord" (Lord tier level) and "atlas:tier" (Riven Tier); the Atlas counts
//   1 per 5 Rupture Levels from 80 to 200 + 2 per Lord tier (80, 130, 180 ...) + Riven Tiers
// from the better of the hero's own and these values. Raising "atlas:lord" gives the Atlas at
// least the points asked for. It is the account's progress: it stays.
// ---------------------------------------------------------------------------

// Points options write lasting progress, so a value counts only after it has stayed the same
// for 2 seconds: dragging a slider past 60 on the way to 20 must not leave 60 behind.
struct Settled {
    float seen = -1.f;
    DWORD since = 0;
    int Value(float v) {
        DWORD now = GetTickCount();
        if (v != seen) seen = v, since = now;
        return now - since >= 2000 ? (int)(v + 0.5f) : 0;
    }
};
Settled g_dragonSettle, g_atlasSettle;
int g_atlasLogged = -1;

int AtlasRlPoints(int rl) { return rl < 80 ? 0 : (std::min(rl, 200) - 80) / 5 + 1; }
int AtlasLordPoints(int lord) { return lord < 80 ? 0 : ((lord - 80) / 50 + 1) * 2; }

void TickAtlas(uint8_t* stash) {
    int want = g_atlasSettle.Value(g_cfg.atlasPoints);
    if (want <= 0 || !g_mats.ok || g_mats.valType != "IntProperty") return;
    struct Found {
        int32_t* rl = nullptr;
        int32_t* lord = nullptr;
    } f;
    ue::ForEachSparseElement(
        stash + g_mats.off, g_mats.stride,
        [](uint8_t* e, void* u) {
            auto* f = static_cast<Found*>(u);
            std::string k = g_mats.Key(e);
            if (k == "atlas:rl") f->rl = reinterpret_cast<int32_t*>(e + g_mats.valOff);
            if (k == "atlas:lord") f->lord = reinterpret_cast<int32_t*>(e + g_mats.valOff);
        },
        &f);
    int32_t rl = 0, lord = 0;
    if (f.rl && !Read(f.rl, rl)) return;
    if (f.lord && !Read(f.lord, lord)) return;
    if (rl < 0 || rl > 100000 || lord < 0 || lord > 1000000) return;
    int have = AtlasRlPoints(rl) + AtlasLordPoints(lord);
    if (have >= want) return;
    int32_t* at = nullptr;
    int32_t v = 0;
    if (f.lord) {  // Lord tiers: 2 points each
        int tiers = (want - AtlasRlPoints(rl) + 1) / 2;
        at = f.lord, v = 80 + 50 * (tiers - 1);
        if (v <= lord) return;
    } else if (f.rl && rl < 200) {  // no Lord broken yet: Rupture Levels up to 200 (25 points)
        at = f.rl, v = std::min(200, 80 + 5 * (want - 1));
        if (v <= rl) return;
    }
    if (at && SafeWrite(at, &v, sizeof(v)) && g_atlasLogged != want) {
        g_atlasLogged = want;
        Log("atlas: points %d -> at least %d (%s %d)", have, want, at == f.lord ? "atlas:lord" : "atlas:rl", v);
    }
}

// ---------------------------------------------------------------------------
// Forge Potential: an item's Potential left is its maximum minus BOItemInstance.ForgeSpent.
// With the option on, ForgeSpent goes back to 0 on the hero's items (bag and equipped, in the
// record) and on the offline league's stash, so every item keeps its full Potential. The
// item's mods, rerolls and craft count stay as they are.
// ---------------------------------------------------------------------------
struct ForgeLayout {
    bool tried = false, ok = false;
    int recItems = -1, itemSize = 0, spent = -1, tabs = -1, tabSize = 0, tabItems = -1;
} g_forge;
long long g_forgeRefilled = 0;

bool ResolveForge() {
    if (g_forge.tried) return g_forge.ok;
    g_forge.tried = true;
    void* ss = ue::FindClass("ScriptStruct");
    void* rec = ue::FindObject("BOCharacterRecord", ss);
    void* item = ue::FindObject("BOItemInstance", ss);
    void* tab = ue::FindObject("BOStashTab", ss);
    if (!rec || !item || !tab) return false;
    g_forge.recItems = Off(rec, "Items"), g_forge.itemSize = ue::StructSize(item), g_forge.spent = Off(item, "ForgeSpent");
    g_forge.tabs = Off(g_lay.stashSaveClass, "Tabs"), g_forge.tabSize = ue::StructSize(tab), g_forge.tabItems = Off(tab, "Items");
    g_forge.ok = g_forge.recItems >= 0 && g_forge.itemSize > 0 && g_forge.spent >= 0 && g_forge.tabs >= 0 && g_forge.tabSize > 0 &&
                 g_forge.tabItems >= 0;
    Log("forge potential: %s (item %d bytes, ForgeSpent +0x%X)", g_forge.ok ? "ready" : "fields missing", g_forge.itemSize, g_forge.spent);
    return g_forge.ok;
}

struct RawArr {
    uint8_t* data;
    int32_t num, max;
};

void RefillItems(uint8_t* arrAddr) {
    RawArr a{};
    if (!Read(arrAddr, a) || a.num <= 0 || a.num > 5000 || !LooksLikePtr(a.data)) return;
    for (int i = 0; i < a.num; ++i) {
        int32_t* sp = reinterpret_cast<int32_t*>(a.data + (size_t)i * g_forge.itemSize + g_forge.spent);
        int32_t v = 0;
        if (Read(sp, v) && v > 0 && v < 100000) {
            *sp = 0;
            g_forgeRefilled += v;
        }
    }
}

void TickForge(uint8_t* rec, void* stash) {
    if (g_cfg.forgePotential < 0.5f || !ResolveForge()) return;
    RefillItems(rec + g_forge.recItems);
    if (!stash) return;
    RawArr tabs{};
    if (!Read((uint8_t*)stash + g_forge.tabs, tabs) || tabs.num <= 0 || tabs.num > 64 || !LooksLikePtr(tabs.data)) return;
    for (int t = 0; t < tabs.num; ++t) RefillItems(tabs.data + (size_t)t * g_forge.tabSize + g_forge.tabItems);
}

// ---------------------------------------------------------------------------
// Dragonling points. Ascension 2.0 counts the points a Dragonling has earned as
//   max(record.DragonlingKept112, Dragon Ruptures at or below the hero's best Rupture Level + ...)
// (DragonlingKept112 keeps what a hero earned before 2.0). Raising that floor gives the
// Dragonling at least that many points; it is saved with the hero like any other progress.
// ---------------------------------------------------------------------------
int g_keptOff = -2, g_ptsOff = -2;  // -2 not resolved, -1 missing
int g_dragonLogged = -1;

void TickDragonling(uint8_t* rec) {
    int want = g_dragonSettle.Value(g_cfg.dragonPoints);
    if (want <= 0) return;
    if (g_keptOff == -2) {
        void* rs = ue::FindObject("BOCharacterRecord", ue::FindClass("ScriptStruct"));
        auto pi = rs ? ue::FindProperty(rs, "DragonlingKept112") : ue::PropInfo{};
        g_keptOff = (pi && pi.type == "IntProperty") ? pi.offset : -1;
        Log("dragonling: %s", g_keptOff >= 0 ? "points floor found" : "DragonlingKept112 not found");
    }
    if (g_ptsOff == -2) {  // since the 1.21 update the record also keeps the points itself
        void* rs = ue::FindObject("BOCharacterRecord", ue::FindClass("ScriptStruct"));
        auto pi = rs ? ue::FindProperty(rs, "DragonlingPoints") : ue::PropInfo{};
        g_ptsOff = (pi && pi.type == "IntProperty") ? pi.offset : -1;
        Log("dragonling: DragonlingPoints %s (+0x%X), floor +0x%X", g_ptsOff >= 0 ? "found" : "missing", g_ptsOff, g_keptOff);
    }
    if (g_ptsOff >= 0) {
        int32_t pc = 0;
        if (Read(rec + g_ptsOff, pc) && pc >= 0 && pc < want) {
            int32_t v = want;
            if (SafeWrite(rec + g_ptsOff, &v, sizeof(v))) Log("dragonling: DragonlingPoints %d -> %d", pc, want);
        }
    }
    if (g_keptOff < 0) return;
    int32_t cur = 0;
    if (!Read(rec + g_keptOff, cur) || cur < 0 || cur > 1000 || cur >= want) return;
    int32_t v = want;
    if (SafeWrite(rec + g_keptOff, &v, sizeof(v)) && g_dragonLogged != want) {
        g_dragonLogged = want;
        Log("dragonling: points raised from %d to %d", cur, want);
    }
}

// ---------------------------------------------------------------------------
// Endgame currencies in record.RiftMap: Core and Robo sigils (counts), Pinnacle fragments,
// red shards and the sigil pouch (maps). Every gain is topped up by (multiplier - 1).
// ---------------------------------------------------------------------------
MapTopup g_pinFrags("pinnacle fragments"), g_redShards("red shards"), g_pouch("sigil pouch");
struct CountTopup {
    Topup t;
    int off = -1;
} g_coreSig, g_roboSig;
int g_riftMapOff = -1;
void* g_riftMapStruct = nullptr;
long long g_currAdded = 0;

void TickCurrencies(uint8_t* rec, const uint8_t* id, double mult) {
    if (g_riftMapOff < 0) {
        void* ss = ue::FindClass("ScriptStruct");
        g_riftMapStruct = ue::FindObject("BORiftMapState", ss);
        g_riftMapOff = Off(ue::FindObject("BOCharacterRecord", ss), "RiftMap");
        if (g_riftMapOff < 0 || !g_riftMapStruct) return;
        g_coreSig.off = Off(g_riftMapStruct, "CoreSigils");
        g_roboSig.off = Off(g_riftMapStruct, "RoboSigils82");
    }
    uint8_t* rm = rec + g_riftMapOff;
    uint8_t tag[16];
    struct {
        MapTopup* m;
        const char* prop;
        uint8_t x;
    } maps[] = {{&g_pinFrags, "PinFrags91", 0x31}, {&g_redShards, "RedShards251", 0x32}, {&g_pouch, "Pouch", 0x33}};
    for (auto& e : maps) {
        memcpy(tag, id, 16);
        tag[14] ^= e.x;
        if (e.m->Resolve(g_riftMapStruct, e.prop)) e.m->Tick(rm, tag, mult);
    }
    for (CountTopup* c : {&g_coreSig, &g_roboSig}) {
        if (c->off < 0) continue;
        memcpy(tag, id, 16);
        tag[13] ^= (uint8_t)(c == &g_coreSig ? 0x41 : 0x42);
        int32_t* p = reinterpret_cast<int32_t*>(rm + c->off);
        int32_t now = 0;
        if (!Read(p, now) || now < 0 || now > 100000) continue;
        long long before = c->t.added;
        int64_t v = c->t.Step(tag, now, mult, true);
        if (v != now) *p = (int32_t)v;
        g_currAdded += c->t.added - before;
    }
}

void TickGemXp(uint8_t* rec, const uint8_t* id, double mult) {
    if (!g_gemTrack.Resolve(ue::FindObject("BOCharacterRecord", ue::FindClass("ScriptStruct")), "GemXp")) return;
    g_gemTrack.Tick(rec, id, mult);
}

// ---------------------------------------------------------------------------
// Gold: the offline league's shared wallet (BOStashSave.WalletGold of the hero's league).
// ---------------------------------------------------------------------------
void* g_stash = nullptr;
int g_stashIdx = -1;

void* FindWallet(uint8_t* rec) {
    std::string league = ue::NameFromFName(rec + g_lay.summary + g_lay.league);
    if (league.empty() || league == "None") return nullptr;
    if (ue::IsLive(g_stash, g_stashIdx) && ue::NameFromFName((uint8_t*)g_stash + g_lay.stashLeague) == league)
        return g_stash;
    static DWORD lastScan = 0;
    if (GetTickCount() - lastScan < 2000) return nullptr;
    lastScan = GetTickCount();
    g_stash = nullptr;
    int n = ue::NumObjects();
    for (int i = 0; i < n; ++i) {
        void* o = ue::ObjectAt(i);
        if (!o || ue::IsCDO(o) || !ue::IsA(o, g_lay.stashSaveClass)) continue;
        if (ue::NameFromFName((uint8_t*)o + g_lay.stashLeague) != league) continue;
        g_stash = o;
        g_stashIdx = i;
        break;
    }
    return g_stash;
}

// ---------------------------------------------------------------------------
// Movement speed and camera distance. The game sets these values itself (slows, channels,
// dodge rolls, dashes, camera moves); the mod only scales the game's normal value and leaves
// any other value alone, and gives the normal value back when switched off.
// ---------------------------------------------------------------------------
struct Scaled {
    float game = 0;     // the game's normal value as last seen
    float applied = 0;  // what we wrote (0 = nothing)
    void Tick(float* v, float normal, float mult, bool on) {
        if (!v) return;
        if (on && mult != 1.f) {
            float want = normal * mult;
            // our own value, or the game's normal value: (re)apply. Anything else is the
            // game doing something special (a slow, a dash): leave it.
            if (std::fabs(*v - applied) < 0.5f || std::fabs(*v - normal) < 0.5f) *v = want;
            applied = want;
        } else if (applied != 0) {
            if (std::fabs(*v - applied) < 0.5f) *v = normal;
            applied = 0;
        }
        game = normal;
    }
} g_move, g_cam;

// Probe: where does the game keep the hero's crit chance? Logs every float of the pawn, its
// Combat component and its attribute set that equals CritChance (or CritChance / 100).
void ProbeCrit(void* pawn) {
    static void* last = nullptr;
    if (!pawn || pawn == last || !g_host || !g_host->GetAttribute) return;
    float base = 0, cur = 0;
    if (!g_host->GetAttribute("CritChance", &base, &cur) || !std::isfinite(cur) || cur <= 0.f) return;
    last = pawn;
    Log("crit probe: CritChance attribute base %.3f cur %.3f", base, cur);
    struct Reg { const char* name; uint8_t* p; int n; } regs[] = {
        {"pawn", (uint8_t*)pawn, 0x2188},
        {"combat", (uint8_t*)ObjProp(pawn, "Combat"), 0x308},
        {"attrs", (uint8_t*)ObjProp(pawn, "Attributes"), 0x150},
    };
    for (const Reg& r : regs) {
        if (!r.p) continue;
        int hits = 0;
        for (int o = 0; o + 4 <= r.n && hits < 40; o += 4) {
            float v = 0;
            if (!Read(r.p + o, v) || !std::isfinite(v)) continue;
            if (std::fabs(v - cur) < 0.02f || std::fabs(v - cur / 100.f) < 0.0002f) {
                Log("crit probe: %s +0x%X = %.4f", r.name, o, v);
                ++hits;
            }
        }
    }
}

void TickMove(void* pawn, bool on) {
    ProbeCrit(pawn);
    void* move = ObjProp(pawn, "CharacterMovement");
    float* walk = FloatProp(move, "MaxWalkSpeed");
    float base = 0, cur = 0;
    if (!walk || !g_host->GetAttribute("MoveSpeed", &base, &cur) || cur <= 1.f) return;
    g_move.Tick(walk, cur, g_cfg.moveMult, on);
}

void TickCamera(void* pawn, bool on) {
    void* boom = ObjProp(pawn, "CameraBoom");
    float* arm = FloatProp(boom, "TargetArmLength");
    if (!arm || *arm <= 1.f) return;
    // the game's normal distance: what is there unless it is our own value
    float normal = (g_cam.applied != 0 && std::fabs(*arm - g_cam.applied) < 0.5f) ? g_cam.game : *arm;
    g_cam.Tick(arm, normal, g_cfg.camMult, on);
}

// ---------------------------------------------------------------------------
// Cast speed: multiplies BOAttributeSet.CastSpeed (BaseValue and CurrentValue) by the
// slider factor (1x - 50x), combined with any other mod's multiply factor via ClaimAttribute.
// Remembers the game's own values, reads back after SetAttribute to avoid compounding on
// clamps/recomputes, and restores the original values when switched off.
// ---------------------------------------------------------------------------
struct CastSpeedTracker {
    bool managing = false;
    float origBase = 0.f, origCur = 0.f;
    float appliedBase = 0.f, appliedCur = 0.f;
    float lastMult = 1.f;
    bool have = false;
    float displayCur = 0.f, displayGame = 0.f;
    int logs = 0;

    void Reset() {
        managing = false;
        have = false;
        origBase = origCur = appliedBase = appliedCur = 0.f;
        lastMult = 1.f;
    }

    void Tick(bool on, bool offline) {
        if (!offline) {
            Reset();
            return;
        }
        float base = 0.f, cur = 0.f;
        if (!g_host->GetAttribute("CastSpeed", &base, &cur) || !std::isfinite(base) || !std::isfinite(cur)) {
            have = false;
            return;
        }
        float ext = g_host->GetAttributeFactor ? g_host->GetAttributeFactor("CastSpeed") : 1.f;
        if (!std::isfinite(ext) || ext <= 0.f) ext = 1.f;
        float mult = std::clamp(g_cfg.castSpeed, 1.f, 50.f) * ext;

        bool stillOurs = managing && std::fabs(base - appliedBase) <= 1e-3f && std::fabs(cur - appliedCur) <= 1e-3f;
        if (!stillOurs) {
            origBase = base;
            origCur = cur;
        }

        if (on && std::fabs(mult - 1.f) > 1e-4f) {
            float wantBase = origBase * mult;
            float wantCur = origCur * mult;
            if (!std::isfinite(wantBase) || !std::isfinite(wantCur)) return;
            bool needWrite = !stillOurs || std::fabs(mult - lastMult) > 1e-4f;
            if (needWrite && (std::fabs(base - wantBase) > 1e-4f || std::fabs(cur - wantCur) > 1e-4f)) {
                g_host->SetAttribute("CastSpeed", wantBase, wantCur);
                float afterBase = wantBase, afterCur = wantCur;
                g_host->GetAttribute("CastSpeed", &afterBase, &afterCur);
                appliedBase = afterBase;
                appliedCur = afterCur;
                lastMult = mult;
                managing = true;
                if (logs < 10) {
                    ++logs;
                    if (std::fabs(afterBase - wantBase) > 1e-3f || std::fabs(afterCur - wantCur) > 1e-3f)
                        Log("cast speed: x%.2f base %.3f->%.3f (got %.3f), cur %.3f->%.3f (got %.3f)",
                            mult, origBase, wantBase, afterBase, origCur, wantCur, afterCur);
                    else
                        Log("cast speed: x%.2f base %.3f->%.3f, cur %.3f->%.3f",
                            mult, origBase, wantBase, origCur, wantCur);
                }
                displayCur = afterCur;
            } else {
                managing = true;
                appliedBase = base;
                appliedCur = cur;
                lastMult = mult;
                displayCur = cur;
            }
            displayGame = origCur;
        } else {
            if (managing && stillOurs) {
                g_host->SetAttribute("CastSpeed", origBase, origCur);
                displayCur = origCur;
                displayGame = origCur;
                Log("cast speed: restored base %.3f, cur %.3f", origBase, origCur);
            } else {
                displayCur = cur;
                displayGame = cur;
            }
            managing = false;
            lastMult = 1.f;
        }
        have = true;
    }
} g_cast;

// ---------------------------------------------------------------------------
// Game-thread tick
// ---------------------------------------------------------------------------
std::string HeroName(uint8_t* rec) {
    struct {
        const wchar_t* data;
        int32_t num, max;
    } s{};
    if (!Read(rec + g_lay.summary + g_lay.name, s) || !LooksLikePtr(s.data) || s.num < 1) return "";
    wchar_t buf[65] = {};
    SafeRead(s.data, buf, sizeof(wchar_t) * std::min(64, s.num));
    char out[200] = {};
    WideCharToMultiByte(CP_UTF8, 0, buf, -1, out, sizeof(out), nullptr, nullptr);
    return out;
}

void Tick() {
    Snapshot snap;
    char why[128] = {};
    bool offline = g_host->apiVersion >= 3 && g_host->IsOfflineHero(why, sizeof(why)) != 0;
    uint8_t* rec = offline ? static_cast<uint8_t*>(g_host->GetHeroRecord()) : nullptr;
    void* pawn = offline ? g_host->GetLocalPawn() : nullptr;
    bool on = g_enabled && offline && rec && pawn && ResolveLayout();
    snap.active = on;
    snap.why = offline ? std::string() : (why[0] ? why : "not in the game (menu or loading)");

    if (on) {
        uint8_t id[16];
        SafeRead(rec + g_lay.summary + g_lay.id, id, 16);
        // experience
        int64_t xp = 0;
        if (Read(rec + g_lay.xp, xp)) {
            // dying costs experience (DeathXp98): with the option on, put it back
            if (g_cfg.noDeathXp > 0.5f && memcmp(id, g_xp.owner, 16) == 0 && g_xp.last > xp &&
                g_xp.last - xp < (1ll << 34)) {
                Log("no death XP loss: gave back %lld experience", (long long)(g_xp.last - xp));
                xp = g_xp.last;
                *reinterpret_cast<int64_t*>(rec + g_lay.xp) = xp;
            }
            int64_t v = g_xp.Step(id, xp, g_cfg.xpMult, true);
            if (v != xp) *reinterpret_cast<int64_t*>(rec + g_lay.xp) = v;
            snap.xp = v;
        }
        // gem experience
        TickGemXp(rec, id, g_cfg.gemXp);
        // gold (shared wallet of the hero's offline league; the record keeps a copy)
        if (void* stash = FindWallet(rec)) {
            int64_t* wallet = reinterpret_cast<int64_t*>((uint8_t*)stash + g_lay.walletGold);
            int64_t* copy = reinterpret_cast<int64_t*>(rec + g_lay.gold);
            int64_t before = *wallet;
            if (g_lay.wagonRefresh >= 0) {
                int32_t cnt = ReadOr<int32_t>(rec + g_lay.wagonRefresh, 0);
                int32_t run = g_lay.wagonRun >= 0 ? ReadOr<int32_t>(rec + g_lay.wagonRun, 0) : 0;
                // fallback only when the price rules were not found (then the price is refunded)
                int64_t back = g_refresh.Step(id, run, cnt, before, g_gold.last, g_cfg.freeRefresh > 0.5f && !tunes::Found());
                if (back > 0) {
                    if (*copy == before) *copy = before + back;
                    before += back;
                    *wallet = before;
                    Log("free wagon refresh: gave back %lld gold", (long long)back);
                }
            }
            // gold is multiplied through the pile size (bo_tables), not here: only track
            int64_t v = g_gold.Step(id, before, g_cfg.goldMult, false);
            if (v != before) {
                *wallet = v;
                if (*copy == before) *copy = v;
            }
            snap.wallet = v;
            // crafting materials in the same wallet (ember, rune, oathsteel, ...)
            uint8_t leagueId[16] = {};
            memcpy(leagueId, id, 16);
            leagueId[15] ^= 0x5A;  // a different owner tag than the hero's gem tracker
            if (g_mats.Resolve(g_lay.stashSaveClass, "WalletMats")) {
                g_mats.newFromZero = true;
                g_mats.specialKey = "rivenstone";
                g_mats.specialMult = g_cfg.rivenAmount;
                g_mats.emberMult = g_cfg.coreEmber;
                static bool keysLogged = false;
                if (!keysLogged) {  // the wallet's material names, once, so a setting can target one of them
                    struct C {
                        MapTopup* m;
                        std::string* line;
                    };
                    std::string line;
                    C c{&g_mats, &line};
                    int n = ue::ForEachSparseElement(
                        (uint8_t*)stash + g_mats.off, g_mats.stride,
                        [](uint8_t* e, void* u) {
                            C* c = static_cast<C*>(u);
                            char b[96];
                            snprintf(b, sizeof(b), " %s=%g", c->m->Key(e).c_str(), ReadNum(e + c->m->valOff, c->m->valType));
                            if (c->line->size() < 3000) *c->line += b;
                        },
                        &c);
                    if (n > 0) {
                        keysLogged = true;
                        Log("materials: %d keys:%s", n, line.c_str());
                    }
                }
                g_mats.Tick((uint8_t*)stash, leagueId, g_cfg.matsMult);
                TickAtlas((uint8_t*)stash);
            }
        }
        TickForge(rec, FindWallet(rec));
        TickDragonling(rec);
        TickCurrencies(rec, id, g_cfg.currencies);
        snap.level = ReadOr<int32_t>(rec + g_lay.summary + g_lay.level, 0);
        snap.hero = HeroName(rec);
    }
    TickMove(pawn, on);
    g_cast.Tick(on, offline);
    tables::Factors tf;
    tf.gemXp = g_cfg.gemXp, tf.gemsOffBar = g_cfg.gemsOffBar > 0.5f, tf.noXpPenalty = g_cfg.noXpPenalty > 0.5f;
    tf.lootQty = g_cfg.lootQty, tf.lootRarity = g_cfg.lootRarity, tf.dodgeCd = g_cfg.dodgeCd;
    tf.freeRespec = g_cfg.freeRespec > 0.5f, tf.noSlowMo = g_cfg.noSlowMo > 0.5f;
    tf.rupture = g_cfg.rupture;
    tf.gold = g_cfg.goldMult;
    tf.runeDrops = g_cfg.runeDrops, tf.runeCost = g_cfg.runeCost, tf.lifeRegen = g_cfg.lifeRegen, tf.manaRegen = g_cfg.manaRegen;
    tf.esRecharge = g_cfg.esRecharge, tf.leech = g_cfg.leech, tf.resistPenalty = g_cfg.resistPenalty, tf.resistCap = g_cfg.resistCap;
    tf.manaCost = g_cfg.manaCost, tf.manaOnHit = g_cfg.manaOnHit, tf.primal = g_cfg.primal, tf.pity = g_cfg.pity;
    tf.shake = g_cfg.shake, tf.hitStop = g_cfg.hitStop, tf.enrage = g_cfg.enrage, tf.noEnrage = g_cfg.noEnrage > 0.5f;
    tf.windUp = g_cfg.windUp, tf.noDeathless = g_cfg.noDeathless > 0.5f, tf.gemReq = g_cfg.gemReq;
    tf.sigilDrops = g_cfg.sigilDrops, tf.cooldown = g_cfg.cooldown, tf.channelMove = g_cfg.channelMove, tf.skillArea = g_cfg.skillArea, tf.critChance = g_cfg.critChance, tf.skillSpeed = g_cfg.skillSpeed;
    tf.density = g_cfg.density, tf.monLife = g_cfg.monLife, tf.monDamage = g_cfg.monDamage;
    tf.orbMagnet = g_cfg.orbMagnet, tf.gemDrops = g_cfg.gemDrops, tf.wagonPrice = g_cfg.wagonPrice;
    tf.keepSigils = g_cfg.keepSigils > 0.5f;
    tables::Tick(tf, on);
    tunes::Tick(on && g_cfg.freeRefresh > 0.5f);
    tunes::TickRivenstone(on ? g_cfg.rivenstone : 1.f);
    tunes::TickSpin(on && g_cfg.spinArea > 0.5f);
    snap.tables = tables::Status();
    // camera distance: off for now - the game eases the arm length from its current value,
    // so scaling TargetArmLength compounds (needs the game's own zoom settings instead)
    TickCamera(pawn, false);
    snap.xpAdded = g_xp.added;
    snap.gemAdded = g_gemTrack.added;
    snap.matsAdded = g_mats.added;
    snap.forgeRefilled = g_forgeRefilled;
    snap.currAdded = g_currAdded + g_pinFrags.added + g_redShards.added + g_pouch.added;
    snap.goldAdded = g_gold.added;
    snap.refreshBack = g_refresh.refunded, snap.refreshes = g_refresh.count;
    if (pawn) {
        if (float* w = FloatProp(ObjProp(pawn, "CharacterMovement"), "MaxWalkSpeed")) snap.walk = *w;
        if (float* a = FloatProp(ObjProp(pawn, "CameraBoom"), "TargetArmLength")) snap.arm = *a;
    }
    snap.walkGame = g_move.game;
    snap.armGame = g_cam.game;
    snap.castHave = g_cast.have;
    snap.castCur = g_cast.displayCur;
    snap.castGame = g_cast.displayGame;
    std::lock_guard<std::mutex> lock(g_snapMutex);
    g_snap = snap;
}

// ---------------------------------------------------------------------------
// UI (panel thread: snapshot only)
// ---------------------------------------------------------------------------
void AddTurkish() {
    const int TR = i18n::TR;
    auto A = [&](const char* en, const char* tr) { i18n::AddTranslation(TR, en, tr); };
    A("Active on offline hero: %s", "Çevrim dışı kahramanda etkin: %s");
    A("Idle: %s", "Beklemede: %s");
    A("Offline heroes only (solo or offline co-op). Online heroes and the game's files are never touched.",
      "Yalnızca çevrim dışı kahramanlar (tek başına ya da çevrim dışı ortak oyun). Çevrim içi kahramanlara ve oyun dosyalarına dokunulmaz.");
    A("Experience", "Deneyim (XP)");
    A("Gold", "Altın");
    A("Movement speed", "Hareket hızı");
    A("Camera distance", "Kamera uzaklığı");
    A("Level %d, experience %lld (mod added %lld)", "Seviye %d, deneyim %lld (modun eklediği %lld)");
    A("Wallet %lld gold (mod added %lld)", "Cüzdan %lld altın (modun eklediği %lld)");
    A("Walk speed %.0f (game %.0f)", "Yürüme hızı %.0f (oyunun değeri %.0f)");
    A("Camera %.0f (game %.0f)", "Kamera %.0f (oyunun değeri %.0f)");
    A("Wallet %lld gold", "Cüzdan %lld altın");
    A("Gold piles in ruptures are bigger; the game counts them itself, so its wallet check stays right.",
      "Rupture'lardaki altın yığınları büyür; oyun bunu kendisi sayar, cüzdan denetimi (mismatch) bozulmaz.");
    A("Gold goes to the offline league's shared wallet, so all offline heroes of that league share it.",
      "Altın, çevrim dışı ligin ortak cüzdanına gider; o ligdeki bütün çevrim dışı kahramanlar onu paylaşır.");
    A("Reset all to x1", "Hepsini x1 yap");
    A("Progress", "Gelişim");
    A("Loot", "Ganimet");
    A("Combat", "Savaş");
    A("Gem experience", "Yetenek taşı (gem) deneyimi");
    A("Gems gain experience off the skill bar too", "Yetenek çubuğunda olmayan taşlar da deneyim kazansın");
    A("No experience penalty for out-levelling monsters", "Canavarlardan yüksek seviyedeyken deneyim cezası olmasın");
    A("Item drops", "Eşya düşme miktarı");
    A("Item rarity (magic, rare, red)", "Eşya nadirliği (büyülü, nadir, kırmızı)");
    A("Dodge cooldown", "Kaçınma (dodge) bekleme süresi");
    A("Lower = shorter cooldown (never under 0.5 s). x0.50 halves the wait.", "Düşük = daha kısa bekleme (en az 0,5 sn). x0.50 beklemeyi yarıya indirir.");
    A("Gem experience added by the mod: %lld", "Modun eklediği taş deneyimi: %lld");
    A("Crafting materials", "Zanaat malzemeleri (Ember, Rune, Oathsteel...)");
    A("Materials added by the mod: %lld", "Modun eklediği malzeme: %lld");
    A("Free passive tree refunds", "Pasif ağaç sıfırlama ücretsiz olsun");
    A("No slow motion on boss kills and big loot", "Boss öldürünce ve büyük ganimette yavaş çekim olmasın");
    A("Rupture and wagon", "Rupture ve Yerleşimci Arabası");
    A("Loot & Craft", "Ganimet & Zanaat");
    A("Hero", "Kahraman");
    A("Enemies", "Düşmanlar");
    A("Endgame", "Oyun sonu");
    A("Effects", "Efektler");
    A("Experience & respec", "Deneyim & sıfırlama");
    A("Gems", "Yetenek taşları");
    A("Drops", "Düşen eşyalar");
    A("Gold & crafting", "Altın & zanaat");
    A("Movement & cooldowns", "Hareket & bekleme süreleri");
    A("Mana", "Mana");
    A("Defence & sustain", "Savunma & yenilenme");
    A("Monsters", "Canavarlar");
    A("Ruptures & atlas", "Rupture'lar & atlas");
    A("Settler Wagon", "Yerleşimci Arabası");
    A("No over-level XP penalty", "Yüksek seviye XP cezası olmasın");
    A("Level gems off the skill bar", "Çubukta olmayan taşlar da gelişsin");
    A("Item rarity", "Eşya nadirliği");
    A("Magic, rare and red items.", "Büyülü, nadir ve kırmızı eşyalar.");
    A("Pity timer delay", "Şanssızlık güvencesi süresi");
    A("Rune, jewel & socket drops", "Rune, jewel & soket düşmesi");
    A("Rune crafting gold cost", "Rune işleme altın maliyeti");
    A("Fuse, unbind and carve. At least 1 gold.", "Birleştirme, sökme ve oyma. En az 1 altın.");
    A("Basic attack mana on hit", "Temel saldırıda vuruş başına mana");
    A("Bonus life regeneration", "Ek can yenilenmesi");
    A("Area resistance penalty", "Bölge direnç cezası");
    A("Offline only", "Yalnızca çevrim dışı");
    A("Level %d  |  Wallet %lld gold  |  Walk %.0f", "Seviye %d  |  Cüzdan %lld altın  |  Yürüme %.0f");
    A("Filter options...", "Seçeneklerde ara...");
    A("Reset all (%d)", "Tümünü sıfırla (%d)");
    A("Reset tab (%d)", "Bu sekmeyi sıfırla (%d)");
    A("No option matches.", "Eşleşen seçenek yok.");
    A("Right-click a value to set it back to its default.", "Bir değere sağ tıklayınca varsayılanına döner.");
    A("Gem attribute requirements", "Taş (gem) özellik şartları");
    A("Lower = gems need less Strength/Dexterity/Intelligence (also other classes' gems).", "Düşük = taşlar daha az Güç/Çeviklik/Zekâ ister (başka sınıfların taşları da).");
    A("Unlimited Forge Potential", "Sınırsız Forge Potential");
    A("Items in your bag, gear and stash keep their full Forge Potential. Stays on the items after you switch it off.", "Çantadaki, üstündeki ve sandıktaki eşyaların Forge Potential'ı hep dolu kalır. Kapatınca eşyalarda öyle kalır.");
    A("Forge Potential given back: %lld", "Geri verilen Forge Potential: %lld");
    A("Rune and jewel drops, sockets", "Rune ve jewel düşmesi, soket şansı");
    A("Rune crafting gold (fuse, unbind, carve)", "Rune işleme altını (birleştirme, sökme, oyma)");
    A("Primal unique chance", "Primal unique şansı");
    A("Dry-spell pity timers", "Kuraklık güvencesi süreleri (pity)");
    A("Lower = the game's guaranteed good drop comes sooner after a dry spell.", "Düşük = uzun süre iyi eşya düşmezse oyunun verdiği garanti daha erken gelir.");
    A("Life regeneration (% of life per second)", "Can yenilenmesi (saniyede canın %'si)");
    A("Mana regeneration", "Mana yenilenmesi");
    A("Mana on hit (basic attacks)", "Vuruşta mana (temel saldırılar)");
    A("Skill mana cost", "Yetenek mana maliyeti");
    A("Skill cooldowns", "Yetenek bekleme süreleri");
    A("Crit chance", "Kritik şansı");
    A("Your hero's base crit chance (attack and spell) x factor. Gear crit is not multiplied.", "Kahramanın temel kritik şansı (saldırı ve büyü) x çarpan. Eşyadan gelen kritik çarpılmaz.");
    A("Skill area of effect", "Yetenek etki alanı (area of effect)");
    A("Every skill's radius x factor (Cyclone, slams, nova, ground effects, minions, totems). Hit area and effect grow together.", "Her yeteneğin yarıçapı x çarpan (Cyclone, vuruşlar, nova, yer etkileri, minion ve totemler). Vuruş alanı ve efekt birlikte büyür.");
    A("Never under a skill's own minimum or 0.25 s. May need a skill swap or new area.", "Yeteneğin kendi alt sınırının ya da 0,25 sn'nin altına inmez. Yeteneği değiştirmek veya yeni bölge gerekebilir.");
    A("Move speed while channelling", "Kanal yeteneklerinde yürüme hızı");
    A("Energy shield recharge", "Enerji kalkanı (ES) dolumu");
    A("Leech rate", "Can/mana çalma (leech) hızı");
    A("Resistance penalty (acts, ruptures)", "Direnç cezası (bölümler, rupture'lar)");
    A("Maximum resistance bonus", "Azami direnç artışı");
    A("Raises both resistance caps, never above 90.", "İki direnç sınırını da yükseltir, 90'ı asla geçmez.");
    A("Screen shake and camera kick", "Ekran sarsıntısı ve kamera tepmesi");
    A("Hit-stop (freeze on hit)", "Vuruş duraksaması (hit-stop)");
    A("Bosses", "Bosslar");
    A("Boss enrage timer", "Boss öfke (enrage) süresi");
    A("Bosses never enrage", "Bosslar hiç öfkelenmesin");
    A("Boss attack wind-up", "Boss saldırı hazırlık süresi");
    A("Above x1 = more time to dodge boss attacks.", "x1 üstü = boss saldırılarından kaçmak için daha çok zaman.");
    A("Sigil drops", "Sigil düşme şansı");
    A("Endgame currencies", "Endgame para birimleri");
    A("Core and Robo sigils, Pinnacle fragments, red shards and the sigil pouch.", "Core ve Robo sigil, Pinnacle parçaları, kırmızı parçalar ve sigil kesesi.");
    A("Currencies added by the mod: %lld", "Modun eklediği para birimi: %lld");
    A("Riven atlas: no deathless clear needed", "Riven Atlas: ölmeden bitirme şartı olmasın");
    A("Rivenstone chance", "Rivenstone düşme şansı");
    A("Rivenstone amount", "Rivenstone miktarı");
    A("Every Rivenstone you get counts this many times (instead of the crafting materials multiplier).",
      "Aldığın her Rivenstone bu kadar sayılır (zanaat malzemesi çarpanı yerine).");
    A("Dragonling points (at least)", "Dragonling puanı (en az)");
    A("Atlas points (at least)", "Atlas puanı (en az)");
    A("0 = off. The game gives 1 point per 5 Rupture Levels from 80 to 200, 2 per Lord tier and some per Riven Tier. Your Riven Atlas gets at least this many (the whole tree takes 163). Saved with the league: they stay after you switch it off.",
      "0 = kapalı. Oyun Rupture Level 80'den 200'e her 5 seviyede 1, her Lord kademesinde 2 ve Riven Tier'larda puan verir. Riven Atlas'ın en az bu kadar puanı olur (bütün ağaç 163 ister). Ligle kaydedilir: kapatınca da puanlar kalır.");
    A("0 = off. The game gives 1 point per Dragon Rupture cleared (15 in all). Your Dragonling gets at least this many in total. Saved with the hero: they stay after you switch it off.",
      "0 = kapalı. Oyun her Dragon Rupture için 1 puan verir (toplam 15). Dragonling'in toplamda en az bu kadar puanı olur. Kahramanla kaydedilir: kapatınca da puanlar kalır.");
    A("Guardians drop Rivenstones from Rupture Level 120: about 1 in 5000 there, 1 in 1000 at 200. Sigil slots and red shards add to it. x1000 = every Guardian from Rupture Level 120 drops one.",
      "Guardian'lar Rupture Level 120'den itibaren Rivenstone düşürür: orada yaklaşık 5000'de 1, 200'de 1000'de 1. Sigil yuvaları ve kırmızı parçalar şansı artırır. x1000 = RL 120'den itibaren her Guardian bir tane düşürür.");
    A("Uncapped spin skill area (Cyclone)", "Dönen yeteneklerde alan sınırı olmasın (Cyclone)");
    A("The game draws spin skills at most x2 their size, however much area of effect you have. On: the effect grows with your full area of effect.",
      "Oyun dönen yetenekleri, alan etkin ne kadar yüksek olursa olsun en fazla x2 boyutta çizer. Açıkken efekt bütün alan etkinle büyür.");
    A("No experience loss on death", "Ölünce deneyim kaybı olmasın");
    A("Gem drops", "Yetenek taşı (gem) düşme şansı");
    A("Monster density", "Canavar yoğunluğu");
    A("More or fewer monsters and packs in new ruptures. Above x1.5 can cost frame rate.", "Yeni rupture'larda daha çok/az canavar ve grup. x1.5 üstü FPS düşürebilir.");
    A("Essence orb pickup radius", "Özüt küresi (essence orb) toplama mesafesi");
    A("Sigils don't shatter when you die", "Ölünce sigiller kırılmasın");
    A("Settler Wagon prices", "Yerleşimci Arabası fiyatları");
    A("Lower = cheaper items (the refresh price drops too).", "Düşük = daha ucuz eşya (yenileme ücreti de düşer).");
    A("Monster life", "Canavar canı");
    A("Monster damage", "Canavar hasarı");
    A("Difficulty: below x1 easier, above x1 harder. New monsters only.", "Zorluk: x1 altı kolay, üstü zor. Yalnızca yeni doğan canavarlar.");
    A("Rupture progress", "Rupture ilerlemesi");
    A("Fewer kills to open the boss. Applies from the next rupture.", "Bossu açmak için daha az öldürme gerekir. Bir sonraki rupture'dan itibaren geçerli.");
    A("Free Settler Wagon refresh", "Yerleşimci Arabası yenilemesi (REFRESH) bedava olsun");
    A("Every refresh costs 1 gold.", "Her yenileme 1 altın tutar.");
    A("Refreshes refunded: %d (%lld gold)", "Geri verilen yenileme: %d (%lld altın)");
    A("Loot and rule changes reach new drops; some apply from the next area.",
      "Ganimet ve kural değişiklikleri yeni düşen eşyalara etki eder; bazıları bir sonraki bölgede başlar.");
    A("Cast speed", "Büyü yapma hızı (Cast speed)");
    A("Skill speed", "Yetenek hızı");
    A("Faster skills: shorter cast time, quicker strikes, hops and channel ticks, faster animations and dashes. Works from the skill table, so it also speeds attack skills.", "Daha hızlı yetenekler: kısa cast süresi, daha hızlı vuruş, sıçrama ve kanal tikleri, hızlı animasyon ve dash. Yetenek tablosundan çalışır, attack skill'leri de hızlandırır.");
    A("Multiplies your hero's current CastSpeed attribute (x1 to x50).",
      "Kahramanının mevcut CastSpeed değerini çarpar (x1 ile x50 arası).");
    A("Cast speed %.2f (game %.2f)", "Büyü hızı %.2f (oyunun değeri %.2f)");
}

void EnsureImGui() {
    if (!g_host || !g_host->imguiContext) return;
    auto* ctx = static_cast<ImGuiContext*>(g_host->imguiContext);
    if (ImGui::GetCurrentContext() == ctx) return;
    ImGui::SetAllocatorFunctions(g_host->imguiAlloc, g_host->imguiFree, g_host->imguiAllocUser);
    ImGui::SetCurrentContext(ctx);
}

void SyncLanguage() {
    if (g_host) i18n::SetLanguage(g_host->GetLanguage());
}

void Slider(const char* label, float* v, float lo, float hi) {
    if (ImGui::SliderFloat(i18n::T(label), v, lo, hi, "x%.2f")) g_dirty = true;
}

void SliderF(const char* label, float* v, float lo, float hi, const char* fmt) {
    if (ImGui::SliderFloat(i18n::T(label), v, lo, hi, fmt)) g_dirty = true;
}

void Toggle(const char* label, float* v) {
    bool b = *v > 0.5f;
    if (ImGui::Checkbox(i18n::T(label), &b)) {
        *v = b ? 1.f : 0.f;
        g_dirty = true;
    }
}

// ---------------------------------------------------------------------------
// Panel: a fixed header (status, search, reset) and six category tabs. Every option is one
// row of a two-column table (label + (?) hint | widget); changed options are tinted and
// counted in their tab's title. A search filters all tabs into one list.
// ---------------------------------------------------------------------------
enum OptKind { kMult, kToggle, kCustom };
struct Opt {
    int tab;
    const char* group;  // sub-heading inside the tab (nullptr = same as before)
    const char* label;
    float* v;
    float lo, hi;
    OptKind kind;
    const char* fmt;   // kCustom only
    const char* hint;  // tooltip (nullptr = none)
};

const char* kTabs[] = {"Progress", "Loot & Craft", "Hero", "Enemies", "Endgame", "Effects"};
const int kTabCount = 6;
std::atomic<int> g_selectSubTab{-1};  // dev command "plus uitab N": select a sub-tab once

const Opt kOpts[] = {
    // Progress
    {0, "Experience & respec", "Experience", &g_cfg.xpMult, 1.f, 10.f, kMult, nullptr, nullptr},
    {0, nullptr, "No over-level XP penalty", &g_cfg.noXpPenalty, 0, 1, kToggle, nullptr,
     "No experience penalty for out-levelling monsters"},
    {0, nullptr, "No experience loss on death", &g_cfg.noDeathXp, 0, 1, kToggle, nullptr, nullptr},
    {0, nullptr, "Free passive tree refunds", &g_cfg.freeRespec, 0, 1, kToggle, nullptr, nullptr},
    {0, "Gems", "Gem experience", &g_cfg.gemXp, 1.f, 10.f, kMult, nullptr, nullptr},
    {0, nullptr, "Level gems off the skill bar", &g_cfg.gemsOffBar, 0, 1, kToggle, nullptr,
     "Gems gain experience off the skill bar too"},
    {0, nullptr, "Gem attribute requirements", &g_cfg.gemReq, 0.f, 1.f, kMult, nullptr,
     "Lower = gems need less Strength/Dexterity/Intelligence (also other classes' gems)."},
    // Loot & Craft
    {1, "Drops", "Item drops", &g_cfg.lootQty, 1.f, 5.f, kMult, nullptr,
     "Loot and rule changes reach new drops; some apply from the next area."},
    {1, nullptr, "Item rarity", &g_cfg.lootRarity, 1.f, 100.f, kMult, nullptr, "Magic, rare and red items; red items and higher rune tiers rise the most."},
    {1, nullptr, "Primal unique chance", &g_cfg.primal, 1.f, 10.f, kMult, nullptr, nullptr},
    {1, nullptr, "Pity timer delay", &g_cfg.pity, 0.25f, 1.f, kMult, nullptr,
     "Lower = the game's guaranteed good drop comes sooner after a dry spell."},
    {1, nullptr, "Gem drops", &g_cfg.gemDrops, 1.f, 5.f, kMult, nullptr, nullptr},
    {1, nullptr, "Rune, jewel & socket drops", &g_cfg.runeDrops, 1.f, 5.f, kMult, nullptr, nullptr},
    {1, "Gold & crafting", "Gold", &g_cfg.goldMult, 1.f, 100.f, kMult, nullptr,
     "Gold piles in ruptures are bigger; the game counts them itself, so its wallet check stays right."},
    {1, nullptr, "Crafting materials", &g_cfg.matsMult, 1.f, 100.f, kMult, nullptr, nullptr},
    {1, nullptr, "Core ember", &g_cfg.coreEmber, 1.f, 100.f, kMult, nullptr,
     "Materials with both core and ember in their name. Above x1 it replaces the crafting materials multiplier for them."},
    {1, nullptr, "Unlimited Forge Potential", &g_cfg.forgePotential, 0, 1, kToggle, nullptr,
     "Items in your bag, gear and stash keep their full Forge Potential. Stays on the items after you switch it off."},
    {1, nullptr, "Rune crafting gold cost", &g_cfg.runeCost, 0.f, 1.f, kMult, nullptr, "Fuse, unbind and carve. At least 1 gold."},
    // Hero
    {2, "Movement & cooldowns", "Movement speed", &g_cfg.moveMult, 1.f, 3.f, kMult, nullptr, nullptr},
    {2, nullptr, "Move speed while channelling", &g_cfg.channelMove, 1.f, 1.75f, kMult, nullptr, nullptr},
    {2, nullptr, "Skill speed", &g_cfg.skillSpeed, 1.f, 10.f, kMult, nullptr,
     "Faster skills: shorter cast time, quicker strikes, hops and channel ticks, faster animations and dashes. Works from the skill table, so it also speeds attack skills."},
    {2, nullptr, "Cast speed", &g_cfg.castSpeed, 1.f, 50.f, kMult, nullptr,
     "Multiplies your hero's current CastSpeed attribute (x1 to x50)."},
    {2, nullptr, "Dodge cooldown", &g_cfg.dodgeCd, 0.25f, 1.f, kMult, nullptr,
     "Lower = shorter cooldown (never under 0.5 s). x0.50 halves the wait."},
    {2, nullptr, "Skill cooldowns", &g_cfg.cooldown, 0.25f, 1.f, kMult, nullptr,
     "Never under a skill's own minimum or 0.25 s. May need a skill swap or new area."},
    {2, nullptr, "Crit chance", &g_cfg.critChance, 1.f, 20.f, kMult, nullptr,
     "Your hero's base crit chance (attack and spell) x factor. Gear crit is not multiplied."},
    {2, nullptr, "Skill area of effect", &g_cfg.skillArea, 1.f, 20.f, kMult, nullptr,
     "Every skill's radius x factor (Cyclone, slams, nova, ground effects, minions, totems). Hit area and effect grow together."},
    {2, nullptr, "Uncapped spin skill area (Cyclone)", &g_cfg.spinArea, 0, 1, kToggle, nullptr,
     "The game draws spin skills at most x2 their size, however much area of effect you have. On: the effect grows with your full area of effect."},
    {2, "Mana", "Skill mana cost", &g_cfg.manaCost, 0.25f, 1.f, kMult, nullptr, nullptr},
    {2, nullptr, "Mana regeneration", &g_cfg.manaRegen, 1.f, 5.f, kMult, nullptr, nullptr},
    {2, nullptr, "Basic attack mana on hit", &g_cfg.manaOnHit, 1.f, 5.f, kMult, nullptr, nullptr},
    {2, "Defence & sustain", "Bonus life regeneration", &g_cfg.lifeRegen, 0.f, 5.f, kCustom, "+%.1f%%/s",
     "Life regeneration (% of life per second)"},
    {2, nullptr, "Energy shield recharge", &g_cfg.esRecharge, 1.f, 3.f, kMult, nullptr, nullptr},
    {2, nullptr, "Leech rate", &g_cfg.leech, 1.f, 3.f, kMult, nullptr, nullptr},
    {2, nullptr, "Area resistance penalty", &g_cfg.resistPenalty, 0.f, 1.f, kMult, nullptr, "Resistance penalty (acts, ruptures)"},
    {2, nullptr, "Maximum resistance bonus", &g_cfg.resistCap, 0.f, 15.f, kCustom, "+%.0f",
     "Raises both resistance caps, never above 90."},
    // Enemies
    {3, "Monsters", "Monster life", &g_cfg.monLife, 0.25f, 5.f, kMult, nullptr,
     "Difficulty: below x1 easier, above x1 harder. New monsters only."},
    {3, nullptr, "Monster damage", &g_cfg.monDamage, 0.25f, 3.f, kMult, nullptr,
     "Difficulty: below x1 easier, above x1 harder. New monsters only."},
    {3, "Bosses", "Bosses never enrage", &g_cfg.noEnrage, 0, 1, kToggle, nullptr, nullptr},
    {3, nullptr, "Boss enrage timer", &g_cfg.enrage, 1.f, 3.f, kMult, nullptr, nullptr},
    {3, nullptr, "Boss attack wind-up", &g_cfg.windUp, 0.7f, 1.5f, kMult, nullptr, "Above x1 = more time to dodge boss attacks."},
    // Endgame
    {4, "Ruptures & atlas", "Rupture progress", &g_cfg.rupture, 1.f, 5.f, kMult, nullptr,
     "Fewer kills to open the boss. Applies from the next rupture."},
    {4, nullptr, "Monster density", &g_cfg.density, 0.5f, 2.f, kMult, nullptr,
     "More or fewer monsters and packs in new ruptures. Above x1.5 can cost frame rate."},
    {4, nullptr, "Essence orb pickup radius", &g_cfg.orbMagnet, 1.f, 100.f, kMult, nullptr, nullptr},
    {4, nullptr, "Sigil drops", &g_cfg.sigilDrops, 1.f, 5.f, kMult, nullptr, nullptr},
    {4, nullptr, "Sigils don't shatter when you die", &g_cfg.keepSigils, 0, 1, kToggle, nullptr, nullptr},
    {4, nullptr, "Endgame currencies", &g_cfg.currencies, 1.f, 100.f, kMult, nullptr,
     "Core and Robo sigils, Pinnacle fragments, red shards and the sigil pouch."},
    {4, nullptr, "Rivenstone chance", &g_cfg.rivenstone, 1.f, 1000.f, kMult, nullptr,
     "Guardians drop Rivenstones from Rupture Level 120: about 1 in 5000 there, 1 in 1000 at 200. Sigil slots and red shards add to it. x1000 = every Guardian from Rupture Level 120 drops one."},
    {4, nullptr, "Rivenstone amount", &g_cfg.rivenAmount, 1.f, 20.f, kMult, nullptr,
     "Every Rivenstone you get counts this many times (instead of the crafting materials multiplier)."},
    {4, nullptr, "Riven atlas: no deathless clear needed", &g_cfg.noDeathless, 0, 1, kToggle, nullptr, nullptr},
    {4, nullptr, "Atlas points (at least)", &g_cfg.atlasPoints, 0.f, 170.f, kCustom, "%.0f",
     "0 = off. The game gives 1 point per 5 Rupture Levels from 80 to 200, 2 per Lord tier and some per Riven Tier. Your Riven Atlas gets at least this many (the whole tree takes 163). Saved with the league: they stay after you switch it off."},
    {4, nullptr, "Dragonling points (at least)", &g_cfg.dragonPoints, 0.f, 60.f, kCustom, "%.0f",
     "0 = off. The game gives 1 point per Dragon Rupture cleared (15 in all). Your Dragonling gets at least this many in total. Saved with the hero: they stay after you switch it off."},
    {4, "Settler Wagon", "Free Settler Wagon refresh", &g_cfg.freeRefresh, 0, 1, kToggle, nullptr, "Every refresh costs 1 gold."},
    {4, nullptr, "Settler Wagon prices", &g_cfg.wagonPrice, 0.1f, 1.f, kMult, nullptr,
     "Lower = cheaper items (the refresh price drops too)."},
    // Effects
    {5, nullptr, "Screen shake and camera kick", &g_cfg.shake, 0.f, 1.f, kMult, nullptr, nullptr},
    {5, nullptr, "Hit-stop (freeze on hit)", &g_cfg.hitStop, 0.f, 1.f, kMult, nullptr, nullptr},
    {5, nullptr, "No slow motion on boss kills and big loot", &g_cfg.noSlowMo, 0, 1, kToggle, nullptr, nullptr},
};

float DefaultOf(const float* v) {
    for (auto& d : g_defs)
        if (d.value == v) return d.def;
    return *v;
}
bool Changed(const Opt& o) { return std::fabs(*o.v - DefaultOf(o.v)) > 1e-4f; }
int ChangedIn(int tab) {
    int n = 0;
    for (auto& o : kOpts)
        if ((tab < 0 || o.tab == tab) && Changed(o)) ++n;
    return n;
}
void ResetTab(int tab) {
    for (auto& o : kOpts)
        if (tab < 0 || o.tab == tab) *o.v = DefaultOf(o.v);
    g_dirty = true;
}

bool ContainsI(const char* hay, const char* needle) {
    if (!hay || !*needle) return !*needle;
    std::string h = hay, n = needle;
    for (auto& c : h) c = (char)tolower((unsigned char)c);
    for (auto& c : n) c = (char)tolower((unsigned char)c);
    return h.find(n) != std::string::npos;
}
bool Matches(const Opt& o, const char* q) {
    using i18n::T;
    return ContainsI(o.label, q) || ContainsI(T(o.label), q) || (o.hint && (ContainsI(o.hint, q) || ContainsI(T(o.hint), q))) ||
           ContainsI(T(kTabs[o.tab]), q);
}

void HelpMarker(const char* text, bool warn = false) {
    ImGui::SameLine();
    if (warn) ImGui::TextColored(ImVec4(1.f, 0.6f, 0.2f, 1), "(!)");
    else ImGui::TextDisabled("(?)");
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// a live counter under some options (only when the mod has done something)
void LiveStat(const Opt& o, const Snapshot& s) {
    using i18n::F;
    if (!s.active) return;
    std::string t;
    if (o.v == &g_cfg.xpMult && s.xpAdded > 0) t = F("Level %d, experience %lld (mod added %lld)", s.level, s.xp, s.xpAdded);
    else if (o.v == &g_cfg.gemXp && s.gemAdded > 0) t = F("Gem experience added by the mod: %lld", s.gemAdded);
    else if (o.v == &g_cfg.matsMult && s.matsAdded > 0) t = F("Materials added by the mod: %lld", s.matsAdded);
    else if (o.v == &g_cfg.forgePotential && s.forgeRefilled > 0) t = F("Forge Potential given back: %lld", s.forgeRefilled);
    else if (o.v == &g_cfg.currencies && s.currAdded > 0) t = F("Currencies added by the mod: %lld", s.currAdded);
    else if (o.v == &g_cfg.moveMult && s.walk > 0) t = F("Walk speed %.0f (game %.0f)", s.walk, s.walkGame);
    else if (o.v == &g_cfg.castSpeed && s.castHave) t = F("Cast speed %.2f (game %.2f)", s.castCur, s.castGame);
    if (t.empty()) return;
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::Indent();
    ImGui::TextDisabled("%s", t.c_str());
    ImGui::Unindent();
}

void DrawOption(const Opt& o, const Snapshot& s, bool showTab) {
    using i18n::T;
    ImGui::PushID(o.v);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    bool changed = Changed(o);
    if (showTab) {
        ImGui::TextDisabled("[%s]", T(kTabs[o.tab]));
        ImGui::SameLine();
    }
    if (changed) ImGui::TextColored(ImVec4(1.f, 0.82f, 0.35f, 1), "%s", T(o.label));
    else ImGui::TextUnformatted(T(o.label));
    bool warn = o.v == &g_cfg.density && g_cfg.density > 1.5f;
    if (o.hint) HelpMarker(T(o.hint), warn);
    ImGui::TableSetColumnIndex(1);
    ImGui::SetNextItemWidth(-FLT_MIN);
    bool disabled = o.v == &g_cfg.enrage && g_cfg.noEnrage > 0.5f;
    if (disabled) ImGui::BeginDisabled();
    if (o.kind == kToggle) {
        bool b = *o.v > 0.5f;
        if (ImGui::Checkbox("##v", &b)) {
            *o.v = b ? 1.f : 0.f;
            g_dirty = true;
        }
    } else if (ImGui::SliderFloat("##v", o.v, o.lo, o.hi, o.kind == kCustom ? o.fmt : (o.hi >= 100.f ? "x%.0f" : "x%.2f"), (o.kind == kMult && o.hi >= 100.f) ? ImGuiSliderFlags_Logarithmic : 0)) {
        g_dirty = true;
    }
    // right click: back to the default
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        *o.v = DefaultOf(o.v);
        g_dirty = true;
    }
    if (disabled) ImGui::EndDisabled();
    LiveStat(o, s);
    ImGui::PopID();
}

bool BeginOptionTable(const char* id) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp)) return false;
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthStretch, 0.58f);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.42f);
    return true;
}

void DrawMain() {
    using i18n::F;
    using i18n::T;
    Snapshot s;
    {
        std::lock_guard<std::mutex> lock(g_snapMutex);
        s = g_snap;
    }
    // --- header: status, live strip, search + reset all ---
    if (s.active)
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1), "%s", F("Active on offline hero: %s", s.hero.c_str()).c_str());
    else
        ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.3f, 1), "%s", F("Idle: %s", T(s.why.c_str())).c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%s", T("Offline only"));
    HelpMarker(T("Offline heroes only (solo or offline co-op). Online heroes and the game's files are never touched."));
    if (s.active)
        ImGui::TextDisabled("%s", F("Level %d  |  Wallet %lld gold  |  Walk %.0f", s.level, s.wallet, s.walk).c_str());

    static char query[64] = {};
    float resetW = ImGui::CalcTextSize(F("Reset all (%d)", 99).c_str()).x + ImGui::GetStyle().FramePadding.x * 2 + 8;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - resetW - (query[0] ? 30.f : 0.f));
    ImGui::InputTextWithHint("##search", T("Filter options..."), query, sizeof(query));
    if (query[0]) {
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) query[0] = 0;
    }
    ImGui::SameLine();
    int total = ChangedIn(-1);
    ImGui::BeginDisabled(total == 0);
    if (ImGui::Button(F("Reset all (%d)", total).c_str())) ResetTab(-1);
    ImGui::EndDisabled();
    ImGui::Separator();

    // --- search: one list over all tabs ---
    if (query[0]) {
        ImGui::BeginChild("##results");
        int n = 0;
        if (BeginOptionTable("##found")) {
            for (auto& o : kOpts)
                if (Matches(o, query)) {
                    DrawOption(o, s, true);
                    ++n;
                }
            ImGui::EndTable();
        }
        if (n == 0) ImGui::TextDisabled("%s", T("No option matches."));
        ImGui::EndChild();
        return;
    }

    // --- tabs ---
    if (!ImGui::BeginTabBar("##plus_tabs", ImGuiTabBarFlags_FittingPolicyScroll)) return;
    for (int t = 0; t < kTabCount; ++t) {
        int k = ChangedIn(t);
        std::string title = k > 0 ? F("%s (%d)", T(kTabs[t]), k) : std::string(T(kTabs[t]));
        title += "###tab" + std::to_string(t);
        int want = g_selectSubTab.load();
        if (!ImGui::BeginTabItem(title.c_str(), nullptr, want == t ? ImGuiTabItemFlags_SetSelected : 0)) continue;
        if (want == t) g_selectSubTab = -1;
        ImGui::BeginChild("##tabbody");
        // reset this tab, right-aligned
        std::string rl = F("Reset tab (%d)", k);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(rl.c_str()).x -
                             ImGui::GetStyle().FramePadding.x * 2);
        ImGui::BeginDisabled(k == 0);
        if (ImGui::SmallButton(rl.c_str())) ResetTab(t);
        ImGui::EndDisabled();
        bool inTable = false;
        for (auto& o : kOpts) {
            if (o.tab != t) continue;
            if (o.group || !inTable) {
                if (inTable) ImGui::EndTable();
                if (o.group) ImGui::SeparatorText(T(o.group));
                inTable = BeginOptionTable(o.group ? o.group : "##main");
            }
            if (inTable) DrawOption(o, s, false);
        }
        if (inTable) ImGui::EndTable();
        if (t == 4 && s.active && s.refreshes > 0)
            ImGui::TextDisabled("%s", F("Refreshes refunded: %d (%lld gold)", s.refreshes, s.refreshBack).c_str());
        ImGui::Spacing();
        ImGui::TextDisabled("%s", T("Right-click a value to set it back to its default."));
        ImGui::EndChild();
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

// ---------------------------------------------------------------------------
// Plugin callbacks
// ---------------------------------------------------------------------------
void OnEnable() {
    g_enabled = true;
    if (g_host && g_host->ClaimAttribute) g_host->ClaimAttribute("CastSpeed");
    Log("enabled");
}

void OnDisable() {
    g_enabled = false;
    if (ue::Ready()) Tick();  // one more tick gives speed and camera back
    // and, whatever that tick did, every global value goes back now
    tables::RestoreAll();
    tunes::RestoreAll();
    SaveSettings();
    Log("disabled");
}

void OnTick(float) {
    SyncLanguage();
    if (!ue::Ready() && !ue::Init()) return;
    Tick();
    static DWORD lastSave = 0;
    if (GetTickCount() - lastSave > 2000) {
        lastSave = GetTickCount();
        SaveSettings();
    }
}

int GetTabCount() { return 1; }
const char* GetTabName(int) {
    EnsureImGui();
    SyncLanguage();
    return "Broken Oath Plus";
}
void DrawTab(int) {
    EnsureImGui();
    SyncLanguage();
    DrawMain();
}

int OnCommand(const char* line, char* out, int outSize) {
    if (!line) return 0;
    std::string l = line;
    if (l.rfind("plus uitab ", 0) == 0) {
        g_selectSubTab = atoi(l.c_str() + 11);
        snprintf(out, outSize, "  sub-tab %d selected", g_selectSubTab.load());
        return 1;
    }
    if (l == "plus tables") {
        Snapshot s;
        {
            std::lock_guard<std::mutex> lock(g_snapMutex);
            s = g_snap;
        }
        snprintf(out, outSize, "  %s | mats %.2f (+%lld) gemxp %.2f (+%lld, map %s) offbar %.0f penalty-off %.0f loot %.2f rarity %.2f dodge %.2f respec %.0f slowmo-off %.0f",
                 s.tables.c_str(), g_cfg.matsMult, s.matsAdded, g_cfg.gemXp, s.gemAdded, g_gemTrack.ok ? g_gemTrack.valType.c_str() : "-", g_cfg.gemsOffBar,
                 g_cfg.noXpPenalty, g_cfg.lootQty, g_cfg.lootRarity, g_cfg.dodgeCd, g_cfg.freeRespec, g_cfg.noSlowMo);
        return 1;
    }
    if (l == "plus") {
        Snapshot s;
        {
            std::lock_guard<std::mutex> lock(g_snapMutex);
            s = g_snap;
        }
        snprintf(out, outSize,
                 "  active %d why '%s' hero %s level %d xp %lld (+%lld) wallet %lld (+%lld) walk %.1f/%.1f arm %.1f/%.1f | "
                 "xp x%.2f gold x%.2f move x%.2f cam x%.2f",
                 s.active, s.why.c_str(), s.hero.c_str(), s.level, s.xp, s.xpAdded, s.wallet, s.goldAdded, s.walk,
                 s.walkGame, s.arm, s.armGame, g_cfg.xpMult, g_cfg.goldMult, g_cfg.moveMult, g_cfg.camMult);
        return 1;
    }
    char key[32] = {};
    float v = 0;
    if (sscanf_s(line, "plus %31s %f", key, (unsigned)sizeof(key), &v) == 2) {
        const wchar_t* k = nullptr;
        std::string ks = key;
        if (ks == "xp") k = L"XpMult";
        if (ks == "gold") k = L"GoldMult";
        if (ks == "move") k = L"MoveMult";
        if (ks == "gemxp") k = L"GemXpMult";
        if (ks == "offbar") k = L"GemsOffBar";
        if (ks == "penalty") k = L"NoXpPenalty";
        if (ks == "loot") k = L"LootQuantity";
        if (ks == "rarity") k = L"LootRarity";
        if (ks == "dodge") k = L"DodgeCooldown";
        if (ks == "respec") k = L"FreeRespec";
        if (ks == "mats") k = L"MaterialsMult";
        if (ks == "refresh") k = L"FreeWagonRefresh";
        if (ks == "rupture") k = L"RuptureProgress";
        if (ks == "density") k = L"MonsterDensity";
        if (ks == "life") k = L"MonsterLife";
        if (ks == "damage") k = L"MonsterDamage";
        if (ks == "magnet") k = L"OrbMagnet";
        if (ks == "gems") k = L"GemDrops";
        if (ks == "wagon") k = L"WagonPrices";
        if (ks == "sigils") k = L"KeepSigils";
        if (ks == "deathxp") k = L"NoDeathXpLoss";
        if (ks == "forge") k = L"UnlimitedForgePotential";
        if (ks == "curr") k = L"EndgameCurrencies";
        if (ks == "runes") k = L"RuneDrops";
        if (ks == "runecost") k = L"RuneCraftCost";
        if (ks == "liferegen") k = L"LifeRegenPct";
        if (ks == "manaregen") k = L"ManaRegen";
        if (ks == "es") k = L"EnergyShieldRecharge";
        if (ks == "leech") k = L"Leech";
        if (ks == "respen") k = L"ResistPenalty";
        if (ks == "rescap") k = L"ResistCapBonus";
        if (ks == "manacost") k = L"ManaCost";
        if (ks == "manahit") k = L"ManaOnHit";
        if (ks == "primal") k = L"PrimalChance";
        if (ks == "pity") k = L"PityTimers";
        if (ks == "shake") k = L"ScreenShake";
        if (ks == "hitstop") k = L"HitStop";
        if (ks == "enrage") k = L"BossEnrageTimer";
        if (ks == "noenrage") k = L"NoBossEnrage";
        if (ks == "windup") k = L"BossWindUp";
        if (ks == "deathless") k = L"NoDeathlessRequirement";
        if (ks == "gemreq") k = L"GemRequirements";
        if (ks == "sigildrops") k = L"SigilDrops";
        if (ks == "cd") k = L"SkillCooldowns";
        if (ks == "chanmove") k = L"ChannelMoveSpeed";
        if (ks == "slowmo") k = L"NoSlowMotion";
        if (ks == "riven") k = L"RivenstoneChance";
        if (ks == "spin") k = L"UncappedSpinArea";
        if (ks == "dragon") k = L"DragonlingPoints";
        if (ks == "atlas") k = L"AtlasPoints";
        if (ks == "rivenamount") k = L"RivenstoneAmount";
        if (ks == "cast" || ks == "castspeed") k = L"CastSpeed";
        for (auto& d : g_defs)
            if (k && wcscmp(d.key, k) == 0) {
                *d.value = std::clamp(v, d.lo, d.hi);
                g_dirty = true;
                snprintf(out, outSize, "  %s x%.2f", key, *d.value);
                return 1;
            }
    }
    return 0;
}

}  // namespace

extern "C" __declspec(dllexport) int DmlInit(const DmlHost* host, DmlPlugin* plugin) {
    if (!host || host->apiVersion < 3) return 0;  // needs the loader's offline-hero gate
    if (!host->imguiVersion || strcmp(host->imguiVersion, IMGUI_VERSION) != 0) return 0;
    g_host = host;
    LogInit(g_self, L"BrokenOathPlus.log");
    Log("Broken Oath Plus 0.7.9 starting (build %s %s), loader API %d", __DATE__, __TIME__, host->apiVersion);
    LoadSettings();
    AddTurkish();
    ue::Init();  // the loader found the same structures already: normally instant

    plugin->apiVersion = DML_API_VERSION;
    plugin->OnEnable = OnEnable;
    plugin->OnDisable = OnDisable;
    plugin->OnTick = OnTick;
    plugin->GetTabCount = GetTabCount;
    plugin->GetTabName = GetTabName;
    plugin->DrawTab = DrawTab;
    plugin->OnCommand = OnCommand;
    return 1;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}
