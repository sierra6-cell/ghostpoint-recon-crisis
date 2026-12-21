#pragma once

// The sheets a wreck's column of smoke is built of: puffs rising through one another, a
// steady one on the wreck and thin smoke in between, all at one scale and all gone at
// about the same height, every wreck's a little different.

#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Graphics/Rendering/Effects/StandingSheet.hpp>

namespace Poseidon::Standing
{
// How one wreck's column differs from the next one's (x the usual), always the same at
// the same place.
struct Character
{
    float top = 1;   // the height it is gone at
    float wide = 1;
    float thick = 1; // how dense
    float pace = 1;  // how fast it rises, goes round and rolls
};
inline Character CharacterOf(Vector3Par foot)
{
    const auto chance = [&](float a, float b)
    {
        const float h = std::sin(std::floor(foot.X() * 2) * a + std::floor(foot.Z() * 2) * b) * 43758.547f;
        return h - std::floor(h);
    };
    return {0.82f + 0.4f * chance(0.129898f, 0.78233f), 0.82f + 0.4f * chance(0.39346f, 0.11135f),
            0.8f + 0.3f * chance(0.73156f, 0.52235f), 0.75f + 0.55f * chance(0.26651f, 0.36477f)};
}

// `own`: the column as a whole, its foot, height, width and wind; `shape`: its picture's
// height for its width; `offset` 0..1, its own. Farthest up first. Returns how many
// (MaxSheets at most).
inline int ColumnSheets(StandingSheet own, float shape, float now, float offset, StandingSheet* sheets)
{
    using namespace EffectTuning;
    const Character is = CharacterOf(own.foot);
    now *= is.pace;
    own.wide *= is.wide;
    own.column = own.tall * ColumnTop * is.top; // (gone by there, all of it)
    own.billow = ColumnBillow;
    // (a part of the picture as tall as the sheet is, as wide as it is: its smoke neither
    // squashed nor stretched, the part from as far up it as the sheet is up the column)
    const auto shown = [&](StandingSheet& s)
    {
        const float part = std::min(s.tall / std::max(s.wide * shape, 0.1f), 1.0f);
        const float up = std::clamp(s.from / std::max(own.column - s.tall, 0.1f), 0.0f, 1.0f) * (1 - part);
        s.vTo = 1 - up, s.vFrom = s.vTo - part;
    };
    constexpr float Stretched = 1.2f; // x its picture's own height, at most
    const auto whole = [](float x) { return x - std::floor(x); };
    int n = 0;
    // thin smoke filling the upper half between them
    StandingSheet above = own;
    above.from = ColumnUpperFrom * own.column;
    above.tall = own.column - above.from;
    above.wide = ColumnUpperWide * own.wide;
    above.alpha = std::min(ColumnUpperThick * is.thick, 1.0f);
    above.glow = 0;
    above.phase = whole(now / (1.5f * ColumnLoop) + offset + 0.4f);
    above.churn = now * 0.35f + offset * 9;
    shown(above);
    sheets[n++] = above;
    StandingSheet puffs[ColumnPuffs];
    float age[ColumnPuffs];
    for (int k = 0; k < ColumnPuffs; k++)
    {
        const float seed = offset * 7.31f + 1.618f * static_cast<float>(k);
        age[k] = whole(now / ColumnPuffRise + static_cast<float>(k) / static_cast<float>(ColumnPuffs) + offset);
        StandingSheet& p = puffs[k];
        p = own;
        p.wide = own.wide * (ColumnPuffWide + ColumnPuffSpread * age[k]);
        p.tall = std::min(ColumnPuffTall * own.column * (0.85f + 0.3f * age[k]), Stretched * shape * p.wide);
        p.from = age[k] * (own.column - 0.6f * p.tall);
        // (in at the foot, thinning toward the top, gone as the next comes up)
        p.alpha = std::min(1.0f, age[k] / 0.12f) * std::min(1.0f, (1 - age[k]) / 0.3f) * (1 - 0.35f * age[k]);
        p.alpha = std::min(p.alpha * is.thick, 1.0f);
        p.turn = ColumnPuffTurn * std::sin(now * (0.05f + 0.02f * static_cast<float>(k)) + seed);
        p.offset = Vector3(std::sin(seed * 2.1f), 0, std::cos(seed * 2.1f)) * (ColumnPuffAside * p.wide);
        p.phase = whole(now / (ColumnLoop * (0.9f + 0.15f * static_cast<float>(k))) + seed);
        p.churn = now * (0.5f + 0.06f * static_cast<float>(k)) + seed * 5;
        p.glow = 0.6f;
        shown(p);
    }
    for (int done = 0; done < ColumnPuffs; done++)
    {
        int highest = -1;
        for (int k = 0; k < ColumnPuffs; k++)
        {
            if (age[k] >= 0 && (highest < 0 || age[k] > age[highest]))
            {
                highest = k;
            }
        }
        sheets[n++] = puffs[highest];
        age[highest] = -1;
    }
    // (the steady one: the foot of the column on the wreck, never a gap there)
    own.wide *= ColumnPuffWide + 0.15f;
    own.tall = std::min(ColumnFootTall * own.column, Stretched * shape * own.wide);
    own.alpha = std::min(is.thick, 1.0f);
    own.phase = whole(now / ColumnLoop + offset);
    own.churn = now * 0.45f + offset * 17;
    shown(own);
    sheets[n++] = own;
    return n;
}
static_assert(EffectTuning::ColumnPuffs + 2 <= MaxSheets);
} // namespace Poseidon::Standing
