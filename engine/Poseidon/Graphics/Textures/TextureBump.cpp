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

float MetalForTexture(std::string_view textureName, bool hasAlpha)
{
    if (textureName.empty())
    {
        return 0;
    }
    std::string path(textureName);
    for (char& c : path)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    std::string name = path;
    const size_t slash = name.find_last_of("\\/");
    if (slash != std::string::npos)
    {
        name = name.substr(slash + 1);
    }
    // glass (windscreens, canopies, windows): a sharp sun glint and the sky
    // reflected at grazing angles over the whole surface
    if (HasAny(name, {"sklo", "glass", "okno", "okna", "window", "canopy"}) && name.rfind("iv_", 0) != 0)
    {
        return kGlass;
    }
    // (gun textures with cut-outs shine too: the mask only lights the solid, dark parts)
    // inventory pictures, sights and gun-camera screens are not the gun
    for (const char* prefix : {"iv_", "ic_", "ica_", "#"})
    {
        if (name.rfind(prefix, 0) == 0)
        {
            return 0;
        }
    }
    if (HasAny(name, {"sight", "optic", "zamer", "reticle", "scop", "icon", "ikon", "znak", "decal"}))
    {
        return 0;
    }
    // GR weapon skins, weapon folders, then the guns by name
    if (name.rfind("iw_", 0) == 0 || name.rfind("it_", 0) == 0 ||
        HasAny(path, {"\\guns\\", "/guns/", "\\weapons\\", "/weapons/", "\\w\\", "/w/", "zbran", "weapon"}))
    {
        return 1.0f;
    }
    // guns without a tell-tale prefix or folder (GR M4/M16, SR-25, Barrett,
    // 9A-91, PSG-1, DP; stock Carl Gustaf, Dragunov, Strela, Stinger, Shmel)
    if (HasAny(name, {"m4a1_m16a3_", "other_accessories", "barrett_", "w_9a91", "w_psg", "degtyarev", "cg84mm_",
                      "dragunov_", "sam_", "stinger_", "shmel_", "_nozka"}))
    {
        return 1.0f;
    }
    for (const char* gun : {"ak4", "ak7", "akm", "aks", "ak_", "m16", "m4_", "m4a", "m60", "m21", "m24", "m240", "m249",
                            "m9", "svd", "pkm", "pk_", "rpk", "rpg", "law_", "m72", "carl", "bizon", "mp5", "g36", "sa80",
                            "glock", "beretta", "tokarev", "uzi", "nsv", "m2_", "dshk", "kord", "m203", "gp25", "xm177",
                            "fal", "psg", "m98", "groza", "an94", "vss", "val_", "pso"})
    {
        if (name.rfind(gun, 0) == 0)
        {
            return 1.0f;
        }
    }
    return 0;
}

} // namespace Poseidon::TextureBump
