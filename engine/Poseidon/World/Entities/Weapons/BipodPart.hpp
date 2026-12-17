#pragma once

#include <cstring>

// A weapon model's bipod parts by their names (in lower case): the one shown with
// the bipod folded, the one with it open, or neither (one base for both).
namespace Poseidon::BipodPart
{
enum Kind
{
    None = 0,
    Folded,
    Open,
};

inline int Of(const char* name)
{
    if (!strstr(name, "bipod"))
    {
        return None;
    }
    if (strstr(name, "open") || strstr(name, "extended"))
    {
        return Open;
    }
    // (a base stays, unless it is one of two)
    if (strstr(name, "base") && !strstr(name, "closed") && !strstr(name, "collapsed"))
    {
        return None;
    }
    return Folded;
}
} // namespace Poseidon::BipodPart
