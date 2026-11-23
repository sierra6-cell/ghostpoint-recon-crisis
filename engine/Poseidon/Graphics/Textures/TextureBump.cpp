#include <Poseidon/Graphics/Textures/TextureBump.hpp>

#include <cctype>
#include <initializer_list>
#include <string>

namespace Poseidon::TextureBump
{

namespace
{
bool HasAny(const std::string& s, std::initializer_list<const char*> words)
{
    for (const char* w : words)
    {
        if (s.find(w) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

// Everon's ground textures: 2-letter corner codes, one or four of them
bool CornerCodedGround(const std::string& name)
{
    if (name.size() != 2 && name.size() != 8)
        return false;
    for (char c : name)
    {
        if (c < 'a' || c > 'z')
            return false;
    }
    return true;
}
} // namespace

float StrengthForTexture(std::string_view textureName, bool hasAlpha)
{
    if (hasAlpha || textureName.empty())
    {
        return 0;
    }
    std::string path(textureName);
    for (char& c : path)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    // generated pictures (cockpit screens, render targets) have no file
    if (path[0] == '#' || path.find('.') == std::string::npos)
    {
        return 0;
    }
    std::string name = path;
    const size_t slash = name.find_last_of("\\/");
    if (slash != std::string::npos)
    {
        name = name.substr(slash + 1);
    }
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos)
    {
        name = name.substr(0, dot);
    }

    // sea, sky, the GR soldiers' skins (gs_/gu_), inventory icons
    for (const char* prefix : {"more", "oblac", "gs_", "gu_", "iv_", "ic_", "ica_"})
    {
        if (name.rfind(prefix, 0) == 0)
        {
            return 0;
        }
    }
    // (Czech words first: the stock textures are named in Czech)
    if (HasAny(path, {"sky", "obloha", "mrak", "cloud", "hvezd", "star", "slunce", "sun", "mesic", "moon"}) ||
        HasAny(name, {"voda", "water", "sklo", "glass", "okno", "okna", "window", "dvere", "door", "svetl", "light", "lamp", "kour",
                      "smoke", "ohen", "fire", "flash", "explo", "vybuch", "jiskr", "spark", "stopa", "track_mark"}) ||
        HasAny(name, {"hlav", "head", "face", "tvar", "oko", "eye", "vlas", "hair", "ruk", "hand", "kuze", "skin"}) ||
        HasAny(name, {"kamo", "camo", "flek", "maskac", "wood_l", "woodland", "dpm", "bdu", "uniform", "unif",
                      "vest", "voj", "soldier", "pilot", "crew"}) ||
        HasAny(name, {"znak", "napis", "text", "sign", "cislo", "number", "decal", "insig", "flag", "vlajk", "logo",
                      "font", "icon", "ikon"}) ||
        HasAny(name, {"sight", "optic", "zamer", "reticle", "kriz", "hud", "budik", "pristroj", "gauge", "dial",
                      "panel", "screen", "displ", "radar", "mapa", "map_", "scop", "kompas"}) ||
        // printed and flat: wallpaper, carpets, cloth, books, pictures, boxes
        HasAny(name, {"tapet", "koberec", "ubrus", "knih", "obraz", "televiz", "krabic", "klavesnic"}) ||
        // foliage: its dark parts are gaps and shading, not dents
        HasAny(name, {"krovi", "strom", "kytk", "listy", "list_", "jehlic", "vetev", "tree", "bush", "leaf"}) ||
        HasAny(path, {"\\ui\\", "/ui/", "\\sights\\", "/sights/", "\\menu", "/menu", "\\fonts\\", "/fonts/"}))
    {
        return 0;
    }
    // ground: gentle, it is seen at grazing angles and tiled
    if (CornerCodedGround(name) || HasAny(name, {"trava", "grass", "pole", "field", "les", "forest", "hlina",
                                                 "dirt", "pisek", "sand", "skal", "rock", "kamen", "stone"}))
    {
        return 1.5f;
    }
    // (gentle: textures that matter get a made-ahead height map instead)
    return 2.5f;
}

bool IsGroundTexture(std::string_view textureName)
{
    std::string name(textureName);
    for (char& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    const size_t slash = name.find_last_of("\\/");
    if (slash != std::string::npos)
    {
        name = name.substr(slash + 1);
    }
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos)
    {
        name = name.substr(0, dot);
    }
    return !name.empty() && (CornerCodedGround(name) || HasAny(name, {"trava", "grass", "pole", "field", "les", "forest",
                                                                     "hlina", "dirt", "pisek", "sand", "skal", "rock",
                                                                     "kamen", "stone"}));
}

} // namespace Poseidon::TextureBump
