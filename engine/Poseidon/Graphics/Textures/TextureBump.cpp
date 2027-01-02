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
    // (gr\\v\\iv_*: Ghost Recon vehicle skins, the T-72 turret, not inventory pictures)
    const bool grVehicleSkin = name.rfind("iv_", 0) == 0 && HasAny(path, {"\\v\\", "/v/"});
    for (const char* prefix : {"more", "oblac", "gs_", "gu_", "iv_", "ic_", "ica_"})
    {
        if (name.rfind(prefix, 0) == 0 && !(grVehicleSkin && std::string_view(prefix) == "iv_"))
        {
            return 0;
        }
    }
    // (Czech words first: the stock textures are named in Czech)
    if (HasAny(path, {"sky", "obloha", "mrak", "cloud", "hvezd", "star", "slunce", "sun", "mesic", "moon"}) ||
        HasAny(name, {"voda", "water", "sklo", "glass", "okno", "okna", "window", "ah-1_kabina_", "dvere", "door", "svetl", "light", "lamp", "kour",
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
    // the sea (more_anim.*): waves, the sky's reflection, the sun's glint
    if (name.rfind("more", 0) == 0)
    {
        return kWater;
    }
    // glass (windscreens, canopies, windows): a sharp sun glint and the sky
    // reflected at grazing angles over the whole surface
    if (HasAny(name, {"sklo", "glass", "okno", "okna", "window", "canopy", "ah-1_kabina_"}) && name.rfind("iv_", 0) != 0)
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
    if (HasAny(name, {"sight", "optic", "zamer", "reticle", "scop", "icon", "ikon", "znak", "decal", "zasleh", "_pic"}))
    {
        return 0;
    }
    // (rifle and scope covers are cloth, not metal, the owner 12-12)
    if (HasAny(name, {"cover", "ghillie", "cloth", "fabric", "latka", "wrap", "_camo"}) && !HasAny(name, {"dustcover", "dust_cover"}))
    {
        return 0;
    }
    // GR weapon skins, weapon folders, then the guns by name
    bool gun = name.rfind("iw_", 0) == 0 || name.rfind("it_", 0) == 0 ||
               HasAny(path, {"\\guns\\", "/guns/", "\\weapons\\", "/weapons/", "\\w\\", "/w/", "zbran", "weapon"});
    // guns without a tell-tale prefix or folder (GR M4/M16, M60 MG, SR-25, Barrett,
    // 9A-91, PSG-1, DP; stock Carl Gustaf, Dragunov, Strela, Stinger, Shmel)
    gun = gun || HasAny(name, {"m4a1_m16a3_", "m60_m60_mg", "other_accessories", "barrett_", "9a91", "9a-91", "w_psg",
                               "sr25", "sr-25", "sr_25", "_m4_m16_",
                               "degtyarev", "cg84mm_", "dragunov_", "sam_", "stinger_", "shmel_", "_nozka"});
    // (not "m60": the stock M60 tank's textures start with it too)
    for (const char* prefix : {"ak4", "ak7", "akm", "aks", "ak_", "m16", "m4_", "m4a", "m21", "m24", "m240", "m249",
                               "m9", "svd", "pkm", "pk_", "rpk", "rpg", "law_", "m72", "carl", "bizon", "mp5", "g36",
                               "sa80", "glock", "beretta", "tokarev", "uzi", "nsv", "m2_", "dshk", "kord", "m203", "gp25",
                               "xm177", "fal", "psg", "m98", "groza", "an94", "vss", "val_", "pso",
                               // (newer weapons' textures start with the model's name, the owner 12-12)
                               "m14_", "m82_", "cz75", "tt33", "makarov", "huntingrifle", "remington"})
    {
        gun = gun || name.rfind(prefix, 0) == 0;
    }
    if (!gun)
    {
        return 0;
    }
    // (the owner: the M60 machine gun shines more, the other Western guns less)
    if (HasAny(name, {"m60_m60_mg"}))
    {
        return kMetalM60;
    }
    // (the SR-25 and 9A-91 as bright as the AKs: they looked dull beside the
    // others, the owner 12-12)
    if (HasAny(name, {"sr25", "sr-25", "sr_25", "9a91", "9a-91"}))
    {
        return 1.0f;
    }
    if (HasAny(name, {"m4a1_m16a3_", "m249", "m240", "srifle_m24", "m24_", "m82", "barrett_", "mp5",
                      "rocket_at4", "carlgustaf", "cg84mm_", "law_", "m16", "m4_", "xm177", "m21_", "stinger_", "oicw",
                      "sa80", "mg3", "l96a", "w_mm1", "starz84", "psg", "m9_", "m203", "beretta", "g36", "fal", "m72"}))
    {
        return kMetalWest;
    }
    return 1.0f;
}

int ThermalClassForTexture(std::string_view textureName, bool hasAlpha)
{
    if (textureName.empty())
    {
        return kThermalDefault;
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
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos)
    {
        name = name.substr(0, dot);
    }
    // (Czech words first: the stock textures are named in Czech)
    if (HasAny(name, {"krovi", "strom", "listy", "list_", "jehlic", "vetev", "tree", "bush", "leaf", "kytk", "smrk",
                      "borov", "dub", "buk", "briz", "lipa", "jedl", "ker_", "hedge", "palm"}))
    {
        // (a conifer's needles: green through the winter; kNeedles added)
        if (HasAny(name, {"jehl", "smrk", "borov", "jedl", "pine", "spruce", "conif", "needle", "kosodrev"}))
        {
            return kThermalFoliage + kNeedles;
        }
        return kThermalFoliage;
    }
    if (HasAny(name, {"kmen", "kura", "bark", "trunk", "drev", "wood", "prkn", "plank", "tram", "fosn", "deck",
                      "plot", "fence"}) &&
        !HasAny(name, {"woodland", "wood_l"}))
    {
        return kThermalWood;
    }
    if (HasAny(name, {"silnic", "asfalt", "asphalt", "road", "runway", "draha", "dalnic", "tarmac", "highway", "letist"}))
    {
        return kThermalAsphalt;
    }
    if (HasAny(name, {"cest", "path", "polni", "blato", "mud", "hlina", "dirt", "pisek", "sand", "prach", "dust"}) &&
        !HasAny(name, {"track_mark"}))
    {
        return kThermalSoil;
    }
    if (HasAny(name, {"plech", "tin_", "_tin", "sheet", "vlnit", "corrug", "zinc"}))
    {
        return kThermalSheet;
    }
    if (HasAny(name, {"beton", "concrete", "kamen", "stone", "skal", "rock", "cihl", "brick", "zed", "wall", "omit",
                      "plaster", "dlazb", "pave", "chodnik", "curb", "obrubn", "most", "bridge", "tasky", "taska",
                      "tile", "strech", "roof"}))
    {
        return kThermalStone;
    }
    if (name.rfind("stan", 0) == 0 || HasAny(name, {"tent", "plach", "canvas", "camonet", "maskovac"}))
    {
        return kThermalCloth;
    }
    if (HasAny(name, {"trava", "grass", "pole", "field", "obili", "crop", "louka", "meadow"}))
    {
        return kThermalGrass;
    }
    if (CornerCodedGround(name) || HasAny(name, {"les", "forest"}))
    {
        return kThermalGround;
    }
    (void)hasAlpha;
    return kThermalDefault;
}

} // namespace Poseidon::TextureBump
