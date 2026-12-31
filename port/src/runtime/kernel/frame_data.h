// Practice's frame data: what a panel shows, worked out from both fighters' state, one battle tick after the other.
// No game access here (practice_training.cpp fills the samples), so a recording can be played through it
// (port/tools/frame_data_test.cpp).
//
// MEASURED 2026-12-29 (TTT2_FIGHT_REC, Jun against Jun): the hit or block lands on the attack's first active frame and the
// other fighter's reaction starts on the next tick, so the frames until each can act are `last - frame` for the attacker
// and `last` for the reaction. Jun's 1: +8 on hit, +1 on block; d+3: -3 and -14.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace frame_data
{
enum Event : uint32_t { kHit = 0x00400000, kBlock = 0x10000000, kCounter = 0x00040000 | 0x00010000 };   // Fighter::events
enum class Level : uint8_t { None, High, Mid, Low, SpecialLow, Other };
enum class Contact : uint8_t { None, Hit, Counter, Block, Throw };

enum class Status : uint8_t { Standing, Crouching, Airborne, Lying, GettingUp };

struct Fighter                                  // one side's fighter in play, at one tick
{
    uint32_t id = 0, move = 0, events = 0;      // id: another one after a tag; move: its move record; events: this tick's
    int frame = 0, last = 0;                    // the move's frame (from 1), the last one before the fighter can act
    int damage = 0, level = 0;                  // the attack in play (0 damage: none)
    int hurt = 0;                               // the last hit's damage as dealt to this fighter (one hit, not the combo)
    int health = 0;                             // falls by `hurt` with each hit; a throw's damage shows only here
    int hits = 0;                               // the combo this fighter is in: its hits before this tick, 0 none
    int activeFirst = 0, activeLast = 0, posture = 0;
    float x = 0, z = 0;                         // millimetres
};

struct Panel
{
    int startup = 0, activeEnd = 0;             // the last attack's (0: none yet)
    Level level = Level::None;
    Contact contact = Contact::None;            // how the last attack met the other fighter
    int hitDamage = 0, comboDamage = 0, hits = 0;       // the last hit, the combo and its hits: they stay until the next contact
    int percent = -1;                           // the last hit's damage of what the move says (scaling, bonuses); -1 not known
    int totalDamage = 0, maxCombo = 0;          // since the start or the last reset
    int total = 0, recovery = 0;                // the last attack when it meets nothing: its frames, those after the active ones
    Status status = Status::Standing;
    int advantage = 0;
    bool hasAdvantage = false, knockdown = false, punish = false;
    float metres = 0;                           // between the fighters, to 0.01
    bool operator==(const Panel&) const = default;
};

inline Level LevelOf(int word)                  // the hit level's second byte
{
    switch (word >> 8 & 0xFF)
    {
    case 1: return Level::Low;
    case 2: return Level::Mid;
    case 4: return Level::SpecialLow;
    case 5: return Level::High;
    default: return Level::Other;
    }
}
inline Status StatusOf(int posture)             // MEASURED: 7 crouches, 12 / 13 lies, 14 / 25 in the air, 20 gets up
{
    switch (posture & 0xFF)
    {
    case 7: return Status::Crouching;
    case 12: case 13: return Status::Lying;
    case 14: case 25: return Status::Airborne;
    case 20: return Status::GettingUp;
    default: return Status::Standing;
    }
}
// How much of `full` a hit dealt, in the steps the game scales by: it cuts the fraction off (17 at 120% deals 20, not 20.4).
inline int PercentOf(int dealt, int full)
{
    if (full <= 0) return -1;
    const int low = (100 * dealt + full - 1) / full;
    for (const int step : { 10, 5 })
        if (const int p = (low + step - 1) / step * step; p * full < 100 * (dealt + 1)) return p;
    return int(std::lround(100. * dealt / full));
}
inline bool OffFeet(int posture) { const int p = posture & 0xFF; return p == 12 || p == 13 || p == 14 || p == 25; }

class Tracker
{
public:
    const Panel& Side(int side) const { return panel_[side]; }
    void Reset() { *this = Tracker(); }

    void Tick(const Fighter (&now)[2])
    {
        if (seen_)
            for (int side = 0; side < 2; ++side) Attack(side, now[side], now[1 - side]);
        if (ticks_++ % 6 == 0)                  // ten times a second: a panel is drawn again for each change
            metres_ = std::round(std::hypot(now[0].x - now[1].x, now[0].z - now[1].z) / 10) / 100;
        panel_[0].metres = panel_[1].metres = metres_;
        for (int side = 0; side < 2; ++side) panel_[side].status = StatusOf(now[side].posture);
        before_[0] = now[0]; before_[1] = now[1];
        seen_ = true;
    }

private:
    void Attack(int side, const Fighter& own, const Fighter& other)
    {
        Panel& p = panel_[side];
        const Fighter &ownBefore = before_[side], &otherBefore = before_[1 - side];
        if (own.damage && (own.move != ownBefore.move || own.frame < ownBefore.frame || !ownBefore.damage))   // a new attack
        {
            p.hasAdvantage = p.knockdown = false;
            p.advantage = 0;
            p.total = own.last; p.recovery = (std::max)(own.last - own.activeLast, 0);
            p.startup = own.activeFirst; p.activeEnd = own.activeLast; p.level = LevelOf(own.level);
        }
        // The reaction's first tick: its length is known now.
        if (reacting_[side])
        {
            reacting_[side] = false;
            if (other.move != otherBefore.move || other.frame < otherBefore.frame)
            {
                p.advantage = other.last - ownLeft_[side];
                p.hasAdvantage = true;
            }
        }
        if (p.hasAdvantage && p.contact != Contact::Block && other.hits && OffFeet(other.posture)) p.knockdown = true;

        const bool block = other.events & kBlock, hit = !block && (other.events & kHit);
        if (!hit && !block)
        {
            // A throw: the health falls, no hit is told (and it is not the price of an attack of the other's own).
            // One in parts is one throw.
            const int lost = otherBefore.health - other.health;
            if (lost <= 0 || other.damage || other.id != otherBefore.id) return;
            const bool more = p.contact == Contact::Throw && ticks_ - thrownAt_[side] < 180 && own.move == thrower_[side];
            p.contact = Contact::Throw;
            p.hasAdvantage = p.knockdown = p.punish = false;
            p.percent = -1;
            p.hits = 1;
            p.hitDamage = p.comboDamage = (more ? p.hitDamage : 0) + lost;
            p.totalDamage += lost;
            p.maxCombo = (std::max)(p.maxCombo, p.comboDamage);
            thrownAt_[side] = ticks_; thrower_[side] = own.move;
            return;
        }
        p.contact = block ? Contact::Block : other.events & kCounter ? Contact::Counter : Contact::Hit;
        p.hasAdvantage = p.knockdown = false;
        p.punish = false;
        p.hits = p.hitDamage = p.comboDamage = 0;
        p.percent = -1;
        if (hit)
        {
            comboTotal_[side] = (other.hits ? comboTotal_[side] : 0) + other.hurt;
            p.hits = other.hits + 1;
            p.hitDamage = other.hurt;
            p.comboDamage = comboTotal_[side];
            p.percent = PercentOf(other.hurt, own.damage);
            p.totalDamage += other.hurt;
            p.maxCombo = (std::max)(p.maxCombo, p.comboDamage);
            // The other fighter was in its own attack, past its active frames.
            p.punish = p.contact == Contact::Hit && otherBefore.damage && otherBefore.activeLast &&
                       otherBefore.frame > otherBefore.activeLast && otherBefore.frame <= otherBefore.last;
        }
        ownLeft_[side] = own.last - own.frame;
        reacting_[side] = true;
    }

    Panel panel_[2];
    Fighter before_[2];
    int ownLeft_[2] = {}, comboTotal_[2] = {};
    uint32_t ticks_ = 0, thrownAt_[2] = {}, thrower_[2] = {};
    float metres_ = 0;
    bool reacting_[2] = {}, seen_ = false;
};
}
