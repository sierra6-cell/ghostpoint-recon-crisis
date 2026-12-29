#pragma once

// Members written twice into one class of a config text (gr mod's config.cpp):
// the engine keeps one and logs "Member already defined" for the other, so a
// weapon variant written with two sets of firing modes silently fires with the
// wrong one. Values, arrays and classes share one name space per class, names
// are compared without case; a class's forward declaration ("class X;") is no
// member. Strings, comments and preprocessor lines are skipped.

#include <cctype>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Poseidon::Asset::Formats::GhostRecon
{
// Each duplicate as its path: "CfgWeapons/GR_SA80_ucs.Single".
inline std::vector<std::string> DuplicateMembers(std::string_view text)
{
    struct Scope
    {
        std::string path;
        std::set<std::string> names;
    };
    std::vector<Scope> scopes{{"", {}}};
    std::vector<std::string> found;
    size_t i = 0;
    const size_t n = text.size();
    auto lower = [](std::string s)
    {
        for (char& c : s)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };
    auto skipSpace = [&]
    {
        for (;;)
        {
            while (i < n && std::isspace(static_cast<unsigned char>(text[i])))
            {
                i++;
            }
            if (i + 1 < n && text[i] == '/' && text[i + 1] == '/')
            {
                while (i < n && text[i] != '\n')
                {
                    i++;
                }
            }
            else if (i + 1 < n && text[i] == '/' && text[i + 1] == '*')
            {
                const size_t end = text.find("*/", i + 2);
                i = end == std::string_view::npos ? n : end + 2;
            }
            else if (i < n && text[i] == '#' && (i == 0 || text[i - 1] == '\n'))
            {
                while (i < n && text[i] != '\n')
                {
                    i++;
                }
            }
            else
            {
                return;
            }
        }
    };
    auto word = [&]
    {
        const size_t from = i;
        while (i < n && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_'))
        {
            i++;
        }
        return std::string(text.substr(from, i - from));
    };
    // (a value to its ';': arrays' braces and strings, "" inside one a quote)
    auto skipValue = [&]
    {
        int depth = 0;
        while (i < n)
        {
            const char c = text[i++];
            if (c == '"')
            {
                while (i < n)
                {
                    if (text[i] == '"' && !(i + 1 < n && text[i + 1] == '"'))
                    {
                        i++;
                        break;
                    }
                    i += text[i] == '"' ? 2 : 1;
                }
            }
            else if (c == '{')
            {
                depth++;
            }
            else if (c == '}')
            {
                depth--;
            }
            else if (c == ';' && depth <= 0)
            {
                return;
            }
        }
    };
    auto add = [&](const std::string& name)
    {
        Scope& scope = scopes.back();
        if (!scope.names.insert(lower(name)).second)
        {
            found.push_back(scope.path.empty() ? name : scope.path + "." + name);
        }
    };
    while (i < n)
    {
        skipSpace();
        if (i >= n)
        {
            break;
        }
        if (text[i] == '}')
        {
            i++;
            if (scopes.size() > 1)
            {
                scopes.pop_back();
            }
            skipSpace();
            if (i < n && text[i] == ';')
            {
                i++;
            }
            continue;
        }
        const std::string name = word();
        if (name.empty())
        {
            skipValue(); // (something else: to its end)
            continue;
        }
        skipSpace();
        if (name == "class")
        {
            const std::string cls = word();
            skipSpace();
            if (i < n && text[i] == ':')
            {
                i++;
                skipSpace();
                word();
                skipSpace();
            }
            if (i < n && text[i] == '{')
            {
                i++;
                add(cls);
                const std::string& outer = scopes.back().path;
                scopes.push_back({outer.empty() ? cls : outer + "/" + cls, {}});
            }
            else
            {
                skipValue(); // (a declaration)
            }
            continue;
        }
        if (i + 1 < n && text[i] == '[' && text[i + 1] == ']')
        {
            i += 2;
            skipSpace();
        }
        if (i < n && text[i] == '=')
        {
            add(name);
        }
        skipValue();
    }
    return found;
}
} // namespace Poseidon::Asset::Formats::GhostRecon
