#include "GhostReconCommand.hpp"
#include "ConfigCommand.hpp"
#include "PboCommand.hpp"

#include <Poseidon/Asset/Formats/GhostRecon/GhostReconCamo.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconConvert.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconIronSights.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconSight.hpp>
#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>
#include <Poseidon/Asset/Formats/P3D/OdolToMlod.hpp>
#include <Poseidon/Asset/Formats/P3D/ODOLLoader.hpp>
#include <Poseidon/Asset/Formats/RTM/RTMReader.hpp>
#include <Poseidon/Audio/Streaming/WaveStream.hpp>
// (windows.h's, through WaveStream.hpp: names used here)
#undef near
#undef far
#include <Poseidon/Graphics/Textures/Image.hpp>
#include <Poseidon/Graphics/Textures/ImageContainer.hpp>
#include <Poseidon/Graphics/Textures/PAADecoder.hpp>
#include <Poseidon/Graphics/Textures/PAAEncoder.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>

#include <CLI/App.hpp>
#include <CLI/Option.hpp>
#include <CLI/Validators.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <cstring>
#include <sstream>
#include <cmath>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace GR = Poseidon::Asset::Formats::GhostRecon;

namespace PoseidonTools
{
namespace
{
std::vector<uint8_t> ReadFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        throw std::runtime_error("cannot open " + path.string());
    }
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string Ext(const fs::path& path)
{
    return Lower(path.extension().string());
}

void PrintModel(const GR::Model& m)
{
    std::cout << "Materials: " << m.materials.size() << ", textures: " << m.textures.size() << std::endl;
    for (const auto& t : m.textures)
    {
        std::cout << "  texture " << t.name << std::endl;
    }
    GR::Vec3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (const auto& o : m.objects)
    {
        size_t faces = 0;
        for (const auto& mesh : o.meshes)
        {
            faces += mesh.faces.size();
        }
        std::cout << "Object '" << o.name << "': " << o.positions.size() << " vertices, " << o.meshes.size()
                  << " meshes, " << faces << " triangles" << std::endl;
        for (const auto& mesh : o.meshes)
        {
            GR::Vec3 mlo{FLT_MAX, FLT_MAX, FLT_MAX}, mhi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
            for (const auto& f : mesh.faces)
            {
                for (auto i : f.position)
                {
                    const GR::Vec3& p = o.positions[i];
                    mlo = {std::min(mlo.x, p.x), std::min(mlo.y, p.y), std::min(mlo.z, p.z)};
                    mhi = {std::max(mhi.x, p.x), std::max(mhi.y, p.y), std::max(mhi.z, p.z)};
                }
            }
            std::cout << "  mesh: " << mesh.faces.size() << " triangles, material " << mesh.materialIndex << " ("
                      << (mesh.materialIndex < m.materials.size() ? m.materials[mesh.materialIndex].name : "?")
                      << "), texture " << mesh.textureIndex << ", (" << mlo.x << ", " << mlo.y << ", " << mlo.z
                      << ") - (" << mhi.x << ", " << mhi.y << ", " << mhi.z << ")" << std::endl;
        }
        GR::Vec3 olo{FLT_MAX, FLT_MAX, FLT_MAX}, ohi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
        for (const auto& p : o.positions)
        {
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
            olo = {std::min(olo.x, p.x), std::min(olo.y, p.y), std::min(olo.z, p.z)};
            ohi = {std::max(ohi.x, p.x), std::max(ohi.y, p.y), std::max(ohi.z, p.z)};
        }
        std::cout << "  bounds (" << olo.x << ", " << olo.y << ", " << olo.z << ") - (" << ohi.x << ", " << ohi.y
                  << ", " << ohi.z << ")" << std::endl;
    }
    std::cout << "Bounds: (" << lo.x << ", " << lo.y << ", " << lo.z << ") - (" << hi.x << ", " << hi.y << ", " << hi.z
              << ")" << std::endl;
    for (const auto& p : m.points)
    {
        std::cout << "Point '" << p.name << "' at (" << p.position.x << ", " << p.position.y << ", " << p.position.z
                  << ")" << std::endl;
    }
    if (!m.bones.empty())
    {
        std::cout << "Bones: " << m.bones.size() << std::endl;
        for (const auto& b : m.bones)
        {
            std::cout << "  " << b.name << " (parent " << (b.parent >= 0 ? m.bones[b.parent].name : "-") << ") pos ("
                      << b.position.x << ", " << b.position.y << ", " << b.position.z << ") rot (" << b.rotation.x
                      << ", " << b.rotation.y << ", " << b.rotation.z << ", " << b.rotation.w << ")" << std::endl;
        }
        std::cout << "Skinned vertices: " << m.skin.size() << std::endl;
        std::map<size_t, int> influenceCounts;
        std::map<std::string, int> boneVertices;
        int badSums = 0;
        for (const auto& [vertex, influences] : m.skin)
        {
            influenceCounts[influences.size()]++;
            float sum = 0;
            for (const auto& inf : influences)
            {
                sum += inf.weight;
                boneVertices[m.bones[inf.bone].name]++;
            }
            badSums += (sum < 0.98f || sum > 1.02f) ? 1 : 0;
        }
        for (const auto& [count, n] : influenceCounts)
        {
            std::cout << "  " << n << " vertices with " << count << " influences" << std::endl;
        }
        for (const auto& [bone, n] : boneVertices)
        {
            std::cout << "  " << bone << " moves " << n << " vertices" << std::endl;
        }
        std::cout << "  weights not summing to 1: " << badSums << std::endl;
        auto world = GR::BindPose(m);
        std::cout << "Bind pose (world):" << std::endl;
        for (size_t i = 0; i < m.bones.size(); i++)
        {
            std::cout << "  " << m.bones[i].name << " at (" << world[i].m[9] << ", " << world[i].m[10] << ", "
                      << world[i].m[11] << ")" << std::endl;
        }
    }
}

void SetupScan(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("scan", "Parse every texture, model and animation under a Ghost Recon folder");
    static std::string dir;
    static int showErrors = 10;
    cmd->add_option("directory", dir, "Ghost Recon install folder")->required()->check(CLI::ExistingDirectory);
    cmd->add_option("--errors", showErrors, "How many failures to list per type");
    cmd->callback(
        []()
        {
            struct Stats
            {
                int ok = 0, failed = 0;
                std::vector<std::string> errors;
            };
            std::map<std::string, Stats> stats;
            for (const auto& entry : fs::recursive_directory_iterator(dir))
            {
                if (!entry.is_regular_file())
                {
                    continue;
                }
                std::string ext = Ext(entry.path());
                if (ext != ".rsb" && ext != ".qob" && ext != ".chr" && ext != ".bmf" && ext != ".gun" &&
                    ext != ".kit" && ext != ".atr")
                {
                    continue;
                }
                Stats& s = stats[ext];
                try
                {
                    auto data = ReadFile(entry.path());
                    if (ext == ".rsb")
                    {
                        GR::ReadRsb(data);
                    }
                    else if (ext == ".qob")
                    {
                        GR::ReadQob(data);
                    }
                    else if (ext == ".chr")
                    {
                        GR::ReadChr(data);
                    }
                    else if (ext == ".bmf")
                    {
                        GR::ReadBmf(data);
                    }
                    else
                    {
                        GR::ReadTextFile(std::string(data.begin(), data.end()));
                    }
                    s.ok++;
                }
                catch (const std::exception& e)
                {
                    s.failed++;
                    if (static_cast<int>(s.errors.size()) < showErrors)
                    {
                        s.errors.push_back(fs::relative(entry.path(), dir).string() + ": " + e.what());
                    }
                }
            }
            for (const auto& [ext, s] : stats)
            {
                std::cout << ext << ": " << s.ok << " ok, " << s.failed << " failed" << std::endl;
                for (const auto& e : s.errors)
                {
                    std::cout << "  " << e << std::endl;
                }
            }
        });
}

void SetupInfo(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("info", "Describe one Ghost Recon file (.rsb, .qob, .chr, .bmf)");
    static std::string input;
    cmd->add_option("input", input, "File")->required()->check(CLI::ExistingFile);
    cmd->callback(
        []()
        {
            try
            {
                auto data = ReadFile(input);
                std::string ext = Ext(input);
                if (ext == ".rsb")
                {
                    auto img = GR::ReadRsb(data);
                    std::cout << "RSB v" << img.version << " " << img.width << "x" << img.height << " bits "
                              << img.bitsRed << "/" << img.bitsGreen << "/" << img.bitsBlue << "/" << img.bitsAlpha
                              << (img.dxtType >= 0 ? " DXT" + std::to_string(img.dxtType) : "") << std::endl;
                }
                else if (ext == ".qob")
                {
                    GR::Model qob = GR::ReadQob(data);
                    PrintModel(qob);
                    // its height along its length (a weapon: barrel +Y, top +Z), every 2 cm
                    std::map<int, float> top;
                    for (const auto& obj : qob.objects)
                    {
                        for (const auto& p : obj.positions)
                        {
                            int bin = static_cast<int>(std::floor(p.y / 0.02f));
                            top[bin] = top.count(bin) ? std::max(top[bin], p.z) : p.z;
                        }
                    }
                    std::cout << "Profile (y: top z):";
                    for (const auto& [bin, z] : top)
                    {
                        std::cout << " " << bin * 0.02f << ":" << z;
                    }
                    std::cout << std::endl;
                }
                else if (ext == ".chr")
                {
                    PrintModel(GR::ReadChr(data));
                }
                else if (ext == ".map")
                {
                    PrintModel(GR::ReadMap(data));
                }
                else if (ext == ".pob")
                {
                    size_t list = 0;
                    PrintModel(GR::ReadPob(data, &list));
                    // the object list, raw (to decode the hierarchy)
                    std::cout << "Object list at " << list << ", " << data.size() - list << " bytes:" << std::endl;
                    for (size_t i = list; i < data.size(); i += 16)
                    {
                        char line[160];
                        int n = std::snprintf(line, sizeof(line), "  %6zu ", i);
                        for (size_t j = i; j < i + 16 && j < data.size(); j++)
                        {
                            n += std::snprintf(line + n, sizeof(line) - n, "%02x ", data[j]);
                        }
                        n += std::snprintf(line + n, sizeof(line) - n, " ");
                        for (size_t j = i; j < i + 16 && j < data.size(); j++)
                        {
                            line[n++] = data[j] >= 32 && data[j] < 127 ? char(data[j]) : '.';
                        }
                        line[n] = 0;
                        std::cout << line << std::endl;
                    }
                }
                else if (ext == ".bmf")
                {
                    auto anim = GR::ReadBmf(data);
                    std::cout << "Length " << anim.Seconds() << " s at " << GR::AnimationFps << " fps, "
                              << anim.frameCount << " frames, " << anim.tracks.size() << " bones" << std::endl;
                    uint32_t lastTick = 0;
                    for (const auto& t : anim.tracks)
                    {
                        for (const auto& k : t.rotations)
                        {
                            lastTick = std::max(lastTick, k.tick);
                        }
                        for (const auto& k : t.positions)
                        {
                            lastTick = std::max(lastTick, k.tick);
                        }
                    }
                    std::cout << "Last key at tick " << lastTick << std::endl;
                    for (const auto& t : anim.tracks)
                    {
                        std::cout << "  " << t.bone << ": " << t.positions.size() << " position keys, "
                                  << t.rotations.size() << " rotation keys" << std::endl;
                        // a keyed position (the root's travel): a few samples
                        for (size_t k = 0; k < t.positions.size(); k += std::max<size_t>(1, t.positions.size() / 6))
                        {
                            const auto& key = t.positions[k];
                            std::cout << "    tick " << key.tick << ": (" << key.position.x << ", " << key.position.y
                                      << ", " << key.position.z << ")" << std::endl;
                        }
                        if (!t.positions.empty())
                        {
                            const auto& key = t.positions.back();
                            std::cout << "    tick " << key.tick << ": (" << key.position.x << ", " << key.position.y
                                      << ", " << key.position.z << ")" << std::endl;
                        }
                    }
                }
                else
                {
                    std::cerr << "Unsupported file type" << std::endl;
                    throw CLI::RuntimeError(1);
                }
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}

void SetupTexture(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("texture", "Convert an RSB texture to PNG/TGA/BMP or PAA");
    static std::string input, output, format;
    cmd->add_option("input", input, "RSB file")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Output file (.paa, .png, .tga, .bmp)")->required();
    cmd->add_option("-f,--format", format, "PAA pixel format (default ARGB4444 with alpha, DXT1 without)");
    cmd->callback(
        []()
        {
            try
            {
                auto rsb = GR::ReadRsb(ReadFile(input));
                if (rsb.rgba.empty())
                {
                    std::cerr << "Error: block-compressed RSB textures are not supported yet" << std::endl;
                    throw CLI::RuntimeError(1);
                }
                auto img = Poseidon::Image::FromRGBA(rsb.width, rsb.height, rsb.rgba);
                std::string ext = Ext(output);
                if (ext == ".paa")
                {
                    auto fmt = rsb.bitsAlpha ? Poseidon::PixelFormat::ARGB4444 : Poseidon::PixelFormat::DXT1;
                    if (!format.empty())
                    {
                        auto* fi = Poseidon::PixelFormatRegistry::FindByName(format.c_str());
                        if (!fi || fi->paaMagic == 0)
                        {
                            std::cerr << "Error: unknown PAA pixel format " << format << std::endl;
                            throw CLI::RuntimeError(1);
                        }
                        fmt = fi->format;
                    }
                    if (!Poseidon::PAAEncoder::WritePAA(output, img, fmt))
                    {
                        std::cerr << "Error: failed to write " << output << std::endl;
                        throw CLI::RuntimeError(1);
                    }
                }
                else if (!img.Save(output))
                {
                    std::cerr << "Error: failed to write " << output << std::endl;
                    throw CLI::RuntimeError(1);
                }
                std::cout << input << " -> " << output << " (" << rsb.width << "x" << rsb.height << ")" << std::endl;
            }
            catch (const CLI::RuntimeError&)
            {
                throw;
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}
// Folder holding Data/ and Mods/, found by walking up from a file inside it.
fs::path FindInstallRoot(const fs::path& file)
{
    for (fs::path p = fs::absolute(file).parent_path(); !p.empty(); p = p.parent_path())
    {
        if (fs::exists(p / "Mods") && fs::exists(p / "Data"))
        {
            return p;
        }
        if (p == p.root_path())
        {
            break;
        }
    }
    return {};
}

// Locates a texture by file name, preferring the model's own mod folder.
fs::path FindTexture(const fs::path& model, const fs::path& root, const std::string& name)
{
    std::string wanted = Lower(name);
    std::vector<fs::path> roots;
    for (fs::path p = fs::absolute(model).parent_path(); !p.empty(); p = p.parent_path())
    {
        roots.push_back(p);
        if (p == root || p == p.root_path())
        {
            break;
        }
    }
    for (const auto& base : roots)
    {
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(base, ec); it != fs::recursive_directory_iterator(); ++it)
        {
            if (it->is_regular_file() && Lower(it->path().filename().string()) == wanted)
            {
                return it->path();
            }
        }
    }
    return {};
}

void SetupModel(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("model", "Convert a QOB or CHR model (and its textures) to an MLOD P3D");
    static std::string input, output, prefix = "gr\\", texturesOut;
    static float scale = 0;
    cmd->add_option("input", input, "QOB or CHR file")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Output .p3d")->required();
    cmd->add_option("--prefix", prefix, "Texture path prefix inside the game (default gr\\)");
    cmd->add_option("--textures", texturesOut,
                    "Folder the prefix maps to; referenced RSB textures are converted there as PAA");
    cmd->add_option("--scale", scale, "Scale to metres (default 1 for QOB, 0.01 for CHR)");
    cmd->callback(
        []()
        {
            try
            {
                std::string ext = Ext(input);
                auto data = ReadFile(input);
                bool chr = ext == ".chr";
                GR::Model model = chr ? GR::ReadChr(data) : GR::ReadQob(data);

                GR::ConvertOptions options;
                options.scale = scale > 0 ? scale : (chr ? GR::CharacterScale : 1.0f);
                options.texturePath = [](const std::string& name)
                {
                    std::string path = prefix + Lower(fs::path(name).stem().string()) + ".paa";
                    if (path.size() > 31)
                    {
                        throw std::runtime_error("texture path longer than 31 characters: " + path);
                    }
                    return path;
                };

                std::vector<Poseidon::Asset::Formats::MLOD::WriterLod> lods;
                lods.push_back(GR::ToVisualLod(model, options));
                auto memory = GR::ToMemoryLod(model, options);
                if (!memory.points.empty())
                {
                    lods.push_back(std::move(memory));
                }
                auto bytes = Poseidon::Asset::Formats::MLOD::WriteMlod(lods);
                std::ofstream out(output, std::ios::binary);
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                if (!out)
                {
                    throw std::runtime_error("cannot write " + output);
                }
                std::cout << input << " -> " << output << " (" << lods[0].points.size() << " points, "
                          << lods[0].faces.size() << " faces, " << lods[0].selections.size() << " bone selections)"
                          << std::endl;

                if (!texturesOut.empty())
                {
                    fs::path root = FindInstallRoot(input);
                    fs::create_directories(texturesOut);
                    std::vector<std::string> done;
                    for (const auto& t : model.textures)
                    {
                        std::string stem = Lower(fs::path(t.name).stem().string());
                        if (std::find(done.begin(), done.end(), stem) != done.end())
                        {
                            continue;
                        }
                        done.push_back(stem);
                        fs::path src = FindTexture(input, root, t.name);
                        if (src.empty())
                        {
                            std::cerr << "  warning: texture " << t.name << " not found" << std::endl;
                            continue;
                        }
                        auto rsb = GR::ReadRsb(ReadFile(src));
                        if (rsb.rgba.empty())
                        {
                            std::cerr << "  warning: " << t.name << " is block compressed, skipped" << std::endl;
                            continue;
                        }
                        auto img = Poseidon::Image::FromRGBA(rsb.width, rsb.height, rsb.rgba);
                        fs::path dst = fs::path(texturesOut) / (stem + ".paa");
                        auto fmt = rsb.bitsAlpha ? Poseidon::PixelFormat::ARGB4444 : Poseidon::PixelFormat::DXT1;
                        if (!Poseidon::PAAEncoder::WritePAA(dst.string(), img, fmt))
                        {
                            throw std::runtime_error("cannot write " + dst.string());
                        }
                        std::cout << "  " << src.filename().string() << " -> " << dst.string() << std::endl;
                    }
                }
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}
// A character texture's name in the mod, short enough for the engine's 31-
// character texture paths (`ice_rebel_georgian_body_1ver` -> `geo_body_1ver`).
std::string ShortStem(const std::string& texture)
{
    std::string stem = Lower(fs::path(texture).stem().string());
    // Island Thunder's "_body_cuba" textures
    const std::string cuba = "_body_cuba";
    if (stem.size() > cuba.size() && stem.compare(stem.size() - cuba.size(), cuba.size(), cuba) == 0)
    {
        stem = stem.substr(0, stem.size() - cuba.size()) + "_c";
    }
    for (auto [from, to] : {std::pair<const char*, const char*>{"ice_rebel_georgian_", "geo_"},
                            {"buzz_gordon_", "gordon_"},
                            {"ice_rebel_", "reb_"},
                            {"jackstone_", "stone_"},
                            {"jack_stone_", "stone_"},
                            {"scott_ibrahim_", "ibrahim_"},
                            {"henry_ramirez_", "ramirez_"},
                            {"nigel_tunney_", "tunney_"},
                            {"klaus_henkel_", "henkel_"},
                            {"will_jacobs_", "jacobs_"},
                            {"npc_us_pilots_", "pilot_"},
                            {"rs_winter_", ""}})
    {
        if (stem.rfind(from, 0) == 0)
        {
            return to + stem.substr(std::strlen(from));
        }
    }
    return stem;
}

// A see-through texture made a cut-out: each texel fully solid or fully clear
// (alpha at half). The engine draws a texture with partly clear texels (over 2%)
// as glass, sorted by object and not blocking what is behind it, so the leaf
// cards of a tree or the strands of a ghillie suit, overlapping in one model,
// erased each other and showed the ground through; cut-outs are alpha-tested
// and occlude, like the stock foliage. The colour of the cleared texels is
// kept (filtering at the edges blends it in).
void MakeCutout(std::vector<uint8_t>& rgba, int width = 0, int height = 0)
{
    for (size_t i = 3; i < rgba.size(); i += 4)
    {
        rgba[i] = rgba[i] >= 128 ? 255 : 0;
    }
    if (width <= 0 || height <= 0 || static_cast<size_t>(width) * height * 4 != rgba.size())
    {
        return;
    }
    // the clear texels take the colour of the solid ones next to them (grown
    // outward a texel at a time, then the rest the mean solid colour): filtering
    // and the smaller mipmaps mix the clear texels' colour into the edges, and
    // Ghost Recon leaves it white or grey, which fringed the leaves light
    std::vector<uint8_t> filled(static_cast<size_t>(width) * height);
    double sum[3] = {0, 0, 0};
    size_t solid = 0;
    for (size_t p = 0; p < filled.size(); p++)
    {
        filled[p] = rgba[p * 4 + 3] != 0;
        if (filled[p])
        {
            for (int c = 0; c < 3; c++)
            {
                sum[c] += rgba[p * 4 + c];
            }
            solid++;
        }
    }
    if (solid == 0 || solid == filled.size())
    {
        return;
    }
    for (int pass = 0; pass < 16; pass++)
    {
        std::vector<uint8_t> next = filled;
        bool grew = false;
        for (int y = 0; y < height; y++)
        {
            for (int x = 0; x < width; x++)
            {
                const size_t p = static_cast<size_t>(y) * width + x;
                if (filled[p])
                {
                    continue;
                }
                int acc[3] = {0, 0, 0}, n = 0;
                for (int dy = -1; dy <= 1; dy++)
                {
                    for (int dx = -1; dx <= 1; dx++)
                    {
                        const int nx = (x + dx + width) % width, ny = (y + dy + height) % height;
                        const size_t q = static_cast<size_t>(ny) * width + nx;
                        if (filled[q])
                        {
                            for (int c = 0; c < 3; c++)
                            {
                                acc[c] += rgba[q * 4 + c];
                            }
                            n++;
                        }
                    }
                }
                if (n > 0)
                {
                    for (int c = 0; c < 3; c++)
                    {
                        rgba[p * 4 + c] = static_cast<uint8_t>(acc[c] / n);
                    }
                    next[p] = 1;
                    grew = true;
                }
            }
        }
        filled.swap(next);
        if (!grew)
        {
            break;
        }
    }
    for (size_t p = 0; p < filled.size(); p++)
    {
        if (!filled[p])
        {
            for (int c = 0; c < 3; c++)
            {
                rgba[p * 4 + c] = static_cast<uint8_t>(sum[c] / solid);
            }
        }
    }
}

// Textures the user can replace (upscaled, repainted): `gr mod` writes each
// Ghost Recon texture it converts to <mod>\textures\default\<category>\<name>.png
// (<name>: the texture's file name, prefixed it_ for Island Thunder's weapons),
// and a picture in <mod>\textures (any subfolder, PNG, any size; "_upscaled"
// at the end of its name is ignored) whose name is the texture's, or ends with
// "_" and the texture's (as "ica_us_rifleman_ica_us_rifleman_body_upscaled"),
// is used instead; of several, the newest. Empty: off.
fs::path GTextureFolder;

std::string NormalisedTextureName(const fs::path& file)
{
    std::string n = Lower(file.stem().string());
    for (const char* tail : {"_upscaled", "-upscaled", " upscaled"})
    {
        const std::string t = tail;
        if (n.size() > t.size() && n.compare(n.size() - t.size(), t.size(), t) == 0)
        {
            n = n.substr(0, n.size() - t.size());
        }
    }
    return n;
}

// The user's picture for a texture (`raw`: its file name without extension,
// lower case; `prefix`: it_ for Island Thunder's own versions), or empty.
fs::path TextureOverride(const std::string& raw, const std::string& prefix)
{
    if (GTextureFolder.empty() || !fs::exists(GTextureFolder))
    {
        return {};
    }
    static std::vector<std::pair<std::string, fs::path>> files;
    static bool listed = false;
    if (!listed)
    {
        listed = true;
        for (auto it = fs::recursive_directory_iterator(GTextureFolder); it != fs::recursive_directory_iterator();
             ++it)
        {
            const fs::path rel = fs::relative(it->path(), GTextureFolder);
            if (!it->is_regular_file() || Lower(rel.begin()->string()) == "default" ||
                Lower(it->path().extension().string()) != ".png")
            {
                continue;
            }
            files.push_back({NormalisedTextureName(it->path()), it->path()});
        }
    }
    const bool island = prefix == "it_";
    auto endsWith = [](const std::string& s, const std::string& tail)
    { return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0; };
    fs::path best;
    fs::file_time_type bestTime;
    for (const auto& [name, path] : files)
    {
        if (island ? (name == "it_" + raw || endsWith(name, "_it_" + raw))
                   : (name.rfind("it_", 0) != 0 && (name == raw || endsWith(name, "_" + raw))))
        {
            const auto time = fs::last_write_time(path);
            if (best.empty() || time > bestTime)
            {
                best = path;
                bestTime = time;
            }
        }
    }
    return best;
}

// `prefix` keeps apart textures of different character sets that share a
// file name (every set has its own head.rsb). `cutout`: see-through textures
// become cut-outs (MakeCutout), for foliage and characters. `category`: the
// subfolder of <mod>\textures\default the textures are exposed in.
// One Ghost Recon texture (`src`, an RSB) as `dst` (PAA), exposed and
// overridden as ConvertTextures does; `raw`: the name it is exposed and
// overridden by (empty: its file name).
// `image`: the picture instead of the file's (a stand-in for a missing
// texture: not exposed, only overridden).
void ConvertTextureFile(const fs::path& src, const fs::path& dst, const std::string& prefix, bool cutout,
                        const std::string& category, std::string raw = "", const GR::RsbImage* image = nullptr)
{
    {
        const std::string name = src.filename().string();
        auto rsb = image ? *image : GR::ReadRsb(ReadFile(src));
        if (rsb.rgba.empty())
        {
            std::cerr << "  warning: " << name << " is block compressed, skipped" << std::endl;
            return;
        }
        // A one-word name (head) is shared by different pictures in different
        // character folders: it is named after its folder (allied_head), and
        // the same picture found again under another name keeps the first.
        if (raw.empty())
        {
            raw = Lower(src.stem().string());
        }
        if (raw.find('_') == std::string::npos)
        {
            static std::map<std::vector<uint8_t>, std::string> seen;
            raw = seen.try_emplace(rsb.rgba, Lower(src.parent_path().filename().string()) + "_" + raw).first->second;
        }
        if (!GTextureFolder.empty() && !category.empty() && !image)
        {
            const std::string exposedPrefix = prefix == "it_" ? "it_" : "";
            const fs::path exposed = GTextureFolder / "default" / category / (exposedPrefix + raw + ".png");
            if (!fs::exists(exposed))
            {
                fs::create_directories(exposed.parent_path());
                Poseidon::Image::FromRGBA(rsb.width, rsb.height, rsb.rgba).Save(exposed.string());
            }
        }
        bool overridden = false;
        if (const fs::path mine = TextureOverride(raw, prefix); !mine.empty())
        {
            const Poseidon::Image img = Poseidon::Image::FromFile(mine.string()).ToRGBA();
            if (img.valid())
            {
                rsb.width = img.width();
                rsb.height = img.height();
                rsb.rgba = img.data();
                bool alpha = false;
                for (size_t i = 3; i < rsb.rgba.size() && !alpha; i += 4)
                {
                    alpha = rsb.rgba[i] < 255;
                }
                rsb.bitsAlpha = alpha ? 4 : 0;
                overridden = true;
                std::cout << "  " << name << ": using " << mine.filename().string() << std::endl;
            }
            else
            {
                std::cerr << "  warning: cannot read " << mine.string() << std::endl;
            }
        }
        if (cutout && rsb.bitsAlpha)
        {
            MakeCutout(rsb.rgba, rsb.width, rsb.height);
        }
        auto img = Poseidon::Image::FromRGBA(rsb.width, rsb.height, rsb.rgba);
        // ARGB4444 keeps the originals' alpha exactly; a user's picture keeps
        // its colours in DXT5.
        auto fmt = !rsb.bitsAlpha ? Poseidon::PixelFormat::DXT1
                   : overridden   ? Poseidon::PixelFormat::DXT5
                                  : Poseidon::PixelFormat::ARGB4444;
        if (!Poseidon::PAAEncoder::WritePAA(dst.string(), img, fmt))
        {
            throw std::runtime_error("cannot write " + dst.string());
        }
        std::cout << "  " << src.filename().string() << " -> " << dst.string() << std::endl;
    }
}

void ConvertTextures(const GR::Model& model, const fs::path& source, const std::string& folder,
                     const std::string& prefix = "", bool cutout = false, const std::string& category = "")
{
    fs::path root = FindInstallRoot(source);
    fs::create_directories(folder);
    for (size_t ti = 0; ti < model.textures.size(); ti++)
    {
        const auto& t = model.textures[ti];
        fs::path dst = fs::path(folder) / (prefix + ShortStem(t.name) + ".paa");
        if (fs::exists(dst))
        {
            continue;
        }
        fs::path src = FindTexture(source, root, t.name);
        if (src.empty())
        {
            std::cerr << "  warning: texture " << t.name << " not found" << std::endl;
            // A texture the game never shipped (Desert Siege's PKM): a plain
            // gunmetal stand-in, and the model's UV layout exposed as
            // <name>_uv.png to paint one on (picked up as <name>.png).
            const std::string raw = Lower(fs::path(t.name).stem().string());
            if (!GTextureFolder.empty() && !category.empty())
            {
                const int size = 1024;
                std::vector<uint8_t> uv(size * size * 4, 0);
                for (size_t p = 0; p < uv.size(); p += 4)
                {
                    uv[p] = uv[p + 1] = uv[p + 2] = 40;
                    uv[p + 3] = 255;
                }
                auto plot = [&](float u, float v)
                {
                    const int x = static_cast<int>(u * size), y = static_cast<int>(v * size);
                    if (x >= 0 && y >= 0 && x < size && y < size)
                    {
                        uint8_t* px = &uv[(static_cast<size_t>(y) * size + x) * 4];
                        px[0] = px[1] = px[2] = 230;
                    }
                };
                for (const auto& object : model.objects)
                {
                    for (const auto& mesh : object.meshes)
                    {
                        if (mesh.textureIndex != static_cast<int>(ti))
                        {
                            continue;
                        }
                        for (const auto& face : mesh.faces)
                        {
                            for (int c = 0; c < 3; c++)
                            {
                                const GR::Vec2 a = mesh.uvs[face.corner[c]], b = mesh.uvs[face.corner[(c + 1) % 3]];
                                const int steps = 2 * size;
                                for (int s = 0; s <= steps; s++)
                                {
                                    const float f = static_cast<float>(s) / steps;
                                    plot(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f);
                                }
                            }
                        }
                    }
                }
                const fs::path template_ = GTextureFolder / "default" / category / (raw + "_uv.png");
                fs::create_directories(template_.parent_path());
                Poseidon::Image::FromRGBA(size, size, uv).Save(template_.string());
            }
            GR::RsbImage standIn;
            standIn.width = standIn.height = 8;
            standIn.rgba.assign(8 * 8 * 4, 255);
            for (size_t p = 0; p < standIn.rgba.size(); p += 4)
            {
                standIn.rgba[p] = 52;
                standIn.rgba[p + 1] = 54;
                standIn.rgba[p + 2] = 56;
            }
            ConvertTextureFile(fs::path(t.name), dst, prefix, cutout, category, raw, &standIn);
            continue;
        }
        ConvertTextureFile(src, dst, prefix, cutout, category);
    }
}

// The decoded image of each of a model's textures (empty when missing or
// block compressed).
std::vector<GR::RsbImage> LoadTextures(const GR::Model& model, const fs::path& source)
{
    fs::path root = FindInstallRoot(source);
    std::vector<GR::RsbImage> images;
    for (const auto& t : model.textures)
    {
        fs::path src = FindTexture(source, root, t.name);
        images.push_back(src.empty() ? GR::RsbImage{} : GR::ReadRsb(ReadFile(src)));
    }
    return images;
}

// A sight picture as the engine's optics overlay: one 4:3 quad (Draw2D scales
// it to the screen) showing `texture`.
std::vector<Poseidon::Asset::Formats::MLOD::WriterLod> SightOverlayLods(const std::string& texture)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    MLOD::WriterLod lod;
    lod.resolution = 1;
    lod.points = {{-2, -1.5f, 0, 0}, {2, -1.5f, 0, 0}, {2, 1.5f, 0, 0}, {-2, 1.5f, 0, 0}};
    lod.normals = {{0, 0, -1}};
    MLOD::WriterFace face;
    face.texture = texture;
    // (u runs right to left: Draw2D mirrors the quad)
    const float uv[4][2] = {{1, 1}, {0, 1}, {0, 0}, {1, 0}};
    for (int i = 0; i < 4; i++)
    {
        MLOD::WriterVertex v;
        v.point = i;
        v.normal = 0;
        v.u = uv[i][0];
        v.v = uv[i][1];
        face.vertices.push_back(v);
    }
    lod.faces.push_back(face);
    return {lod};
}

// Drawn sight pictures (GhostReconIronSights) by name, each with the zoom it is
// seen at: iron sights unmagnified (UnmagnifiedSightZoom), launcher telescopes
// at their real magnification. 0 = the weapon's own zoom.
constexpr float UnmagnifiedSightZoom = 0.35f;
struct SightSpec
{
    const char* name;
    GR::SightKind kind;
    float zoom;
};
const SightSpec SightSpecs[] = {
    {"m16", GR::SightKind::M16, 0},
    {"ak", GR::SightKind::AK, 0},
    {"mp5", GR::SightKind::MP5, 0},
    {"m249", GR::SightKind::M249, 0},
    {"mg3", GR::SightKind::MG3, 0},
    {"m60", GR::SightKind::M60, 0},
    {"m9", GR::SightKind::M9, 0},
    {"m1911", GR::SightKind::M1911, 0},
    {"law", GR::SightKind::LAW, UnmagnifiedSightZoom},
    {"rpg75", GR::SightKind::RPG75, UnmagnifiedSightZoom},
    {"carlgustav", GR::SightKind::CarlGustav, UnmagnifiedSightZoom / 3},  // 3x telescope
    {"fagot", GR::SightKind::Fagot, UnmagnifiedSightZoom / 10},           // 9Sh119, 10x
    {"at4", GR::SightKind::AT4, UnmagnifiedSightZoom},
    {"pgo", GR::SightKind::PGO, UnmagnifiedSightZoom / 2.7f},             // RPG-29's 1P38, 2.7x
    {"acog", GR::SightKind::ACOG, UnmagnifiedSightZoom / 4},              // ACOG TA01, 4x
    {"susat", GR::SightKind::SUSAT, UnmagnifiedSightZoom / 4},            // SUSAT L9A1, 4x
    {"aug", GR::SightKind::AUG, UnmagnifiedSightZoom / 1.5f},             // Steyr AUG, 1.5x
    {"g36", GR::SightKind::G36, UnmagnifiedSightZoom / 3},                // G36's HKV, 3x
    {"reflex", GR::SightKind::Reflex, 0},                                 // Trijicon reflex, 1x
    {"aimpoint", GR::SightKind::Aimpoint, 0},                             // Aimpoint (M68 CCO), 1x
    {"pvs4", GR::SightKind::PVS4, UnmagnifiedSightZoom / 3.6f},           // AN/PVS-4, 3.6x
    {"pso1", GR::SightKind::Blank, UnmagnifiedSightZoom / 4},              // PSO-1, 4x (no reticle drawn)
    {"okp7", GR::SightKind::OKP7, 0},                                     // OKP-7 reflex, 1x
    {"1p78", GR::SightKind::Kashtan, UnmagnifiedSightZoom / 2.8f},        // 1P78 Kashtan, 2.8x
    {"1pn58", GR::SightKind::PN58, UnmagnifiedSightZoom / 2.7f},          // 1PN58 night sight, 2.7x
};

const SightSpec& Sight(GR::SightKind kind)
{
    for (const SightSpec& s : SightSpecs)
    {
        if (s.kind == kind)
        {
            return s;
        }
    }
    throw std::runtime_error("no sight spec");
}

// The unguided anti-tank rounds, with their real muzzle velocities: none has
// a motor burning in flight (the LAW's and RPG-75's burn out in the tube; the
// Carl Gustav is a recoilless gun), so the mod gives their CfgAmmo no thrust
// (thrustTime=0) and the engine flies them as free-falling missiles: a
// ballistic arc, slowed along it by the engine's air friction (the ammo's
// sideAirFriction scales it).
struct UnguidedRound
{
    const char* ammo;     // CfgAmmo class
    const char* launcher; // CfgWeapons class (its initSpeed is the launch speed)
    float speed;          // m/s
    float airFriction;    // sideAirFriction
};
const UnguidedRound LawRound{"LAW", "LAWLauncher", 145, 0.15f};           // M72A2 LAW
const UnguidedRound Rpg75Round{"RPG", "RPGLauncher", 189, 0.12f};         // RPG-75
const UnguidedRound CarlGustavRound{"CarlGustav", "CarlGustavLauncher", 255, 0.08f}; // M2, FFV 551 HEAT
const UnguidedRound M136Round{"GR_M136", "GR_AT4", 285, 0.08f};                  // AT4 (M136), HEAT

// Where an unguided round is when it has flown `range` metres: how far below
// the line of departure (m), and when (s). The engine's free-fall missile
// (Missile::Simulate with thrustTime 0): gravity, and its friction along the
// flight path.
std::pair<float, float> RoundFlight(const UnguidedRound& round, float range)
{
    const float dt = 0.002f;
    float x = 0, y = 0, vx = round.speed, vy = 0, t = 0;
    while (x < range && t < 30)
    {
        float v = std::sqrt(vx * vx + vy * vy);
        float drag = round.airFriction * (v * v * v * 1e-5f + 0.01f * v * v + 2 * v) / 10;
        vx -= drag * vx / v * dt;
        vy -= (drag * vy / v + 9.81f) * dt;
        x += vx * dt;
        y += vy * dt;
        t += dt;
    }
    return {-y, t};
}

// Range marks for a sight: drop and 15 mph lead (mrad) every `step` metres.
std::vector<GR::RangeMark> RangeMarks(const UnguidedRound& round, float from, float to, float step)
{
    std::vector<GR::RangeMark> marks;
    for (float range = from; range <= to + 0.5f; range += step)
    {
        auto [drop, time] = RoundFlight(round, range);
        marks.push_back({range, drop / range * 1000, 6.7f * time / range * 1000});
    }
    return marks;
}

// The 5.56 mm M855's air drag (Calibres) and the M4's muzzle velocity (its
// .gun file's), for the ACOG's bullet-drop lines; BulletImpacts flies them.
constexpr float M855Drag = -0.00110f;
constexpr float M4MuzzleVelocity = 930.571f;
std::vector<GR::RangeMark> BulletImpacts(float muzzleVelocity, float sightHeight, float airFriction, float zero,
                                         const std::vector<float>& ranges);

// Draws a sight picture at `zoom` (tangent of half the 4:3 view).
std::vector<uint8_t> DrawSight(GR::SightKind kind, float zoom, int size = 1024)
{
    GR::IronSightOptions o;
    o.width = o.height = size;
    o.tanHalfFov = zoom;
    // Magnified scopes are drawn 4:3 (round) inside the engine's scope picture-in-picture;
    // other sights are stretched over the whole (16:9) screen.
    if (zoom <= Poseidon::WeaponHandling::ScopeZoomMax)
    {
        o.aspect = 4.0f / 3;
    }
    switch (kind)
    {
        // (the M72's range line: 50 to 350 m every 25 m)
        case GR::SightKind::LAW: o.marks = RangeMarks(LawRound, 50, 350, 25); break;
        case GR::SightKind::RPG75: o.marks = RangeMarks(Rpg75Round, 100, 300, 50); break;
        case GR::SightKind::CarlGustav: o.marks = RangeMarks(CarlGustavRound, 200, 700, 100); break;
        case GR::SightKind::PGO: o.marks = RangeMarks(Rpg75Round, 200, 500, 100); break; // the RPG's ammunition
        // where the M4's rounds strike, zeroed at 100 m on the chevron (the sight
        // 7 cm above the bore)
        case GR::SightKind::ACOG:
            o.marks = BulletImpacts(M4MuzzleVelocity, 0.07f, M855Drag, 100, {400, 500, 600, 700, 800});
            break;
        default: break;
    }
    return GR::DrawSightPicture(kind, o);
}

// Writes a sight picture into the mod as w\<file>.paa and its overlay model
// w\<file>.p3d; returns the modelOptics value for it.
// Sight pictures the user can edit: a picture saved as <mod>\sights\<file>.png
// (square, a power of two such as 2048; transparent where the view is clear)
// is used instead of the drawn one. `gr mod` writes each drawn picture to
// <mod>\sights\default\drawn\<file>.png and the one in use (drawn or edited)
// to <mod>\sights\default\<file>.png. Empty: off.
fs::path GSightFolder;

// Weapon models the user can edit: `gr mod` writes each converted weapon to
// <mod>\models\default\<file>.p3d (MLOD, every LOD with its selections and
// memory points: Object Builder, or Blender with the Arma Toolbox) and, for
// reference, <mod>\models\default\obj\<file>.obj with its textures; a model
// saved as <mod>\models\<file>.p3d is put in the mod instead. Empty: off.
fs::path GModelFolder;
bool GMi8Built = false; // (BuildMi8 made the Mi-8: its config written)
bool GMi24Built = false, GMi24PBuilt = false; // (BuildMi24 made gr_mi24v, gr_mi24p)
bool GBrdm2Built = false; // (BuildBrdm2 made gr_brdm2)
bool GAh64dBuilt = false; // (BuildAh64d made gr_ah64d)
bool GTankSightBuilt = false; // (BuildTankSightOverlay: the M1's and M60's sight without its reticle)
// the static NSV's seated gunner (his proxy's origin) from the gun's pivot, the
// gun pointing -z: the Mi-8's door gunner sits the same way at his gun
std::optional<GR::Vec3> GNsvSeatFromPivot;
// Weapons built from a .blend: their parts (the Blender objects, lower case:
// named selections the weapon's classes can hide), by weapon class.
std::map<std::string, std::vector<std::string>> GBlendParts;
// The medium-mount M2's seated gunner (BuildM2Medium): his state's class, which
// MakeMovesConfig writes among the stock M2 gunner's ("" none).
std::string GM2MediumMoves;
// Each weapon's firing modes as written in its class (variants rewrite them).
std::map<std::string, std::string> GModeText;

// A reticle as white light on the clear glass, its colour taken away (the mask
// round the view stays black), and a soft halo round its lines.
Poseidon::Image GlowingReticle(const Poseidon::Image& rgba)
{
    const int w = rgba.width(), h = rgba.height();
    std::vector<uint8_t> px = rgba.data();
    std::vector<float> glow(static_cast<size_t>(w) * h, 0.0f), line(glow.size(), 0.0f);
    for (int i = 0; i < w * h; i++)
    {
        const float v = std::max({px[4 * i], px[4 * i + 1], px[4 * i + 2]}) / 255.0f;
        glow[i] = v * px[4 * i + 3] / 255.0f;
        px[4 * i] = px[4 * i + 1] = px[4 * i + 2] = static_cast<uint8_t>(v * 255);
    }
    constexpr int Reach = 5;
    for (int pass = 0; pass < 2; pass++)
    {
        for (int y = 0; y < h; y++)
        {
            float sum = 0;
            for (int x = -Reach; x < w; x++)
            {
                if (x + Reach < w)
                {
                    sum += glow[static_cast<size_t>(y) * w + x + Reach];
                }
                if (x - Reach - 1 >= 0)
                {
                    sum -= glow[static_cast<size_t>(y) * w + x - Reach - 1];
                }
                if (x >= 0)
                {
                    line[static_cast<size_t>(y) * w + x] = sum / (2 * Reach + 1);
                }
            }
        }
        for (int x = 0; x < w; x++)
        {
            float sum = 0;
            for (int y = -Reach; y < h; y++)
            {
                if (y + Reach < h)
                {
                    sum += line[static_cast<size_t>(y + Reach) * w + x];
                }
                if (y - Reach - 1 >= 0)
                {
                    sum -= line[static_cast<size_t>(y - Reach - 1) * w + x];
                }
                if (y >= 0)
                {
                    glow[static_cast<size_t>(y) * w + x] = sum / (2 * Reach + 1);
                }
            }
        }
    }
    for (int i = 0; i < w * h; i++)
    {
        const int halo = static_cast<int>(std::min(1.0f, glow[i] * 2.2f) * 150);
        if (px[4 * i + 3] < 128 && halo > px[4 * i + 3])
        {
            px[4 * i] = px[4 * i + 1] = px[4 * i + 2] = 255;
            px[4 * i + 3] = static_cast<uint8_t>(halo);
        }
    }
    return Poseidon::Image::FromRGBA(w, h, std::move(px));
}

std::string WriteSight(const fs::path& staging, GR::SightKind kind, float zoom, const std::string& file)
{
    // sights over the whole screen 2048 pixels, about the screen's own (crisp at
    // 1080p and up); scopes, drawn in the engine's picture-in-picture, 1024
    const int size = zoom <= Poseidon::WeaponHandling::ScopeZoomMax ? 1024 : 2048;
    auto img = Poseidon::Image::FromRGBA(size, size, DrawSight(kind, zoom, size));
    if (!GSightFolder.empty())
    {
        fs::create_directories(GSightFolder / "default" / "drawn");
        img.Save((GSightFolder / "default" / "drawn" / (file + ".png")).string());
        const fs::path edited = GSightFolder / (file + ".png");
        if (fs::exists(edited))
        {
            Poseidon::Image mine = Poseidon::Image::FromFile(edited.string());
            if (mine.valid())
            {
                img = mine.ToRGBA();
                std::cout << "  sight " << file << ": using " << edited.string() << std::endl;
            }
            else
            {
                std::cerr << "  warning: cannot read " << edited.string() << ", using the drawn sight" << std::endl;
            }
        }
    }
    // a night sight's reticle is drawn in the tube's colour by the engine: the
    // picture holds only how bright it is, with a soft glow round it
    if (kind == GR::SightKind::PN58 || kind == GR::SightKind::PVS4)
    {
        img = GlowingReticle(img.ToRGBA());
    }
    if (!GSightFolder.empty())
    {
        img.Save((GSightFolder / "default" / (file + ".png")).string()); // the picture in use
    }
    // The texture keeps 4 bits a channel: an edited picture (a photograph, a
    // painting) is put on those levels here with an ordered dither, the same on
    // every channel (greys stay grey, not tinted), alpha too, so its gradients
    // and soft edges survive instead of banding (drawn pictures are on them
    // already)
    {
        img = img.ToRGBA();
        std::vector<uint8_t> px = img.data();
        const int iw = img.width();
        static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
        for (size_t i = 0; i < px.size() / 4; i++)
        {
            const int x = static_cast<int>(i % iw), y = static_cast<int>(i / iw);
            const float d = (bayer[y % 4][x % 4] + 0.5f) / 16;
            for (int c = 0; c < 4; c++)
            {
                const int n = static_cast<int>(std::floor(px[i * 4 + c] / 255.0f * 15 + 1e-4f + d * 0.999f));
                px[i * 4 + c] = static_cast<uint8_t>(std::min(n, 15) * 17);
            }
        }
        img = Poseidon::Image::FromRGBA(img.width(), img.height(), px);
    }
    std::string paa = (staging / "w" / (file + ".paa")).string();
    if (!Poseidon::PAAEncoder::WritePAA(paa, img, Poseidon::PixelFormat::ARGB4444))
    {
        throw std::runtime_error("cannot write " + paa);
    }
    auto overlay = Poseidon::Asset::Formats::MLOD::WriteMlod(SightOverlayLods("gr\\w\\" + file + ".paa"));
    std::ofstream(staging / "w" / (file + ".p3d"), std::ios::binary)
        .write(reinterpret_cast<const char*>(overlay.data()), static_cast<std::streamsize>(overlay.size()));
    return "\\gr\\w\\" + file;
}

// Wavefront OBJ of a QOB (with its .mtl and PNG textures next to it), for
// looking at a model in any 3D viewer (Windows' 3D Viewer included). Y up,
// metres; Ghost Recon's weapons face +Y, so the barrel points away (-Z).
// A character (CHR) as OBJ, standing in Ghost Recon's relaxed stance (its
// standing legs, 001_tum_base, and the lowered-weapon upper body,
// 089_tsm_base, first frame), Y up, facing -Z, in metres; its textures as PNG
// (alpha kept: a ghillie's strands, hair).
void WriteCharacterObj(const std::string& input, const std::string& output, const std::string& pose = "",
                       float armsForward = 0)
{
    GR::Model model = GR::ReadChr(ReadFile(input));
    const fs::path motion = FindInstallRoot(input) / "Data" / "Motion";
    // `pose`: a whole-body animation (Data/Motion, no .bmf) instead of the relaxed stance
    const GR::Animation legs = GR::ReadBmf(ReadFile(motion / ((pose.empty() ? "001_tum_base" : pose) + ".bmf")));
    const GR::Animation upper = GR::ReadBmf(ReadFile(motion / "089_tsm_base.bmf"));
    GR::WeaponPlacement placement;
    placement.armsForward = armsForward;
    const GR::RtmAnimation rtm =
        GR::ToRtm(model, legs, GR::CharacterScale, false, pose.empty() ? &upper : nullptr, placement);
    const GR::RtmPhase& phase = rtm.phases.front();
    GR::ConvertOptions options;
    options.scale = GR::CharacterScale;
    options.texturePath = [&model](const std::string& name)
    {
        for (size_t t = 0; t < model.textures.size(); t++)
        {
            if (model.textures[t].name == name)
            {
                return std::to_string(t);
            }
        }
        return std::string("0");
    };
    auto lod = GR::ToVisualLod(model, options);
    const float lift = GR::SoldierLift(model, GR::CharacterScale);
    std::vector<GR::Vec3> posed(lod.points.size());
    for (size_t v = 0; v < lod.points.size(); v++)
    {
        const float in[3] = {lod.points[v].x, lod.points[v].y + lift, lod.points[v].z};
        float out[3] = {0, 0, 0}, total = 0;
        for (size_t b = 0; b < lod.selections.size() && b < phase.matrices.size(); b++)
        {
            const float w = lod.selections[b].pointWeights[v];
            if (w <= 0)
            {
                continue;
            }
            const float* m = phase.matrices[b].m;
            for (int r = 0; r < 3; r++)
            {
                out[r] += w * (m[r] * in[0] + m[3 + r] * in[1] + m[6 + r] * in[2] + m[9 + r]);
            }
            total += w;
        }
        posed[v] = total > 0 ? GR::Vec3{out[0] / total, out[1] / total, out[2] / total}
                             : GR::Vec3{in[0], in[1], in[2]};
    }
    const fs::path out(output);
    const fs::path dir = out.parent_path().empty() ? fs::path(".") : out.parent_path();
    fs::create_directories(dir);
    const std::string stem = out.stem().string();
    auto images = LoadTextures(model, input);
    std::ofstream mtl(dir / (stem + ".mtl"));
    for (size_t t = 0; t < model.textures.size(); t++)
    {
        const std::string png = stem + "_" + Lower(fs::path(model.textures[t].name).stem().string()) + ".png";
        mtl << "newmtl tex" << t << "\nKd 1 1 1\nKa 0 0 0\nKs 0 0 0\nillum 1\n";
        if (t < images.size() && !images[t].rgba.empty())
        {
            Poseidon::Image::FromRGBA(images[t].width, images[t].height, images[t].rgba).Save((dir / png).string());
            mtl << "map_Kd " << png << "\n";
            if (images[t].bitsAlpha)
            {
                mtl << "map_d " << png << "\n";
            }
        }
        mtl << "\n";
    }
    std::ofstream obj(out);
    obj << "# " << fs::path(input).filename().string() << " (Ghost Recon), exported by PoseidonTools gr obj\n"
        << "mtllib " << stem << ".mtl\n";
    for (const auto& p : posed)
    {
        obj << "v " << p.x << " " << p.y << " " << p.z << "\n";
    }
    for (const auto& n : lod.normals)
    {
        obj << "vn " << n.x << " " << n.y << " " << n.z << "\n";
    }
    size_t uv = 1;
    std::string current;
    for (const auto& f : lod.faces)
    {
        if (f.texture != current)
        {
            current = f.texture;
            obj << "usemtl tex" << (current.empty() ? "0" : current) << "\n";
        }
        for (const auto& v : f.vertices)
        {
            obj << "vt " << v.u << " " << 1 - v.v << "\n";
        }
        // both windings: shown from either side in any viewer
        for (bool back : {false, true})
        {
            obj << "f";
            for (size_t k = 0; k < f.vertices.size(); k++)
            {
                const size_t i = back ? f.vertices.size() - 1 - k : k;
                obj << " " << f.vertices[i].point + 1 << "/" << uv + i << "/" << f.vertices[i].normal + 1;
            }
            obj << "\n";
        }
        uv += f.vertices.size();
    }
    std::cout << input << " -> " << output << std::endl;
}

// A QOB model as Wavefront OBJ, its .mtl and PNG textures next to it; `bothSides`:
// every face also wound the other way, shown from either side in any viewer.
void WriteQobObj(const GR::Model& model, const fs::path& input, const fs::path& output, bool bothSides = true)
{
    const fs::path& out = output;
    const fs::path dir = out.parent_path().empty() ? fs::path(".") : out.parent_path();
    fs::create_directories(dir);
    const std::string stem = out.stem().string();
    auto images = LoadTextures(model, input);
    std::ofstream mtl(dir / (stem + ".mtl"));
    for (size_t t = 0; t < model.textures.size(); t++)
    {
        const std::string png = stem + "_" + Lower(fs::path(model.textures[t].name).stem().string()) + ".png";
        mtl << "newmtl tex" << t << "\nKd 1 1 1\nKa 0 0 0\nKs 0 0 0\nillum 1\n";
        if (t < images.size() && !images[t].rgba.empty())
        {
            Poseidon::Image::FromRGBA(images[t].width, images[t].height, images[t].rgba)
                .Save((dir / png).string());
            mtl << "map_Kd " << png << "\n";
        }
        mtl << "\n";
    }
    std::ofstream obj(out);
    obj << "# " << input.filename().string() << " (Ghost Recon), exported by PoseidonTools gr obj\n"
        << "mtllib " << stem << ".mtl\n";
    size_t positionBase = 1, uvBase = 1, normalBase = 1;
    for (const auto& o : model.objects)
    {
        obj << "o " << (o.name.empty() ? "part" : o.name) << "\n";
        for (const auto& p : o.positions)
        {
            obj << "v " << p.x << " " << p.z << " " << -p.y << "\n";
        }
        for (const auto& mesh : o.meshes)
        {
            for (const auto& uv : mesh.uvs)
            {
                obj << "vt " << uv.x << " " << 1 - uv.y << "\n";
            }
            for (const auto& n : mesh.normals)
            {
                obj << "vn " << n.x << " " << n.z << " " << -n.y << "\n";
            }
            obj << "usemtl tex" << std::max(0, mesh.textureIndex) << "\n";
            for (const auto& f : mesh.faces)
            {
                for (int side = 0; side < (bothSides ? 2 : 1); side++)
                {
                    const std::array<int, 3> order = side == 0 ? std::array<int, 3>{0, 1, 2} : std::array<int, 3>{0, 2, 1};
                    obj << "f";
                    for (int k : order)
                    {
                        obj << " " << positionBase + f.position[k] << "/" << uvBase + f.corner[k] << "/"
                            << normalBase + f.corner[k];
                    }
                    obj << "\n";
                }
            }
            uvBase += mesh.uvs.size();
            normalBase += mesh.normals.size();
        }
        positionBase += o.positions.size();
    }
}

// A converted LOD (engine axes: Y up, Z forward, the other handedness) as
// Wavefront OBJ, its .mtl and PNG textures next to it, each texture found by
// `textureFile` (empty: none), one OBJ object per texture.
void WriteMlodObj(const Poseidon::Asset::Formats::MLOD::WriterLod& lod, const fs::path& output,
                  const std::function<fs::path(const std::string&)>& textureFile)
{
    const fs::path dir = output.parent_path().empty() ? fs::path(".") : output.parent_path();
    fs::create_directories(dir);
    const std::string stem = output.stem().string();
    std::vector<std::string> textures;
    for (const auto& f : lod.faces)
    {
        if (std::find(textures.begin(), textures.end(), f.texture) == textures.end())
        {
            textures.push_back(f.texture);
        }
    }
    std::ofstream mtl(dir / (stem + ".mtl"));
    for (size_t t = 0; t < textures.size(); t++)
    {
        mtl << "newmtl tex" << t << "\nKd 1 1 1\nKa 0 0 0\nKs 0 0 0\nillum 1\n";
        const fs::path src = textures[t].empty() ? fs::path() : textureFile(textures[t]);
        if (!src.empty() && fs::exists(src))
        {
            const Poseidon::DecodedImage image = Poseidon::DecodePAAFile(src.string());
            if (image.valid())
            {
                const std::string png = stem + "_" + Lower(src.stem().string()) + ".png";
                Poseidon::Image::FromRGBA(image.width, image.height, image.rgba).Save((dir / png).string());
                mtl << "map_Kd " << png << "\n";
            }
        }
        mtl << "# " << textures[t] << "\n\n";
    }
    std::ofstream obj(output);
    obj << "# exported by PoseidonTools gr mod\nmtllib " << stem << ".mtl\n";
    // mirrored back (Z negated): the winding comes out right again
    for (const auto& p : lod.points)
    {
        obj << "v " << p.x << " " << p.y << " " << -p.z << "\n";
    }
    for (const auto& n : lod.normals)
    {
        obj << "vn " << n.x << " " << n.y << " " << -n.z << "\n";
    }
    size_t uv = 1;
    for (size_t t = 0; t < textures.size(); t++)
    {
        obj << "o " << (textures[t].empty() ? "untextured" : fs::path(textures[t]).stem().string()) << "\nusemtl tex"
            << t << "\n";
        for (const auto& f : lod.faces)
        {
            if (f.texture != textures[t])
            {
                continue;
            }
            for (const auto& v : f.vertices)
            {
                obj << "vt " << v.u << " " << 1 - v.v << "\n";
            }
            obj << "f";
            for (const auto& v : f.vertices)
            {
                obj << " " << v.point + 1 << "/" << uv++ << "/" << v.normal + 1;
            }
            obj << "\n";
        }
    }
}

// Blender, for the user's own models (.blend): GR_BLENDER, else Steam's or the
// newest Blender Foundation install. Empty when there is none.
fs::path FindBlender()
{
    if (const char* env = std::getenv("GR_BLENDER"); env && *env && fs::exists(env))
    {
        return env;
    }
    const fs::path steam = "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Blender\\blender.exe";
    if (fs::exists(steam))
    {
        return steam;
    }
    fs::path newest;
    std::error_code ec;
    for (const char* root : {"C:\\Program Files\\Blender Foundation", "C:\\Program Files (x86)\\Blender Foundation"})
    {
        for (const auto& dir : fs::directory_iterator(root, ec))
        {
            if (fs::exists(dir.path() / "blender.exe") && (newest.empty() || dir.path() > newest.parent_path()))
            {
                newest = dir.path() / "blender.exe";
            }
        }
    }
    return newest;
}

// Writes out a .blend's meshes (as the render shows them: modifiers applied,
// world space) and empties, one per line:
//   O <object>          a mesh object; then its positions:
//   V x y z
//   G <group>\t<group>...  its vertex groups, if it has any; then per vertex in any:
//   W <vertex> <group> <weight> [<group> <weight>...]
//   T <n> <stem>|<path> texture n: the image file's name and full path
//   F <n> then per corner: <position> u v nx ny nz   (one triangle, texture n)
//   E <name> x y z      an empty (an arrow: also <name>_end, 2 cm along it)
// Left out: what the render hides and collections named "ignore".
const char* BlendDumpScript = R"PY(
import bpy, mathutils, os, sys
out = sys.argv[sys.argv.index("--") + 1]
dg = bpy.context.evaluated_depsgraph_get()
def ignored(ob):
    if ob.hide_render:
        return True
    return any(c.hide_render or c.name.lower() == "ignore" for c in ob.users_collection)
textures = {}
lines = []
def texture(mat):
    if mat and mat.use_nodes:
        for n in mat.node_tree.nodes:
            if n.type == 'TEX_IMAGE' and n.image:
                path = bpy.path.abspath(n.image.filepath) if n.image.filepath else ""
                stem = os.path.splitext(os.path.basename(path or n.image.name))[0]
                key = (stem, path)
                if key not in textures:
                    textures[key] = len(textures)
                    lines.append("T %d %s|%s" % (textures[key], stem, path))
                return textures[key]
    return -1
for ob in bpy.context.scene.objects:
    if ignored(ob):
        continue
    m = ob.matrix_world
    if ob.type == 'EMPTY':
        p = m.translation
        lines.append("E %s %r %r %r" % (ob.name.replace(" ", "_"), p.x, p.y, p.z))
        if ob.empty_display_type == 'SINGLE_ARROW':
            e = p + (m.to_3x3() @ mathutils.Vector((0, 0, 1))).normalized() * 0.02
            lines.append("E %s_end %r %r %r" % (ob.name.replace(" ", "_"), e.x, e.y, e.z))
        continue
    if ob.type != 'MESH':
        continue
    ev = ob.evaluated_get(dg)
    me = ev.to_mesh()
    me.calc_loop_triangles()
    nm = m.to_3x3().inverted().transposed()
    flip = m.determinant() < 0
    lines.append("O %s" % ob.name)
    for v in me.vertices:
        p = m @ v.co
        lines.append("V %r %r %r" % (p.x, p.y, p.z))
    if ob.vertex_groups:
        lines.append("G " + "\t".join(g.name for g in ob.vertex_groups))
        for v in me.vertices:
            if v.groups:
                lines.append("W %d %s" % (v.index, " ".join("%d %r" % (g.group, g.weight) for g in v.groups)))
    uv = me.uv_layers.active.data if me.uv_layers.active else None
    texs = [texture(s.material) for s in ev.material_slots]
    for t in me.loop_triangles:
        loops = list(t.loops)
        if flip:
            loops = [loops[0], loops[2], loops[1]]
        parts = [texs[t.material_index] if t.material_index < len(texs) else -1]
        for l in loops:
            u, v = uv[l].uv if uv else (0.0, 0.0)
            n = (nm @ me.corner_normals[l].vector).normalized()
            parts += [me.loops[l].vertex_index, u, v, n.x, n.y, n.z]
        lines.append("F " + " ".join(repr(x) for x in parts))
    ev.to_mesh_clear()
with open(out, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
)PY";

// Gives a .blend's meshes vertex groups and saves it, from a file of
//   O <object> <vertices>   (left alone if it has other than that many vertices)
//   G <group>\t<group>...
//   W <vertex> <group> <weight> [<group> <weight>...]
const char* BlendGroupsScript = R"PY(
import bpy, sys
src = sys.argv[sys.argv.index("--") + 1]
ob = None
names = []
for line in open(src, encoding="utf-8").read().splitlines():
    if line.startswith("O "):
        name, count = line[2:].rsplit(" ", 1)
        ob = bpy.data.objects.get(name)
        if ob is None or ob.type != 'MESH' or len(ob.data.vertices) != int(count):
            print("left alone:", name)
            ob = None
    elif line.startswith("G ") and ob is not None:
        names = line[2:].split("\t")
        for n in names:
            if ob.vertex_groups.get(n) is None:
                ob.vertex_groups.new(name=n)
    elif line.startswith("W ") and ob is not None:
        parts = line[2:].split()
        v = int(parts[0])
        for i in range(1, len(parts), 2):
            ob.vertex_groups[names[int(parts[i])]].add([v], float(parts[i + 1]), 'REPLACE')
bpy.ops.wm.save_mainfile()
)PY";

// A .blend as a Ghost Recon model (one object per Blender object, one mesh per
// texture; Blender's space is Ghost Recon's, as `gr obj` exports it) and its
// empties as attachment points. `textures` gets each texture's file name stem
// and full path, by the model's texture index.
GR::Model ReadBlend(const fs::path& blend, const fs::path& work,
                    std::vector<std::pair<std::string, std::string>>& textures)
{
    const fs::path blender = FindBlender();
    if (blender.empty())
    {
        throw std::runtime_error("Blender not found (set GR_BLENDER to blender.exe) for " + blend.string());
    }
    fs::create_directories(work);
    const fs::path script = work / "blend_dump.py", dump = work / (blend.stem().string() + ".txt");
    std::ofstream(script) << BlendDumpScript;
    fs::remove(dump);
    const std::string command = "\"\"" + blender.string() + "\" -b \"" + blend.string() + "\" --python \"" +
                                script.string() + "\" -- \"" + dump.string() + "\" > \"" +
                                (work / "blender.log").string() + "\" 2>&1\"";
    if (std::system(command.c_str()) != 0 || !fs::exists(dump))
    {
        throw std::runtime_error("Blender could not read " + blend.string() + " (see " +
                                 (work / "blender.log").string() + ")");
    }
    GR::Model model;
    std::ifstream in(dump);
    std::string line;
    std::map<int, std::map<int, size_t>> meshOf; // object, texture -> mesh index
    while (std::getline(in, line))
    {
        std::istringstream s(line.size() > 2 ? line.substr(2) : std::string());
        if (line.rfind("T ", 0) == 0)
        {
            int n = 0;
            s >> n;
            std::string rest;
            std::getline(s >> std::ws, rest);
            const size_t bar = rest.find('|');
            textures.resize(std::max<size_t>(textures.size(), n + 1));
            textures[n] = {rest.substr(0, bar), bar == std::string::npos ? "" : rest.substr(bar + 1)};
            model.textures.resize(textures.size());
            model.textures[n].name = textures[n].first + ".png";
        }
        else if (line.rfind("O ", 0) == 0)
        {
            model.objects.push_back({});
            model.objects.back().name = line.substr(2);
        }
        else if (line.rfind("V ", 0) == 0 && !model.objects.empty())
        {
            GR::Vec3 p;
            s >> p.x >> p.y >> p.z;
            model.objects.back().positions.push_back(p);
        }
        else if (line.rfind("F ", 0) == 0 && !model.objects.empty())
        {
            int tex = -1;
            s >> tex;
            const int o = static_cast<int>(model.objects.size()) - 1;
            auto& meshes = model.objects.back().meshes;
            auto found = meshOf[o].find(tex);
            if (found == meshOf[o].end())
            {
                found = meshOf[o].emplace(tex, meshes.size()).first;
                meshes.push_back({});
                meshes.back().textureIndex = tex;
            }
            GR::Mesh& mesh = meshes[found->second];
            GR::Mesh::Face face;
            for (int c = 0; c < 3; c++)
            {
                int position = 0;
                GR::Vec2 uv;
                GR::Vec3 n;
                s >> position >> uv.x >> uv.y >> n.x >> n.y >> n.z;
                uv.y = 1 - uv.y; // as `gr obj` turned it
                face.position[c] = static_cast<uint16_t>(position);
                face.corner[c] = static_cast<uint16_t>(mesh.uvs.size());
                mesh.uvs.push_back(uv);
                mesh.normals.push_back(n);
            }
            mesh.faces.push_back(face);
        }
        else if (line.rfind("E ", 0) == 0)
        {
            GR::AttachPoint point;
            s >> point.name >> point.position.x >> point.position.y >> point.position.z;
            point.axisX = {1, 0, 0}, point.axisY = {0, 1, 0}, point.axisZ = {0, 0, 1};
            model.points.push_back(point);
        }
    }
    // vertices no face uses (left over from editing) left out: one stray point
    // far off would stretch the model's bounds
    for (auto& obj : model.objects)
    {
        std::vector<int> remap(obj.positions.size(), -1);
        std::vector<GR::Vec3> used;
        for (auto& mesh : obj.meshes)
        {
            for (auto& face : mesh.faces)
            {
                for (auto& p : face.position)
                {
                    if (p >= remap.size())
                    {
                        throw std::runtime_error("vertex out of range in " + obj.name);
                    }
                    if (remap[p] < 0)
                    {
                        remap[p] = static_cast<int>(used.size());
                        used.push_back(obj.positions[p]);
                    }
                    p = static_cast<uint16_t>(remap[p]);
                }
            }
        }
        obj.positions = std::move(used);
    }
    if (model.objects.empty())
    {
        throw std::runtime_error("no meshes in " + blend.string());
    }
    return model;
}

// Soldier animations for editing in Blender (gr mod writes them to
// <mod>\animations\default\<set>.blend; an edited .blend saved in
// <mod>\animations replaces the animations its actions are named after). A
// .blend holds the soldier (Ghost Recon's rifleman, skinned to an armature of
// the engine's bones) and one action per animation, named after its RTM file,
// a frame per RTM phase. Blender's space is the engine's with Y and Z
// swapped (Z up); a bone's pose is its RTM matrix applied to its rest.
//
// The data file the export script reads, one item per line:
//   B <bone> <parent or -> hx hy hz tx ty tz      a bone, head and tail
//   V x y z                                       a vertex
//   W <vertex> <bone> <weight>
//   F a b c u0 v0 u1 v1 u2 v2 <texture>           a triangle
//   T <n> <png path>                              texture n
//   A <action> <state>...                         an animation, the states using it
//   P <time>                                      a phase (0..1)
//   M <bone> 12 numbers                           its matrix, 3 rows of x y z t
const char* AnimExportScript = R"PY(
import bpy, sys, mathutils
args = sys.argv[sys.argv.index("--") + 1:]
data, out = args[0], args[1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bones, verts, faces, weights, textures, actions = [], [], [], {}, {}, []
cur = None
for line in open(data, encoding="utf-8"):
    p = line.split()
    if not p:
        continue
    k = p[0]
    if k == "B":
        bones.append((p[1], p[2], tuple(map(float, p[3:6])), tuple(map(float, p[6:9]))))
    elif k == "V":
        verts.append(tuple(map(float, p[1:4])))
    elif k == "W":
        weights.setdefault(p[2], []).append((int(p[1]), float(p[3])))
    elif k == "F":
        faces.append((tuple(map(int, p[1:4])), tuple(map(float, p[4:10])), int(p[10])))
    elif k == "T":
        textures[int(p[1])] = line.split(" ", 2)[2].strip()
    elif k == "A":
        cur = {"name": p[1], "states": p[2:], "phases": []}
        actions.append(cur)
    elif k == "P":
        cur["phases"].append((float(p[1]), {}))
    elif k == "M":
        cur["phases"][-1][1][p[1]] = [float(x) for x in p[2:14]]
scene = bpy.context.scene
arm_data = bpy.data.armatures.new("GR_Soldier")
arm = bpy.data.objects.new("GR_Soldier", arm_data)
scene.collection.objects.link(arm)
bpy.context.view_layer.objects.active = arm
arm.select_set(True)
bpy.ops.object.mode_set(mode="EDIT")
for name, parent, head, tail in bones:
    eb = arm_data.edit_bones.new(name)
    eb.head, eb.tail = head, tail
for name, parent, head, tail in bones:
    if parent != "-" and parent in arm_data.edit_bones:
        arm_data.edit_bones[name].parent = arm_data.edit_bones[parent]
bpy.ops.object.mode_set(mode="OBJECT")
me = bpy.data.meshes.new("GR_SoldierMesh")
me.from_pydata(verts, [], [f[0] for f in faces])
me.update()
uvl = me.uv_layers.new(name="UV")
mats = {}
for t, path in textures.items():
    mat = bpy.data.materials.new("tex%d" % t)
    try:
        mat.use_nodes = True
        img = bpy.data.images.load(path)
        node = mat.node_tree.nodes.new("ShaderNodeTexImage")
        node.image = img
        bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
        mat.node_tree.links.new(node.outputs["Color"], bsdf.inputs["Base Color"])
    except Exception:
        pass
    me.materials.append(mat)
    mats[t] = len(me.materials) - 1
for i, poly in enumerate(me.polygons):
    uv = faces[i][1]
    for j, li in enumerate(poly.loop_indices):
        uvl.data[li].uv = (uv[2 * j], 1 - uv[2 * j + 1])
    poly.material_index = mats.get(faces[i][2], 0)
ob = bpy.data.objects.new("GR_SoldierMesh", me)
scene.collection.objects.link(ob)
for b, ws in weights.items():
    g = ob.vertex_groups.new(name=b)
    for vi, w in ws:
        g.add([vi], w, "REPLACE")
ob.parent = arm
ob.modifiers.new("Armature", "ARMATURE").object = arm
rest = {b.name: b.matrix_local.copy() for b in arm_data.bones}
parent = {b.name: (b.parent.name if b.parent else None) for b in arm_data.bones}
arm.animation_data_create()
def mat(v):
    return mathutils.Matrix(((v[0], v[1], v[2], v[3]), (v[4], v[5], v[6], v[7]),
                             (v[8], v[9], v[10], v[11]), (0, 0, 0, 1)))
for a in actions:
    act = bpy.data.actions.new(a["name"])
    act.use_fake_user = True
    act["gr_states"] = " ".join(a["states"])
    act["gr_times"] = [t for t, m in a["phases"]]
    arm.animation_data.action = act
    for f, (t, ms) in enumerate(a["phases"]):
        pose = {}
        for b in arm_data.bones:
            m = mat(ms[b.name]) if b.name in ms else mathutils.Matrix.Identity(4)
            # its rotation alone, about where it puts the bone's joint (the
            # retargeted animations stretch the arms: bones can't)
            head = rest[b.name].translation
            rigid = (mathutils.Matrix.Translation(m @ head) @ m.to_3x3().to_quaternion().to_matrix().to_4x4()
                     @ mathutils.Matrix.Translation(-head))
            pose[b.name] = rigid @ rest[b.name]
        for b in arm_data.bones:
            pb = arm.pose.bones[b.name]
            par = parent[b.name]
            if par:
                basis = rest[b.name].inverted() @ rest[par] @ pose[par].inverted() @ pose[b.name]
            else:
                basis = rest[b.name].inverted() @ pose[b.name]
            loc, rot, sca = basis.decompose()
            pb.location, pb.rotation_quaternion = loc, rot
            pb.keyframe_insert("location", frame=f)
            pb.keyframe_insert("rotation_quaternion", frame=f)
if actions:
    # opened on the talking (not the salute that comes first), where there is one
    first = next((a for a in actions if any("Talk" in s for s in a["states"])), actions[0])
    arm.animation_data.action = bpy.data.actions[first["name"]]
scene.frame_start = 0
scene.frame_end = max(len(a["phases"]) for a in actions) - 1 if actions else 0
bpy.ops.wm.save_as_mainfile(filepath=out)
)PY";

// An edited animations .blend back, every action's pose per frame:
//   A <action> <frames>, then per frame P <time> and M <bone> 12 numbers (as above)
const char* AnimDumpScript = R"PY(
import bpy, sys
out = sys.argv[sys.argv.index("--") + 1]
arm = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
lines = []
if arm:
    if not arm.animation_data:
        arm.animation_data_create()
    scene = bpy.context.scene
    for act in bpy.data.actions:
        arm.animation_data.action = act
        if hasattr(act, "slots") and len(act.slots) and hasattr(arm.animation_data, "action_slot"):
            arm.animation_data.action_slot = act.slots[0]
        start, end = int(round(act.frame_range[0])), int(round(act.frame_range[1]))
        n = end - start + 1
        times = list(act.get("gr_times", []))
        lines.append("A %s %d" % (act.name, n))
        for i, f in enumerate(range(start, end + 1)):
            scene.frame_set(f)
            t = times[i] if len(times) == n else (i / (n - 1) if n > 1 else 0.0)
            lines.append("P %r" % t)
            for pb in arm.pose.bones:
                m = pb.matrix @ pb.bone.matrix_local.inverted()
                lines.append("M %s %s" % (pb.name, " ".join(repr(m[r][c]) for r in range(3) for c in range(4))))
with open(out, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
)PY";

// Engine space <-> Blender's (Y and Z swapped): a 3x4 matrix as Blender rows.
std::array<float, 12> AffineToBlender(const GR::Affine& a)
{
    static const int p[3] = {0, 2, 1};
    std::array<float, 12> rows{};
    for (int r = 0; r < 3; r++)
    {
        for (int c = 0; c < 3; c++)
        {
            rows[r * 4 + c] = a.m[p[c] * 3 + p[r]];
        }
        rows[r * 4 + 3] = a.m[9 + p[r]];
    }
    return rows;
}

GR::Affine AffineFromBlender(const std::array<float, 12>& rows)
{
    static const int p[3] = {0, 2, 1};
    GR::Affine a;
    for (int r = 0; r < 3; r++)
    {
        for (int c = 0; c < 3; c++)
        {
            a.m[p[c] * 3 + p[r]] = rows[r * 4 + c];
        }
        a.m[9 + p[r]] = rows[r * 4 + 3];
    }
    return a;
}

// Runs Blender on `blend` (empty: a new file) with a script and its arguments.
void RunBlender(const fs::path& blend, const char* scriptText, const std::string& scriptName,
                const std::vector<std::string>& args, const fs::path& work)
{
    const fs::path blender = FindBlender();
    if (blender.empty())
    {
        throw std::runtime_error("Blender not found (set GR_BLENDER to blender.exe)");
    }
    fs::create_directories(work);
    const fs::path script = work / scriptName;
    std::ofstream(script) << scriptText;
    std::string command = "\"\"" + blender.string() + "\" -b " + (blend.empty() ? "" : "\"" + blend.string() + "\" ") +
                          "--python \"" + script.string() + "\" --";
    for (const auto& a : args)
    {
        command += " \"" + a + "\"";
    }
    command += " > \"" + (work / (scriptName + ".log")).string() + "\" 2>&1\"";
    if (std::system(command.c_str()) != 0)
    {
        throw std::runtime_error("Blender failed running " + scriptName + " (see " +
                                 (work / (scriptName + ".log")).string() + ")");
    }
}

// The soldier and `anims` (by name, with the states using each) as an
// animations .blend.
void WriteAnimationsBlend(const GR::Model& soldier, const std::vector<std::pair<std::string, GR::RtmAnimation>>& anims,
                          const std::map<std::string, std::vector<std::string>>& statesOf, const fs::path& out,
                          const fs::path& work, const std::function<fs::path(const std::string&)>& texturePng)
{
    // (the soldier's file space: engine axes, lifted to stand on the origin,
    // which the RTMs' matrices apply to)
    const float lift = GR::SoldierLift(soldier, GR::CharacterScale);
    auto toBlender = [lift](const GR::Vec3& gr)
    {
        const GR::Vec3 e = GR::ToEngine(gr, GR::CharacterScale);
        return GR::Vec3{e.x, e.z, e.y + lift};
    };
    std::ostringstream data;
    data.precision(7);
    // bones: the skeleton's (engine names), then the weapons' (off the right hand)
    const std::vector<GR::Affine> bind = GR::BindPose(soldier);
    std::vector<std::string> names;
    std::vector<GR::Vec3> heads;
    for (size_t i = 0; i < soldier.bones.size(); i++)
    {
        names.push_back(GR::EngineBoneName(soldier.bones[i].name));
        heads.push_back(toBlender({bind[i].m[9], bind[i].m[10], bind[i].m[11]}));
    }
    auto boneLine = [&](const std::string& name, const std::string& parent, const GR::Vec3& head, GR::Vec3 tail)
    {
        if (std::fabs(tail.x - head.x) + std::fabs(tail.y - head.y) + std::fabs(tail.z - head.z) < 0.01f)
        {
            tail = {head.x, head.y, head.z + 0.05f};
        }
        data << "B " << name << " " << parent << " " << head.x << " " << head.y << " " << head.z << " " << tail.x
             << " " << tail.y << " " << tail.z << "\n";
    };
    for (size_t i = 0; i < soldier.bones.size(); i++)
    {
        GR::Vec3 tail = heads[i];
        bool found = false;
        for (size_t j = 0; j < soldier.bones.size() && !found; j++)
        {
            if (soldier.bones[j].parent == static_cast<int>(i))
            {
                tail = heads[j];
                found = true;
            }
        }
        const int parent = soldier.bones[i].parent;
        if (!found && parent >= 0)
        {
            // a bone without children (hands, feet, head): on along its parent's line
            const GR::Vec3& ph = heads[parent];
            GR::Vec3 d{heads[i].x - ph.x, heads[i].y - ph.y, heads[i].z - ph.z};
            const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (len > 1e-4f)
            {
                tail = {heads[i].x + d.x / len * 0.08f, heads[i].y + d.y / len * 0.08f, heads[i].z + d.z / len * 0.08f};
            }
        }
        boneLine(names[i], parent >= 0 ? names[parent] : "-", heads[i], tail);
    }
    GR::Vec3 hand{0, 0, 0};
    for (size_t i = 0; i < names.size(); i++)
    {
        if (names[i] == "pruka")
        {
            hand = heads[i];
        }
    }
    std::set<std::string> known(names.begin(), names.end());
    for (const auto& [name, rtm] : anims)
    {
        for (const auto& b : rtm.bones)
        {
            if (known.insert(b).second)
            {
                boneLine(b, "pruka", hand, {hand.x + 0.1f, hand.y, hand.z});
            }
        }
    }
    // the mesh, skinned
    std::map<std::string, int> textureIndex;
    uint32_t base = 0;
    for (const auto& obj : soldier.objects)
    {
        for (const auto& p : obj.positions)
        {
            const GR::Vec3 b = toBlender(p);
            data << "V " << b.x << " " << b.y << " " << b.z << "\n";
        }
        for (const auto& mesh : obj.meshes)
        {
            int tex = -1;
            if (mesh.textureIndex >= 0 && mesh.textureIndex < static_cast<int>(soldier.textures.size()))
            {
                const std::string& t = soldier.textures[mesh.textureIndex].name;
                auto it = textureIndex.find(t);
                if (it == textureIndex.end())
                {
                    it = textureIndex.emplace(t, static_cast<int>(textureIndex.size())).first;
                    const fs::path png = texturePng(t);
                    if (!png.empty())
                    {
                        data << "T " << it->second << " " << png.string() << "\n";
                    }
                }
                tex = it->second;
            }
            for (const auto& f : mesh.faces)
            {
                data << "F " << base + f.position[0] << " " << base + f.position[1] << " " << base + f.position[2];
                for (int c = 0; c < 3; c++)
                {
                    const GR::Vec2 uv = f.corner[c] < mesh.uvs.size() ? mesh.uvs[f.corner[c]] : GR::Vec2{0, 0};
                    data << " " << uv.x << " " << uv.y;
                }
                data << " " << tex << "\n";
            }
        }
        base += static_cast<uint32_t>(obj.positions.size());
    }
    for (const auto& [vertex, influences] : soldier.skin)
    {
        for (const auto& inf : influences)
        {
            if (inf.bone >= 0 && inf.bone < static_cast<int>(names.size()) && inf.weight > 0)
            {
                data << "W " << vertex << " " << names[inf.bone] << " " << inf.weight << "\n";
            }
        }
    }
    // the animations
    for (const auto& [name, rtm] : anims)
    {
        data << "A " << name;
        if (auto it = statesOf.find(name); it != statesOf.end())
        {
            for (const auto& s : it->second)
            {
                data << " " << s;
            }
        }
        data << "\n";
        for (const auto& phase : rtm.phases)
        {
            data << "P " << phase.time << "\n";
            for (size_t b = 0; b < rtm.bones.size() && b < phase.matrices.size(); b++)
            {
                const auto rows = AffineToBlender(phase.matrices[b]);
                data << "M " << rtm.bones[b];
                for (float v : rows)
                {
                    data << " " << v;
                }
                data << "\n";
            }
        }
    }
    fs::create_directories(work);
    fs::create_directories(out.parent_path());
    const fs::path dataFile = work / (out.stem().string() + "_anim.txt");
    std::ofstream(dataFile) << data.str();
    RunBlender({}, AnimExportScript, "anim_export.py", {dataFile.string(), out.string()}, work);
    if (!fs::exists(out))
    {
        throw std::runtime_error("Blender did not write " + out.string());
    }
}

// An animations .blend's actions, as RTMs by action name (the bones it has).
std::map<std::string, GR::RtmAnimation> DumpAnimationBlend(const fs::path& blend, const fs::path& work,
                                                           const std::string& tag)
{
    std::map<std::string, GR::RtmAnimation> anims;
    {
        const fs::path dump = work / (blend.stem().string() + "_" + tag + ".txt");
        fs::remove(dump);
        RunBlender(blend, AnimDumpScript, "anim_dump.py", {dump.string()}, work);
        std::ifstream in(dump);
        std::string line;
        GR::RtmAnimation* cur = nullptr;
        while (std::getline(in, line))
        {
            std::istringstream s(line.size() > 2 ? line.substr(2) : std::string());
            if (line.rfind("A ", 0) == 0)
            {
                std::string name;
                s >> name;
                cur = &anims[name];
                *cur = {};
            }
            else if (line.rfind("P ", 0) == 0 && cur)
            {
                GR::RtmPhase phase;
                s >> phase.time;
                cur->phases.push_back(phase);
            }
            else if (line.rfind("M ", 0) == 0 && cur && !cur->phases.empty())
            {
                std::string bone;
                std::array<float, 12> rows{};
                s >> bone;
                for (float& v : rows)
                {
                    s >> v;
                }
                auto& phase = cur->phases.back();
                auto at = std::find(cur->bones.begin(), cur->bones.end(), bone);
                if (at == cur->bones.end())
                {
                    cur->bones.push_back(bone);
                    at = cur->bones.end() - 1;
                }
                const size_t index = static_cast<size_t>(at - cur->bones.begin());
                if (phase.matrices.size() <= index)
                {
                    phase.matrices.resize(index + 1);
                }
                phase.matrices[index] = AffineFromBlender(rows);
            }
        }
    }
    return anims;
}

// The user's edits: every action in the .blend files directly in `folder`
// against the same action in the untouched export (<folder>\default, the last
// build's). Blender bones can't hold every skin matrix (the retargeted stock
// animations stretch limbs: scale, shear), so only what was changed counts: an
// action identical to the export is left out, and in a changed one a bone's
// matrix on a frame is the user's only where it differs from the export's
// (`unchanged` marks the rest, by action, frame and bone; the original
// animation is kept there). An action whose frame count changed is all the
// user's.
std::map<std::string, GR::RtmAnimation> ReadAnimationBlends(
    const fs::path& folder, const fs::path& work, std::map<std::string, std::vector<std::vector<bool>>>& unchanged)
{
    std::map<std::string, GR::RtmAnimation> edited;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec))
    {
        if (!entry.is_regular_file() || Lower(entry.path().extension().string()) != ".blend")
        {
            continue;
        }
        auto mine = DumpAnimationBlend(entry.path(), work, "edited");
        const fs::path original = folder / "default" / entry.path().filename();
        const auto theirs = fs::exists(original) ? DumpAnimationBlend(original, work, "default")
                                                 : std::map<std::string, GR::RtmAnimation>{};
        int changed = 0;
        for (auto& [name, anim] : mine)
        {
            auto it = theirs.find(name);
            std::vector<std::vector<bool>> same;
            bool any = it == theirs.end() || it->second.phases.size() != anim.phases.size();
            if (!any)
            {
                const auto& base = it->second;
                same.resize(anim.phases.size());
                for (size_t f = 0; f < anim.phases.size(); f++)
                {
                    same[f].assign(anim.bones.size(), false);
                    for (size_t b = 0; b < anim.bones.size(); b++)
                    {
                        auto at = std::find(base.bones.begin(), base.bones.end(), anim.bones[b]);
                        if (at == base.bones.end())
                        {
                            any = true;
                            continue;
                        }
                        const size_t bi = static_cast<size_t>(at - base.bones.begin());
                        if (b >= anim.phases[f].matrices.size() || bi >= base.phases[f].matrices.size())
                        {
                            continue;
                        }
                        float diff = 0;
                        for (int k = 0; k < 12; k++)
                        {
                            diff = std::max(diff, std::fabs(anim.phases[f].matrices[b].m[k] -
                                                            base.phases[f].matrices[bi].m[k]));
                        }
                        same[f][b] = diff < 1e-4f;
                        any = any || !same[f][b];
                    }
                }
            }
            if (any)
            {
                edited[name] = anim;
                unchanged[name] = same;
                changed++;
            }
        }
        std::cout << "  animations: " << changed << " edited in " << entry.path().filename().string() << std::endl;
    }
    return edited;
}

void SetupObj(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("obj", "Export a QOB, POB or CHR model as Wavefront OBJ (+ .mtl, PNG textures) for viewing");
    static std::string input, output, pose;
    static float armsForward = 0;
    cmd->add_option("input", input, "QOB model, or CHR character (standing, relaxed)")->required()->check(CLI::ExistingFile);
    cmd->add_option("--pose", pose, "CHR: posed by this animation (Data/Motion name, first frame)");
    cmd->add_option("--arms-forward", armsForward, "CHR: arms swung forward at the shoulders (radians)");
    cmd->add_option("output", output, "Output .obj")->required();
    cmd->callback(
        []()
        {
            try
            {
                if (Lower(fs::path(input).extension().string()) == ".chr")
                {
                    WriteCharacterObj(input, output, pose, armsForward);
                    return;
                }
                // (a POB too: a vehicle or an emplaced weapon)
                const bool pob = Lower(fs::path(input).extension().string()) == ".pob";
                WriteQobObj(pob ? GR::ReadPob(ReadFile(input)) : GR::ReadQob(ReadFile(input)), input, output);
                std::cout << input << " -> " << output << std::endl;
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}

// A sight picture from a photograph or a painting of the view down the sights
// on a white background, framed as the whole (16:9) screen: the white keyed
// out (transparent, its blurred fringes partly so, the colour unmixed from the
// white), the point of aim moved to the centre, its height the screen's (its
// proportions kept, whatever its shape) and the picture resampled to a square
// 2048 (the engine stretches it back over the screen).
void SetupSightImport(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("sight-import",
                                  "Make a sight picture from an image of the view on white (the point of aim given)");
    static std::string input, output;
    static std::vector<float> aim;
    static int size = 2048;
    cmd->add_option("input", input, "Image of the whole screen's view, on white (PNG, JPG, BMP, TGA)")
        ->required()
        ->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Sight picture (.png, .paa)")->required();
    cmd->add_option("--aim", aim, "Point of aim in the input, pixels: x y (default: its centre)")->expected(2);
    cmd->add_option("--size", size, "Picture size in pixels (square)");
    cmd->callback(
        []()
        {
            const Poseidon::Image src = Poseidon::Image::FromFile(input).ToRGBA();
            if (!src.valid())
            {
                std::cerr << "Error: cannot read " << input << std::endl;
                throw CLI::RuntimeError(1);
            }
            const int w = src.width(), h = src.height();
            const uint8_t* in = src.data().data();
            const float ax = aim.size() == 2 ? aim[0] : w / 2.0f, ay = aim.size() == 2 ? aim[1] : h / 2.0f;
            auto texel = [&](int x, int y, int c) -> float
            {
                // beyond the image its edges go on (the gun running off the bottom
                // of the screen); the white around it stays clear
                x = std::clamp(x, 0, w - 1);
                y = std::clamp(y, 0, h - 1);
                return in[(static_cast<size_t>(y) * w + x) * 4 + c];
            };
            std::vector<uint8_t> out(static_cast<size_t>(size) * size * 4, 0);
            for (int oy = 0; oy < size; oy++)
            {
                for (int ox = 0; ox < size; ox++)
                {
                    // the output's centre is the point of aim; the image's height is
                    // the screen's, its proportions kept (the output is stretched
                    // over a 16:9 screen)
                    const float sy = ((oy + 0.5f) / size - 0.5f) * h + ay - 0.5f;
                    const float sx = ((ox + 0.5f) / size - 0.5f) * h * 16 / 9 + ax - 0.5f;
                    const int x0 = static_cast<int>(std::floor(sx)), y0 = static_cast<int>(std::floor(sy));
                    const float fx = sx - x0, fy = sy - y0;
                    float rgb[3];
                    for (int c = 0; c < 3; c++)
                    {
                        rgb[c] = (texel(x0, y0, c) * (1 - fx) + texel(x0 + 1, y0, c) * fx) * (1 - fy) +
                                 (texel(x0, y0 + 1, c) * (1 - fx) + texel(x0 + 1, y0 + 1, c) * fx) * fy;
                    }
                    // the white keyed out: a pixel is the part (anything as dark as
                    // `Solid` or darker) blended with white, so its cover is how far it
                    // is from white toward that; near-white is clear
                    constexpr float Solid = 110;
                    const float lightest = std::max({rgb[0], rgb[1], rgb[2]});
                    const float a = lightest > 248 ? 0 : std::clamp((255 - lightest) / (255 - Solid), 0.0f, 1.0f);
                    uint8_t* o = &out[(static_cast<size_t>(oy) * size + ox) * 4];
                    if (a <= 0)
                    {
                        continue;
                    }
                    for (int c = 0; c < 3; c++)
                    {
                        // unmixed from the white it was blended with, then darkened by
                        // what the engine adds drawing the overlay (measured: black shows
                        // as 15 of 255, greys about 1.1 times as light), so it shows as
                        // the image is
                        const float v = (rgb[c] - (1 - a) * 255) / a;
                        o[c] = static_cast<uint8_t>(std::clamp((v - 15) / 1.1f, 0.0f, 255.0f) + 0.5f);
                    }
                    o[3] = static_cast<uint8_t>(a * 255 + 0.5f);
                }
            }
            auto img = Poseidon::Image::FromRGBA(size, size, out);
            const bool ok = Ext(output) == ".paa"
                                ? Poseidon::PAAEncoder::WritePAA(output, img, Poseidon::PixelFormat::ARGB4444)
                                : img.Save(output);
            if (!ok)
            {
                std::cerr << "Error: cannot write " << output << std::endl;
                throw CLI::RuntimeError(1);
            }
            std::cout << input << " -> " << output << " (aim " << ax << ", " << ay << ")" << std::endl;
        });
}

// Where a hand-held weapon's rounds strike, seen through its sight: the engine's
// flight (WeaponHandling::ZeroedDirection: aimed down the sights the round is
// fired to cross the line of sight at `zero`, then falls, slowed by its
// calibre's air drag, `airFriction`), as angles below the aim, by range.
std::vector<GR::RangeMark> BulletImpacts(float muzzleVelocity, float sightHeight, float airFriction, float zero,
                                         const std::vector<float>& ranges)
{
    constexpr float BulletLife = 3;         // s (ShotBullet)
    const float muzzle[3] = {0, 0, 0}, eye[3] = {0, sightHeight, 0}, sight[3] = {0, 0, 1};
    float dir[3];
    Poseidon::WeaponHandling::ZeroedDirection(muzzle, eye, sight, zero, muzzleVelocity, airFriction, 1, dir);
    std::vector<GR::RangeMark> marks;
    float p[3] = {0, 0, 0}, v[3] = {dir[0] * muzzleVelocity, dir[1] * muzzleVelocity, dir[2] * muzzleVelocity};
    float t = 0;
    constexpr float dt = 0.0005f;
    for (float range : ranges)
    {
        while (p[2] < range && t < BulletLife)
        {
            const float speed = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            for (int k = 0; k < 3; k++)
            {
                float a = v[k] * speed * airFriction;
                if (k == 1)
                {
                    a -= 9.81f;
                }
                p[k] += v[k] * dt;
                v[k] += a * dt;
            }
            t += dt;
        }
        if (p[2] < range)
        {
            break; // the round is gone before it gets there
        }
        // below the line of sight, as an angle from the eye
        marks.push_back({range, std::atan((sightHeight - p[1]) / range) * 1000, 0});
    }
    return marks;
}

void SetupDropChart(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("drop-chart", "Draw a sight picture with where the rounds strike at each range");
    static std::string name, output;
    static float velocity = 0, height = 0.07f;
    static float magnify = 1;
    static float drag = -0.0005f, zero = 0;
    static int size = 2048;
    cmd->add_option("sight", name, "Sight (acog, pvs4, pso1, ...)")->required();
    cmd->add_option("--magnify", magnify, "Show the middle this many times larger (to read the marks)");
    cmd->add_option("--drag", drag, "The round's bulletAirFriction (default: the engine's -0.0005)");
    cmd->add_option("--zero", zero, "Zero range (m; default: the engine's, by muzzle velocity)");
    cmd->add_option("velocity", velocity, "Muzzle velocity (m/s; the weapon's initSpeed)")->required();
    cmd->add_option("output", output, "Output image (.png)")->required();
    cmd->add_option("--height", height, "Sight above the bore (m)");
    cmd->add_option("--size", size, "Picture size in pixels (square)");
    cmd->callback(
        []()
        {
            for (const SightSpec& s : SightSpecs)
            {
                if (name != s.name)
                {
                    continue;
                }
                GR::IronSightOptions o;
                o.width = o.height = size;
                o.tanHalfFov = s.zoom > 0 ? s.zoom : UnmagnifiedSightZoom;
                if (o.tanHalfFov <= Poseidon::WeaponHandling::ScopeZoomMax)
                {
                    o.aspect = 4.0f / 3;
                }
                o.tanHalfFov /= magnify;
                if (s.kind == GR::SightKind::ACOG)
                {
                    o.marks = BulletImpacts(M4MuzzleVelocity, 0.07f, M855Drag, 100, {400, 500, 600, 700, 800}); // (as DrawSight)
                }
                const float zeroAt = zero > 0 ? zero : Poseidon::WeaponHandling::ZeroRange(velocity);
                o.impacts = BulletImpacts(velocity, height, drag, zeroAt, {100, 200, 300, 400, 500, 600, 700, 800});
                const float half = std::atan(o.tanHalfFov * magnify * 0.75f) * 1000 * 0.84f; // the field's radius
                std::cout << name << ", " << velocity << " m/s, drag " << drag << ", zeroed at "
                          << zeroAt << " m (field of view "
                          << 2 * half << " mrad across):" << std::endl;
                for (const auto& m : o.impacts)
                {
                    std::cout << "  " << m.range << " m: " << m.drop << " mrad (" << m.drop * 3.43775f << " MOA) "
                              << (m.drop >= 0 ? "low" : "high") << (std::fabs(m.drop) > half ? ", outside the view" : "")
                              << std::endl;
                }
                auto img = Poseidon::Image::FromRGBA(size, size, GR::DrawSightPicture(s.kind, o));
                if (!img.Save(output))
                {
                    std::cerr << "Error: cannot write " << output << std::endl;
                    throw CLI::RuntimeError(1);
                }
                std::cout << "  -> " << output << std::endl;
                return;
            }
            std::cerr << "Error: unknown sight " << name << std::endl;
            throw CLI::RuntimeError(1);
        });
}

void SetupSizeChart(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("size-chart",
                                  "Draw a telescope's view with a soldier to scale at 100-1000 m (and 10 cm, 1 m at 100 m)");
    static std::string output;
    static float magnify = 4;
    static bool moa = false;
    static int size = 2048;
    cmd->add_option("magnification", magnify, "The telescope's magnification (2.8, 4, 10...)")->required();
    cmd->add_option("output", output, "Output image (.png)")->required();
    cmd->add_flag("--moa", moa, "A ruler in minutes of angle across the view too");
    cmd->add_option("--size", size, "Picture size in pixels (square)");
    cmd->callback(
        []()
        {
            GR::IronSightOptions o;
            o.width = o.height = size;
            o.tanHalfFov = UnmagnifiedSightZoom / magnify;
            o.aspect = 1; // (a chart to read: the field round, true to scale both ways)
            o.moaScale = moa;
            auto img = Poseidon::Image::FromRGBA(size, size, GR::DrawSightPicture(GR::SightKind::SizeChart, o));
            if (!img.Save(output))
            {
                std::cerr << "Error: cannot write " << output << std::endl;
                throw CLI::RuntimeError(1);
            }
            std::cout << magnify << "x: a soldier (1.8 m) is " << 18.0f << " mrad tall at 100 m, " << 1.8f
                      << " at 1000 m -> " << output << std::endl;
        });
}

void SetupSightDraw(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("sight-draw", "Draw a sight picture (m16, ak, mp5, ..., law, rpg75, carlgustav)");
    static std::string name, output;
    static float zoom = 0;
    static int size = 1024;
    cmd->add_option("sight", name, "Sight")->required();
    cmd->add_option("output", output, "Output image (.png, .paa)")->required();
    cmd->add_option("--zoom", zoom, "Tangent of half the 4:3 view (default: the sight's own, or 0.35)");
    cmd->add_option("--size", size, "Picture size in pixels (square)");
    cmd->callback(
        []()
        {
            for (const SightSpec& s : SightSpecs)
            {
                if (name == s.name)
                {
                    float z = zoom > 0 ? zoom : s.zoom > 0 ? s.zoom : UnmagnifiedSightZoom;
                    auto img = Poseidon::Image::FromRGBA(size, size, DrawSight(s.kind, z, size));
                    bool ok = Ext(output) == ".paa"
                                  ? Poseidon::PAAEncoder::WritePAA(output, img, Poseidon::PixelFormat::ARGB4444)
                                  : img.Save(output);
                    if (!ok)
                    {
                        std::cerr << "Error: cannot write " << output << std::endl;
                        throw CLI::RuntimeError(1);
                    }
                    std::cout << name << " -> " << output << std::endl;
                    for (const UnguidedRound* round : {&LawRound, &Rpg75Round, &CarlGustavRound})
                    {
                        std::cout << "  " << round->ammo << ":";
                        for (float range : {100.0f, 200.0f, 300.0f, 500.0f})
                        {
                            auto [drop, time] = RoundFlight(*round, range);
                            std::cout << " " << range << " m " << drop << " m/" << time << " s;";
                        }
                        std::cout << std::endl;
                    }
                    return;
                }
            }
            std::cerr << "Error: unknown sight " << name << std::endl;
            throw CLI::RuntimeError(1);
        });
}

void SetupSight(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("sight", "Render a QOB weapon's sight picture (what aiming down sights shows)");
    static std::string input, output;
    static float fov = 0.35f;
    static int size = 1024;
    cmd->add_option("input", input, "QOB weapon")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Output image (.png, .paa)")->required();
    cmd->add_option("--fov", fov, "Tangent of half the horizontal field of view (the weapon's opticsZoom)");
    cmd->add_option("--size", size, "Picture size in pixels (square)");
    static float clearance = 0.45f;
    cmd->add_option("--clearance", clearance, "Leave out geometry nearer the eye than this (m); 0.1 for pistols");
    cmd->callback(
        []()
        {
            try
            {
                GR::Model model = GR::ReadQob(ReadFile(input));
                GR::SightPictureOptions options;
                options.tanHalfFov = fov;
                options.width = options.height = size;
                options.clearance = clearance;
                auto rgba = GR::RenderSightPicture(model, LoadTextures(model, input), options);
                auto img = Poseidon::Image::FromRGBA(size, size, rgba);
                bool ok = Ext(output) == ".paa"
                              ? Poseidon::PAAEncoder::WritePAA(output, img, Poseidon::PixelFormat::ARGB4444)
                              : img.Save(output);
                if (!ok)
                {
                    throw std::runtime_error("cannot write " + output);
                }
                std::cout << input << " -> " << output << std::endl;
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}

void SetupSoldier(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand(
        "soldier", "Convert a CHR character (and its _a/_b detail levels) to a complete soldier P3D for the game");
    static std::string input, output, prefix = "gr\\", texturesOut;
    cmd->add_option("input", input, "Main CHR file")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Output .p3d")->required();
    cmd->add_option("--prefix", prefix, "Texture path prefix inside the game (default gr\\)");
    cmd->add_option("--textures", texturesOut, "Folder the prefix maps to; textures are converted there as PAA");
    cmd->callback(
        []()
        {
            try
            {
                std::vector<GR::Model> models;
                std::vector<fs::path> sources;
                fs::path main = input;
                sources.push_back(main);
                for (const char* suffix : {"_a", "_b"})
                {
                    fs::path lower = main.parent_path() / (main.stem().string() + suffix + main.extension().string());
                    if (fs::exists(lower))
                    {
                        sources.push_back(lower);
                    }
                }
                for (const auto& s : sources)
                {
                    models.push_back(GR::ReadChr(ReadFile(s)));
                }
                std::vector<const GR::Model*> lodModels;
                for (const auto& m : models)
                {
                    lodModels.push_back(&m);
                }

                GR::ConvertOptions options;
                options.scale = GR::CharacterScale;
                options.texturePath = [](const std::string& name)
                {
                    std::string path = prefix + Lower(fs::path(name).stem().string()) + ".paa";
                    if (path.size() > 31)
                    {
                        throw std::runtime_error("texture path longer than 31 characters: " + path);
                    }
                    return path;
                };
                auto lods = GR::ToSoldierLods(lodModels, options);
                auto bytes = Poseidon::Asset::Formats::MLOD::WriteMlod(lods);
                std::ofstream out(output, std::ios::binary);
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                if (!out)
                {
                    throw std::runtime_error("cannot write " + output);
                }
                std::cout << input << " -> " << output << " (" << lods.size() << " LODs, " << models.size()
                          << " visual)" << std::endl;
                if (!texturesOut.empty())
                {
                    for (size_t i = 0; i < models.size(); i++)
                    {
                        ConvertTextures(models[i], sources[i], texturesOut);
                    }
                }
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}

// ---------------------------------------------------------------------------
// gr mod: a playable Ghost Recon soldier for the game
// ---------------------------------------------------------------------------

enum class Stance
{
    Upright,
    Crouch,
    Prone
};

enum class Motion
{
    Idle,
    WalkForward,
    RunForward,
    Sprint,
    Back,
    Left,
    Right,
    TurnLeft,
    TurnRight,
    Death,
};

enum class Hands
{
    Rifle,
    Pistol,
    Binoculars,
    Launcher,
    Reload,
    ReloadLauncher,
    Grenade,
    Empty,
};

// Ghost Recon animation (Data/Motion, without .bmf) per stance and motion.
const char* LegsAnimation(Stance stance, Motion motion)
{
    static const char* upright[] = {"001_tum_base",     "087_tum_w2",      "088_tum_w3",    "088_tum_w3",
                                    "083_tum_wb1",      "011_tum_ssl_2",   "014_tum_ssr_2", "1075_tum_pivot_l",
                                    "1076_tum_pivot_r", "744_tud_torso_f1"};
    static const char* crouch[] = {"300_tcm_base",     "325_tcm_wk2",     "2065_tcm_wlk3", "2065_tcm_wlk3",
                                   "326_tcm_wbk_2",    "311_tcm_ssl_2",   "312_tcm_ssr_2", "1089_tcm_pivot_l",
                                   "1090_tcm_pivot_r", "633_tcd_torso_f2"};
    static const char* prone[] = {"500_tpm_base", "505_tpm_mf", "505_tpm_mf",   "505_tpm_mf",   "506_tpm_mb",
                                  "507_tpm_ml",   "508_tpm_mr", "500_tpm_base", "500_tpm_base", "586_tpd_head_f"};
    const char** table = stance == Stance::Upright ? upright : stance == Stance::Crouch ? crouch : prone;
    return table[static_cast<int>(motion)];
}

// Upper-body (equipment) animation, or nullptr to use the legs animation's own.
const char* HandsAnimation(Stance stance, Hands hands)
{
    int s = static_cast<int>(stance);
    static const char* rifle[] = {"1000_upright_fire", "1001_crouch_fire", "1002_prone_fire"};
    static const char* pistol[] = {"162_tue_pst_rdy_c", "415_tce_pst_rdy_c", "555_tpe_pst_rdy_c"};
    static const char* binoculars[] = {"1006_tue_binoc_use_base", "1006_tue_binoc_use_base", "1022_tpe_binoc_use_base"};
    switch (hands)
    {
        case Hands::Rifle:
            return rifle[s];
        case Hands::Pistol:
            return pistol[s];
        case Hands::Binoculars:
            return binoculars[s];
        case Hands::Launcher:
            return "2908_tce_at4_rdy";
        default:
            return nullptr;
    }
}

// Where in Ghost Recon's throws the hand lets go of the grenade (a fraction).
constexpr float ThrowRelease = 0.55f;

// Whole-body one-shot animations (their own legs) for actions.
const char* ActionAnimation(Stance stance, Hands hands)
{
    int s = static_cast<int>(stance);
    static const char* reload[] = {"166_tue_rfl_mag", "405_tce_rfl_mag", "535_tpe_rfl_mag"};
    static const char* grenade[] = {"150_tue_gre_thr_ovr", "436_tce_gre_thro", "566_tpe_gre_thr"};
    switch (hands)
    {
        case Hands::Reload:
            return reload[s];
        case Hands::ReloadLauncher:
            return "2906_tce_at4_draw";
        case Hands::Grenade:
            return grenade[s];
        default:
            return nullptr;
    }
}

bool Contains(const std::string& text, const char* part)
{
    return text.find(part) != std::string::npos;
}

// The rifle held low (relaxed, jogging) brought out from the body (arms swung
// forward at the shoulders), clear of the bulkier kits' pouches.
constexpr float LoweredArmsForward = 0.17f; // about 10 degrees
// How much of the relaxed (lowered-weapon) stance the jog mixes into the aim.
constexpr float JogLowered = 0.35f;
// The sprint: Ghost Recon's run (2.55 m/s) played this much faster, about 21 km/h.
constexpr float SprintRate = 2.3f;
// The launcher's draw (2 s in Ghost Recon) and stow played slower: unslung
// from the back and shouldered, a heavy tube takes about 3 s
constexpr float LauncherDrawRate = 0.7f;
constexpr float LauncherStowRate = 0.8f;

struct StatePlan
{
    std::string rtm;      // file name inside the mod, e.g. "u_rifle_walkf.rtm"
    std::string legs;     // BMF
    std::string hands;    // BMF for the upper body, or empty
    bool travel = false;  // locomotion: root travel becomes the RTM step
    bool holdEnd = false; // keep only the final pose (dead states)
    float rate = 1;       // playback speed-up (sprint is the run cycle played faster)
    std::string hands2;   // BMF mixed into the upper body (handsMix of it), or empty
    float handsMix = 0;
    GR::WeaponPlacement weapons; // which weapon is in the hands, which slung
    std::string stockRtm;        // a vehicle pose: the stock animation, retargeted (RetargetRtm)
    // the part of the animation it plays (fractions; a throw is two states)
    float from = 0, to = 1;
};

// States with an animation of their own in Ghost Recon: stance changes, raising
// and lowering launchers and binoculars, idle variants, the relaxed and safe
// (weapon slung) stances and the sprint.
struct SpecialState
{
    const char* state;
    const char* legs; // whole-body animation
    bool rifleInHands;
    bool launcherInHands;
    bool travel;
    float rate;
    const char* hands = nullptr; // upper body from another animation
};

const SpecialState SpecialStates[] = {
    // stance changes (rifle); they move the body (prone lies ahead of the feet),
    // so their travel moves the soldier as in Ghost Recon
    {"CombatToCrouch", "995_tts_u_c", true, false, true, 1},
    {"CrouchToCombat", "993_tts_c_u", true, false, true, 1},
    {"CombatToLying", "994_tts_u_p", true, false, true, 1},
    {"CombatRunFToLying", "994_tts_u_p", true, false, true, 1},
    {"LyingToCombat", "996_tts_p_u", true, false, true, 1},
    {"LyingToCombatRun", "996_tts_p_u", true, false, true, 1},
    {"CrouchToLying", "999_tts_c_p", true, false, true, 1},
    {"LyingToCrouch", "997_tts_p_c", true, false, true, 1},
    // raising and lowering the launcher and binoculars; the launcher off the
    // back and onto the shoulder in about 3 s (the draw played at LauncherDrawRate),
    // put away in a little less; standing: the kneeling draw's upper body on the
    // standing legs (AddLauncherMoves)
    {"CombatToWeapon", "2906_tce_at4_draw", false, true, false, LauncherDrawRate},
    {"CrouchToWeapon", "2906_tce_at4_draw", false, true, false, LauncherDrawRate},
    {"LyingToWeapon", "2906_tce_at4_draw", false, true, false, LauncherDrawRate},
    {"CombatToWeaponStand", "001_tum_base+2906_tce_at4_draw", false, true, false, LauncherDrawRate},
    {"WeaponToCombat", "2907_tce_at4_hls", false, true, false, LauncherStowRate},
    {"WeaponToCrouch", "2907_tce_at4_hls", false, true, false, LauncherStowRate},
    {"WeaponToLying", "2907_tce_at4_hls", false, true, false, LauncherStowRate},
    {"WeaponStandToCombat", "001_tum_base+2907_tce_at4_hls", false, true, false, LauncherStowRate},
    {"CombatToBinoc", "136_tue_binoc_drw", false, false, false, 1},
    {"StandToBinocStand", "136_tue_binoc_drw", false, false, false, 1},
    // (kneeling: the standing draw with the kneeling legs, LegsOf; whole, he
    // stood up to draw them)
    {"CrouchToBinocCrouch", "300_tcm_base+136_tue_binoc_drw", false, false, false, 1},
    {"BinocToCombat", "138_tue_binoc_hls", false, false, false, 1},
    {"BinocStandToStand", "138_tue_binoc_hls", false, false, false, 1},
    {"BinocCrouchToCrouch", "300_tcm_base+138_tue_binoc_hls", false, false, false, 1},
    {"LyingToBinocLying", "561_tpe_binoc_drw", false, false, false, 1},
    {"BinocLyingToLying", "564_tpe_binoc_hls", false, false, false, 1},
    // rifle <-> pistol (the draw states AddHandGunMoves makes), in two steps:
    // the weapon in the hands put away (the rifle onto the back, the pistol
    // into its thigh holster), then the other one drawn. The West skips the
    // first step (WestQuickSwitch): its rifle drops onto the chest.
    {"CombatToHandGunStand", "169_tue_rfl_hls", true, false, false, 1},
    {"CombatToHandGunStandDraw", "156_tue_pst_drw_thi", false, false, false, 1},
    {"CrouchToHandGunCrouch", "2900_tce_rfl_hls", true, false, false, 1},
    {"CrouchToHandGunCrouchDraw", "2903_tce_pst_draw", false, false, false, 1},
    {"LyingToHandGunLying", "536_tpe_rfl_hls", true, false, false, 1},
    {"LyingToHandGunLyingDraw", "554_tpe_pst_drw", false, false, false, 1},
    {"HandGunStandToCombat", "160_tue_pst_hls_thi", false, false, false, 1},
    {"HandGunStandToCombatDraw", "167_tue_rfl_draw", true, false, false, 1},
    {"HandGunCrouchToCrouch", "2902_tce_pst_hls", false, false, false, 1},
    {"HandGunCrouchToCrouchDraw", "2901_tce_rfl_draw", true, false, false, 1},
    {"HandGunLyingToLying", "560_tpe_pst_hls", false, false, false, 1},
    {"HandGunLyingToLyingDraw", "530_tpe_rfl_drw", true, false, false, 1},
    // combat <-> safe: the rifle goes onto the back and comes off it
    {"CombatToStand", "169_tue_rfl_hls", true, false, false, 1},
    {"StandToCombat", "167_tue_rfl_draw", true, false, false, 1},
    // idle variants the engine picks now and then (variantsAI / variantsPlayer)
    {"CombatStillPlayer", "003_tum_idle6", true, false, false, 1},
    {"CombatStillV1", "122_tum_idle2", true, false, false, 1},
    {"LyingStillV1", "503_tpm_idle2", true, false, false, 1},
    // and Ghost Recon's other idles (IdleVariants)
    {"GRCombatIdle3", "123_tum_idle3", true, false, false, 1},
    {"GRCombatIdle7", "003_tum_idle7", true, false, false, 1},
    {"GRCombatIdle8", "003_tum_idle8", true, false, false, 1},
    {"GRCrouchIdle3", "305_tcm_idle3", true, false, false, 1},
    {"GRCrouchIdle4", "305_tcm_idle4", true, false, false, 1},
    {"GRCrouchIdle5", "305_tcm_idle5", true, false, false, 1},
    {"GRCrouchIdle6", "305_tcm_idle6", true, false, false, 1},
    {"GRCrouchIdle7", "305_tcm_idle7", true, false, false, 1},
    {"GRCrouchIdle8", "305_tcm_idle8", true, false, false, 1},
    {"GRRelaxedIdle1", "089_tsm_idle1", true, false, false, 1},
    {"GRHandGunStandIdleB", "2020_tum_idle_pst_b", false, false, false, 1},
    {"GRHandGunStandIdleD", "2022_tum_idle_pst_d", false, false, false, 1},
    {"GRHandGunStandIdleE", "2023_tum_idle_pst_e", false, false, false, 1},
    {"GRHandGunCrouchIdleA", "2069_tcm_idle_pst_a", false, false, false, 1},
    {"GRHandGunCrouchIdleB", "2070_tcm_idle_pst_b", false, false, false, 1},
    // relaxed (aware, weapon lowered)
    {"CombatRelaxed", "089_tsm_base", true, false, false, 1},
    {"CombatRelaxedStill", "089_tsm_idle2", true, false, false, 1},
    // safe and careless: the rifle slung on the back, arms free (Ghost Recon's
    // walking pace, about 1.4 m/s; the run is that walk played faster)
    // (standing: Ghost Recon's NPC idle and empty-handed stand; its tsm idles hold
    // a lowered rifle in the hands, which here is on the back)
    {"Stand", "1035_npc_bs_frm", false, false, false, 1},
    {"StandVar2", "1004_tue_nada_base", false, false, false, 1},
    {"StandWalkF", "923_npc_wlk3", false, false, true, 1},
    {"StandWalkLF", "923_npc_wlk3", false, false, true, 1},
    {"StandWalkRF", "923_npc_wlk3", false, false, true, 1},
    {"StandWalkB", "924_npc_wlkb3", false, false, true, 1},
    // sidestepping, the rifle on the back: the sidestep's legs, the NPC
    // idle's free arms
    {"StandWalkL", "011_tum_ssl_2", false, false, true, 1, "1035_npc_bs_frm"},
    {"StandWalkR", "014_tum_ssr_2", false, false, true, 1, "1035_npc_bs_frm"},
    {"StandWalkLB", "924_npc_wlkb3", false, false, true, 1},
    {"StandWalkRB", "924_npc_wlkb3", false, false, true, 1},
    {"StandRunF", "923_npc_wlk3", false, false, true, 1.8f},
    // the pistol's magazine change (AddHandGunMoves), standing, kneeling, prone
    {"HandGunStandReloadMagazine", "161_tue_pst_mag", false, false, false, 1},
    {"HandGunCrouchReloadMagazine", "420_tce_pst_mag", false, false, false, 1},
    {"HandGunLyingReloadMagazine", "559_tpe_pst_mag", false, false, false, 1},
    // turning on the spot, the rifle on the back: the pivot's legs, the NPC
    // idle's free arms (the combat pivot would bring the rifle round)
    {"StandTurnL", "1075_tum_pivot_l", false, false, false, 1, "1035_npc_bs_frm"},
    {"StandTurnR", "1076_tum_pivot_r", false, false, false, 1, "1035_npc_bs_frm"},
    // crawling: Ghost Recon's ordinary crawl keeps both hands on the rifle,
    // aimed ahead; its crawl with a grenade in hand pulls with alternate arms,
    // the rifle carried in the right hand as Cold War Assault's crawl does
    {"LyingCrawlF", "2115_tpm_mf_grn", true, false, true, 1},
    {"LyingCrawlLF", "2115_tpm_mf_grn", true, false, true, 1},
    {"LyingCrawlRF", "2115_tpm_mf_grn", true, false, true, 1},
    {"LyingCrawlB", "2116_tpm_mb_grn", true, false, true, 1},
    {"LyingCrawlLB", "2116_tpm_mb_grn", true, false, true, 1},
    {"LyingCrawlRB", "2116_tpm_mb_grn", true, false, true, 1},
    {"LyingCrawlL", "2117_tpm_ml_grn", true, false, true, 1},
    {"LyingCrawlR", "2118_tpm_mr_grn", true, false, true, 1},
    {"LyingFastCrawlF", "2115_tpm_mf_grn", true, false, true, 1.6f},
    // sprint (about 21 km/h): Ghost Recon's run played faster, the weapon lowered
    // across the body (the relaxed run's upper body)
    {"CombatSprintF", "088_tum_w3", true, false, true, SprintRate, "094_tsm_wf3"},
    {"CombatSprintLF", "088_tum_w3", true, false, true, SprintRate, "094_tsm_wf3"},
    {"CombatSprintRF", "088_tum_w3", true, false, true, SprintRate, "094_tsm_wf3"},
    {"CrouchSprintF", "088_tum_w3", true, false, true, SprintRate, "094_tsm_wf3"},
    {"CrouchSprintLF", "088_tum_w3", true, false, true, SprintRate, "094_tsm_wf3"},
    {"CrouchSprintRF", "088_tum_w3", true, false, true, SprintRate, "094_tsm_wf3"},
    {"CrouchToCrouchSprintF", "088_tum_w3", true, false, true, SprintRate, "094_tsm_wf3"},
    // and with the launcher on the shoulder (AddLauncherMoves)
    {"WeaponStandSprintF", "088_tum_w3", false, true, true, SprintRate, "2908_tce_at4_rdy"},
    {"WeaponStandSprintLF", "088_tum_w3", false, true, true, SprintRate, "2908_tce_at4_rdy"},
    {"WeaponStandSprintRF", "088_tum_w3", false, true, true, SprintRate, "2908_tce_at4_rdy"},
};

// `anim` (its timing, its upper body) with the hips and legs held in `legs`'s
// first pose: a standing action done kneeling.
GR::Animation LegsOf(const GR::Animation& legs, GR::Animation anim)
{
    static const std::set<std::string> lower = {"SpineRoot01", "RThigh", "RCalf", "RFoot", "RToe",
                                                "LThigh",      "LCalf",  "LFoot", "LToe"};
    for (auto& track : anim.tracks)
    {
        if (!lower.count(track.bone))
        {
            continue;
        }
        for (const auto& from : legs.tracks)
        {
            if (from.bone != track.bone)
            {
                continue;
            }
            track.positions.clear();
            track.rotations.clear();
            if (!from.positions.empty())
            {
                track.positions.push_back({0, from.positions.front().position});
            }
            if (!from.rotations.empty())
            {
                track.rotations.push_back({0, from.rotations.front().rotation});
            }
        }
    }
    return anim;
}

// The West's weapon switches skip putting the weapon away: these states hold
// the draw's first pose for QuickSwitchSeconds instead.
const char* const WestQuickSwitch[] = {"CombatToHandGunStand", "CrouchToHandGunCrouch", "LyingToHandGunLying",
                                       "HandGunStandToCombat", "HandGunCrouchToCrouch", "HandGunLyingToLying"};
constexpr float QuickSwitchSeconds = 0.05f;

// Picks the Ghost Recon animation for a Cold War Assault move state from its name.
// The stock soldier the stock animations were made for (a binarized P3D): the
// centre of each bone's vertices in its first LOD.
GR::StockRig ReadStockRig(const fs::path& p3d)
{
    auto lods = Poseidon::Asset::Formats::MLOD::OdolToMlod(p3d.string());
    if (lods.empty())
    {
        throw std::runtime_error("no LODs in " + p3d.string());
    }
    const auto& lod = lods.front();
    GR::StockRig rig;
    for (const auto& sel : lod.selections)
    {
        float total = 0;
        GR::Vec3 c{};
        for (size_t p = 0; p < sel.pointWeights.size() && p < lod.points.size(); p++)
        {
            const float w = sel.pointWeights[p];
            c.x += lod.points[p].x * w;
            c.y += lod.points[p].y * w;
            c.z += lod.points[p].z * w;
            total += w;
        }
        if (total > 0)
        {
            rig.bones[Lower(sel.name)] = {c.x / total, c.y / total, c.z / total};
        }
        // the rifle's proxy: its triangle's frame
        if (Lower(sel.name).find("ak_47_v58_proxy") != std::string::npos)
        {
            for (size_t f = 0; f < sel.faces.size() && f < lod.faces.size() && !rig.hasRifleProxy; f++)
            {
                const auto& v = lod.faces[f].vertices;
                if (sel.faces[f] && v.size() == 3)
                {
                    auto at = [&](int i)
                    {
                        const auto& p = lod.points[v[i].point];
                        return GR::Vec3{p.x, p.y, p.z};
                    };
                    rig.rifleProxy = GR::ProxyFrame(at(0), at(1), at(2));
                    rig.hasRifleProxy = true;
                }
            }
        }
    }
    if (!rig.hasRifleProxy)
    {
        std::cerr << "  warning: no rifle proxy in " << p3d.filename().string() << std::endl;
    }
    return rig;
}

GR::StockAnimation ReadStockAnimation(const fs::path& rtm)
{
    Poseidon::Asset::Formats::RTMAnimation anim;
    if (!Poseidon::Asset::Formats::readRTMFromFile(rtm.string().c_str(), anim))
    {
        throw std::runtime_error("cannot read " + rtm.string());
    }
    GR::StockAnimation out;
    out.bones = anim.boneNames;
    out.stepX = anim.stepX;
    out.stepZ = anim.stepZ;
    for (const auto& phase : anim.phases)
    {
        GR::RtmPhase p;
        p.time = phase.time;
        for (const auto& t : phase.transforms)
        {
            GR::Affine a;
            std::memcpy(a.m, t.m, sizeof(a.m));
            p.matrices.push_back(a);
        }
        out.phases.push_back(std::move(p));
    }
    return out;
}

StatePlan PlanState(const std::string& state)
{
    for (const auto& special : SpecialStates)
    {
        if (state == special.state)
        {
            StatePlan plan;
            plan.legs = special.legs;
            plan.hands = special.hands ? special.hands : "";
            plan.travel = special.travel;
            plan.rate = special.rate;
            plan.weapons.rifleInHands = special.rifleInHands;
            plan.weapons.launcherInHands = special.launcherInHands;
            if (std::string(special.legs).rfind("089_tsm", 0) == 0)
            {
                plan.weapons.armsForward = LoweredArmsForward; // the rifle held low
            }
            // named after the animation (states sharing one share the file)
            std::string legsName = Lower(special.legs);
            std::replace(legsName.begin(), legsName.end(), '+', '_');
            plan.rtm = std::string("g_") + legsName +
                       (special.hands ? "_" + Lower(special.hands).substr(0, Lower(special.hands).find('_')) : "") +
                       (special.rifleInHands ? "" : "_s") +
                       (special.launcherInHands ? "_l" : "") +
                       (special.rate != 1 ? "_x" + std::to_string(static_cast<int>(special.rate * 10)) : "") + ".rtm";
            return plan;
        }
    }
    std::string name = state;
    // A transition plays the destination's pose.
    size_t to = name.find("To");
    if (to != std::string::npos && to > 0 && to + 2 < name.size() &&
        std::isupper(static_cast<unsigned char>(name[to + 2])))
    {
        name = name.substr(to + 2);
    }

    Stance stance = Stance::Upright;
    if (Contains(name, "Lying") || Contains(name, "Crawl"))
    {
        stance = Stance::Prone;
    }
    else if (name.rfind("WeaponStand", 0) == 0)
    {
        stance = Stance::Upright; // the launcher standing (AddLauncherMoves)
    }
    else if (name.rfind("Crouch", 0) == 0 || name.rfind("Weapon", 0) == 0 || Contains(name, "HandGunCrouch") ||
             Contains(name, "BinocCrouch"))
    {
        stance = Stance::Crouch;
    }

    Hands hands = Hands::Rifle;
    if (Contains(name, "HandGun"))
    {
        hands = Hands::Pistol;
    }
    else if (Contains(name, "Binoc"))
    {
        hands = Hands::Binoculars;
    }
    else if (Contains(name, "ReloadAT"))
    {
        hands = Hands::ReloadLauncher;
    }
    else if (Contains(name, "Reload"))
    {
        hands = Hands::Reload;
    }
    else if (Contains(name, "ThrowGrenade"))
    {
        hands = Hands::Grenade;
    }
    else if (name.rfind("Weapon", 0) == 0)
    {
        hands = Hands::Launcher;
    }

    Motion motion = Motion::Idle;
    if (Contains(name, "Dying") || Contains(name, "Dead"))
    {
        motion = Motion::Death;
    }
    else if (Contains(name, "TurnL"))
    {
        motion = Motion::TurnLeft;
    }
    else if (Contains(name, "TurnR"))
    {
        motion = Motion::TurnRight;
    }
    else if (Contains(name, "Sprint") || Contains(name, "FastCrawl"))
    {
        motion = Motion::Sprint;
    }
    else
    {
        bool run = Contains(name, "Run");
        bool moving = run || Contains(name, "Walk") || Contains(name, "Crawl");
        if (moving)
        {
            // direction suffix: F, LF, RF, NF, L, R, LB, RB, B
            std::string dir = name.substr(name.find_last_of("abcdefghijklmnopqrstuvwxyz") + 1);
            if (dir == "B" || dir == "LB" || dir == "RB")
            {
                motion = Motion::Back;
            }
            else if (dir == "L")
            {
                motion = Motion::Left;
            }
            else if (dir == "R")
            {
                motion = Motion::Right;
            }
            else
            {
                motion = run ? Motion::RunForward : Motion::WalkForward;
            }
        }
    }

    // Standing moves Ghost Recon has nothing for (taking a flag, treating the
    // wounded, ladders, orders, getting in, civilians...): the relaxed stance,
    // the rifle lowered, not the combat stance aiming straight ahead.
    if (stance == Stance::Upright && hands == Hands::Rifle && motion == Motion::Idle && name != "Combat" &&
        state != "CombatRelaxed")
    {
        return PlanState("CombatRelaxed");
    }

    static const char* stanceName[] = {"u", "c", "p"};
    static const char* motionName[] = {"idle", "walkf", "runf",  "sprint", "back",
                                       "left", "right", "turnl", "turnr",  "death"};
    static const char* handsName[] = {"rifle", "pistol", "binoc", "at", "reload", "reloadat", "grenade", "empty"};

    StatePlan plan;
    // Launcher states hold the launcher; launcher, pistol and binocular states sling the rifle.
    plan.weapons.launcherInHands = hands == Hands::Launcher || hands == Hands::ReloadLauncher;
    plan.weapons.rifleInHands = !plan.weapons.launcherInHands && hands != Hands::Pistol && hands != Hands::Binoculars;
    if (motion == Motion::Death)
    {
        plan.legs = LegsAnimation(stance, motion);
        plan.holdEnd = Contains(name, "Dead");
        plan.rtm = std::string(stanceName[static_cast<int>(stance)]) + (plan.holdEnd ? "_dead" : "_dying");
    }
    else if (const char* action = ActionAnimation(stance, hands))
    {
        plan.legs = action;
        plan.rtm = std::string(stanceName[static_cast<int>(stance)]) + "_" + handsName[static_cast<int>(hands)];
        // a throw: its start winds up and lets go (the grenade flies when it
        // ends), its end follows through
        if (hands == Hands::Grenade && Contains(name, "Start"))
        {
            plan.to = ThrowRelease;
            plan.rtm += "_a";
        }
        else if (hands == Hands::Grenade && Contains(name, "End"))
        {
            plan.from = ThrowRelease;
            plan.rtm += "_b";
        }
    }
    else
    {
        plan.legs = LegsAnimation(stance, motion);
        const char* upper = HandsAnimation(stance, hands);
        plan.hands = upper ? upper : "";
        // jogging: the rifle a little lowered (some of the relaxed stance mixed in)
        if (upper && hands == Hands::Rifle && Contains(name, "Run") && stance != Stance::Prone)
        {
            plan.hands2 = "089_tsm_base";
            plan.handsMix = JogLowered;
            plan.weapons.armsForward = LoweredArmsForward;
        }
        plan.travel = motion != Motion::Idle && motion != Motion::TurnLeft && motion != Motion::TurnRight;
        plan.rate = motion == Motion::Sprint ? 1.6f : 1.0f;
        plan.rtm = std::string(stanceName[static_cast<int>(stance)]) + "_" + handsName[static_cast<int>(hands)] + "_" +
                   motionName[static_cast<int>(motion)] + (plan.hands2.empty() ? "" : "_low");
    }
    plan.rtm += ".rtm";
    return plan;
}

// Cold War Assault bone -> Ghost Recon bone for the BlendAnims lists ("" = none).
std::string BlendBone(const std::string& cwa)
{
    static const std::map<std::string, std::string> map = {
        {"hlava", "hlava"},      {"krk", "krk"},         {"zbran", "zbran"},     {"roura", "roura"},
        {"lrameno", ""},         {"prameno", ""},        {"lbiceps", "LBicep"},  {"pbiceps", "RBicep"},
        {"lloket", "LForearm"},  {"ploket", "RForearm"}, {"lruka", "lruka"},     {"pruka", "pruka"},
        {"hrudnik", "SpineTop"}, {"zebra", "SpineMid"},  {"bricho", "SpineLow"}, {"lprsty", "LToe"},
        {"pprsty", "RToe"},      {"lchodidlo", "LFoot"}, {"pchodidlo", "RFoot"}, {"lholen", "LCalf"},
        {"pholen", "RCalf"},     {"lstehno", "LThigh"},  {"pstehno", "RThigh"},  {"lzadek", ""},
        {"pzadek", ""},
    };
    auto it = map.find(Lower(cwa));
    return it == map.end() ? "" : it->second;
}

std::string Trim(const std::string& s)
{
    size_t b = s.find_first_not_of(" \t\r\n");
    size_t e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? "" : s.substr(b, e - b + 1);
}

// Cold War Assault's moves have only empty stubs for the hand-gun states
// (HandGunStand, HandGunCrouch, HandGunLying), though the engine fully
// supports pistols. This adds what pistols need to the decompiled CfgMovesMC
// lines before the Ghost Recon copy is made: an action map per stance, the
// idle, walk, run and turn states (each derived from its rifle counterpart for
// speed and step, with its own pistol animation planned from its name), the
// interpolation groups that connect them, and transitions to and from the
// rifle stances.
// Ghost Recon's deaths, as it picks them: by stance (upright, running,
// crouched, prone), by where the bullet struck (head, torso, arm, leg) and
// the side it came from (f: from the front, the body falls back; b: from
// behind; l, r: from that side; several letters: any of them). Each becomes
// a dying move and its held last pose (AddDeathMoves); the engine chooses
// among them from the killing hit (CfgGRDeaths, Man::ChooseDeathMove).
struct DeathAnim
{
    const char* bmf;
    const char* stance; // Upright, Run, Crouch, Prone
    const char* zone;   // head, torso, larm, rarm, lleg, rleg, explosion, any
    const char* from;   // f, b, l, r (any of the letters given)
};

const DeathAnim DeathAnims[] = {
    {"707_tud_head_f3", "Upright", "head", "f"},
    {"708_tud_head_f4", "Upright", "head", "f"},
    {"710_tud_head_f6", "Upright", "head", "f"},
    {"712_tud_head_f8", "Upright", "head", "f"},
    {"713_tud_head_f9", "Upright", "head", "f"},
    {"714_tud_head_f10", "Upright", "head", "f"},
    {"762_tud_face_f1", "Upright", "head", "f"},
    {"764_tud_face_f2", "Upright", "head", "f"},
    {"766_tud_head", "Upright", "head", "f"},
    {"701_tud_head_b2", "Upright", "head", "b"},
    {"704_tud_head_b5", "Upright", "head", "b"},
    {"715_tud_head_l1", "Upright", "head", "l"},
    {"716_tud_head_l2", "Upright", "head", "l"},
    {"717_tud_head_l3", "Upright", "head", "l"},
    {"720_tud_head_r1", "Upright", "head", "r"},
    {"721_tud_head_r2", "Upright", "head", "r"},
    {"723_tud_head_r4", "Upright", "head", "r"},
    {"724_tud_head_r5", "Upright", "head", "r"},
    {"744_tud_torso_f1", "Upright", "torso", "f"},
    {"745_tud_torso_f2", "Upright", "torso", "f"},
    {"747_tud_torso_f4", "Upright", "torso", "f"},
    {"767_tud_guts", "Upright", "torso", "f"},
    {"740_tud_torso_b2", "Upright", "torso", "b"},
    {"741_tud_torso_b3", "Upright", "torso", "b"},
    {"752_tud_torso_l4", "Upright", "torso", "l"},
    {"754_tud_torso_r1", "Upright", "torso", "r"},
    {"765_tud_torso_r1", "Upright", "torso", "r"},
    {"726_tud_larm_2", "Upright", "larm", "fblr"},
    {"727_tud_larm_3", "Upright", "larm", "fblr"},
    {"732_tud_rarm_2", "Upright", "rarm", "fblr"},
    {"733_tud_rarm_3", "Upright", "rarm", "fblr"},
    {"730_tud_lleg_f", "Upright", "lleg", "f"},
    {"729_tud_lleg_s", "Upright", "lleg", "blr"},
    {"737_tud_rleg_f", "Upright", "rleg", "f"},
    {"736_tud_rleg_b", "Upright", "rleg", "b"},
    {"738_tud_rleg_s", "Upright", "rleg", "lr"},
    // (a blast's deaths are named for the way it throws him: _f forward,
    // from a blast behind him)
    {"760_tud_exp_f", "Upright", "explosion", "b"},
    {"759_tud_exp_b", "Upright", "explosion", "f"},
    {"2012_tud_run_a", "Run", "any", "fblr"},
    {"2013_tud_run_b", "Run", "any", "fblr"},
    {"2014_tud_run_c", "Run", "any", "fblr"},
    {"2015_tud_run_d", "Run", "any", "fblr"},
    {"2037_tud_run_e", "Run", "any", "fblr"},
    {"2038_tud_run_f", "Run", "any", "fblr"},
    {"2009_tud_run_hl_a", "Run", "head", "fblr"},
    {"2010_tud_run_hl_b", "Run", "head", "fblr"},
    {"2011_tud_run_hl_c", "Run", "head", "fblr"},
    {"602_tcd_head_f3", "Crouch", "head", "f"},
    {"617_tcd_head_b3", "Crouch", "head", "b"},
    {"619_tcd_head_b5", "Crouch", "head", "b"},
    {"605_tcd_head_l5", "Crouch", "head", "l"},
    {"609_tcd_head_l5", "Crouch", "head", "l"},
    {"614_tcd_head_r5", "Crouch", "head", "r"},
    {"633_tcd_torso_f2", "Crouch", "torso", "f"},
    {"637_tcd_torso_b1", "Crouch", "torso", "b"},
    {"642_tcd_torso_l1", "Crouch", "torso", "l"},
    {"647_tcd_torso_r1", "Crouch", "torso", "r"},
    {"620_tcd_larm_f1", "Crouch", "larm", "fblr"},
    {"626_tcd_rarm_f1", "Crouch", "rarm", "fblr"},
    {"627_tcd_rarm_f2", "Crouch", "rarm", "fblr"},
    {"628_tcd_rarm_f3", "Crouch", "rarm", "fblr"},
    {"623_tcd_lleg_f", "Crouch", "lleg", "fb"},
    {"624_tcd_lleg_s", "Crouch", "lleg", "lr"},
    {"629_tcd_rleg_f2", "Crouch", "rleg", "fb"},
    {"630_tcd_rleg_s", "Crouch", "rleg", "lr"},
    {"586_tpd_head_f", "Prone", "head", "f"},
    {"585_tpd_head_b", "Prone", "head", "b"},
    {"587_tpd_head_l", "Prone", "head", "l"},
    {"588_tpd_head_r", "Prone", "head", "r"},
    {"590_tpd_lleg_f", "Prone", "lleg", "fblr"},
    {"591_tpd_rarm_f", "Prone", "rarm", "fblr"},
    {"592_tpd_rleg_f", "Prone", "rleg", "fblr"},
};

std::string DeathDyingState(const DeathAnim& d)
{
    return std::string("GRDie_") + d.bmf;
}

std::string DeathDeadState(const DeathAnim& d)
{
    return std::string("GRDead_") + d.bmf;
}

// The death moves (into CfgMovesMC >> States, before it is copied to the
// Ghost Recon moves): each death's dying move, reached from its stance as the
// stock deaths are, and its held last pose, kept (no stock variants).
// Ghost Recon's idles: variants of a stance the engine plays now and then
// (variantsAI[] / variantsPlayer[]: the variants and their chances, the rest the
// stance itself), each a state of its own (in SpecialStates) like the stock
// CombatStillV1: looped, equivalent to the stance.
struct IdleVariants
{
    const char* stance;
    std::vector<const char*> variants; // the stock ones the stance had, then Ghost Recon's
    float aiShare, playerShare;        // of the time, all its variants together
};
const IdleVariants IdleSets[] = {
    {"Combat", {"CombatStillPlayer", "CombatStillV1", "GRCombatIdle3", "GRCombatIdle7", "GRCombatIdle8"}, 0.6f, 0.4f},
    {"Crouch",
     {"GRCrouchIdle3", "GRCrouchIdle4", "GRCrouchIdle5", "GRCrouchIdle6", "GRCrouchIdle7", "GRCrouchIdle8"},
     0.6f,
     0.4f},
    {"CombatRelaxed", {"CombatRelaxedStill", "GRRelaxedIdle1"}, 0.8f, 0.5f},
    {"HandGunStand", {"GRHandGunStandIdleB", "GRHandGunStandIdleD", "GRHandGunStandIdleE"}, 0.5f, 0.4f},
    {"HandGunCrouch", {"GRHandGunCrouchIdleA", "GRHandGunCrouchIdleB"}, 0.5f, 0.4f},
};

// Where a States member class's body is (the line of its "{" and of its "};"),
// in CfgMovesMC; false if there is none.
bool FindMoveState(const std::vector<std::string>& lines, const std::string& state, size_t& open, size_t& close)
{
    bool inMoves = false, inStates = false;
    int depth = 0;
    for (size_t i = 0; i < lines.size(); i++)
    {
        const std::string t = Trim(lines[i]);
        if (!inMoves)
        {
            inMoves = t == "class CfgMovesMC";
            continue;
        }
        if (t == "{")
        {
            depth++;
            continue;
        }
        if (t == "};" || t == "}")
        {
            if (--depth == 0)
            {
                return false;
            }
            if (depth == 1)
            {
                inStates = false;
            }
            continue;
        }
        if (depth == 1 && t.rfind("class States", 0) == 0)
        {
            inStates = true;
        }
        if (inStates && depth == 2 && t.rfind("class ", 0) == 0 && t.back() != ';')
        {
            const std::string rest = t.substr(6);
            if (Trim(rest.substr(0, rest.find(':'))) != state)
            {
                continue;
            }
            open = i + 1;
            int d = 0;
            for (size_t j = open; j < lines.size(); j++)
            {
                const std::string u = Trim(lines[j]);
                if (u == "{")
                {
                    d++;
                }
                else if ((u == "};" || u == "}") && --d == 0)
                {
                    close = j;
                    return true;
                }
            }
            return false;
        }
    }
    return false;
}

void AddIdleMoves(std::vector<std::string>& lines)
{
    for (const IdleVariants& set : IdleSets)
    {
        size_t open = 0, close = 0;
        if (!FindMoveState(lines, set.stance, open, close))
        {
            throw std::runtime_error(std::string("no move state ") + set.stance);
        }
        // the stance's own variant lists out (one line or several), the new ones in
        for (size_t i = open + 1; i < close;)
        {
            const std::string t = Trim(lines[i]);
            if (t.rfind("variantsAI[]", 0) != 0 && t.rfind("variantsPlayer[]", 0) != 0)
            {
                i++;
                continue;
            }
            size_t end = i;
            if (t.find("};") == std::string::npos)
            {
                while (end < close && Trim(lines[end]) != "};")
                {
                    end++;
                }
            }
            lines.erase(lines.begin() + i, lines.begin() + end + 1);
            close -= end + 1 - i;
        }
        auto list = [&](const char* key, float share)
        {
            std::ostringstream l;
            l << "\t\t\t" << key << "[]={";
            for (const char* v : set.variants)
            {
                l << "\"" << v << "\"," << share / set.variants.size() << ",";
            }
            l << "\"" << set.stance << "\"};";
            return l.str();
        };
        lines.insert(lines.begin() + close, {list("variantsAI", set.aiShare), list("variantsPlayer", set.playerShare)});
        // Ghost Recon's: states like CombatStillV1 (the stock ones are there)
        std::vector<std::string> states;
        for (const char* v : set.variants)
        {
            size_t o = 0, c = 0;
            if (std::string(v).rfind("GR", 0) != 0 || FindMoveState(lines, v, o, c))
            {
                continue;
            }
            states.push_back(std::string("\t\tclass ") + v + ": " + set.stance);
            states.push_back("\t\t{");
            states.push_back("\t\t\tlooped=1;");
            states.push_back(std::string("\t\t\tequivalentTo=\"") + set.stance + "\";");
            states.push_back("\t\t\tvariantsAI[]={};");
            states.push_back("\t\t\tvariantsPlayer[]={};");
            states.push_back("\t\t};");
        }
        FindMoveState(lines, set.stance, open, close);
        lines.insert(lines.begin() + close + 1, states.begin(), states.end());
    }
}

// The stock addons' own crew moves (CfgMovesMC States in AddOns\*.pbo: the
// Vulcan's gunner, the M2A2's crew, the AH-64's...) put in the game config's
// States, so the Ghost Recon moves (CfgMovesGR, copied from them) have them and
// their animations are retargeted as the game's are: without them a Ghost Recon
// soldier in such a seat stood up through it. Their files lower case, without
// the leading '\'; their RTMs in stockanim\<the path's first folder>. States
// the game config already has are left as they are.
void AppendAddonMoves(std::vector<std::string>& lines, const fs::path& cwaDir, const fs::path& stagingRoot)
{
    // (the game config's States: where they end, and their names)
    size_t statesEnd = 0;
    std::set<std::string> known, bases;
    {
        int depth = 0;
        bool inMoves = false, inStates = false;
        for (size_t i = 0; i < lines.size(); i++)
        {
            const std::string t = Trim(lines[i]);
            if (!inMoves)
            {
                inMoves = t == "class CfgMovesMC";
                continue;
            }
            if (t == "{")
            {
                depth++;
                continue;
            }
            if (t == "};")
            {
                depth--;
                if (inStates && depth == 1)
                {
                    statesEnd = i;
                    break;
                }
                continue;
            }
            if (depth == 1 && t.rfind("class States", 0) == 0)
            {
                inStates = true;
            }
            if (inStates && depth == 2 && t.rfind("class ", 0) == 0)
            {
                std::string rest = t.substr(6);
                known.insert(Trim(rest.substr(0, rest.find_first_of(":;"))));
            }
            // (the moves' own classes, the bases states may name: Default, DefaultDie)
            if (depth == 1 && t.rfind("class ", 0) == 0)
            {
                std::string rest = t.substr(6);
                bases.insert(Trim(rest.substr(0, rest.find_first_of(":;"))));
            }
        }
    }
    if (statesEnd == 0)
    {
        return;
    }
    std::vector<std::string> insert;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(cwaDir / "AddOns", ec))
    {
        if (Lower(entry.path().extension().string()) != ".pbo")
        {
            continue;
        }
        // (not the Resistance addon's, O.pbo: its own hand-gun moves, no crew's)
        if (Lower(entry.path().stem().string()) == "o")
        {
            continue;
        }
        const fs::path work = stagingRoot / "addonmoves" / Lower(entry.path().stem().string());
        fs::create_directories(work);
        PboCommand::Extract(entry.path().string(), work.string(), "config.bin");
        fs::path bin;
        for (const auto& f : fs::recursive_directory_iterator(work, ec))
        {
            if (Lower(f.path().filename().string()) == "config.bin")
            {
                bin = f.path();
            }
        }
        if (bin.empty() || ConfigCommand::Debin(bin.string(), (work / "config.cpp").string()) != 0)
        {
            continue;
        }
        std::vector<std::string> mine;
        {
            std::ifstream in(work / "config.cpp");
            for (std::string line; std::getline(in, line);)
            {
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                mine.push_back(line);
            }
        }
        // its States' classes (depth 2 on), each kept unless the game has it
        std::vector<std::string> states;
        std::set<std::string> folders;
        int depth = 0;
        bool inMoves = false, inStates = false, skipping = false;
        for (const auto& line : mine)
        {
            const std::string t = Trim(line);
            if (!inMoves)
            {
                inMoves = t == "class CfgMovesMC";
                continue;
            }
            if (t == "{")
            {
                depth++;
            }
            else if (t == "};")
            {
                depth--;
                if (depth == 0)
                {
                    break;
                }
                if (inStates && depth == 1)
                {
                    inStates = false;
                    continue;
                }
            }
            else if (depth == 1 && t.rfind("class States", 0) == 0)
            {
                inStates = true;
                continue;
            }
            // (the States' own brace: a state's takes the depth to 3)
            if (!inStates || depth < 2 || (depth == 2 && t == "{"))
            {
                continue;
            }
            if (depth == 2 && t.rfind("class ", 0) == 0)
            {
                std::string rest = t.substr(6);
                const std::string name = Trim(rest.substr(0, rest.find_first_of(":;")));
                // (and one whose base the game's moves have not: the Resistance
                // addon's hand-gun states, on its own HandGunDefault)
                const size_t colon = rest.find(':');
                const std::string base = colon == std::string::npos ? std::string() : Trim(rest.substr(colon + 1));
                skipping = known.count(name) > 0 || (!base.empty() && !known.count(base) && !bases.count(base));
                if (!skipping)
                {
                    known.insert(name);
                }
            }
            if (skipping)
            {
                continue;
            }
            std::string out = line;
            if (t.rfind("file=", 0) == 0)
            {
                std::string v = t.substr(5);
                v.erase(std::remove(v.begin(), v.end(), '"'), v.end());
                v.erase(std::remove(v.begin(), v.end(), ';'), v.end());
                v = Lower(Trim(v));
                while (!v.empty() && (v.front() == '\\' || v.front() == '/'))
                {
                    v.erase(v.begin());
                }
                if (const size_t slash = v.find('\\'); slash != std::string::npos)
                {
                    folders.insert(v.substr(0, slash));
                }
                out = line.substr(0, line.find_first_not_of(" \t")) + "file=\"" + v + "\";";
            }
            states.push_back(out);
        }
        if (states.empty())
        {
            continue;
        }
        for (const std::string& folder : folders)
        {
            PboCommand::Extract(entry.path().string(), (stagingRoot / "stockanim" / folder).string(), ".rtm");
        }
        std::cout << "  crew moves from " << entry.path().filename().string() << ": " << states.size() << " lines"
                  << std::endl;
        insert.insert(insert.end(), states.begin(), states.end());
    }
    lines.insert(lines.begin() + statesEnd, insert.begin(), insert.end());
}

void AddDeathMoves(std::vector<std::string>& lines)
{
    size_t begin = lines.size();
    for (size_t i = 0; i < lines.size(); i++)
    {
        if (Trim(lines[i]) == "class CfgMovesMC")
        {
            begin = i;
            break;
        }
    }
    if (begin == lines.size())
    {
        throw std::runtime_error("CfgMovesMC not found in the game config");
    }
    // the States block (a depth-1 member) and its closing brace
    size_t states = lines.size();
    int depth = 0;
    for (size_t i = begin + 1; i < lines.size(); i++)
    {
        const std::string t = Trim(lines[i]);
        if (t == "{")
        {
            depth++;
        }
        else if (t == "};" || t == "}")
        {
            if (--depth == 0)
            {
                break;
            }
        }
        else if (depth == 1 && t.rfind("class States", 0) == 0)
        {
            states = i;
            break;
        }
    }
    if (states == lines.size())
    {
        throw std::runtime_error("CfgMovesMC has no States");
    }
    size_t close = lines.size();
    depth = 0;
    for (size_t i = states + 1; i < lines.size(); i++)
    {
        const std::string t = Trim(lines[i]);
        if (t == "{")
        {
            depth++;
        }
        else if (t == "};" || t == "}")
        {
            if (--depth == 0)
            {
                close = i;
                break;
            }
        }
    }
    std::vector<std::string> extra;
    for (const DeathAnim& d : DeathAnims)
    {
        const std::string stance = d.stance;
        const char* dyingBase = stance == "Crouch" ? "CrouchDying" : stance == "Prone" ? "LyingDying" : "CombatDying";
        const char* deadBase = stance == "Crouch" ? "CrouchDead" : stance == "Prone" ? "LyingDead" : "CombatDead";
        const char* from = stance == "Crouch" ? "Crouch" : stance == "Prone" ? "Lying" : "Combat";
        const std::string dying = DeathDyingState(d), dead = DeathDeadState(d);
        extra.push_back("\t\tclass " + dying + ": " + dyingBase);
        extra.push_back("\t\t{");
        extra.push_back("\t\t\tfile=\"" + Lower(d.bmf) + ".rtm\";");
        extra.push_back("\t\t\tspeed=-1;");
        if (stance == "Run")
        {
            extra.push_back("\t\t\tconnectFrom[]={\"Combat\",1};");
            extra.push_back("\t\t\tinterpolateFrom[]={\"CombatRunF\",1,\"CombatWalkF\",1};");
        }
        else
        {
            extra.push_back(std::string("\t\t\tconnectFrom[]={\"") + from + "\",1};");
        }
        extra.push_back("\t\t\tconnectTo[]={\"" + dead + "\",1};");
        extra.push_back("\t\t};");
        extra.push_back("\t\tclass " + dead + ": " + deadBase);
        extra.push_back("\t\t{");
        extra.push_back("\t\t\tfile=\"" + Lower(d.bmf) + "_dead.rtm\";");
        extra.push_back("\t\t\tspeed=10000000000.000000;");
        extra.push_back("\t\t\tvariantsPlayer[]={};");
        extra.push_back("\t\t\tvariantsAI[]={};");
        extra.push_back("\t\t\tequivalentTo=\"" + dead + "\";");
        extra.push_back("\t\t\tconnectFrom[]={};");
        extra.push_back("\t\t\tinterpolateFrom[]={};");
        extra.push_back("\t\t};");
    }
    lines.insert(lines.begin() + close, extra.begin(), extra.end());
}

// The engine's choice of death (Man::ChooseDeathMove): per stance, the dead
// states for each zone and side (zone_side), each zone (zone) and all (any).
std::string DeathConfig()
{
    std::ostringstream cfg;
    cfg << "class CfgGRDeaths\n{\n";
    for (const char* stance : {"Upright", "Run", "Crouch", "Prone"})
    {
        std::map<std::string, std::vector<std::string>> lists;
        for (const DeathAnim& d : DeathAnims)
        {
            if (std::string(d.stance) != stance)
            {
                continue;
            }
            const std::string dead = DeathDeadState(d);
            if (std::string(d.zone) != "explosion")
            {
                lists["any"].push_back(dead);
            }
            lists[d.zone].push_back(dead);
            for (const char* c = d.from; *c; c++)
            {
                lists[std::string(d.zone) + "_" + *c].push_back(dead);
            }
        }
        cfg << "\tclass " << stance << "\n\t{\n";
        for (const auto& [key, states] : lists)
        {
            cfg << "\t\t" << key << "[]={";
            for (size_t i = 0; i < states.size(); i++)
            {
                cfg << (i ? "," : "") << "\"" << states[i] << "\"";
            }
            cfg << "};\n";
        }
        cfg << "\t};\n";
    }
    cfg << "};\n";
    return cfg.str();
}

void AddHandGunMoves(std::vector<std::string>& lines)
{
    struct Stance
    {
        const char* name;       // HandGunStand
        const char* rifle;      // its rifle idle state
        const char* rifleMoves; // prefix of the rifle movement states
        const char* actions;    // rifle action map
        const char* walk;       // movement verb in the state names
        const char* fast;       // fast movement verb
        int upDegree;           // ManPosHandGunStand...
        const char* up;
        const char* down;
    };
    // upDegree values are the engine's ManPos numbers (ManPosHandGunLying = 5,
    // ManPosHandGunCrouch = 7, ManPosHandGunStand = 9).
    static const Stance stances[] = {
        {"HandGunStand", "Combat", "Combat", "CombatActions", "Walk", "Run", 9, "HandGunStand", "HandGunCrouch"},
        {"HandGunCrouch", "Crouch", "Crouch", "CrouchActions", "Walk", "Run", 7, "HandGunStand", "HandGunLying"},
        {"HandGunLying", "Lying", "Lying", "LyingActions", "Crawl", "Crawl", 5, "HandGunCrouch", "HandGunLying"},
    };
    static const char* dirs[] = {"F", "LF", "RF", "L", "R", "LB", "RB", "B"};

    // Locate the blocks inside CfgMovesMC (depth 1 members).
    size_t begin = lines.size();
    for (size_t i = 0; i < lines.size(); i++)
    {
        if (Trim(lines[i]) == "class CfgMovesMC")
        {
            begin = i;
            break;
        }
    }
    if (begin == lines.size())
    {
        throw std::runtime_error("CfgMovesMC not found in the game config");
    }
    auto blockEnd = [&](size_t open) // index of the "};" closing the block whose "{" is at `open`
    {
        int depth = 0;
        for (size_t i = open; i < lines.size(); i++)
        {
            std::string t = Trim(lines[i]);
            if (t == "{")
            {
                depth++;
            }
            else if (t == "};" || t == "}")
            {
                if (--depth == 0)
                {
                    return i;
                }
            }
        }
        throw std::runtime_error("unbalanced braces in the game config");
    };
    auto member = [&](const std::string& prefix) // a depth-1 member of CfgMovesMC starting with `prefix`
    {
        size_t end = blockEnd(begin + 1);
        int depth = 0;
        for (size_t i = begin + 1; i < end; i++)
        {
            std::string t = Trim(lines[i]);
            if (t == "{")
            {
                depth++;
            }
            else if (t == "};" || t == "}")
            {
                depth--;
            }
            else if (depth == 1 && t.rfind(prefix, 0) == 0)
            {
                return i;
            }
        }
        throw std::runtime_error("CfgMovesMC has no " + prefix);
    };

    // Work from the end of the file backwards so earlier indices stay valid.
    // transitionsSimple: pistol <-> rifle in each stance, pistol stances among themselves.
    {
        size_t at = member("transitionsSimple[]=") + 1; // its "{" line
        std::vector<std::string> extra;
        auto pair = [&](const std::string& a, const std::string& b)
        {
            extra.push_back("\t\t\"" + a + "\",");
            extra.push_back("\t\t\"" + b + "\",");
            extra.push_back("\t\t1,");
        };
        // (rifle <-> pistol goes through the draw states added below)
        pair("HandGunStand", "HandGunCrouch");
        pair("HandGunCrouch", "HandGunStand");
        pair("HandGunCrouch", "HandGunLying");
        pair("HandGunLying", "HandGunCrouch");
        lines.insert(lines.begin() + at + 1, extra.begin(), extra.end());
    }
    // Interpolations: each stance's pistol states blend into each other.
    {
        size_t open = member("class Interpolations") + 1;
        size_t close = blockEnd(open);
        std::vector<std::string> extra;
        for (const auto& s : stances)
        {
            extra.push_back(std::string("\t\t") + s.name + "Moves[]=");
            extra.push_back("\t\t{");
            extra.push_back("\t\t\t1,");
            std::vector<std::string> names{s.name};
            for (const char* d : dirs)
            {
                names.push_back(std::string(s.name) + s.walk + d);
                if (std::string(s.fast) != s.walk)
                {
                    names.push_back(std::string(s.name) + s.fast + d);
                }
            }
            for (size_t n = 0; n < names.size(); n++)
            {
                extra.push_back("\t\t\t\"" + names[n] + "\"" + (n + 1 < names.size() ? "," : ""));
            }
            extra.push_back("\t\t};");
        }
        lines.insert(lines.begin() + close, extra.begin(), extra.end());
    }
    // States: replace the stubs, add the movement states.
    {
        size_t open = member("class States") + 1;
        for (const auto& s : stances)
        {
            for (size_t i = open; i < lines.size(); i++)
            {
                std::string t = Trim(lines[i]);
                if (t.rfind(std::string("class ") + s.name + ":", 0) == 0 || t == std::string("class ") + s.name)
                {
                    size_t end = blockEnd(i + 1);
                    lines.erase(lines.begin() + i, lines.begin() + end + 1);
                    break;
                }
            }
        }
        size_t close = blockEnd(open);
        std::vector<std::string> extra;
        auto state = [&](const std::string& name, const std::string& base, const char* actions)
        {
            extra.push_back("\t\tclass " + name + ": " + base);
            extra.push_back("\t\t{");
            extra.push_back(std::string("\t\t\tactions=\"") + actions + "\";");
            extra.push_back("\t\t\tfile=\"\";");
            extra.push_back("\t\t\tshowHandGun=1;"); // the pistol is drawn in the right hand
            // not the rifle stance's idle variants (rifle states: the pistol
            // would be put away for them), nor taken for the rifle stance
            extra.push_back("\t\t\tvariantsAI[]={};");
            extra.push_back("\t\t\tvariantsPlayer[]={};");
            extra.push_back("\t\t\tequivalentTo=\"" + name + "\";");
            extra.push_back("\t\t};");
        };
        for (const auto& s : stances)
        {
            std::string actions = std::string(s.name) + "Actions";
            state(s.name, s.rifle, actions.c_str());
            for (const char* d : dirs)
            {
                state(std::string(s.name) + s.walk + d, std::string(s.rifleMoves) + s.walk + d, actions.c_str());
                if (std::string(s.fast) != s.walk)
                {
                    state(std::string(s.name) + s.fast + d, std::string(s.rifleMoves) + s.fast + d, actions.c_str());
                }
            }
            for (const char* turn : {"TurnL", "TurnR"})
            {
                state(std::string(s.name) + turn, std::string(s.rifleMoves) + turn, actions.c_str());
            }
            // the pistol's magazine change, from the stance and back to it
            {
                const std::string reload = std::string(s.name) + "ReloadMagazine";
                extra.push_back("\t\tclass " + reload + ": " + s.rifle + "ReloadMagazine");
                extra.push_back("\t\t{");
                extra.push_back("\t\t\tactions=\"" + actions + "\";");
                extra.push_back("\t\t\tfile=\"\";");
                extra.push_back("\t\t\tspeed=-1;");
                extra.push_back("\t\t\tshowHandGun=1;");
                extra.push_back(std::string("\t\t\tconnectFrom[]={\"") + s.name + "\",1};");
                extra.push_back(std::string("\t\t\tconnectTo[]={\"") + s.name + "\",1};");
                extra.push_back("\t\t};");
            }
            // Switching weapons plays two one-shot states between the two stances:
            // the weapon in the hands put away (CombatToHandGunStand), then the
            // other drawn (CombatToHandGunStandDraw); and back the same way.
            auto draw = [&](const std::string& from, const std::string& to, const std::string& toActions, bool pistol)
            {
                const std::string away = from + "To" + to;
                auto oneShot = [&](const std::string& name, bool handGun, const std::string& next)
                {
                    extra.push_back("\t\tclass " + name + ": Default");
                    extra.push_back("\t\t{");
                    extra.push_back("\t\t\tactions=\"" + toActions + "\";");
                    extra.push_back("\t\t\tfile=\"\";");
                    extra.push_back("\t\t\tspeed=-1;");
                    extra.push_back("\t\t\tlooped=0;");
                    extra.push_back("\t\t\tsoundEnabled=0;");
                    extra.push_back("\t\t\tenableOptics=0;");
                    if (handGun)
                    {
                        extra.push_back("\t\t\tshowHandGun=1;");
                    }
                    if (name == away)
                    {
                        extra.push_back("\t\t\tconnectFrom[]={\"" + from + "\",0.5};");
                    }
                    extra.push_back("\t\t\tconnectTo[]={\"" + next + "\",0.5};");
                    extra.push_back("\t\t};");
                };
                // the pistol shows while it is out: putting it away, or once drawn
                oneShot(away, !pistol, away + "Draw");
                oneShot(away + "Draw", pistol, to);
            };
            draw(s.rifle, s.name, actions, true);
            draw(s.name, s.rifle, s.actions, false);
        }
        lines.insert(lines.begin() + close, extra.begin(), extra.end());
    }
    // Action maps, one per stance, on top of the rifle ones.
    {
        size_t open = member("class Actions") + 1;
        size_t close = blockEnd(open);
        std::vector<std::string> extra;
        for (const auto& s : stances)
        {
            extra.push_back(std::string("\t\tclass ") + s.name + "Actions: " + s.actions);
            extra.push_back("\t\t{");
            auto set = [&](const std::string& key, const std::string& value)
            { extra.push_back("\t\t\t" + key + "=\"" + value + "\";"); };
            set("stop", s.name);
            set("default", s.name);
            set("handGunOn", s.name);
            set("up", s.up);
            set("down", s.down);
            for (const char* d : dirs)
            {
                set(std::string("walk") + d, std::string(s.name) + s.walk + d);
                set(std::string("slow") + d, std::string(s.name) + s.walk + d);
                set(std::string("fast") + d, std::string(s.name) + s.fast + d);
            }
            set("turnL", std::string(s.name) + "TurnL");
            set("turnR", std::string(s.name) + "TurnR");
            // aware (relaxed) soldiers stand and turn with the pistol too: the
            // rifle's relaxed moves would put it back in their hands
            set("stopRelaxed", s.name);
            set("turnLRelaxed", std::string(s.name) + "TurnL");
            set("turnRRelaxed", std::string(s.name) + "TurnR");
            // changing the pistol's magazine, not the rifle's
            set("reloadMagazine", std::string(s.name) + "ReloadMagazine");
            extra.push_back("\t\t\tupDegree=" + std::to_string(s.upDegree) + ";");
            extra.push_back("\t\t};");
        }
        lines.insert(lines.begin() + close, extra.begin(), extra.end());
    }
}

// The launcher standing (WeaponStand): the stock launcher stance (Weapon) is
// kneeling only, and up or down put the launcher away. This one stands with it
// on the shoulder (the rifle's standing moves, the AT4's upper body: PlanState),
// walks, runs and sprints at the rifle's pace, and fires; down kneels with it
// (Weapon), up from there stands with it again (the engine keeps the launcher
// when up or down lead to a launcher stance). Raised it is taken off the
// back (CombatToWeaponStand), put away slung again (WeaponStandToCombat), and
// its reload is a gesture (ReloadAT).
void AddLauncherMoves(std::vector<std::string>& lines)
{
    static const char* dirs[] = {"F", "LF", "RF", "L", "R", "LB", "RB", "B"};
    static const char* sprintDirs[] = {"F", "LF", "RF"};
    size_t begin = lines.size();
    for (size_t i = 0; i < lines.size(); i++)
    {
        if (Trim(lines[i]) == "class CfgMovesMC")
        {
            begin = i;
            break;
        }
    }
    if (begin == lines.size())
    {
        throw std::runtime_error("CfgMovesMC not found in the game config");
    }
    auto blockEnd = [&](size_t open)
    {
        int depth = 0;
        for (size_t i = open; i < lines.size(); i++)
        {
            const std::string t = Trim(lines[i]);
            if (t == "{")
            {
                depth++;
            }
            else if ((t == "};" || t == "}") && --depth == 0)
            {
                return i;
            }
        }
        throw std::runtime_error("unbalanced braces in the game config");
    };
    auto member = [&](const std::string& prefix)
    {
        const size_t end = blockEnd(begin + 1);
        int depth = 0;
        for (size_t i = begin + 1; i < end; i++)
        {
            const std::string t = Trim(lines[i]);
            if (t == "{")
            {
                depth++;
            }
            else if (t == "};" || t == "}")
            {
                depth--;
            }
            else if (depth == 1 && t.rfind(prefix, 0) == 0)
            {
                return i;
            }
        }
        throw std::runtime_error("CfgMovesMC has no " + prefix);
    };
    // an action map's member (depth 2 in Actions), set to `value`
    auto setAction = [&](const std::string& map, const std::string& key, const std::string& value)
    {
        const size_t actions = member("class Actions") + 1;
        const size_t end = blockEnd(actions);
        for (size_t i = actions; i < end; i++)
        {
            const std::string t = Trim(lines[i]);
            if (t.rfind("class " + map + ":", 0) != 0 && t != "class " + map)
            {
                continue;
            }
            const size_t close = blockEnd(i + 1);
            for (size_t j = i + 2; j < close; j++)
            {
                if (Trim(lines[j]).rfind(key + "=", 0) == 0)
                {
                    lines[j] = "\t\t\t" + key + "=\"" + value + "\";";
                    return;
                }
            }
            lines.insert(lines.begin() + close, "\t\t\t" + key + "=\"" + value + "\";");
            return;
        }
        throw std::runtime_error("CfgMovesMC has no action map " + map);
    };

    // Interpolations: the standing launcher's moves among themselves and with the
    // kneeling one.
    {
        const size_t open = member("class Interpolations") + 1;
        const size_t close = blockEnd(open);
        std::vector<std::string> names{"WeaponStand", "WeaponStandTurnL", "WeaponStandTurnR"};
        for (const char* d : dirs)
        {
            names.push_back(std::string("WeaponStandWalk") + d);
            names.push_back(std::string("WeaponStandRun") + d);
        }
        for (const char* d : sprintDirs)
        {
            names.push_back(std::string("WeaponStandSprint") + d);
        }
        std::vector<std::string> extra;
        auto group = [&](const std::string& name, const char* speed, const std::vector<std::string>& states)
        {
            extra.push_back("\t\t" + name + "[]=");
            extra.push_back("\t\t{");
            extra.push_back(std::string("\t\t\t") + speed + ",");
            for (size_t n = 0; n < states.size(); n++)
            {
                extra.push_back("\t\t\t\"" + states[n] + "\"" + (n + 1 < states.size() ? "," : ""));
            }
            extra.push_back("\t\t};");
        };
        group("WeaponStandMoves", "1", names);
        // (no blend with the rifle's: raised and put away through the draw,
        // CombatToWeaponStand, and the stow, WeaponStandToCombat)
        group("WeaponStandKneel", "0.8", {"WeaponStand", "Weapon"});
        // the binoculars kept up from one stance to another (BinocActions'
        // up and down below)
        group("BinocStandKneel", "0.6", {"Binoc", "BinocCrouch"});
        group("BinocKneelProne", "0.5", {"BinocCrouch", "BinocLying"});
        group("BinocStandProne", "0.4", {"Binoc", "BinocLying"});
        lines.insert(lines.begin() + close, extra.begin(), extra.end());
    }
    // States, on the rifle's standing ones (their speeds, deaths, transitions).
    {
        const size_t open = member("class States") + 1;
        const size_t close = blockEnd(open);
        std::vector<std::string> extra;
        auto state = [&](const std::string& name, const std::string& base, bool fire)
        {
            extra.push_back("\t\tclass " + name + ": " + base);
            extra.push_back("\t\t{");
            extra.push_back("\t\t\tactions=\"WeaponStandActions\";");
            extra.push_back("\t\t\tfile=\"\";");
            extra.push_back("\t\t\tvariantsAI[]={};");
            extra.push_back("\t\t\tvariantsPlayer[]={};");
            extra.push_back("\t\t\tequivalentTo=\"" + name + "\";");
            if (fire)
            {
                extra.push_back("\t\t\tenableMissile=1;");
                extra.push_back("\t\t\tdisableWeapons=0;");
                extra.push_back("\t\t\trecoilSuffix=\"halffixed\";");
            }
            extra.push_back("\t\t};");
        };
        state("WeaponStand", "Combat", true);
        for (const char* d : dirs)
        {
            state(std::string("WeaponStandWalk") + d, std::string("CombatWalk") + d, true);
            state(std::string("WeaponStandRun") + d, std::string("CombatRun") + d, false);
        }
        for (const char* d : sprintDirs)
        {
            state(std::string("WeaponStandSprint") + d, std::string("CombatSprint") + d, false);
        }
        state("WeaponStandTurnL", "CombatTurnL", true);
        state("WeaponStandTurnR", "CombatTurnR", true);
        // taken off the back and shouldered standing, and put away again (the
        // rifle's standing stance only through these: SpecialStates)
        auto transition = [&](const std::string& name, const std::string& base, const std::string& from,
                              const std::string& to)
        {
            extra.push_back("\t\tclass " + name + ": " + base);
            extra.push_back("\t\t{");
            extra.push_back("\t\t\tactions=\"WeaponStandActions\";");
            extra.push_back("\t\t\tfile=\"\";");
            extra.push_back("\t\t\tequivalentTo=\"" + name + "\";");
            extra.push_back("\t\t\tconnectFrom[]={\"" + from + "\",1};");
            extra.push_back("\t\t\tconnectTo[]={\"" + to + "\",1};");
            extra.push_back("\t\t\tinterpolateTo[]={\"CombatDying\",0.1,\"CombatDyingVer2\",0.1};");
            extra.push_back("\t\t};");
        };
        transition("CombatToWeaponStand", "CombatToWeapon", "Combat", "WeaponStand");
        transition("WeaponStandToCombat", "WeaponToCombat", "WeaponStand", "Combat");
        lines.insert(lines.begin() + close, extra.begin(), extra.end());
    }
    // The action maps: its own, standing; raised standing from the standing
    // stances, kneeling from the others; up from kneeling stands with it.
    {
        const size_t open = member("class Actions") + 1;
        const size_t close = blockEnd(open);
        std::vector<std::string> extra;
        extra.push_back("\t\tclass WeaponStandActions: WeaponActions");
        extra.push_back("\t\t{");
        auto set = [&](const std::string& key, const std::string& value)
        { extra.push_back("\t\t\t" + key + "=\"" + value + "\";"); };
        set("stop", "WeaponStand");
        set("default", "WeaponStand");
        set("weaponOn", "WeaponStand");
        set("weaponOff", "Combat");
        set("handGunOn", "HandGunStand");
        // (as with the rifle: up kneels, with the launcher; down lies, putting it away)
        set("up", "Weapon");
        set("combat", "WeaponStand");
        set("down", "Lying");
        set("crouch", "Weapon");
        set("die", "CombatDying");
        for (const char* d : dirs)
        {
            set(std::string("walk") + d, std::string("WeaponStandWalk") + d);
            set(std::string("slow") + d, std::string("WeaponStandRun") + d);
            // sprinting ahead, as with the rifle; running the other ways
            const bool sprint = std::find_if(std::begin(sprintDirs), std::end(sprintDirs), [&](const char* s)
                                             { return std::string(s) == d; }) != std::end(sprintDirs);
            set(std::string("fast") + d, std::string(sprint ? "WeaponStandSprint" : "WeaponStandRun") + d);
        }
        set("turnL", "WeaponStandTurnL");
        set("turnR", "WeaponStandTurnR");
        set("reloadAT", "WeaponStand"); // (the reload is a gesture)
        extra.push_back("\t\t};");
        lines.insert(lines.begin() + close, extra.begin(), extra.end());
    }
    setAction("CombatActions", "weaponOn", "WeaponStand");
    setAction("StandActions", "weaponOn", "WeaponStand");
    setAction("WeaponActions", "up", "WeaponStand");
    setAction("WeaponActions", "combat", "WeaponStand");
    // the binoculars kept up through a change of stance, as the rifle's keys
    // change it: up from standing kneels, up from kneeling or lying stands,
    // down lies (BinocStandKneel...)
    setAction("BinocActions", "up", "BinocCrouch");
    setAction("BinocActions", "down", "BinocLying");
    setAction("BinocCrouchActions", "up", "Binoc");
    setAction("BinocCrouchActions", "down", "BinocLying");
    setAction("BinocLyingActions", "up", "Binoc");
    setAction("BinocLyingActions", "down", "BinocLying");
}

// Moving (walking, running, crawling, turning) and changing stance play this
// much faster than Ghost Recon's animations: they felt slow next to the rest.
constexpr float MoveAnimSpeed = 1.3f;

// Whether a state is a movement or a change of stance (CombatToLying,
// HandGunStandToCombatDraw), not an action (throwing, reloading, the binoculars).
bool IsMovementState(const std::string& state)
{
    if (Contains(state, "Throw") || Contains(state, "Reload") || Contains(state, "Binoc"))
    {
        return false;
    }
    for (const char* move : {"Walk", "Run", "Sprint", "Crawl", "Turn"})
    {
        if (Contains(state, move))
        {
            return true;
        }
    }
    const size_t to = state.find("To");
    // (raising or putting away the launcher: its own pace, LauncherDrawRate)
    if (to == std::string::npos || to == 0 || Contains(state, "Weapon"))
    {
        return false;
    }
    auto stance = [](std::string s)
    {
        if (s.size() > 4 && s.compare(s.size() - 4, 4, "Draw") == 0)
        {
            s.resize(s.size() - 4);
        }
        for (const char* name : {"Stand", "Combat", "Crouch", "Lying", "Civil", "CivilLying", "HandGunStand",
                                 "HandGunCrouch", "HandGunLying", "Weapon"})
        {
            if (s == name)
            {
                return true;
            }
        }
        return false;
    };
    return stance(state.substr(0, to)) && stance(state.substr(to + 2));
}

// Copies CfgMovesMC to CfgMovesGR, pointing the infantry states at Ghost Recon
// animations and the blend lists at Ghost Recon bones.
// `blendExtra` goes at the end of BlendAnims, `classExtra` at the end of the class.
std::string MakeMovesConfig(const std::vector<std::string>& lines, const std::map<std::string, StatePlan>& plans,
                            const std::map<std::string, float>& durations, const std::string& animPrefix,
                            const std::string& blendExtra, const std::string& classExtra,
                            const std::string& className = "CfgMovesGR")
{
    size_t begin = lines.size();
    for (size_t i = 0; i < lines.size(); i++)
    {
        if (Trim(lines[i]) == "class CfgMovesMC")
        {
            begin = i;
            break;
        }
    }
    if (begin == lines.size())
    {
        throw std::runtime_error("CfgMovesMC not found in the game config");
    }
    std::ostringstream out;
    int depth = 0;
    bool inStates = false, inBlend = false;
    std::string state;
    bool fileWritten = false, speedWritten = false;
    // pending pair for blend arrays: bone name line followed by weight line
    std::string pendingBone;
    auto stateFile = [&](const std::string& name) -> const StatePlan*
    {
        auto it = plans.find(name);
        return it == plans.end() ? nullptr : &it->second;
    };
    for (size_t i = begin; i < lines.size(); i++)
    {
        std::string line = lines[i];
        std::string t = Trim(line);
        if (i == begin)
        {
            out << "class " << className << ": CfgMovesMC\n";
            continue;
        }
        if (t == "{")
        {
            depth++;
            out << line << "\n";
            continue;
        }
        if (t == "};" || t == "}")
        {
            if (inStates && depth == 3 && !state.empty())
            {
                if (const StatePlan* plan = stateFile(state))
                {
                    std::string indent(3, '\t');
                    if (!fileWritten)
                    {
                        out << indent << "file=\"" << animPrefix << plan->rtm << "\";\n";
                    }
                    if (!speedWritten)
                    {
                        auto d = durations.find(plan->rtm);
                        if (d != durations.end() && !plan->holdEnd)
                        {
                            out << indent << "speed=" << -d->second / (IsMovementState(state) ? MoveAnimSpeed : 1.0f)
                                << ";\n";
                        }
                    }
                }
                state.clear();
            }
            if (depth == 2 && inBlend)
            {
                out << blendExtra;
            }
            if (depth == 1)
            {
                out << classExtra;
            }
            depth--;
            if (depth == 1)
            {
                inStates = inBlend = false;
            }
            out << line << "\n";
            if (depth == 0)
            {
                break;
            }
            continue;
        }
        if (depth == 1 && t.rfind("class States", 0) == 0)
        {
            inStates = true;
        }
        if (depth == 1 && t.rfind("class BlendAnims", 0) == 0)
        {
            inBlend = true;
        }
        if (inStates && depth == 2 && t.rfind("class M2GunnerV1", 0) == 0)
        {
            out << GM2MediumMoves; // (after the stock M2 gunner it derives from)
        }
        if (inStates && depth == 2 && t.rfind("class ", 0) == 0)
        {
            std::string rest = t.substr(6);
            state = Trim(rest.substr(0, rest.find_first_of(":;")));
            fileWritten = speedWritten = false;
            if (t.back() == ';')
            {
                state.clear(); // forward declaration
            }
        }
        if (inStates && depth == 3 && !state.empty())
        {
            if (const StatePlan* plan = stateFile(state))
            {
                if (t.rfind("file=", 0) == 0)
                {
                    out << "\t\t\tfile=\"" << animPrefix << plan->rtm << "\";\n";
                    fileWritten = true;
                    continue;
                }
                if (t.rfind("speed=", 0) == 0)
                {
                    float speed = std::strtof(t.c_str() + 6, nullptr);
                    auto d = durations.find(plan->rtm);
                    if (std::fabs(speed) < 1e5f && d != durations.end() && !plan->holdEnd)
                    {
                        out << "\t\t\tspeed=" << -d->second / (IsMovementState(state) ? MoveAnimSpeed : 1.0f)
                            << ";\n";
                    }
                    else
                    {
                        out << line << "\n";
                    }
                    speedWritten = true;
                    continue;
                }
            }
        }
        if (inBlend && depth == 3)
        {
            // arrays are written one value per line: "bone", then weight
            if (!t.empty() && t[0] == '"')
            {
                std::string bone = t.substr(1, t.find('"', 1) - 1);
                pendingBone = BlendBone(bone);
                if (!pendingBone.empty())
                {
                    out << "\t\t\t\"" << pendingBone << "\",\n";
                }
                continue;
            }
            if (!t.empty() && (std::isdigit(static_cast<unsigned char>(t[0])) || t[0] == '.' || t[0] == '-'))
            {
                if (!pendingBone.empty())
                {
                    out << line << "\n";
                }
                continue;
            }
        }
        out << line << "\n";
    }
    // drop trailing commas before a closing brace in the blend arrays
    std::string text = out.str();
    for (size_t p = text.find(",\n\t\t};"); p != std::string::npos; p = text.find(",\n\t\t};", p))
    {
        text.erase(p, 1);
    }
    return text;
}

// Ghost Recon weapons the mod converts, each on the Cold War Assault weapon
// closest to it: the class keeps that weapon's ammunition, recoil and AI
// behaviour, and takes Ghost Recon's model, magazine size, muzzle velocity,
// firing modes (rate of fire, burst, full auto), sounds and accuracy.
struct WeaponPlan
{
    const char* gun;       // .gun file in Mods/*/Equip
    const char* className; // CfgWeapons class
    const char* base;      // Cold War Assault class it derives from
    const char* displayName;
    bool ownMagazine; // the class is its own magazine (rifles, MGs, pistols)
    std::optional<GR::SightKind> sight; // drawn sight picture for aiming down sights (none: the base weapon's)
    const char* model = nullptr; // another model than the .gun file's (in Mods/*/Model)
    const char* strip = nullptr; // meshes textured with this (part of a name) taken off (a scope)
    const char* extra = nullptr; // more config lines
    // for a model on another weapon's data: its own magazine size and muzzle
    // velocity (0: the .gun file's)
    int capacity = 0;
    float velocity = 0;
};

// The M60's rate of fire (rounds a minute; the M240's data is faster).
constexpr float M60Rate = 550;

// Base of the pistols (Cold War Assault has no hand gun), defined by the mod.
constexpr const char* PistolBase = "GR_PistolBase";

const WeaponPlan WeaponPlans[] = {
    // (Ghost Recon's M16 and M4 carry a Trijicon reflex sight on the rail)
    {"m16.GUN", "GR_M16", "M16", "M16A4", true, GR::SightKind::Reflex},
    {"m4.GUN", "GR_M4", "M4", "M4A1", true, GR::SightKind::Reflex},
    {"sa80.GUN", "GR_SA80", "M16", "SA80", true, GR::SightKind::SUSAT},
    // the M4 with an Aimpoint red dot (M68 CCO): Island Thunder's SOPMOD model, its
    // suppressor off (the M4's data and sounds), for the XMS soldiers; the stock M4
    // magazines
    {"m4.GUN", "GR_M4CCO", "M4", "M4A1 / Aimpoint", false, GR::SightKind::Aimpoint},
    // (grenade launchers: the rifle muzzle's sight; the launcher keeps its own)
    {"m16gl.gun", "GR_M16GL", "M16GrenadeLauncher", "M16A2 / M203", false, std::nullopt},
    // the AKM (the user's akm.blend; also the AKMS, its attachments: on Ghost
    // Recon's AK-47 data, Desert Siege's model for its points), in place of the
    // AK-47s and vz. 58s; suppressed, on subsonic rounds (AkmSubsonic)
    {"ak47.gun", "GR_AK47", "AK47", "AKM", true, GR::SightKind::AK, "w_ak47.qob"},
    {"ak74.gun", "GR_AK74", "AK74", "AK-74", true, GR::SightKind::AK},
    {"AKS74U.GUN", "GR_AKS74U", "AK74SU", "AKS-74U", true, GR::SightKind::AK},
    {"ak74gl.gun", "GR_AK74GL", "AK74GrenadeLauncher", "AK-74 / GP-25", false, std::nullopt},
    {"mp5.GUN", "GR_MP5", "HK", "MP5A3", true, GR::SightKind::MP5},
    {"mp5SD.GUN", "GR_MP5SD", "HK", "MP5SD", true, GR::SightKind::MP5},
    {"m24.GUN", "GR_M24", "M21", "M24", true, std::nullopt},
    {"Dragunov.GUN", "GR_SVD", "SVDDragunov", "SVD", true, std::nullopt},
    {"m249.GUN", "GR_M249", "M60", "M249 SAW", true, GR::SightKind::M249},
    // the RPK-74 (the user's RPK_74.blend): on the AK-74 for its single shots and
    // full auto, from the bipod; its 45-round magazines (the drum's GR_RPK74Drum,
    // RpkDrum), taking the AK-74's 30-round ones picked up
    {"RPK74.GUN", "GR_RPK74", "AK74", "RPK-74", true, GR::SightKind::AK, nullptr, nullptr,
     "\t\tbipod=1;\n\t\thandheldSwayCoef=1.2;\n\t\thandheldRecoilCoef=1.1;\n", 45},
    {"MG3.gun", "GR_MG3", "M60", "MG3", true, GR::SightKind::MG3},
    // Island Thunder's M240G: with iron sights (rear aperture leaf, blade front
    // sight like the M60's), its AN/PVS-4 night sight taken off; and with the
    // AN/PVS-4 (3.6x, night vision). 100-round belt boxes (Ghost Recon's
    // data has 50).
    {"m240.gun", "GR_M240", "M60", "M240G", true, GR::SightKind::M60, nullptr, "accesor",
     "\t\thandling=\"machineGun\";\n", 100},
    {"m240.gun", "GR_M240NV", "M60", "M240G / AN/PVS-4", true, GR::SightKind::PVS4, nullptr, nullptr,
     "\t\thandling=\"machineGun\";\n\t\topticsNightVision=1;\n", 100},
    // the M60 (the user's m60_mg.blend, the stock ArmA M60 turned into Ghost
    // Recon's frame): on the M240's data (Ghost Recon has none), its 100-round
    // belt, the stock M60's report and its slower rate (M60Rate)
    {"m240.gun", "GR_M60", "M60", "M60", true, GR::SightKind::M60, nullptr, nullptr, "\t\thandling=\"machineGun\";\n",
     100},
    // the PKM: Desert Siege's model (which shipped without its texture: the
    // stock PK's is projected onto it, ProjectTexture) on the RPK-74's data,
    // with a 100-round belt and the 7.62x54R's muzzle velocity
    {"RPK74.GUN", "GR_PKM", "PK", "PKM", true, GR::SightKind::AK, "pkm.qob", nullptr,
     "\t\thandling=\"machineGun\";\n", 100, 825},
    {"m9.gun", "GR_M9", PistolBase, "M9", true, GR::SightKind::M9},
    {"m9SD.gun", "GR_M9SD", PistolBase, "M9 SD", true, GR::SightKind::M9},
    {"m1911.gun", "GR_M1911", PistolBase, "M1911", true, GR::SightKind::M1911},
    // the AT4 (M136): single-shot like the LAW, its unguided HEAT rocket (M136Round),
    // its rear sight set for range (50 m steps to 500 m, the rocket fired up to it)
    {"at4.gun", "GR_AT4", "LAWLauncher", "AT4 (M136)", true, GR::SightKind::AT4, nullptr, nullptr,
     "\t\tammo=\"GR_M136\";\n\t\tcanLock=0;\n\t\tdisposable=1;\n"
     "\t\tsightRangeMax=500;\n\t\tsightRanges[]={50,100,150,200,250,300,350,400,450,500};\n\t\tzeroRange=200;\n",
     1, 285},
    // (the RPG-75's rockets, reloadable: the RPG-75 itself is single-shot)
    {"russianat4.gun", "GR_RPG29", "RPGLauncher", "RPG-29", false, GR::SightKind::PGO, nullptr, nullptr,
     "\t\tdisposable=0;\n"},

    // Ghost Recon's OICW (the XM29's 5.56 mm half, its sight at 3x), also with
    // its 20 mm launcher (on the M203's grenades)
    {"oicw.GUN", "GR_OICW", "M16", "OICW", true, std::nullopt},
    {"OICWGL.gun", "GR_OICWGL", "M16GrenadeLauncher", "OICW / 20 mm", false, std::nullopt},
    // sniper rifles: the base game's M82A1 and L96A1, Island Thunder's SR-25s
    {"m82barret.gun", "GR_M82", "M21", "M82A1", true, std::nullopt},
    {"L96A1.GUN", "GR_L96", "M21", "L96A1", true, std::nullopt},
    {"sr25.gun", "GR_SR25", "M21", "SR-25", true, std::nullopt},
    // Island Thunder's Cuban arsenal
    {"degtyarev.gun", "GR_DP", "PK", "DP-28", true, GR::SightKind::AK, nullptr, nullptr,
     "\t\thandling=\"machineGun\";\n"},
    {"rp46.gun", "GR_RP46", "PK", "RP-46", true, GR::SightKind::AK, nullptr, nullptr,
     "\t\thandling=\"machineGun\";\n"},
    {"vz58.gun", "GR_VZ58", "AK47", "vz. 58", true, GR::SightKind::AK},
    {"sa25.gun", "GR_SA25", "HK", "Sa 25", true, GR::SightKind::AK},
    {"z84.gun", "GR_Z84", "HK", "Z-84", true, GR::SightKind::M16},
    {"hk4.gun", "GR_HK4", PistolBase, "HK4", true, GR::SightKind::M1911},
    {"makarov.gun", "GR_Makarov", PistolBase, "Makarov PM", true, GR::SightKind::M1911},
    // the MM-1, a 12-shot 40 mm revolver launcher, as a rifle of its own
    {"mm1.gun", "GR_MM1", "GrenadeLauncher", "MM-1", true, std::nullopt, nullptr, nullptr,
     "\t\tweaponType=1;\n\t\toptics=1;\n\t\topticsZoomMin=0.35;\n\t\topticsZoomMax=0.35;\n"
     "\t\tmuzzlePos=\"usti hlavne\";\n\t\tmuzzleEnd=\"konec hlavne\";\n\t\tautoReload=1;\n"
     "\t\tmagazineReloadTime=8;\n\t\taiRateOfFire=4;\n\t\taiRateOfFireDistance=200;\n",
     0, 60},
    // Desert Siege's models, which came without weapon data: each on the data
    // of the Ghost Recon weapon nearest to it, with its own magazine and
    // muzzle velocity
    {"ak74.gun", "GR_AN94", "AK74", "AN-94", true, GR::SightKind::AK, "w_an94.qob"},
    {"ak74gl.gun", "GR_AN94GL", "AK74GrenadeLauncher", "AN-94 / GP-25", false, std::nullopt, "w_an94_gp25.qob"},
    {"AKS74U.GUN", "GR_9A91", "AK74SU", "9A-91", true, GR::SightKind::AK, "w_9a91.qob", nullptr, nullptr, 20, 270},
    {"AKS74U.GUN", "GR_Groza", "AK74SU", "OTs-14 Groza", true, GR::SightKind::AK, "w_groza.qob", nullptr, nullptr,
     20, 300},
    {"mp5.GUN", "GR_Bizon", "HK", "PP-19 Bizon", true, GR::SightKind::AK, "w_bizon9mm.qob", nullptr, nullptr, 64,
     330},
    {"ak47.gun", "GR_FAL", "AK47", "FN FAL Para", true, GR::SightKind::MP5, "w_fn_fal_para.qob", nullptr, nullptr, 20,
     810},
    {"Dragunov.GUN", "GR_PSG1", "SVDDragunov", "PSG-1", true, std::nullopt, "w_psg1.qob", nullptr, nullptr, 20, 868},
    {"m24.GUN", "GR_M98", "M21", "Barrett M98", true, std::nullopt, "w_barrettm98.qob", nullptr, nullptr, 10, 905},
    {"m9.gun", "GR_M92FS", PistolBase, "Beretta 92FS", true, GR::SightKind::M9, "iw_pistol_barretta92fs.qob"},
    {"m9SD.gun", "GR_M92FSSD", PistolBase, "Beretta 92FS SD", true, GR::SightKind::M9,
     "iw_pistol_barretta92fs_sil.qob"},
};

// First-person camera shift for Ghost Recon soldiers (metres: right, up,
// forward): their weapon-ready poses hold the rifle shouldered right under the
// eye, which would fill the view; a little left, up and back, the rifle shows
// low on the right. Adjustable live in the dev panel's Weapons tab.
const char* const GRCameraOffset = "\t\tcameraOffset[]={-0.06,0.05,-0.05};\n";

// Ghost Recon soldiers by kit, each on its Ghost Recon character model.
struct SoldierKit
{
    const char* className;
    const char* displayName;
    const char* model;  // p3d in the mod (see the soldier models below)
    const char* weapon; // primary; also its magazine
    int magazines;
    const char* launcher = nullptr;
    const char* launcherMagazine = nullptr;
};

const SoldierKit SoldierKits[] = {
    {"GR_US_Rifleman", "Ghost Recon rifleman", "us_rifleman", "GR_M16", 6},
    {"GR_US_Gunner", "Ghost Recon gunner", "us_support", "GR_M249", 3},
    {"GR_US_Sniper", "Ghost Recon sniper", "us_sniper", "GR_M24", 6},
    {"GR_US_Demolitions", "Ghost Recon demolitions", "us_demolition", "GR_M4", 6, "GR_AT4", "GR_AT4"},
};

// Soldier models besides the rifleman (the --character option): the other US
// kits, and the Russians of Ghost Recon's woodland set that replace Cold War
// Assault's Soviet infantry. Each character set gets a texture prefix, as every
// set has its own head.rsb.
struct ExtraSoldier
{
    const char* chr; // relative to the Ghost Recon folder
    const char* name;
    const char* texturePrefix;
    // re-camouflaged uniform (jacket and trousers; None keeps the original)
    GR::CamoPattern jacket = GR::CamoPattern::None;
    GR::CamoPattern trousers = GR::CamoPattern::None;
    uint32_t camoSeed = 0;
};

const ExtraSoldier ExtraSoldiers[] = {
    {"Mods/Origmiss/Character/Allied/ica_us_support.chr", "us_support", ""},
    {"Mods/Origmiss/Character/Allied/ica_us_sniper.chr", "us_sniper", ""},
    {"Mods/Origmiss/Character/Allied/ica_us_demolition.chr", "us_demolition", ""},
    {"Mods/Origmiss/Character/RS_north/rs_north_ak74.chr", "ru_rifleman", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_gp25.chr", "ru_grenadier", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_pkm.chr", "ru_gunner", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_svd.chr", "ru_sniper", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_offa.chr", "ru_officer", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_offn.chr", "ru_officer_n", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_aks.chr", "ru_aks", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_enl.chr", "ru_enlisted", "rn_"},
    // the Resistance: Ghost Recon's Georgian rebels and their leader, in their
    // own uniforms (`gr camo` can still repaint one: Alpenflage, Flecktarn)
    {"Mods/Origmiss/Character/GR/ice_rebel_georgian_2ver.chr", "res_rebel2", "rb_"},
    {"Mods/Origmiss/Character/GR/ice_rebel_georgian_3ver.chr", "res_rebel3", "rb_"},
    {"Mods/Origmiss/Character/GR/ice_rebel_georgian_4ver.chr", "res_rebel4", "rb_"},
    {"Mods/Origmiss/Character/GR/ice_rebel_georgian_5ver.chr", "res_rebel5", "rb_"},
    {"Mods/Origmiss/Character/GR/ice_rebel_georgian_6ver.chr", "res_rebel6", "rb_"},
    {"Mods/Origmiss/Character/GR/ice_rebel_leader_1ver.chr", "res_leader", "rb_"},
    // the Black Ops (saboteurs): Ghost Recon's US specialists
    {"Mods/Origmiss/Character/Specialists/jack_stone.chr", "bo_stone", "sp_"},
    {"Mods/Origmiss/Character/Specialists/scott_ibrahim.chr", "bo_ibrahim", "sp_"},
    {"Mods/Origmiss/Character/Specialists/henry_ramirez.chr", "bo_ramirez", "sp_"},
    {"Mods/Origmiss/Character/Specialists/buzz_gordon.chr", "bo_gordon", "sp_"},
    {"Mods/Origmiss/Character/Specialists/will_jacobs.chr", "bo_jacobs", "sp_"},
    // the Spetsnaz (saboteurs): Ghost Recon's winter Russians
    {"Mods/Origmiss/Character/RS_winter/rs_winter_ak74.chr", "rw_rifleman", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_aks.chr", "rw_aks", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_aksh.chr", "rw_aksh", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_enl.chr", "rw_enlisted", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_foff.chr", "rw_foff", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_frad.chr", "rw_radio", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_gaf.chr", "rw_gaf", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_garm_m11.chr", "rw_guard", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_gnav.chr", "rw_gnav", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_gp25.chr", "rw_grenadier", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_pkm.chr", "rw_gunner", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_svd.chr", "rw_sniper", "rw_"},
    {"Mods/Origmiss/Character/RS_winter/rs_winter_tank.chr", "rw_tanker", "rw_"},
    // the Steyr soldier: Nigel Tunney, the British (SAS) specialist, with the
    // L85; the G36 soldier: Klaus Henkel, the German one
    {"Mods/Origmiss/Character/Specialists/nigel_tunney.chr", "uk_tunney", "sp_"},
    {"Mods/Origmiss/Character/Specialists/klaus_henkel.chr", "de_henkel", "sp_"},
    // variants a class's soldiers are chosen from at random (SoldierModels):
    // Island Thunder's Ghosts, the plain US soldier, the woodland Russians'
    // other kits and the southern (summer) Russians; tank crews; the US
    // officer, Buzz Gordon in Island Thunder's kit
    {"Mods/Mp2/Character/Allied/ica_us_rifleman_cuba.chr", "us_rifleman_it", "ic_"},
    {"Mods/Mp2/Character/Allied/ica_us_support_cuba.chr", "us_support_it", "ic_"},
    {"Mods/Mp2/Character/Allied/ica_us_demolition_cuba.chr", "us_demolition_it", "ic_"},
    {"Mods/Mp2/Character/Allied/ica_us_sniper_cuba.chr", "us_sniper_it", "ic_"},
    {"Mods/Origmiss/Character/Allied/npc_us_soldier.chr", "us_soldier", ""},
    {"Mods/Origmiss/Character/Allied/npc_us_tanker.chr", "us_tanker", ""},
    // the US pilots (each its own head picture), the stock pilot's helmet put on
    {"Mods/Origmiss/Character/Allied/npc_us_pilots_1ver.chr", "us_pilot1", "p1_"},
    {"Mods/Origmiss/Character/Allied/npc_us_pilots_2ver.chr", "us_pilot2", "p2_"},
    {"Mods/Origmiss/Character/Allied/npc_us_pilots_3ver.chr", "us_pilot3", "p3_"},
    {"Mods/Mp2/Character/specialists/buzz_gordon_cuba.chr", "us_gordon", "sc_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_aksh.chr", "ru_aksh", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_garm.chr", "ru_guard", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_frad.chr", "ru_radio", "rn_"},
    {"Mods/Origmiss/Character/RS_north/rs_north_tank.chr", "ru_tanker", "rn_"},
    {"Mods/Origmiss/Character/RS_south/rs_south_ak74.chr", "rs_rifleman", "rz_"},
    {"Mods/Origmiss/Character/RS_south/rs_south_aksh.chr", "rs_aksh", "rz_"},
    {"Mods/Origmiss/Character/RS_south/rs_south_gp25.chr", "rs_grenadier", "rz_"},
    {"Mods/Origmiss/Character/RS_south/rs_south_pkm.chr", "rs_gunner", "rz_"},
    {"Mods/Origmiss/Character/RS_south/rs_south_svd.chr", "rs_sniper", "rz_"},
    {"Mods/Origmiss/Character/RS_south/rs_south_frad.chr", "rs_radio", "rz_"},
};

// The faces Ghost Recon deals its soldiers (each with its blinking picture,
// <face>_blink): the Ghosts' camouflage-painted ones (Textures\Allied, icg_*)
// for the US soldiers, the Russians' (Textures\RS, ICE_rus_NN) for the
// Russians; worn on their head's "gr_face" selection (the engine's grFaces[],
// dealt to a class's soldiers in turn), as gr\<prefix><i>.paa (gr\gu_0.paa,
// gr\gf_0.paa), the blinking ones gr\<prefix><i>b.paa. Every Ghost Recon face
// is made for the same head.
struct FacePool
{
    const char* folder; // in the Ghost Recon folder
    const char* prefix;
    const char* pattern; // the faces' names begin with this
};
const FacePool USFaces{"Mods/Origmiss/Textures/Allied", "gu_", "icg_"};
const FacePool USSniperFaces{"Mods/Origmiss/Textures/US_Sniper", "gs_", "icg_"};
const FacePool RussianFaces{"Mods/Origmiss/Textures/RS", "gf_", "ice_rus_"};

// How many faces each pool converted (by prefix).
std::map<std::string, int> GFaceCounts;

// A soldier class's grFaces[] from a pool.
std::string GrFacesLine(const FacePool& pool)
{
    std::ostringstream line;
    line << "\t\tgrFaces[]={";
    const int n = GFaceCounts.count(pool.prefix) ? GFaceCounts[pool.prefix] : 0;
    for (int i = 0; i < n; i++)
    {
        line << (i ? "," : "") << "\"gr\\" << pool.prefix << i << ".paa\"";
    }
    line << "};\n";
    return line.str();
}

// A US soldier model's faces: the Ghosts' have a helmet's chin strap painted
// on, so only the helmeted (Ghost Recon's kits, the plain soldier) wear them;
// those in a boonie hat (Island Thunder's kits) or a ghillie hood (the
// snipers) the sniper faces, painted without one; the tank crew (a CVC helmet
// over the ears) the model's own face (an empty grFaces[], overriding what the
// class inherits)
// Every other US model (the specialists: the officer, the Black Ops) wears its
// own face, which may be laid out for a head of its own: an empty grFaces[]
// too, or it would inherit SoldierWB's.
std::string USFacesLine(const std::string& model)
{
    static const std::set<std::string> helmeted = {"us_rifleman", "us_support", "us_demolition", "us_soldier"};
    static const std::set<std::string> unhelmeted = {"us_rifleman_it", "us_support_it", "us_demolition_it",
                                                     "us_sniper", "us_sniper_it"};
    if (helmeted.count(model))
    {
        return GrFacesLine(USFaces);
    }
    if (unhelmeted.count(model))
    {
        return GrFacesLine(USSniperFaces);
    }
    return "\t\tgrFaces[]={};\n";
}

// A pool's faces (not their blinking pictures), sorted.
std::vector<fs::path> PoolFaces(const fs::path& grDir, const FacePool& pool)
{
    std::vector<fs::path> faces;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(grDir / pool.folder, ec))
    {
        const std::string name = Lower(entry.path().filename().string());
        if (name.rfind(pool.pattern, 0) == 0 && name.find("_blink") == std::string::npos &&
            name.find("leader") == std::string::npos && Ext(entry.path()) == ".rsb")
        {
            faces.push_back(entry.path());
        }
    }
    std::sort(faces.begin(), faces.end());
    return faces;
}

// Soldier model pools: a soldier of the class gets one of the models at
// random when created (the engine's CfgVehicles variants[], VehicleTypes'
// NewVehicle); the first is the class's own model.
struct SoldierModels
{
    const char* className;
    std::vector<const char*> models;
};
const SoldierModels SoldierModelPools[] = {
    // US: Ghost Recon's and Island Thunder's Ghosts in the kit for the role, the
    // riflemen also the plain US soldier
    {"SoldierWB", {"us_rifleman", "us_rifleman_it", "us_soldier"}},
    {"SoldierWG", {"us_rifleman", "us_rifleman_it", "us_soldier"}},
    {"SoldierWMedic", {"us_rifleman", "us_rifleman_it", "us_soldier"}},
    {"SoldierWMortar", {"us_rifleman", "us_rifleman_it", "us_soldier"}},
    {"SoldierWMG", {"us_support", "us_support_it"}},
    {"SoldierWLAW", {"us_demolition", "us_demolition_it"}},
    {"SoldierWAT", {"us_demolition", "us_demolition_it"}},
    {"SoldierWAA", {"us_demolition", "us_demolition_it"}},
    {"SoldierWMiner", {"us_demolition", "us_demolition_it"}},
    {"SoldierWSniper", {"us_sniper", "us_sniper_it"}},
    {"SoldierWPilot", {"us_pilot1", "us_pilot2", "us_pilot3"}},
    {"GR_SoldierWJetPilot", {"us_pilot1", "us_pilot2", "us_pilot3"}},
    {"SoldierWLAWSniper", {"us_sniper", "us_sniper_it"}},
    // the Black Ops: any of Ghost Recon's US (male) specialists
    {"SoldierWSaboteur", {"bo_stone", "bo_ibrahim", "bo_ramirez", "bo_gordon", "bo_jacobs"}},
    {"SoldierWSaboteurPipe", {"bo_stone", "bo_ibrahim", "bo_ramirez", "bo_gordon", "bo_jacobs"}},
    {"SoldierWSaboteurDay", {"bo_stone", "bo_ibrahim", "bo_ramirez", "bo_gordon", "bo_jacobs"}},
    // the Spetsnaz: one of these winter Russians (their subclasses too, the
    // engine's InheritedVariant)
    {"SoldierESaboteur",
     {"rw_rifleman", "rw_aks", "rw_aksh", "rw_enlisted", "rw_radio", "rw_guard", "rw_grenadier", "rw_gunner",
      "rw_tanker"}},
    // Russians: woodland (north) or summer (south) kit, with or without a helmet
    {"SoldierEB", {"ru_rifleman", "ru_aksh", "ru_guard", "rs_rifleman", "rs_aksh"}},
    {"SoldierELAW", {"ru_rifleman", "ru_aksh", "ru_guard", "rs_rifleman", "rs_aksh"}},
    {"SoldierEAT", {"ru_rifleman", "ru_aksh", "ru_guard", "rs_rifleman", "rs_aksh"}},
    {"SoldierEAA", {"ru_rifleman", "ru_aksh", "ru_guard", "rs_rifleman", "rs_aksh"}},
    {"SoldierEMedic", {"ru_rifleman", "ru_aksh", "ru_guard", "rs_rifleman", "rs_aksh"}},
    {"SoldierEMiner", {"ru_rifleman", "ru_aksh", "ru_guard", "rs_rifleman", "rs_aksh"}},
    {"SoldierEG", {"ru_grenadier", "rs_grenadier"}},
    {"SoldierEMG", {"ru_gunner", "rs_gunner"}},
    {"SoldierESniper", {"ru_sniper", "rs_sniper"}},
    {"OfficerE", {"ru_radio", "rs_radio"}},
    {"OfficerENight", {"ru_radio", "rs_radio"}},
};

// Cold War Assault's Soviet infantry, replaced: each class keeps its role,
// name and AI, and takes a Ghost Recon Russian model, Ghost Recon's moves and
// Ghost Recon weapons. A null model keeps the stock one (crew, pilots, the
// general, Angelina: Ghost Recon has no seated or special poses for them), and
// with it the stock moves, which they would otherwise inherit from SoldierEB.
struct EastSoldier
{
    const char* className;
    const char* base;
    const char* model;
    const char* weapons;   // config array body, or null to keep the stock kit
    const char* magazines; // likewise
};

const EastSoldier EastSoldiers[] = {
    {"SoldierEB", "Soldier", "ru_rifleman", R"("GR_AK74","Throw","Put")",
     R"("GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","HandGrenade","HandGrenade","SmokeShell","SmokeShell")"},
    {"SoldierEG", "SoldierEB", "ru_grenadier", R"("GR_AK74GL","Throw","Put")",
     R"("GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher")"},
    {"SoldierEMG", "SoldierEB", "ru_gunner", R"("GR_RPK74","Throw","Put")",
     R"("GR_RPK74","GR_RPK74","GR_RPK74","GR_RPK74","GR_RPK74","GR_RPK74")"},
    {"SoldierELAW", "SoldierEB", "ru_rifleman", R"("GR_AK74","RPGLauncher","Throw","Put")",
     R"("GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","RPGLauncher")"},
    {"SoldierEAT", "SoldierELAW", "ru_rifleman", R"("GR_AK74","AT4Launcher","Throw","Put")",
     R"("GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","AT4Launcher")"},
    {"SoldierEAA", "SoldierELAW", "ru_rifleman", R"("GR_AK74","9K32Launcher","Throw","Put")",
     R"("GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","9K32Launcher")"},
    {"SoldierESniper", "SoldierEB", "ru_sniper", R"("GR_SVD","Tokarev","Throw","Put")", R"("GR_SVD","GR_SVD","GR_SVD","GR_SVD")"},
    {"SoldierEMedic", "SoldierEB", "ru_rifleman", R"("GR_AK74","Throw","Put")",
     R"("GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74")"},
    {"SoldierEMiner", "SoldierEB", "ru_rifleman", R"("GR_AK74","Throw","Put")",
     R"("GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","MineE","MineE","MineE")"},
    {"OfficerE", "SoldierEB", "ru_radio", R"("GR_AKS74U","Binocular","Tokarev","Throw","Put")",
     R"("GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","TokarevMag","TokarevMag","HandGrenade","HandGrenade","SmokeShell","SmokeShell")"},
    {"OfficerENight", "SoldierEB", "ru_radio", R"("GR_AK74GL","Binocular","NVGoggles","Throw","Put")",
     R"("GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","GR_AK74","HandGrenade","HandGrenade","Flare","Flare","Flare")"},
    {"SoldierESaboteur", "SoldierEB", "ru_aks", R"("GR_AKS74U","Tokarev","Throw","Put")",
     R"("GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U","TokarevMag","TokarevMag","TimeBomb","TimeBomb","TimeBomb")"},
    // (armour crews and pilots: the user's AKS-74U)
    {"SoldierECrew", "SoldierEB", "ru_tanker", R"("GR_AKS74U","NVGoggles","Throw","Put")",
     R"("GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U")"},
    {"SoldierEPilot", "SoldierEB", nullptr, R"("GR_AKS74U","NVGoggles","Throw","Put")",
     R"("GR_AKS74U","GR_AKS74U","GR_AKS74U","GR_AKS74U")"},
    {"GeneralE", "SoldierEB", nullptr, nullptr, nullptr},
    {"Angelina", "SoldierEB", nullptr, nullptr, nullptr},
};

// Cold War Assault's US infantry, replaced the same way by the Ghost Recon US
// soldiers (rifleman, support, sniper and demolitions characters). Launchers
// Ghost Recon has no model for stay stock (LAW, Carl Gustav, Stinger). Crews,
// pilots keep their stock models (the captive takes the rifleman's); the Black
// Op saboteurs are Ghost Recon's US specialists.
const EastSoldier WestSoldiers[] = {
    {"SoldierWB", "Soldier", "us_rifleman", R"("GR_M16","GR_M9","Throw","Put")",
     R"("GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M9","GR_M9","HandGrenade","HandGrenade","SmokeShell","SmokeShell")"},
    {"SoldierWG", "SoldierWB", "us_rifleman", R"("GR_M16GL","Throw","Put")",
     R"("M16","M16","M16","M16","M16","M16","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher")"},
    {"SoldierWMedic", "SoldierWB", "us_rifleman", R"("GR_M16","Throw","Put")",
     R"("GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M16")"},
    {"SoldierWMG", "SoldierWB", "us_support", R"("GR_M249","Throw","Put")", R"("GR_M249","GR_M249","GR_M249","GR_M249")"},
    {"SoldierWLAW", "SoldierWB", "us_demolition", R"("GR_M4","LAWLauncher","Throw","Put")",
     R"("GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","LAWLauncher")"},
    {"SoldierWAT", "SoldierWLAW", "us_demolition", R"("GR_M4","CarlGustavLauncher","Throw","Put")",
     R"("GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","CarlGustavLauncher")"},
    {"SoldierWAA", "SoldierWLAW", "us_demolition", R"("GR_M4","AALauncher","Throw","Put")",
     R"("GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","AALauncher")"},
    {"SoldierWMortar", "SoldierWG", "us_rifleman", R"("GR_M16","Throw","Put")",
     R"("GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M16","GR_M16")"},
    {"SoldierWSniper", "SoldierWB", "us_sniper", R"("GR_M24","GR_M9","Throw","Put")",
     R"("GR_M24","GR_M24","GR_M24","GR_M24","GR_M24","GR_M24","GR_M9","GR_M9")"},
    {"SoldierWLAWSniper", "SoldierWSniper", "us_sniper", R"("GR_M24","LAWLauncher","Throw","Put")",
     R"("GR_M24","GR_M24","GR_M24","GR_M24","LAWLauncher")"},
    {"SoldierWMiner", "SoldierWB", "us_demolition", R"("GR_M4","Binocular","Throw","Put")",
     R"("GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","Mine","Mine","Mine")"},
    {"OfficerW", "SoldierWB", "us_gordon", R"("GR_M4","Binocular","GR_M9","Throw","Put")",
     R"("GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M9","GR_M9","HandGrenade","HandGrenade","SmokeShell","SmokeShell")"},
    {"OfficerWNight", "SoldierWB", "us_gordon", R"("GR_M4","Binocular","NVGoggles","Throw","Put")",
     R"("GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","GR_M4","HandGrenade","HandGrenade","SmokeShell","SmokeShell")"},
    // (crews: the MP5 with its collapsible stock, unsuppressed)
    {"SoldierWCrew", "SoldierWB", "us_tanker", R"("GR_MP5_x","Throw","Put")",
     R"("GR_MP5","GR_MP5","GR_MP5","GR_MP5","GR_MP5","GR_MP5","GR_MP5","GR_MP5")"},
    // (pilots: Ghost Recon's, with the stock pilot's helmet)
    // (helicopter pilots: the crews' MP5 with its collapsible stock, unsuppressed;
    // the A-10's pilot, his own class: a pistol only)
    {"SoldierWPilot", "SoldierWB", "us_pilot1", R"("GR_MP5_x","Throw","Put")",
     R"("GR_MP5","GR_MP5","GR_MP5","GR_MP5","GR_MP5","GR_MP5")"},
    {"GR_SoldierWJetPilot", "SoldierWPilot", "us_pilot1", R"("GR_M9","Throw","Put")",
     R"("GR_M9","GR_M9","GR_M9","GR_M9")"},
    // the Black Ops: Ghost Recon specialists with suppressed MP5s (the user's,
    // GR_MP5_s; any combination theirs to pick, the IR laser too) and M9s
    {"SoldierWSaboteur", "SoldierWB", "bo_stone", R"("GR_MP5_s","GR_M9SD","Throw","Put")",
     R"("GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_M9SD","GR_M9SD","TimeBomb","TimeBomb","TimeBomb")"},
    {"SoldierWSaboteurPipe", "SoldierWSaboteur", "bo_ibrahim", R"("GR_MP5_s","GR_M9SD","NVGoggles","Throw","Put")",
     R"("GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_M9SD","GR_M9SD","PipeBomb","PipeBomb","PipeBomb")"},
    {"SoldierWSaboteurDay", "SoldierWSaboteurPipe", "bo_ramirez", R"("GR_MP5_s","GR_M9SD","Binocular","Throw","Put")",
     R"("GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_MP5SD","GR_M9SD","GR_M9SD","PipeBomb","PipeBomb","PipeBomb")"},
};

// Cold War Assault's Resistance, replaced: each class keeps its role, kit and
// AI, and takes one of Ghost Recon's Georgian rebels (re-camouflaged) and its
// moves. A null model keeps the stock one (crew and pilots: Ghost Recon has no
// seated poses) and the stock moves.
struct GuerrillaSoldier
{
    const char* className;
    const char* base;
    const char* model;
    const char* weapons = nullptr; // stock kit with a pistol added, or null to keep it
    const char* magazines = nullptr;
};

// (riflemen, medics and officers carry the Resistance expansion's CZ 75; the
// AK-47s, vz. 58s (AK47CZ) and AK-47 / GP-25s the user's AKM, GR_AK47, and
// the AKM with its GP-25)
const GuerrillaSoldier GuerrillaSoldiers[] = {
    {"SoldierGB", "Soldier", "res_rebel2", R"("GR_AK47","CZ75","Throw","Put")",
     R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","CZ75Mag","CZ75Mag","HandGrenade","HandGrenade","SmokeShell","SmokeShell")"},
    {"SoldierGMedic", "SoldierGB", "res_rebel6", R"("GR_AK47","CZ75","Throw","Put")",
     R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","CZ75Mag","CZ75Mag")"},
    {"SoldierGCrew", "SoldierGB", nullptr, R"("GR_AK47","NVGoggles","Throw","Put")", R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47")"},
    {"SoldierGPilot", "SoldierGB", nullptr, R"("GR_AK47","NVGoggles","Throw","Put")", R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47")"},
    {"SoldierGG", "SoldierGB", "res_rebel3", R"("GR_AK47_ig","Throw","Put")",
     R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher")"},
    {"SoldierGMG", "SoldierGB", "res_rebel4"},
    {"SoldierGLAW", "SoldierGB", "res_rebel5", R"("GR_AK47","RPGLauncher","Throw","Put")",
     R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","RPGLauncher","RPGLauncher","RPGLauncher")"},
    {"SoldierGAT", "SoldierGLAW", "res_rebel6", R"("GR_AK47","AT4Launcher","Throw","Put")",
     R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","AT4Launcher")"},
    {"SoldierGAA", "SoldierGLAW", "res_rebel5", R"("GR_AK47","9K32Launcher","Throw","Put")",
     R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","9K32Launcher")"},
    {"OfficerG", "SoldierGB", "res_leader", R"("GR_AK47","Binocular","CZ75","Throw","Put")",
     R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","CZ75Mag","CZ75Mag","HandGrenade","HandGrenade","SmokeShell","SmokeShell")"},
    {"OfficerGNight", "SoldierGB", "res_leader", R"("GR_AK47_ig","Binocular","NVGoggles","CZ75","Throw","Put")",
     R"("GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GR_AK47","GrenadeLauncher","GrenadeLauncher","GrenadeLauncher","CZ75Mag","CZ75Mag","Flare","Flare")"},
};

// The weapon select screen at the start of a mission (the engine's
// WeaponSelect): Ghost Recon's kit classes, each soldier class's kit class
// (grKitClass), and the primary weapons each faction's kit class may carry
// (CfgGRWeaponPools >> side >> kit class >> weapons[]).
const char* KitClass(const std::string& soldierClass)
{
    auto ends = [&](const char* tail)
    {
        const size_t n = std::strlen(tail);
        return soldierClass.size() >= n && soldierClass.compare(soldierClass.size() - n, n, tail) == 0;
    };
    for (const char* none : {"Crew", "Pilot", "General", "Angelina", "FakeE"})
    {
        if (soldierClass.find(none) != std::string::npos)
        {
            return nullptr;
        }
    }
    if (soldierClass.find("Sniper") != std::string::npos)
    {
        return "Sniper";
    }
    if (soldierClass == "SoldierESaboteur")
    {
        return "Spetsnaz"; // (their own weapons and attachments: the AKMS)
    }
    if (soldierClass.rfind("SoldierWSaboteur", 0) == 0)
    {
        return "BlackOps"; // (likewise: the MP5's IR laser)
    }
    if (ends("MG") || ends("Gunner"))
    {
        return "Support";
    }
    if (ends("LAW") || ends("AT") || ends("AA") || ends("Mortar") || ends("Miner") || ends("Demolitions"))
    {
        return "Specialist";
    }
    return "Rifleman";
}

struct WeaponPool
{
    const char* side;
    const char* kitClass;
    const char* weapons;   // config array bodies: primary weapons,
    const char* pistols;   // sidearms,
    const char* launchers; // launchers (empty: none)
};
// sidearms and launchers by faction
#define GR_WEST_PISTOLS R"("GR_M9","GR_M9SD","GR_M1911","GR_M92FS","GR_M92FSSD")"
#define GR_EAST_PISTOLS R"("Tokarev","GR_Makarov","GR_M9")"
#define GR_RES_PISTOLS R"("CZ75","Tokarev","GR_Makarov","GR_HK4","GR_M1911","GR_M92FS")"
#define GR_WEST_LAUNCHERS R"("GR_AT4","LAWLauncher","CarlGustavLauncher","AALauncher")"
#define GR_EAST_LAUNCHERS R"("GR_RPG29","RPGLauncher","AT4Launcher","9K32Launcher")"
#define GR_RES_LAUNCHERS R"("RPGLauncher","LAWLauncher","GR_RPG29")"
// the crew-served weapons' loads (BuildCrewServedParts): the Carl Gustav
// assistant's rounds, the M2's three parts
#define GR_WEST_CREW R"("GR_CarlGustavRounds","GR_M2Receiver","GR_M2Tripod","GR_M2Ammo")"
const WeaponPool WeaponPools[] = {
    {"West", "Rifleman",
     R"("GR_M16","GR_M4","GR_M4CCO","GR_M16GL","GR_SA80","GR_OICW","GR_OICWGL","GR_MP5","GR_MP5SD")", GR_WEST_PISTOLS,
     GR_WEST_CREW},
    {"West", "Support", R"("GR_M249","GR_M240","GR_M240NV","GR_M60","GR_MG3")", GR_WEST_PISTOLS, ""},
    {"West", "Specialist", R"("GR_M4","GR_M4CCO","GR_M16","GR_OICW","GR_MP5","GR_MP5SD","GR_MM1")", GR_WEST_PISTOLS,
     GR_WEST_LAUNCHERS "," GR_WEST_CREW},
    {"West", "Sniper",
     R"("GR_M24","GR_M21","GR_SR25","GR_M82","GR_M98","GR_L96","GR_PSG1","GR_M16","GR_M4CCO")",
     GR_WEST_PISTOLS, ""},
    // (the Black Ops: the suppressed MP5 first, any of its combinations theirs)
    {"West", "BlackOps", R"("GR_MP5_s","GR_M4","GR_M4CCO","GR_M16","GR_SR25","GR_OICW")", GR_WEST_PISTOLS,
     GR_WEST_LAUNCHERS},
    {"East", "Rifleman", R"("GR_AK74","GR_AK47","GR_AKS74U","GR_AK74GL","GR_AN94","GR_AN94GL","GR_9A91","GR_Groza")",
     GR_EAST_PISTOLS, ""},
    // (the Russians' own machine guns; the older DP-28 and RP-46 the Resistance's)
    {"East", "Support", R"("GR_PKM","GR_RPK74")", GR_EAST_PISTOLS, ""},
    {"East", "Specialist", R"("GR_AK74","GR_AKS74U","GR_AK47","GR_AN94","GR_9A91","GR_Groza","GR_Bizon")",
     GR_EAST_PISTOLS, GR_EAST_LAUNCHERS},
    {"East", "Sniper", R"("GR_SVD","GR_SVDS","GR_AK74")", GR_EAST_PISTOLS, ""},
    // (the AKM theirs as the AKMS, its folding stock: GR_AK47_ix; every
    // attachment theirs, AttachmentOption::forWho)
    {"East", "Spetsnaz", R"("GR_AKS74U","GR_AK47_ix","GR_AK74","GR_AN94","GR_9A91","GR_Groza","GR_Bizon")",
     GR_EAST_PISTOLS, GR_EAST_LAUNCHERS},
    // (the AKM in place of the vz. 58)
    {"Resistance", "Rifleman", R"("GR_AK47","GR_AK74","GR_AKS74U","GR_FAL","GR_M16","GR_SA25","GR_Z84")",
     GR_RES_PISTOLS, ""},
    {"Resistance", "Support", R"("GR_PKM","GR_RPK74","GR_DP","GR_RP46","GR_M60","GR_M240","GR_M240NV","GR_MG3")",
     GR_RES_PISTOLS, ""},
    {"Resistance", "Specialist", R"("GR_AK47","GR_AKS74U","GR_AK74","GR_SA25","GR_Z84","GR_Bizon","GR_MM1")",
     GR_RES_PISTOLS, GR_RES_LAUNCHERS},
    {"Resistance", "Sniper", R"("GR_SVD","GR_SVDS","GR_M21","GR_FAL","GR_AK47")", GR_RES_PISTOLS, ""},
};

// Cold War Assault weapon classes the plans derive from, with their bases, as
// the addon config has to redeclare them.
// Magazines that fit the same weapons (one calibre, one magazine pattern): a
// weapon takes any of its family's, its own first.
const std::vector<std::vector<const char*>> MagazineFamilies = {
    {"GR_M16", "GR_M4", "GR_SA80", "GR_OICW", "M16", "M4"}, // 5.56 mm STANAG
    {"GR_AK74", "GR_AKS74U", "GR_RPK74", "GR_AN94", "AK74"}, // 5.45 mm
    {"GR_AK47", "AK47"},                                     // 7.62x39 mm
    {"GR_M240", "GR_M240NV", "GR_MG3", "GR_M60"},            // 7.62 mm NATO belts
    {"GR_MP5", "GR_MP5SD"},                                  // 9 mm
    {"GR_M9", "GR_M9SD", "GR_M92FS", "GR_M92FSSD"},          // 9 mm pistol (Beretta 92 magazines)
    {"GR_DP", "GR_RP46"},                                    // 7.62x54R pans
    {"GR_9A91", "GR_Groza"},                                 // 9x39 mm
    {"GR_SVD", "GR_SVDS", "SVDDragunov"},                    // 7.62x54R, SVD box
};

// Each calibre's air drag, as the engine flies bullets (dv/dt = k v|v|, so the
// speed falls as exp(k x) with distance): k from the real round's speed at the
// muzzle and downrange (ballistic tables; 500 m for rifles, 100 m for pistol
// calibres), written to its magazines as bulletAirFriction. Every bullet had
// the same -0.0005, a third to a half of most rounds' real drag.
// And what each goes through (bulletPenetration, mm of steel at the muzzle,
// less as it slows; ShotShell::PassThrough): a soldier stops 4, a vehicle its
// armour where struck (CfgGRArmor). The 7.62s go through a man, a car or an
// aircraft's skin; the .50 through light armour.
struct Calibre
{
    float airFriction;
    std::vector<const char*> magazines;
    float penetration = 0;
};
const std::vector<Calibre> Calibres = {
    // 5.56x45 M855: 948 m/s, 543 m/s at 500 m
    {M855Drag, {"GR_M16", "GR_M4", "GR_SA80", "GR_OICW", "GR_M249", "M16", "M4"}, 4.5f},
    // 5.45x39 7N6: 880 m/s, 520 m/s
    {-0.00105f, {"GR_AK74", "GR_AKS74U", "GR_RPK74", "GR_AN94", "AK74", "AK74SU"}, 4.5f},
    // 7.62x39 M43: 715 m/s, 340 m/s
    {-0.00149f, {"GR_AK47", "GR_VZ58", "AK47", "AK47CZ"}, 6.0f},
    // 7.62x51 M80 ball: 853 m/s, 540 m/s
    {-0.00091f, {"GR_M240", "GR_M240NV", "GR_MG3", "GR_M60", "GR_FAL", "M60"}, 9.0f},
    // 7.62x51 M118 match (the sniper rifles): 790 m/s, 560 m/s
    {-0.00069f, {"GR_M24", "GR_M21", "GR_SR25", "GR_PSG1", "GR_L96", "GR_M98", "M21"}, 9.0f},
    // 7.62x54R LPS: 830 m/s, 530 m/s
    {-0.00090f, {"GR_PKM", "GR_DP", "GR_RP46", "PK"}, 9.0f},
    // 7.62x54R 7N1 sniper (SVD): 823 m/s, 555 m/s
    {-0.00078f, {"GR_SVD", "GR_SVDS", "SVDDragunov"}, 9.0f},
    // 9x39 SP-5: 290 m/s, 245 m/s at 300 m
    {-0.00056f, {"GR_9A91", "GR_Groza"}, 4.0f},
    // 12.7x99 M33: 890 m/s, 690 m/s
    {-0.00051f, {"GR_M82"}, 20.0f},
    // 9x19: 400 m/s, 335 m/s at 100 m
    {-0.00170f, {"GR_MP5", "GR_MP5SD", "GR_M9", "GR_M9SD", "GR_M92FS", "GR_M92FSSD", "GR_Z84", "GR_SA25", "HK", "CZ75"}},
    // 9x18, .380, .45 ACP, 7.62x25: slower, blunter pistol rounds
    {-0.00180f, {"GR_Makarov", "GR_Bizon", "GR_HK4", "GR_M1911", "Tokarev"}},
};

// The bulletAirFriction (and bulletPenetration) lines for magazine class
// `magazine` ("" if none).
std::string BulletDragLine(const std::string& magazine)
{
    for (const Calibre& c : Calibres)
    {
        for (const char* m : c.magazines)
        {
            if (magazine == m)
            {
                std::ostringstream o;
                o << "\t\tbulletAirFriction=" << c.airFriction << ";\n";
                if (c.penetration > 0)
                {
                    o << "\t\tbulletPenetration=" << c.penetration << ";\n";
                }
                return o.str();
            }
        }
    }
    return "";
}

// Weapons zeroed at 100 m (the reticle's centre; ZeroRange otherwise): those
// whose telescopes mark the drop beyond it (the PSO-1, the AN/PVS-4).
const char* const ZeroedAt100[] = {"GR_SVD", "GR_SVDS", "GR_M240NV"};

// The magazines[] body for a weapon whose own magazine is `own`.
std::string MagazineList(const std::string& own)
{
    std::string list = "\"" + own + "\"";
    for (const auto& family : MagazineFamilies)
    {
        if (std::find_if(family.begin(), family.end(), [&](const char* m) { return own == m; }) == family.end())
        {
            continue;
        }
        for (const char* m : family)
        {
            if (own != m)
            {
                list += std::string(",\"") + m + "\"";
            }
        }
    }
    if (own == "GR_M249") // the SAW takes rifle magazines too
    {
        list += ",\"GR_M16\",\"GR_M4\",\"GR_SA80\",\"M16\",\"M4\"";
    }
    if (own == "GR_RPK74") // and the RPK-74 its drum
    {
        list += ",\"GR_RPK74Drum\"";
    }
    if (own == "GR_AK47") // and the AKM its subsonic rounds
    {
        list += ",\"GR_AK47SD\"";
    }
    return list;
}

// The RPK-74's drum (its 45-round magazine's class, GR_RPK74, with more rounds),
// and how many of each a soldier picking it takes (loadoutCount: WeaponSelect)
const char* const RpkDrum = "GR_RPK74Drum";
constexpr int RpkDrumRounds = 93;
constexpr int RpkMagazines = 6, RpkDrums = 4;

// The suppressed AKM's magazine (the blue-taped one in the user's model): its
// rounds subsonic (US-made 7.62x39 subsonic loads: about 310 m/s, a heavy
// bullet that slows less and goes through less), so the suppressor leaves only
// a cough (the MP5SD's report)
const char* const AkmSubsonic = "GR_AK47SD";
// (fired without the suppressor they do not cycle the action; the sights stay
// set for the regular rounds, which these fall short of)
const char* const AkmSubsonicLines = "\t\tinitSpeed=310;\n\t\tbulletAirFriction=-0.0006;\n\t\tbulletPenetration=3;\n"
                                     "\t\tcyclesSuppressedOnly=1;\n\t\tzeroAs=\"GR_AK47\";\n";

// Magazines shown in the weapon by their own parts (partMagazines[]: part,
// magazine class; WeaponType::ShowParts): the one loaded shows
const std::map<std::string, std::vector<std::pair<const char*, const char*>>> MagazineParts = {
    {"GR_RPK74",
     {{"magazine45", "GR_RPK74"},
      {"magdrum75", RpkDrum},
      {"magazine30", "GR_AK74"},
      {"magazine30", "GR_AKS74U"},
      {"magazine30", "GR_AN94"},
      {"magazine30", "AK74"}}},
    {"GR_AK47", {{"magazine", "GR_AK47"}, {"magazine", "AK47"}, {"magazine_subsonic", AkmSubsonic}}},
};

const char* const WeaponBases[][2] = {
    {"Default", nullptr},
    {"MGun", "Default"},
    {"Riffle", "MGun"},
    {"M16", "Riffle"},
    {"M4", "Riffle"},
    {"AK47", "Riffle"},
    {"AK74", "Riffle"},
    {"AK74SU", "AK74"},
    {"HK", "Riffle"},
    {"SniperRiffle", "Riffle"},
    {"M21", "SniperRiffle"},
    {"SVDDragunov", "SniperRiffle"},
    {"MachineGun7_6", "MGun"},
    {"MachineGun12_7", "MachineGun7_6"},
    {"Browning", "MachineGun12_7"}, // (the static M2's)
    {"MachineGun7_6Manual", "MachineGun7_6"},
    {"M60", "MachineGun7_6Manual"},
    {"PK", "MachineGun7_6Manual"},
    {"M16GrenadeLauncher", nullptr},
    {"AK74GrenadeLauncher", nullptr},
    {"GrenadeLauncher", "Default"},
    {"LAWLauncher", "Default"},
    {"RPGLauncher", "LAWLauncher"},
    {"CarlGustavLauncher", "LAWLauncher"},
    {"AT4Launcher", "CarlGustavLauncher"},
    {"AT3Launcher", "CarlGustavLauncher"},
    {"HellfireLauncher", "AT3Launcher"}, // (the stock vehicles' TOW: GR_TOWLauncher's)
    {PistolBase, "Riffle"}, // defined by the mod, not redeclared
};

fs::path FindInInstall(const fs::path& grDir, const char* folder, const std::string& name)
{
    std::string wanted = Lower(name);
    for (const char* mod : {"Origmiss", "Mp1", "Mp2"})
    {
        fs::path dir = grDir / "Mods" / mod / folder;
        std::error_code ec;
        for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); ++it)
        {
            if (Lower(it->path().filename().string()) == wanted)
            {
                return it->path();
            }
        }
    }
    return {};
}

// The lines inside a class of the decompiled game config, found by its path
// (e.g. CfgWeapons, M16, Single); empty when it is not there.
std::vector<std::string> ConfigClassBody(const std::vector<std::string>& lines, const std::vector<std::string>& path)
{
    size_t matched = 0;
    int depth = 0;
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::string t = Trim(lines[i]);
        if (t == "{")
        {
            depth++;
            continue;
        }
        if (t == "};")
        {
            depth--;
            if (depth < static_cast<int>(matched))
            {
                return {};
            }
            continue;
        }
        if (depth == static_cast<int>(matched) && t.rfind("class ", 0) == 0 && t.back() != ';')
        {
            std::string rest = t.substr(6);
            std::string name = Trim(rest.substr(0, rest.find(':')));
            if (name != path[matched])
            {
                continue;
            }
            matched++;
            if (matched < path.size())
            {
                continue;
            }
            // collect up to the matching close
            std::vector<std::string> body;
            int inner = 0;
            for (size_t j = i + 2; j < lines.size(); j++)
            {
                std::string u = Trim(lines[j]);
                if (u == "{")
                {
                    inner++;
                }
                else if (u == "};")
                {
                    if (inner == 0)
                    {
                        return body;
                    }
                    inner--;
                }
                body.push_back(u);
            }
            return {};
        }
    }
    return {};
}

// Optical sights at their real (period) magnification, not Ghost Recon's
// zoom levels. The zoom (tangent of half the view) is the unmagnified one
// divided by the magnification; unmagnified is the iron-sight view, which on
// a typical monitor shows things about life size.
constexpr float UnmagnifiedZoom = 0.35f;

struct ScopeSpec
{
    const char* className;
    float magnification;
    const char* modelOptics; // overlay, or null to keep the base weapon's
    const char* extra;       // more config lines, or null
};

const ScopeSpec WeaponScopes[] = {
    // Leupold Mark 4 M3A, fixed 10x (M24 SWS); a heavy recoil twists it a little
    {"GR_M24", 10, nullptr, "\t\trecoilShiftSide=0.4;\n"},
    {"GR_SVD", 4, nullptr, nullptr},  // PSO-1, 4x
    // SUSAT, 4x; no bipod and a plain rifle's handling despite the scope
    {"GR_SA80", 4, nullptr, "\t\thandling=\"rifle\";\n\t\tbipod=0;\n"},
    // the OICW's day sight, 3x (the sniper sight's reticle), a rifle's handling
    {"GR_OICW", 3, "optika_snpierw", "\t\thandling=\"rifle\";\n\t\tbipod=0;\n"},
    // Unertl / Leupold 10x; its barrel kicks back an inch on each shot and the
    // aim is thrown to one side; heavy to hold standing (heavySway)
    {"GR_M82", 10, nullptr,
     "\t\tbarrelRecoil=0.0254;\n\t\tbarrelReturn=0.1;\n\t\trecoilShiftSide=0.8;\n\t\tammo=\"GR_Bullet50\";\n"
     "\t\theavySway=1;\n"},
    {"GR_L96", 6, nullptr, nullptr},    // Schmidt & Bender 6x42 (L13A1)
    {"GR_SR25", 10, nullptr, nullptr},  // Leupold Mark 4 10x
    {"GR_PSG1", 6, nullptr, nullptr},   // Hensoldt 6x42
    {"GR_M98", 10, nullptr, nullptr},
    {"GR_M21", 9, nullptr, nullptr},    // ART II, 3-9x at 9x
    {"GR_SVDS", 4, nullptr, nullptr},   // PSO-1, 4x
};

const ScopeSpec* WeaponScope(const std::string& className)
{
    for (const ScopeSpec& scope : WeaponScopes)
    {
        if (className == scope.className)
        {
            return &scope;
        }
    }
    return nullptr;
}

// Dispersion (rad) per MOA of group size, as the engine reads it.
constexpr float DispersionPerMoa = Poseidon::WeaponHandling::DispersionPerGroupMoa;

// Group size of each weapon, in MOA, from published figures for the real
// weapon with service ammunition (rack-grade guns, not match ones): the cone
// every shot comes from, whatever the stance.
float WeaponGroupMoa(const std::string& className)
{
    static const std::map<std::string, float> moa = {
        {"GR_M16", 3.0f},    // M16A2, M855
        {"GR_M4", 3.5f},     // M4A1, shorter barrel
        {"GR_M4CCO", 3.5f},  // the same, with a red dot
        {"GR_SA80", 3.0f},   // L85A1
        {"GR_AK47", 4.5f},   // AKM-pattern, 7.62x39
        {"GR_AK74", 3.5f},   // AK-74, 5.45x39
        {"GR_AKS74U", 6.0f}, // short-barrelled AKS-74U
        {"GR_MP5", 3.5f},    // MP5A3 at short range
        {"GR_MP5SD", 4.5f},  // integral suppressor, subsonic ammunition
        {"GR_M24", 0.75f},   // M24 SWS, M118 match
        {"GR_SVD", 1.25f},   // SVD, 7N1 sniper ammunition
        {"GR_M249", 5.0f},   // M249 from the bipod
        {"GR_RPK74", 1.75f}, // RPK-74, heavier and longer barrel (a little wider than the SVD's)
        {"GR_MG3", 5.0f},    // MG3 from the bipod
        {"GR_M9", 6.0f},     // M9 pistol
        {"GR_M9SD", 7.0f},   // M9 with suppressor
        {"GR_M1911", 7.0f},  // M1911A1
        {"GR_OICW", 3.0f},   // XM29's 5.56 mm, M4-length barrel, steadier sight
        {"GR_M82", 1.5f},    // M82A1 with M33 ball
        {"GR_L96", 0.75f},   // L96A1, L42 match
        {"GR_SR25", 1.0f},   // SR-25, M118 match
        {"GR_PSG1", 1.0f},   // PSG-1
        {"GR_M98", 0.75f},   // Barrett M98, .338 Lapua
        {"GR_M21", 1.5f},    // M21 (M14 accurized)
        {"GR_SVDS", 1.25f},  // SVD
        {"GR_DP", 5.0f},     // DP-28 from the bipod
        {"GR_RP46", 5.0f},   // RP-46 from the bipod
        {"GR_M60", 5.0f},    // M60 from the bipod
        {"GR_PKM", 4.5f},    // PKM from the bipod
        {"GR_M240", 4.0f},   // M240 from the bipod
        {"GR_M240NV", 4.0f},
        {"GR_VZ58", 4.0f},   // vz. 58, 7.62x39
        {"GR_FAL", 3.5f},    // FAL Para, 7.62 mm NATO, short barrel
        {"GR_AN94", 2.5f},   // AN-94
        {"GR_9A91", 5.0f},   // 9A-91, subsonic 9x39
        {"GR_Groza", 5.0f},  // OTs-14, subsonic 9x39
        {"GR_Bizon", 5.0f},  // PP-19 Bizon
        {"GR_SA25", 5.0f},   // Sa 25
        {"GR_Z84", 5.0f},    // Star Z-84
        {"GR_HK4", 8.0f},    // HK4, short barrel
        {"GR_Makarov", 7.0f}, // Makarov PM
        {"GR_M92FS", 6.0f},  // Beretta 92FS
        {"GR_M92FSSD", 7.0f},
    };
    auto it = moa.find(className);
    return it == moa.end() ? 0.0f : it->second;
}

// The class a weapon class derives from (WeaponBases), or "" for the top.
std::string WeaponParent(const std::string& cls)
{
    for (const auto& b : WeaponBases)
    {
        if (cls == b[0])
        {
            return b[1] ? b[1] : "";
        }
    }
    return "";
}

// A class body of the game's CfgWeapons, looked up along the class's bases
// (the nearest class that defines `sub`; empty `sub` = the class itself).
std::vector<std::string> InheritedBody(const std::vector<std::string>& config, std::string cls, const char* sub)
{
    for (; !cls.empty(); cls = WeaponParent(cls))
    {
        std::vector<std::string> path{"CfgWeapons", cls};
        if (sub && *sub)
        {
            path.push_back(sub);
        }
        auto body = ConfigClassBody(config, path);
        if (!body.empty())
        {
            return body;
        }
    }
    return {};
}

// A value of the game's CfgWeapons class `cls` (or the nearest base that sets it).
std::string InheritedValue(const std::vector<std::string>& config, std::string cls, const std::string& key)
{
    for (; !cls.empty(); cls = WeaponParent(cls))
    {
        for (const auto& line : ConfigClassBody(config, {"CfgWeapons", cls}))
        {
            if (line.rfind(key + "=", 0) == 0)
            {
                std::string v = line.substr(key.size() + 1);
                if (!v.empty() && v.back() == ';')
                {
                    v.pop_back();
                }
                return v;
            }
        }
    }
    return "";
}

// One firing option of a .gun file's <Selective> list.
struct FireOption
{
    float rateOfFire = 0; // rounds per minute
    int rounds = 1;       // per trigger pull (3 = burst)
    bool fullAuto = false;
    std::string sound; // copied .wav, or ""
};

// Writes a mode or weapon body: the template's lines with Ghost Recon's
// values replacing the ones it sets. `values` are written as key=value.
void WriteBody(std::ostringstream& cfg, const std::vector<std::string>& body,
               const std::vector<std::pair<std::string, std::string>>& values, const char* indent)
{
    std::set<std::string> written;
    for (size_t i = 0; i < body.size(); i++)
    {
        const std::string& line = body[i];
        std::string key = line.substr(0, line.find('='));
        if (key.size() > 2 && key.compare(key.size() - 2, 2, "[]") == 0)
        {
            key.resize(key.size() - 2);
        }
        auto it = std::find_if(values.begin(), values.end(),
                               [&](const auto& v) { return v.first == key || v.first == key + "[]"; });
        if (it != values.end())
        {
            // skip the template's value (an array runs to its closing "};")
            if (line.back() != ';')
            {
                while (i < body.size() && body[i] != "};")
                {
                    i++;
                }
            }
            continue;
        }
        cfg << indent << line << "\n";
    }
    for (const auto& [key, value] : values)
    {
        cfg << indent << key << "=" << value << ";\n";
    }
}

// A grenade launcher's sight, the user's picture for each range
// (<mod>\sights\<prefix>_050.png, _100.png and on, every 50 m): the lines for its muzzle, none
// without the pictures.
std::vector<std::pair<std::string, std::string>> GrenadeSightValues(const fs::path& staging, const std::string& prefix)
{
    if (GSightFolder.empty() || !fs::exists(GSightFolder / (prefix + "_050.png")))
    {
        return {};
    }
    std::string ranges, models, first;
    for (int range = 50; range <= 400; range += 50)
    {
        char file[32];
        std::snprintf(file, sizeof(file), "%s_%03d", prefix.c_str(), range);
        if (!fs::exists(GSightFolder / (std::string(file) + ".png")))
        {
            break; // (as far as the user has drawn them)
        }
        const std::string picture = WriteSight(staging, GR::SightKind::AK, UnmagnifiedSightZoom, file);
        first = first.empty() ? picture : first;
        ranges += (ranges.empty() ? "" : ",") + std::to_string(range);
        models += (models.empty() ? "\"" : ",\"") + picture + "\"";
    }
    return {{"optics", "1"},
            {"opticsZoomMin", "0.35"},
            {"opticsZoomMax", "0.35"},
            {"modelOptics", "\"" + first + "\""},
            {"opticsRanges[]", "{" + ranges + "}"},
            {"modelOpticsRanges[]", "{" + models + "}"}};
}

// Converts every planned weapon into staging/w (models and sight pictures),
// staging (textures) and staging/s (sounds), and returns its CfgWeapons classes.
// Ghost Recon vegetation for Cold War Assault's trees and bushes. The stock
// maps place models from Data3D.pbo by file name, so the mod ships its own
// Dta\data3d.pbo (a mod's Dta bank replaces the game's whole bank): the stock
// files with these models replaced by Ghost Recon foliage from a level, fitted
// to each stock model's height and base so the maps' placements still fit.
struct FoliagePlan
{
    const char* stock; // model in Data3D.pbo, without ".p3d"
    const char* level; // Ghost Recon level (Map\<folder>\<file>.map)
    const char* object;
    const char* distant; // its distant version in the level, or null
    bool bush;
};
const char* const Conifers = "m07_River/m07_river";
const char* const Swamp = "m09_Swamp/m09_swamp";
const char* const Broadleaf = "m03_RRBridge/m03_rrbridge";
const FoliagePlan FoliagePlans[] = {
    {"str smrk", Conifers, "TreePineFull", "++1_TreePineFull", false},
    {"str smrk vysoky", Conifers, "TreePineFull", "++1_TreePineFull", false},
    {"str smrk dvoj", Conifers, "TreePineA", "++1_pineA", false},
    {"str smrk ridky", Conifers, "pinedrooping", "++1_pinedrooping", false},
    {"str smrk_medium", Conifers, "TreePineA", "++1_pineA", false},
    {"str jedle", Conifers, "pinedrooping", "++1_pinedrooping", false},
    {"afstr smrk", Conifers, "TreePineFull", "++1_TreePineFull", false},
    {"afstr smrk ridky", Conifers, "pinedrooping", "++1_pinedrooping", false},
    {"str borovice", Conifers, "TreePineA", "++1_pineA", false},
    {"afstr borovice", Conifers, "TreePineA", "++1_pineA", false},
    {"afstr borovice horska", Swamp, "mossyconifB", "++mossyconifB", false},
    {"str_smrcicicek", Conifers, "TreePineA", "++1_pineA", false},
    {"str_smrcicicek_les", Conifers, "TreePineA", "++1_pineA", false},
    {"str briza", Broadleaf, "TwistedBirch", "++1_twistedbirch", false},
    {"str_briza_kriva", Broadleaf, "TwistedBirch", "++1_twistedbirch", false},
    {"str_briza_rovna", Broadleaf, "TwistedBirch", "++1_twistedbirch", false},
    {"str osika", Broadleaf, "TwistedBirch", "++1_twistedbirch", false},
    {"str dub", Broadleaf, "Bigtree", "++1_Bigtree", false},
    {"str dub jiny", Broadleaf, "DecNewWide", "++1_DecNewWide", false},
    {"str buk", Broadleaf, "DecTallNew", "++1_DecTallNew", false},
    {"str javor", Broadleaf, "DecNewWide", "++1_DecNewWide", false},
    {"str kastan", Broadleaf, "Bigtree", "++1_Bigtree", false},
    {"str habr", Broadleaf, "DecNewSmall", "++1_DecNewSmall", false},
    {"str_topol2", Broadleaf, "DecTallNew", "++1_DecTallNew", false},
    {"str vrba", Broadleaf, "DecNewWide", "++1_DecNewWide", false},
    {"str jerabina", Broadleaf, "DecNewSmall", "++1_DecNewSmall", false},
    {"str_jablon", Broadleaf, "DecNewSmall", "++1_DecNewSmall", false},
    {"str trnka", Broadleaf, "TreeFiller", "++1_treefiller", false},
    {"str krovisko vysoke", Broadleaf, "TreeFiller", "++1_treefiller", false},
    {"str_fikovnik", Broadleaf, "DecNewSmall", "++1_DecNewSmall", false},
    {"str_fikovnik2", Broadleaf, "DecNewSmall", "++1_DecNewSmall", false},
    {"ker buxus", Broadleaf, "Shrub", "++1_Shrub", true},
    {"ker deravej", Broadleaf, "Tree_Shrub", "++1_Tree_Shrub", true},
    {"ker s bobulema", Broadleaf, "Shrub", "++1_Shrub", true},
};

// The fit of a stock model: its first LOD's height, base and centre, and its
// geometry LOD's named properties.
GR::FoliageFit StockFit(const fs::path& p3d, bool bush)
{
    auto model = Poseidon::Asset::Formats::ODOLLoader::load(p3d.string());
    GR::FoliageFit fit;
    fit.bush = bush;
    if (model.lodLevels.empty() || model.lodLevels[0].mesh.vertices.empty())
    {
        throw std::runtime_error("no visual LOD in " + p3d.string());
    }
    float lo[3] = {FLT_MAX, FLT_MAX, FLT_MAX}, hi[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (const auto& v : model.lodLevels[0].mesh.vertices)
    {
        const float p[3] = {v.position.x, v.position.y, v.position.z};
        for (int i = 0; i < 3; i++)
        {
            lo[i] = std::min(lo[i], p[i]);
            hi[i] = std::max(hi[i], p[i]);
        }
    }
    fit.height = hi[1] - lo[1];
    // ODOL vertices are stored about the model's bounding centre, which the
    // engine adds back when it places the model (a map object's origin goes on
    // the ground); the converted model has no such centre, so its base is the
    // stock model's in the original frame: sunk by the centre's height otherwise.
    fit.baseY = lo[1] + model.boundingCenter.y;
    fit.centerX = (lo[0] + hi[0]) / 2;
    fit.centerZ = (lo[2] + hi[2]) / 2;
    if (model.geometryIdx >= 0 && model.geometryIdx < static_cast<int>(model.lodLevels.size()))
    {
        for (const auto& prop : model.lodLevels[model.geometryIdx].mesh.properties)
        {
            fit.geometryProperties.push_back({prop.name, prop.value});
        }
    }
    return fit;
}

// Mean colour saturation (HSL) of a texture's opaque pixels.
float MeanSaturation(const std::vector<uint8_t>& rgba)
{
    double sum = 0;
    size_t n = 0;
    for (size_t i = 0; i + 3 < rgba.size(); i += 4)
    {
        if (rgba[i + 3] < 128)
        {
            continue;
        }
        const float r = rgba[i] / 255.f, g = rgba[i + 1] / 255.f, b = rgba[i + 2] / 255.f;
        const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), l = (mx + mn) / 2;
        if (mx > mn)
        {
            sum += l <= 0.5f ? (mx - mn) / (mx + mn) : (mx - mn) / (2 - mx - mn);
        }
        n++;
    }
    return n ? static_cast<float>(sum / n) : 0;
}

// Nogova's forest textures are a little more colourful than the stock forests'
// (the same on Everon, Malden and Kolgujev): any that is more saturated than
// the stock forest foliage is toned down to it, as a copy in the gr addon
// (\gr\nfo\), and the Nogova blocks in data3d point at the copies. The paths
// keep their length ("o\tree\x.pac" -> "gr\nfo\x.paa"), so the models' texture
// names are patched in place.
template <typename BlockPlan>
void ToneDownNogovaForests(const fs::path& addon, const fs::path& data3d, const fs::path& stagingRoot,
                           const fs::path& staging, const BlockPlan* blocks, size_t blockCount)
{
    constexpr float StockForestSaturation = 0.26f; // mean of the stock forest foliage textures
    const std::string from = "o\\tree\\", to = "gr\\nfo\\";
    fs::path textures = stagingRoot / "otex";
    if (PboCommand::Extract(addon.string(), textures.string(), "tree\\") != 0)
    {
        return;
    }
    std::set<std::string> done;
    int toned = 0;
    for (size_t i = 0; i < blockCount; i++)
    {
        fs::path model = data3d / (std::string(blocks[i].stock) + ".p3d");
        if (!fs::exists(model))
        {
            continue;
        }
        auto bytes = ReadFile(model);
        bool patched = false;
        for (size_t at = 0; at + from.size() < bytes.size(); at++)
        {
            if (std::memcmp(bytes.data() + at, from.data(), from.size()) != 0)
            {
                continue;
            }
            size_t end = at + from.size();
            while (end < bytes.size() && bytes[end] != 0 && end - at < 64)
            {
                end++;
            }
            std::string name(reinterpret_cast<const char*>(bytes.data()) + at, end - at);
            std::string stem = Lower(fs::path(name.substr(from.size())).stem().string());
            if (Lower(Ext(name)) != ".pac" && Lower(Ext(name)) != ".paa")
            {
                continue;
            }
            fs::path copy = staging / "nfo" / (stem + ".paa");
            if (!done.count(stem))
            {
                done.insert(stem);
                fs::path source = textures / "tree" / fs::path(name.substr(from.size()));
                auto img = Poseidon::Image::FromFile(source.string());
                if (!img.valid())
                {
                    continue;
                }
                auto rgba = img.ToRGBA().data();
                const float saturation = MeanSaturation(rgba);
                if (saturation <= StockForestSaturation)
                {
                    continue;
                }
                const float keep = StockForestSaturation / saturation;
                bool alpha = false;
                for (size_t p = 0; p + 3 < rgba.size(); p += 4)
                {
                    const float grey = 0.299f * rgba[p] + 0.587f * rgba[p + 1] + 0.114f * rgba[p + 2];
                    for (int c = 0; c < 3; c++)
                    {
                        rgba[p + c] = static_cast<uint8_t>(std::clamp(grey + (rgba[p + c] - grey) * keep, 0.f, 255.f));
                    }
                    alpha = alpha || rgba[p + 3] < 255;
                }
                fs::create_directories(copy.parent_path());
                auto out = Poseidon::Image::FromRGBA(img.width(), img.height(), rgba);
                if (!Poseidon::PAAEncoder::WritePAA(
                        copy.string(), out, alpha ? Poseidon::PixelFormat::ARGB4444 : Poseidon::PixelFormat::DXT1))
                {
                    throw std::runtime_error("cannot write " + copy.string());
                }
                std::cout << "  " << name << ": saturation " << saturation << " -> " << StockForestSaturation
                          << std::endl;
                toned++;
            }
            if (!fs::exists(copy))
            {
                continue;
            }
            // same length: "o\tree\" -> "gr\nfo\", ".pac" -> ".paa"
            std::memcpy(bytes.data() + at, to.data(), to.size());
            std::memcpy(bytes.data() + end - 4, ".paa", 4);
            patched = true;
        }
        if (patched)
        {
            std::ofstream(model, std::ios::binary | std::ios::trunc)
                .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
    }
    std::cout << "Forest blocks: " << toned << " Nogova textures toned down to the stock forests' colour" << std::endl;
}

// The T-72 (data3d\t72.p3d, in the mod's Dta bank): the stock model as an
// editable MLOD (MLOD::OdolToMlod) with Ghost Recon's T-72 turret and gun in
// place of its own in the outside LODs. The engine turns them about the stock
// axes of the memory LOD ("osaveze" the turret's, "osahlavne" the gun's): the
// Ghost Recon turret goes on the turret axis, and the gun axis and the muzzle
// points ("usti hlavne", "konec hlavne") move to its gun. The turret has the
// stock roof: Ghost Recon's roof raised to the stock one's height, the stock
// commander's cupola, hatches and sight head instead of Ghost Recon's (they
// fit the stock interior and crew), and Ghost Recon's machine gun on the
// stock cupola, facing back. The texture is repainted in the stock green. The
// stock crew proxies and interior stay, and the inside (view) LODs and the
// geometries are the stock ones.
namespace T72
{
// Ghost Recon's T-72 against the stock one: scale, the stock tank's size
// against the real one's (3.51 m across the tracks against 3.59 m; Ghost
// Recon's is near life size), and the turret's origin above the stock turret
// axis point. Ghost Recon's origin sits 0.1 m under its own hull's deck; the
// stock deck under the turret is 0.12 m below the axis point.
constexpr float Scale = 0.98f;
constexpr float Lift = -0.2f;
// The gun's trunnions in the turret's frame (iv_tank_t72.pob's object list).
constexpr GR::Vec3 GunPivot{1.511f, 0.0155f, 0.363f};
// Ghost Recon (X forward, Y left, Z up) to the stock model's file frame (front
// -Z, left +X, up +Y); like every Ghost Recon conversion it changes handedness,
// so faces keep their corner order (see GR::ToVisualLod).
GR::Vec3 ToFile(const GR::Vec3& v)
{
    return {v.y, v.z, -v.x};
}

// The stock turret's interior: the commander's station and periscopes
// (t72_com_*), the breech and the gunner's sight (t72_gun_*), the turret
// ceiling and ring (t72_vez_strop, t72_vez_okolo).
bool Inside(const std::string& texture)
{
    const std::string t = Lower(texture);
    for (const char* prefix : {"data\\t72_com_", "data\\t72_gun_", "data\\t72_vez_strop", "data\\t72_vez_okolo"})
    {
        if (t.rfind(prefix, 0) == 0)
        {
            return true;
        }
    }
    return false;
}

// The stock T-72's colour by height on the turret (0 the deck, 1 the roof),
// RGB, from the stock textures' rows: darker and bluer low down (as the hull's
// skirts go), a lighter band below the roof's edge, the roof's green on top.
void Shade(float height, float rgb[3])
{
    struct Stop
    {
        float at, r, g, b;
    };
    static const Stop stops[] = {{0.0f, 60, 63, 57}, {0.3f, 72, 78, 52}, {0.65f, 98, 104, 66}, {1.0f, 92, 102, 58}};
    const size_t n = sizeof(stops) / sizeof(stops[0]);
    height = std::clamp(height, 0.0f, 1.0f);
    for (size_t i = 1; i < n; i++)
    {
        if (height <= stops[i].at || i + 1 == n)
        {
            const float t = (height - stops[i - 1].at) / (stops[i].at - stops[i - 1].at);
            rgb[0] = stops[i - 1].r + t * (stops[i].r - stops[i - 1].r);
            rgb[1] = stops[i - 1].g + t * (stops[i].g - stops[i - 1].g);
            rgb[2] = stops[i - 1].b + t * (stops[i].b - stops[i - 1].b);
            return;
        }
    }
}
} // namespace T72

// A model's detailed outside view edited in Blender: its OBJ export (WriteMlodObj,
// one object per texture, named after it) imported, changed and saved as a
// .blend. The mesh replaces `lod`'s, each object's faces keeping the texture it
// is named after (the pictures in the .blend are only for show). What it
// doesn't hold, which parts move (the named selections: turret, gun, wheels,
// tracks, hatches, proxies), comes from the original: a face still where an
// original face with its texture is takes that face's corners' points (and so
// exactly their selections; the original keeps several points in one place for
// parts that move apart, a hatch's edge on the roof it opens from, which a
// vertex alone can't tell between); a moved or new face's corners take their
// nearest original vertex's: they go with what they sit on.
// Objects named GunnerSight and CommanderSight are sights: kept (each face with
// its picture's texture, the turret's, or the cupola's too), and their middles
// returned in `sights` ("gunnersight", "commandersight"; engine space).
void ApplyEditedLod(Poseidon::Asset::Formats::MLOD::WriterLod& lod, const fs::path& blend, const fs::path& work,
                    std::map<std::string, Poseidon::Asset::Formats::MLOD::WriterLod::Point>* sights = nullptr)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    fs::create_directories(work);
    const fs::path dump = work / (blend.stem().string() + ".txt");
    fs::remove(dump);
    RunBlender(blend, BlendDumpScript, "blend_dump.py", {dump.string()}, work);
    // the original's textures by name (the OBJ's object names), faces and points by texture
    std::map<std::string, std::string> textureOf;
    std::map<std::string, int> flagsOf; // (its faces' flags: lighting)
    std::map<std::string, std::vector<size_t>> facesOf;
    std::map<std::string, std::vector<int>> pointsOf;
    for (size_t f = 0; f < lod.faces.size(); f++)
    {
        const auto& face = lod.faces[f];
        textureOf[face.texture.empty() ? "untextured" : Lower(fs::path(face.texture).stem().string())] = face.texture;
        flagsOf.emplace(face.texture, face.flags);
        facesOf[face.texture].push_back(f);
        for (const auto& v : face.vertices)
        {
            pointsOf[face.texture].push_back(v.point);
        }
    }
    for (auto& [t, list] : pointsOf)
    {
        std::sort(list.begin(), list.end());
        list.erase(std::unique(list.begin(), list.end()), list.end());
    }
    struct Corner
    {
        int vertex;
        float u, v, nx, ny, nz;
    };
    struct EditedFace
    {
        std::string texture;
        Corner corners[3];
        std::string sight; // a sight's face ("gunnersight", "commandersight")
    };
    std::vector<MLOD::WriterLod::Point> vertices; // engine space
    std::vector<std::map<std::string, float>> vertexGroups; // each vertex's groups and weights
    std::vector<std::pair<std::string, int>> objects;      // the meshes and where their vertices start
    std::vector<std::pair<std::string, int>> sightRanges; // the sight objects and where theirs start
    std::vector<EditedFace> faces;
    {
        std::ifstream in(dump);
        std::string line, texture;
        std::vector<std::string> groupNames;
        bool skip = false;
        int objectBase = 0;
        std::map<int, std::string> pictureStems; // the dump's texture numbers
        std::string sight; // the sight object being read ("": none)
        while (std::getline(in, line))
        {
            std::istringstream s(line.size() > 2 ? line.substr(2) : std::string());
            if (line.rfind("T ", 0) == 0)
            {
                int n = -1;
                s >> n;
                std::string rest;
                std::getline(s >> std::ws, rest);
                pictureStems[n] = Lower(rest.substr(0, rest.find('|')));
            }
            else if (line.rfind("G ", 0) == 0)
            {
                groupNames.clear();
                std::istringstream names(line.substr(2));
                for (std::string n; std::getline(names, n, '\t');)
                {
                    groupNames.push_back(n);
                }
            }
            else if (line.rfind("W ", 0) == 0)
            {
                int v, g;
                float w;
                s >> v;
                while (s >> g >> w)
                {
                    if (g >= 0 && static_cast<size_t>(g) < groupNames.size() &&
                        static_cast<size_t>(objectBase + v) < vertexGroups.size())
                    {
                        vertexGroups[objectBase + v][groupNames[g]] = w;
                    }
                }
            }
            else if (line.rfind("O ", 0) == 0)
            {
                groupNames.clear();
                objects.push_back({line.substr(2), static_cast<int>(vertices.size())});
                std::string name = Lower(line.substr(2));
                if (const size_t dot = name.rfind('.'); dot != std::string::npos && dot + 4 == name.size() &&
                                                         std::isdigit(static_cast<unsigned char>(name[dot + 1])))
                {
                    name.resize(dot); // Blender's duplicate suffix (.001)
                }
                auto it = textureOf.find(name);
                sight = name.rfind("gunnersight", 0) == 0      ? "gunnersight"
                        : name.rfind("commandersight", 0) == 0 ? "commandersight"
                                                               : "";
                skip = it == textureOf.end() && sight.empty();
                if (!sight.empty())
                {
                    sightRanges.push_back({sight, static_cast<int>(vertices.size())});
                }
                else if (skip)
                {
                    std::cout << "  " << blend.filename().string() << ": object " << name
                              << " is named after no texture of the model, left out" << std::endl;
                }
                else
                {
                    texture = it->second;
                }
                objectBase = static_cast<int>(vertices.size());
            }
            else if (line.rfind("V ", 0) == 0)
            {
                float bx, by, bz;
                s >> bx >> by >> bz;
                // Blender's space: the engine's with Y and Z swapped (vertices of
                // left-out objects too, keeping the indices)
                vertices.push_back({bx, bz, by, 0});
                vertexGroups.emplace_back();
            }
            else if (line.rfind("F ", 0) == 0 && !skip)
            {
                int tex;
                s >> tex;
                EditedFace face;
                face.texture = texture;
                if (!sight.empty())
                {
                    // a sight's own picture: the model's texture it shows ("t72_iv_tank_t72"
                    // as exported: the model's name, then the texture's)
                    std::string stem = pictureStems.count(tex) ? pictureStems[tex] : "";
                    auto known = textureOf.find(stem);
                    if (known == textureOf.end() && stem.find('_') != std::string::npos)
                    {
                        known = textureOf.find(stem.substr(stem.find('_') + 1));
                    }
                    if (known == textureOf.end())
                    {
                        continue;
                    }
                    face.texture = known->second;
                    face.sight = sight;
                }
                for (auto& c : face.corners)
                {
                    int p;
                    float bnx, bny, bnz;
                    s >> p >> c.u >> c.v >> bnx >> bny >> bnz;
                    c.vertex = objectBase + p;
                    c.v = 1 - c.v; // (the OBJ's v counts up from the bottom)
                    c.nx = bnx;
                    c.ny = bnz;
                    c.nz = bny;
                }
                faces.push_back(face);
            }
        }
    }
    if (faces.empty())
    {
        throw std::runtime_error("no faces read from " + blend.string());
    }
    // the sights: their middles; they turn with the turret (the commander's with
    // the cupola too), in the vertex groups when the model has them
    bool hasGroups = false;
    for (const auto& groups : vertexGroups)
    {
        hasGroups = hasGroups || !groups.empty();
    }
    for (const auto& [kind, begin] : sightRanges)
    {
        int end = static_cast<int>(vertices.size());
        for (const auto& [name, base] : objects)
        {
            if (base > begin && base < end)
            {
                end = base;
            }
        }
        if (end <= begin)
        {
            continue;
        }
        MLOD::WriterLod::Point middle;
        for (int v = begin; v < end; v++)
        {
            middle.x += vertices[v].x / (end - begin);
            middle.y += vertices[v].y / (end - begin);
            middle.z += vertices[v].z / (end - begin);
            if (hasGroups)
            {
                vertexGroups[v]["otocvez"] = 1;
                if (kind == "commandersight")
                {
                    vertexGroups[v]["otocvelitele"] = 1;
                }
            }
        }
        if (sights)
        {
            (*sights)[kind] = middle;
        }
        std::cout << "  " << blend.filename().string() << ": " << kind << " at " << middle.x << " " << middle.y << " "
                  << middle.z << std::endl;
    }
    auto dist2 = [&](const MLOD::WriterLod::Point& a, int p)
    {
        const auto& q = lod.points[p];
        return (q.x - a.x) * (q.x - a.x) + (q.y - a.y) * (q.y - a.y) + (q.z - a.z) * (q.z - a.z);
    };
    constexpr float Same = 0.002f * 0.002f; // within 2 mm: where it was
    constexpr float Moved = 0.06f * 0.06f;  // within 6 cm: moved a little (a hatch lowered), still that face
    // each corner's original point
    std::vector<std::array<int, 3>> source(faces.size());
    int matched = 0;
    // which original points a sight may take its parts from: the turret's (the
    // cupola's too for the commander's), not a hatch's, the gun's or a proxy's
    std::vector<char> onTurret(lod.points.size(), 0), onCupola(lod.points.size(), 0), elsewhere(lod.points.size(), 0);
    for (const auto& sel : lod.selections)
    {
        const std::string n = Lower(sel.name);
        const bool other = n.rfind("poklop", 0) == 0 || n == "otochlaven" || n.rfind("proxy:", 0) == 0;
        for (size_t p = 0; p < sel.pointWeights.size() && p < lod.points.size(); p++)
        {
            if (sel.pointWeights[p] <= 0)
            {
                continue;
            }
            onTurret[p] |= n == "otocvez";
            onCupola[p] |= n == "otocvelitele";
            elsewhere[p] |= other;
        }
    }
    for (size_t f = 0; f < faces.size(); f++)
    {
        const auto& face = faces[f];
        if (!face.sight.empty())
        {
            // a sight: each corner the nearest point that turns as it does
            const bool commander = face.sight == "commandersight";
            for (int c = 0; c < 3; c++)
            {
                const auto& at = vertices[face.corners[c].vertex];
                int nearest = -1;
                float d = 1e30f;
                for (size_t p = 0; p < lod.points.size(); p++)
                {
                    if (!onTurret[p] || elsewhere[p] || onCupola[p] != (commander ? 1 : 0))
                    {
                        continue;
                    }
                    if (dist2(at, static_cast<int>(p)) < d)
                    {
                        d = dist2(at, static_cast<int>(p));
                        nearest = static_cast<int>(p);
                    }
                }
                source[f][c] = nearest;
            }
            continue;
        }
        // the original face with this texture whose corners all lie on this one's
        // (first where it was, else moved a little)
        int best = -1;
        for (const float limit : {Same, Moved})
        {
            float bestScore = 1e30f;
            std::array<int, 3> bestPoints{};
            for (size_t o : facesOf[face.texture])
            {
                const auto& orig = lod.faces[o];
                std::array<int, 3> pts{};
                float score = 0;
                bool ok = true;
                for (int c = 0; c < 3 && ok; c++)
                {
                    float d = 1e30f;
                    for (const auto& v : orig.vertices)
                    {
                        const float dd = dist2(vertices[face.corners[c].vertex], v.point);
                        if (dd < d)
                        {
                            d = dd;
                            pts[c] = v.point;
                        }
                    }
                    ok = d < limit;
                    score += d;
                }
                // (each corner a different one of the face's: not a small face
                // fitted onto a bigger one's single corner)
                ok = ok && pts[0] != pts[1] && pts[1] != pts[2] && pts[0] != pts[2];
                if (ok && score < bestScore)
                {
                    bestScore = score;
                    best = static_cast<int>(o);
                    bestPoints = pts;
                }
            }
            if (best >= 0)
            {
                source[f] = bestPoints;
                break;
            }
        }
        if (best >= 0)
        {
            matched++;
            continue;
        }
        for (int c = 0; c < 3; c++)
        {
            const auto& at = vertices[face.corners[c].vertex];
            int nearest = -1;
            float d = 1e30f;
            for (int p : pointsOf[face.texture])
            {
                if (dist2(at, p) < d)
                {
                    d = dist2(at, p);
                    nearest = p;
                }
            }
            for (size_t p = 0; nearest < 0 && p < lod.points.size(); p++)
            {
                if (dist2(at, static_cast<int>(p)) < d)
                {
                    d = dist2(at, static_cast<int>(p));
                    nearest = static_cast<int>(p);
                }
            }
            source[f][c] = nearest;
        }
    }
    // The moving parts the .blend's vertex groups (named after them) hold: a
    // face is in one if all its corners are in its group. Others come from the
    // original, as above.
    std::set<std::string> grouped;
    for (const auto& sel : lod.selections)
    {
        if (sel.name.rfind("proxy:", 0) == 0)
        {
            continue;
        }
        for (const auto& groups : vertexGroups)
        {
            if (groups.count(sel.name))
            {
                grouped.insert(sel.name);
                break;
            }
        }
    }
    // each face's grouped parts (the same vertex can be a point of several: a
    // hatch's edge where it meets the roof, a point of each)
    std::vector<int> partsOf(faces.size(), 0);
    std::vector<std::set<std::string>> partSets;
    std::map<std::set<std::string>, int> partSetIndex;
    for (size_t f = 0; f < faces.size(); f++)
    {
        std::set<std::string> parts;
        for (const auto& name : grouped)
        {
            bool all = true;
            for (const auto& c : faces[f].corners)
            {
                auto w = vertexGroups[c.vertex].find(name);
                all = all && w != vertexGroups[c.vertex].end() && w->second > 0;
            }
            if (all)
            {
                parts.insert(name);
            }
        }
        auto [it, added] = partSetIndex.emplace(parts, static_cast<int>(partSets.size()));
        if (added)
        {
            partSets.push_back(parts);
        }
        partsOf[f] = it->second;
    }
    // the points: one per edited vertex, original point it stands for and parts
    MLOD::WriterLod out;
    out.resolution = lod.resolution;
    out.properties = lod.properties;
    std::map<std::tuple<int, int, int>, int> pointOf;
    std::vector<int> origin, pointVertex, pointParts;
    for (size_t f = 0; f < faces.size(); f++)
    {
        MLOD::WriterFace face;
        face.texture = faces[f].texture;
        face.flags = flagsOf[face.texture];
        for (int c = 0; c < 3; c++)
        {
            const Corner& corner = faces[f].corners[c];
            const auto key = std::make_tuple(corner.vertex, source[f][c], partsOf[f]);
            auto it = pointOf.find(key);
            if (it == pointOf.end())
            {
                it = pointOf.emplace(key, static_cast<int>(out.points.size())).first;
                MLOD::WriterLod::Point p = vertices[corner.vertex];
                p.flags = source[f][c] >= 0 ? lod.points[source[f][c]].flags : 0;
                out.points.push_back(p);
                origin.push_back(source[f][c]);
                pointVertex.push_back(corner.vertex);
                pointParts.push_back(partsOf[f]);
            }
            out.normals.push_back({corner.nx, corner.ny, corner.nz});
            face.vertices.push_back({it->second, static_cast<int>(out.normals.size()) - 1, corner.u, corner.v});
        }
        out.faces.push_back(face);
    }
    // the selections, from those points; a face is in one if all its corners are
    for (const auto& sel : lod.selections)
    {
        MLOD::WriterSelection copy;
        copy.name = sel.name;
        copy.pointWeights.assign(out.points.size(), 0.0f);
        const bool isGrouped = grouped.count(sel.name) > 0;
        for (size_t p = 0; p < out.points.size(); p++)
        {
            if (isGrouped)
            {
                if (partSets[pointParts[p]].count(sel.name))
                {
                    copy.pointWeights[p] = vertexGroups[pointVertex[p]].at(sel.name);
                }
            }
            else if (origin[p] >= 0 && static_cast<size_t>(origin[p]) < sel.pointWeights.size())
            {
                copy.pointWeights[p] = sel.pointWeights[origin[p]];
            }
        }
        copy.faces.assign(out.faces.size(), false);
        for (size_t f = 0; f < out.faces.size(); f++)
        {
            bool all = true;
            for (const auto& v : out.faces[f].vertices)
            {
                all = all && copy.pointWeights[v.point] > 0;
            }
            copy.faces[f] = all;
        }
        out.selections.push_back(std::move(copy));
    }
    std::cout << "  " << blend.filename().string() << ": " << out.faces.size() << " faces (" << matched
              << " where they were), " << out.points.size() << " points in the outside view (was "
              << lod.faces.size() << ", " << lod.points.size() << "), " << grouped.size()
              << " parts from its vertex groups" << std::endl;
    // No groups yet: the parts as worked out go into the .blend as vertex
    // groups, to put right there what the guess got wrong (a face of the hatch
    // left on the roof, one of the roof taken along). The .blend as it was is
    // kept beside it.
    if (grouped.empty())
    {
        std::vector<size_t> named; // the selections that become groups (not the proxies)
        for (size_t s = 0; s < out.selections.size(); s++)
        {
            if (out.selections[s].name.rfind("proxy:", 0) != 0)
            {
                named.push_back(s);
            }
        }
        const fs::path groupsFile = work / "groups.txt";
        {
            std::ofstream g(groupsFile);
            for (size_t o = 0; o < objects.size(); o++)
            {
                const int begin = objects[o].second;
                const int end = o + 1 < objects.size() ? objects[o + 1].second : static_cast<int>(vertices.size());
                g << "O " << objects[o].first << " " << (end - begin) << "\nG ";
                for (size_t n = 0; n < named.size(); n++)
                {
                    g << (n ? "\t" : "") << out.selections[named[n]].name;
                }
                g << "\n";
                // a vertex is in a group if a face of the part has it
                std::map<int, std::map<int, float>> weights;
                for (size_t f = 0; f < out.faces.size(); f++)
                {
                    for (size_t n = 0; n < named.size(); n++)
                    {
                        const auto& sel = out.selections[named[n]];
                        if (!sel.faces[f])
                        {
                            continue;
                        }
                        for (const auto& v : out.faces[f].vertices)
                        {
                            const int vertex = pointVertex[v.point];
                            if (vertex >= begin && vertex < end)
                            {
                                float& w = weights[vertex - begin][static_cast<int>(n)];
                                w = std::max(w, sel.pointWeights[v.point]);
                            }
                        }
                    }
                }
                for (const auto& [vertex, ws] : weights)
                {
                    g << "W " << vertex;
                    for (const auto& [n, w] : ws)
                    {
                        g << " " << n << " " << w;
                    }
                    g << "\n";
                }
            }
        }
        const fs::path kept = blend.parent_path() / (blend.stem().string() + "_before_groups.blend");
        fs::copy_file(blend, kept, fs::copy_options::overwrite_existing);
        RunBlender(blend, BlendGroupsScript, "blend_groups.py", {groupsFile.string()}, work);
        std::cout << "  " << blend.filename().string() << ": the moving parts written into it as vertex groups ("
                  << kept.filename().string() << " is it as it was)" << std::endl;
    }
    lod = std::move(out);
}

void BuildT72(const fs::path& grDir, const fs::path& cwaDir, const fs::path& data3d, const fs::path& staging)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    const fs::path stock = data3d / "t72.p3d";
    const fs::path pob = grDir / "Mods" / "Origmiss" / "Model" / "iv_tank_t72.pob";
    if (!fs::exists(stock) || !fs::exists(pob))
    {
        std::cerr << "  warning: no t72.p3d or iv_tank_t72.pob, the T-72 is left alone" << std::endl;
        return;
    }
    auto lods = MLOD::OdolToMlod(stock.string());
    const GR::Model gr = GR::ReadPob(ReadFile(pob));
    const GR::GeometryObject *turret = nullptr, *gun = nullptr;
    for (const auto& object : gr.objects)
    {
        if (object.name.find("<turret>") != std::string::npos)
        {
            turret = &object;
        }
        else if (object.name.find("<maingun>") != std::string::npos)
        {
            gun = &object;
        }
    }
    MLOD::WriterLod* memory = nullptr;
    for (auto& lod : lods)
    {
        if (lod.resolution > 0.9e15f && lod.resolution < 1.1e15f)
        {
            memory = &lod;
        }
    }
    auto pointOf = [](MLOD::WriterLod& lod, const char* name) -> MLOD::WriterLod::Point*
    {
        for (const auto& sel : lod.selections)
        {
            if (sel.name != name)
            {
                continue;
            }
            for (size_t p = 0; p < sel.pointWeights.size(); p++)
            {
                if (sel.pointWeights[p] > 0)
                {
                    return &lod.points[p];
                }
            }
        }
        return nullptr;
    };
    MLOD::WriterLod::Point* turretAxis = memory ? pointOf(*memory, "osaveze") : nullptr;
    MLOD::WriterLod::Point* gunAxis = memory ? pointOf(*memory, "osahlavne") : nullptr;
    MLOD::WriterLod::Point* muzzle = memory ? pointOf(*memory, "usti hlavne") : nullptr;
    MLOD::WriterLod::Point* breech = memory ? pointOf(*memory, "konec hlavne") : nullptr;
    if (!turret || !gun || !turretAxis || !gunAxis || !muzzle || !breech)
    {
        std::cerr << "  warning: T-72 turret, gun or axes not found, the T-72 is left alone" << std::endl;
        return;
    }
    const GR::Vec3 base{turretAxis->x, turretAxis->y + T72::Lift, turretAxis->z};
    auto place = [&](const GR::Vec3& v)
    {
        const GR::Vec3 f = T72::ToFile(v);
        return GR::Vec3{base.x + f.x * T72::Scale, base.y + f.y * T72::Scale, base.z + f.z * T72::Scale};
    };
    auto add = [](const GR::Vec3& a, const GR::Vec3& b) { return GR::Vec3{a.x + b.x, a.y + b.y, a.z + b.z}; };

    // the gun axis on Ghost Recon's trunnions, the muzzle points on its muzzle
    // (the bore along the gun's X), "konec hlavne" as far behind as the stock one
    float gunLength = 0;
    for (const auto& p : gun->positions)
    {
        gunLength = std::max(gunLength, p.x);
    }
    const float behind = std::sqrt((muzzle->x - breech->x) * (muzzle->x - breech->x) +
                                   (muzzle->y - breech->y) * (muzzle->y - breech->y) +
                                   (muzzle->z - breech->z) * (muzzle->z - breech->z));
    const GR::Vec3 pivot = place(T72::GunPivot);
    const GR::Vec3 tip = place(add(T72::GunPivot, {gunLength, 0, 0}));
    gunAxis->x = pivot.x, gunAxis->y = pivot.y, gunAxis->z = pivot.z;
    muzzle->x = tip.x, muzzle->y = tip.y, muzzle->z = tip.z;
    breech->x = tip.x, breech->y = tip.y, breech->z = tip.z + behind;

    // Ghost Recon's turret in its pieces (meshes sharing no vertex), placed: the
    // shell (the biggest), the fittings on its roof and the cupola machine gun.
    // Relative to the turret axis point, in the stock file frame (front -Z, left
    // +X): the machine gun stands on the commander's side (right, -X) behind
    // the cupola, its barrel pointing back.
    std::vector<int> partOf(turret->positions.size());
    for (size_t i = 0; i < partOf.size(); i++)
    {
        partOf[i] = static_cast<int>(i);
    }
    std::function<int(int)> rootOf = [&](int i) { return partOf[i] == i ? i : partOf[i] = rootOf(partOf[i]); };
    for (const auto& mesh : turret->meshes)
    {
        for (const auto& f : mesh.faces)
        {
            partOf[rootOf(f.position[1])] = rootOf(f.position[0]);
            partOf[rootOf(f.position[2])] = rootOf(f.position[0]);
        }
    }
    struct Part
    {
        int tris = 0;
        GR::Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        GR::Vec3 Centre() const { return {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z) / 2}; }
    };
    std::vector<GR::Vec3> placed(turret->positions.size());
    for (size_t i = 0; i < placed.size(); i++)
    {
        placed[i] = place(turret->positions[i]);
    }
    std::map<int, Part> parts;
    for (const auto& mesh : turret->meshes)
    {
        if (mesh.textureIndex < 0)
        {
            continue; // untextured: Ghost Recon's own shadow and collision shapes
        }
        for (const auto& f : mesh.faces)
        {
            Part& part = parts[rootOf(f.position[0])];
            part.tris++;
            for (int c = 0; c < 3; c++)
            {
                const GR::Vec3& p = placed[f.position[c]];
                part.lo = {std::min(part.lo.x, p.x), std::min(part.lo.y, p.y), std::min(part.lo.z, p.z)};
                part.hi = {std::max(part.hi.x, p.x), std::max(part.hi.y, p.y), std::max(part.hi.z, p.z)};
            }
        }
    }
    int shell = -1;
    for (const auto& [r, part] : parts)
    {
        if (shell < 0 || part.tris > parts[shell].tris)
        {
            shell = r;
        }
    }
    const float shellTop = parts[shell].hi.y;
    enum class Role
    {
        Keep,
        RoofFitting, // Ghost Recon's cupola, hatches and sights: the stock ones replace them
        MachineGun,
    };
    std::map<int, Role> roles;
    for (const auto& [r, part] : parts)
    {
        const GR::Vec3 c = part.Centre();
        Role role = Role::Keep;
        if (r != shell && part.lo.y - base.y > 0.9f && part.lo.z - base.z > 0.5f && part.hi.x - base.x < 0)
        {
            role = Role::MachineGun;
        }
        else if (r != shell && part.lo.y > shellTop - 0.2f && std::abs(c.x - base.x) < 1.0f && c.z - base.z > -0.6f &&
                 c.z - base.z < 1.0f)
        {
            role = Role::RoofFitting;
        }
        roles[r] = role;
    }
    auto roleOf = [&](int position) { return roles[rootOf(position)]; };

    // The stock roof (the outside LODs' most detailed), as a height over the
    // ground plan: its top plate without the cupola and the hatches.
    const MLOD::WriterLod* detailed = nullptr;
    for (const auto& lod : lods)
    {
        if (lod.resolution < 900 && (!detailed || lod.resolution < detailed->resolution))
        {
            detailed = &lod;
        }
    }
    auto inSelection = [](const MLOD::WriterLod& lod, size_t f, const char* name)
    {
        for (const auto& sel : lod.selections)
        {
            if (sel.name == name && f < sel.faces.size() && sel.faces[f])
            {
                return true;
            }
        }
        return false;
    };
    std::vector<std::array<GR::Vec3, 3>> stockRoof;
    for (size_t f = 0; detailed && f < detailed->faces.size(); f++)
    {
        const auto& face = detailed->faces[f];
        if (Lower(face.texture) != "data\\t72_vez_top.pac" || !inSelection(*detailed, f, "otocvez") ||
            inSelection(*detailed, f, "otocvelitele") || inSelection(*detailed, f, "poklop_gunner") ||
            inSelection(*detailed, f, "poklop_commander"))
        {
            continue;
        }
        for (size_t k = 1; k + 1 < face.vertices.size(); k++)
        {
            std::array<GR::Vec3, 3> t;
            for (int c = 0; c < 3; c++)
            {
                const auto& p = detailed->points[face.vertices[c == 0 ? 0 : k + c - 1].point];
                t[c] = {p.x, p.y, p.z};
            }
            stockRoof.push_back(t);
        }
    }
    // the highest stock roof point over (x, z), or none
    auto roofAt = [&](float x, float z)
    {
        float top = -1e9f;
        for (const auto& t : stockRoof)
        {
            const float d = (t[1].x - t[0].x) * (t[2].z - t[0].z) - (t[2].x - t[0].x) * (t[1].z - t[0].z);
            if (std::abs(d) < 1e-9f)
            {
                continue;
            }
            const float u = ((x - t[0].x) * (t[2].z - t[0].z) - (t[2].x - t[0].x) * (z - t[0].z)) / d;
            const float v = ((t[1].x - t[0].x) * (z - t[0].z) - (x - t[0].x) * (t[1].z - t[0].z)) / d;
            if (u >= -0.01f && v >= -0.01f && u + v <= 1.01f)
            {
                top = std::max(top, t[0].y + u * (t[1].y - t[0].y) + v * (t[2].y - t[0].y));
            }
        }
        return top;
    };
    // Ghost Recon's shell with the stock roof: its upper vertices raised to the
    // stock roof where that is higher (Ghost Recon's roof is lower; the stock
    // hatches, cupola and interior are built to the stock one), at most 20 cm,
    // so the shell keeps its shape
    int raised = 0;
    for (size_t i = 0; i < placed.size(); i++)
    {
        if (rootOf(static_cast<int>(i)) != shell || placed[i].y < shellTop - 0.3f)
        {
            continue;
        }
        const float roof = roofAt(placed[i].x, placed[i].z);
        if (roof > placed[i].y)
        {
            placed[i].y = std::min(roof, placed[i].y + 0.2f);
            raised++;
        }
    }

    // The machine gun onto the stock cupola, where it stood on Ghost Recon's:
    // the same place relative to the cupola's centre and top
    GR::Vec3 mgShift{};
    {
        Part grCupola;
        for (const auto& [r, part] : parts)
        {
            if (roles[r] == Role::RoofFitting && part.Centre().x < base.x && part.tris > grCupola.tris)
            {
                grCupola = part;
            }
        }
        Part stockCupola;
        for (size_t f = 0; detailed && f < detailed->faces.size(); f++)
        {
            if (!inSelection(*detailed, f, "otocvelitele") ||
                Lower(detailed->faces[f].texture) != "data\\t72_vez_top.pac")
            {
                continue;
            }
            stockCupola.tris++;
            for (const auto& v : detailed->faces[f].vertices)
            {
                const auto& p = detailed->points[v.point];
                stockCupola.lo = {std::min(stockCupola.lo.x, p.x), std::min(stockCupola.lo.y, p.y),
                                  std::min(stockCupola.lo.z, p.z)};
                stockCupola.hi = {std::max(stockCupola.hi.x, p.x), std::max(stockCupola.hi.y, p.y),
                                  std::max(stockCupola.hi.z, p.z)};
            }
        }
        if (grCupola.tris > 0 && stockCupola.tris > 0)
        {
            const GR::Vec3 a = grCupola.Centre(), b = stockCupola.Centre();
            mgShift = {b.x - a.x, stockCupola.hi.y - grCupola.hi.y, b.z - a.z};
        }
    }

    // Ghost Recon's kept turret, placed, as the shell a point can be inside: a
    // point is inside when most rays from it (up and sideways; the shell is
    // open underneath, and its stowage boxes are not all closed) cross it an
    // odd number of times
    std::vector<std::array<GR::Vec3, 3>> shellTris;
    for (const auto& mesh : turret->meshes)
    {
        if (mesh.textureIndex < 0)
        {
            continue;
        }
        for (const auto& f : mesh.faces)
        {
            if (roleOf(f.position[0]) == Role::Keep)
            {
                shellTris.push_back({placed[f.position[0]], placed[f.position[1]], placed[f.position[2]]});
            }
        }
    }
    auto sub = [](const GR::Vec3& a, const GR::Vec3& b) { return GR::Vec3{a.x - b.x, a.y - b.y, a.z - b.z}; };
    auto cross = [](const GR::Vec3& a, const GR::Vec3& b)
    { return GR::Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    auto dot = [](const GR::Vec3& a, const GR::Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    auto enclosed = [&](float x, float y, float z)
    {
        // slightly skewed, so no ray runs along an edge
        const GR::Vec3 rays[] = {{0.013f, 1, 0.007f}, {1, 0.011f, 0.017f}, {-1, 0.019f, -0.013f},
                                 {0.009f, 0.023f, 1}, {-0.015f, 0.021f, -1}};
        const GR::Vec3 o{x, y, z};
        int odd = 0;
        for (const auto& dir : rays)
        {
            int crossings = 0;
            for (const auto& t : shellTris)
            {
                // Moller-Trumbore
                const GR::Vec3 e1 = sub(t[1], t[0]), e2 = sub(t[2], t[0]);
                const GR::Vec3 p = cross(dir, e2);
                const float det = dot(e1, p);
                if (std::abs(det) < 1e-12f)
                {
                    continue;
                }
                const GR::Vec3 s = sub(o, t[0]);
                const float u = dot(s, p) / det;
                const GR::Vec3 q = cross(s, e1);
                const float v = dot(dir, q) / det;
                crossings += u >= 0 && v >= 0 && u + v <= 1 && dot(e2, q) / det > 0;
            }
            odd += crossings % 2;
        }
        return odd >= 3;
    };
    // Ghost Recon's origin sits 0.1 m under its own deck
    const float deck = base.y + 0.1f * T72::Scale;

    const std::string texture = "gr\\v\\" + ShortStem(gr.textures.empty() ? "" : gr.textures[0].name) + ".paa";
    // The commander's NSV and the infrared searchlights, from the user's edited
    // outside view (<mod>\models\t72.blend: objects AAMG, MG_Mount, AmmoBox and
    // Round4.., empties IR_light_Commander and IR_light_turret). The gun stands
    // at the back of the cupola pointing back: turned half round on the cupola,
    // it points where the commander, out of his hatch behind it, looks (the
    // commander's turret aims its forward). Its own textures go to gr\v.
    struct NsvTri
    {
        MLOD::WriterLod::Point p[3];
        MLOD::WriterLod::Normal n[3];
        float u[3], v[3];
        std::string texture;
        bool elevates; // with the gun (not its mount)
        bool out;      // the turned-out one (half round, working), else the stowed one (as modelled)
    };
    std::vector<NsvTri> nsvTris;
    MLOD::WriterLod::Point nsvMuzzle{}, nsvPivot{}, irCommander{}, irGunner{};
    bool hasIrCommander = false, hasIrGunner = false;
    {
        const fs::path blend = GModelFolder.empty() ? fs::path() : GModelFolder / "t72.blend";
        MLOD::WriterLod::Point* cupola = memory ? pointOf(*memory, "osavelitele") : nullptr;
        if (!blend.empty() && fs::exists(blend) && cupola)
        {
            std::vector<std::pair<std::string, std::string>> images;
            const GR::Model parts = ReadBlend(blend, staging.parent_path() / "t72parts", images);
            std::map<int, std::string> textureOf;
            auto partTexture = [&](int index) -> std::string
            {
                if (textureOf.count(index))
                {
                    return textureOf[index];
                }
                std::string result;
                if (index >= 0 && static_cast<size_t>(index) < images.size())
                {
                    fs::path path = images[index].second;
                    if (path.empty() || !fs::exists(path))
                    {
                        path = GModelFolder / fs::path(images[index].second).filename();
                    }
                    const std::string stem = Lower(fs::path(images[index].second).stem().string());
                    const Poseidon::Image img = fs::exists(path) ? Poseidon::Image::FromFile(path.string()).ToRGBA()
                                                                 : Poseidon::Image();
                    if (img.valid())
                    {
                        fs::create_directories(staging / "v");
                        Poseidon::PAAEncoder::WritePAA((staging / "v" / ("t72_" + stem + ".paa")).string(), img,
                                                       Poseidon::PixelFormat::DXT1);
                        result = std::string(R"(gr\v\t72_)") + stem + ".paa";
                    }
                    else
                    {
                        std::cerr << "  warning: T-72 NSV texture " << path.string() << " not found" << std::endl;
                    }
                }
                textureOf[index] = result;
                return result;
            };
            const float cx = cupola->x, cz = cupola->z;
            auto turn = [&](const GR::Vec3& b) // Blender's (x, y, z) -> the file's (x, z, y), half round
            { return MLOD::WriterLod::Point{2 * cx - b.x, b.z, 2 * cz - b.y, 0}; };
            float muzzleZ = 1e9f;
            float mountLo[3] = {1e9f, 1e9f, 1e9f}, mountHi[3] = {-1e9f, -1e9f, -1e9f};
            for (const auto& object : parts.objects)
            {
                std::string name = Lower(object.name);
                if (const size_t dot = name.rfind('.'); dot != std::string::npos && dot + 4 == name.size())
                {
                    name.resize(dot);
                }
                const bool gun = name == "aamg", mount = name == "mg_mount";
                if (!gun && !mount && name != "ammobox" && name.rfind("round", 0) != 0)
                {
                    continue;
                }
                for (const auto& p : object.positions)
                {
                    const MLOD::WriterLod::Point e = turn(p);
                    if (gun)
                    {
                        muzzleZ = std::min(muzzleZ, e.z);
                    }
                    if (mount)
                    {
                        const float c[3] = {e.x, e.y, e.z};
                        for (int k = 0; k < 3; k++)
                        {
                            mountLo[k] = std::min(mountLo[k], c[k]);
                            mountHi[k] = std::max(mountHi[k], c[k]);
                        }
                    }
                }
                for (const auto& mesh : object.meshes)
                {
                    const std::string texture = partTexture(mesh.textureIndex);
                    if (texture.empty())
                    {
                        continue;
                    }
                    for (const auto& f : mesh.faces)
                    {
                        // twice: stowed as modelled (pointing back, the
                        // commander's sights forward, turned in) and turned
                        // half round for the commander out at it
                        for (const bool out : {false, true})
                        {
                            NsvTri tri;
                            tri.texture = texture;
                            tri.elevates = !mount && out;
                            tri.out = out;
                            for (int c = 0; c < 3; c++)
                            {
                                const GR::Vec3& b = object.positions[f.position[c]];
                                tri.p[c] = out ? turn(b) : MLOD::WriterLod::Point{b.x, b.z, b.y, 0};
                                const GR::Vec3& n = mesh.normals[f.corner[c]];
                                tri.n[c] = out ? MLOD::WriterLod::Normal{-n.x, n.z, -n.y} : MLOD::WriterLod::Normal{n.x, n.z, n.y};
                                tri.u[c] = mesh.uvs[f.corner[c]].x;
                                tri.v[c] = mesh.uvs[f.corner[c]].y;
                            }
                            nsvTris.push_back(tri);
                        }
                    }
                }
            }
            if (!nsvTris.empty() && muzzleZ < 1e8f && mountLo[0] < 1e8f)
            {
                // the muzzle: the middle of the gun's front end; the pivot: the
                // top of its mount
                float sx = 0, sy = 0;
                int n = 0;
                for (const auto& tri : nsvTris)
                {
                    for (const auto& p : tri.p)
                    {
                        if (tri.elevates && p.z < muzzleZ + 0.02f)
                        {
                            sx += p.x, sy += p.y, n++;
                        }
                    }
                }
                nsvMuzzle = {sx / std::max(n, 1), sy / std::max(n, 1), muzzleZ, 0};
                nsvPivot = {(mountLo[0] + mountHi[0]) / 2, mountHi[1], (mountLo[2] + mountHi[2]) / 2, 0};
            }
            else
            {
                nsvTris.clear();
            }
            for (const auto& point : parts.points)
            {
                const std::string name = Lower(point.name);
                const MLOD::WriterLod::Point e{point.position.x, point.position.z, point.position.y, 0};
                if (name == "ir_light_commander")
                {
                    irCommander = e, hasIrCommander = true;
                }
                else if (name == "ir_light_turret")
                {
                    irGunner = e, hasIrGunner = true;
                }
            }
            std::cout << "  T-72: the commander's NSV (" << nsvTris.size() << " triangles)"
                      << (hasIrCommander ? ", the commander's IR light" : "")
                      << (hasIrGunner ? ", the gunner's IR light" : "") << std::endl;
        }
    }

    int replaced = 0, keptInside = 0, keptRoof = 0;
    for (auto& lod : lods)
    {
        if (lod.resolution >= 900)
        {
            continue; // inside views, geometries, memory...
        }
        auto find = [&](const char* name) -> MLOD::WriterSelection*
        {
            for (auto& sel : lod.selections)
            {
                if (sel.name == name)
                {
                    return &sel;
                }
            }
            lod.selections.push_back({name, std::vector<float>(lod.points.size(), 0.0f),
                                      std::vector<bool>(lod.faces.size(), false)});
            return &lod.selections.back();
        };
        // The stock turret and gun out, but for the crew (proxies), the flash,
        // the roof's fittings and the interior.
        // Roof fittings: the commander's cupola (it turns: otocvelitele) with its
        // searchlight and hatch, the gunner's hatch, and what stands on the roof
        // (the gunner's sight head, periscopes: t55_infra, t55_sum, t72_hlaven_s
        // above the roof).
        std::vector<bool> drop(lod.faces.size(), false);
        for (const char* name : {"otocvez", "otochlaven"})
        {
            const MLOD::WriterSelection* sel = find(name);
            for (size_t f = 0; f < sel->faces.size(); f++)
            {
                drop[f] = drop[f] || (sel->faces[f] && !T72::Inside(lod.faces[f].texture));
            }
        }
        std::vector<bool> roofFitting(lod.faces.size(), false);
        GR::Vec3 fitLo{1e9f, 1e9f, 1e9f}, fitHi{-1e9f, -1e9f, -1e9f};
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            if (!inSelection(lod, f, "otocvez") || inSelection(lod, f, "otochlaven") || T72::Inside(lod.faces[f].texture))
            {
                continue;
            }
            bool fitting = inSelection(lod, f, "otocvelitele") || inSelection(lod, f, "poklop_gunner") ||
                           inSelection(lod, f, "poklop_commander");
            const std::string t = Lower(lod.faces[f].texture);
            if (!fitting && (t == "data\\t55_infra.pac" || t == "data\\t55_sum.pac" || t == "data\\t72_hlaven_s.pac"))
            {
                fitting = true;
                for (const auto& v : lod.faces[f].vertices)
                {
                    const auto& p = lod.points[v.point];
                    const float roof = roofAt(p.x, p.z);
                    fitting = fitting && roof > -1e8f && p.y >= roof - 0.03f;
                }
            }
            if (fitting)
            {
                roofFitting[f] = true;
                drop[f] = false;
                keptRoof++;
                for (const auto& v : lod.faces[f].vertices)
                {
                    const auto& p = lod.points[v.point];
                    fitLo = {std::min(fitLo.x, p.x), std::min(fitLo.y, p.y), std::min(fitLo.z, p.z)};
                    fitHi = {std::max(fitHi.x, p.x), std::max(fitHi.y, p.y), std::max(fitHi.z, p.z)};
                }
            }
        }
        // the interior stays where Ghost Recon's turret or the stock cupola and
        // hatches cover it, or below the deck (inside the hull)
        auto covered = [&](const MLOD::WriterLod::Point& p)
        {
            const bool underFittings = p.x > fitLo.x - 0.02f && p.x < fitHi.x + 0.02f && p.z > fitLo.z - 0.02f &&
                                       p.z < fitHi.z + 0.02f && p.y < fitHi.y + 0.02f;
            return p.y <= deck || enclosed(p.x, p.y, p.z) || underFittings;
        };
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            if (drop[f] || roofFitting[f] || !T72::Inside(lod.faces[f].texture))
            {
                continue;
            }
            for (const auto& v : lod.faces[f].vertices)
            {
                drop[f] = drop[f] || !covered(lod.points[v.point]);
            }
        }
        for (const auto& sel : lod.selections)
        {
            if (sel.name == "zasleh" || sel.name.rfind("proxy:", 0) == 0)
            {
                for (size_t f = 0; f < sel.faces.size(); f++)
                {
                    drop[f] = drop[f] && !sel.faces[f];
                }
            }
        }
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            keptInside += !drop[f] && T72::Inside(lod.faces[f].texture);
        }
        std::vector<MLOD::WriterFace> faces;
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            if (!drop[f])
            {
                faces.push_back(std::move(lod.faces[f]));
            }
        }
        lod.faces = std::move(faces);
        for (auto& sel : lod.selections)
        {
            std::vector<bool> kept;
            for (size_t f = 0; f < sel.faces.size(); f++)
            {
                if (!drop[f])
                {
                    kept.push_back(sel.faces[f]);
                }
            }
            sel.faces = std::move(kept);
        }

        // Ghost Recon's: the turret (its roof fittings left out, its machine gun
        // on the stock cupola, turning with it), and the gun in the gun's
        // selection too
        struct Piece
        {
            const GR::GeometryObject* object;
            Role role;
        };
        for (const Piece& piece : {Piece{turret, Role::Keep}, Piece{turret, Role::MachineGun}, Piece{gun, Role::Keep}})
        {
            if (piece.role == Role::MachineGun && !nsvTris.empty())
            {
                continue; // (the user's NSV in its place)
            }
            const bool isGun = piece.object == gun;
            const size_t pointStart = lod.points.size();
            const size_t faceStart = lod.faces.size();
            for (size_t i = 0; i < piece.object->positions.size(); i++)
            {
                GR::Vec3 v = isGun ? place(add(T72::GunPivot, piece.object->positions[i])) : placed[i];
                if (piece.role == Role::MachineGun)
                {
                    v = add(v, mgShift);
                }
                lod.points.push_back({v.x, v.y, v.z, 0});
            }
            for (const auto& mesh : piece.object->meshes)
            {
                if (mesh.textureIndex < 0)
                {
                    continue; // untextured: Ghost Recon's own shadow and collision shapes
                }
                const size_t normalStart = lod.normals.size();
                for (const auto& n : mesh.normals)
                {
                    const GR::Vec3 e = T72::ToFile(n);
                    lod.normals.push_back({e.x, e.y, e.z});
                }
                for (const auto& f : mesh.faces)
                {
                    if (!isGun && roleOf(f.position[0]) != piece.role)
                    {
                        continue;
                    }
                    MLOD::WriterFace face;
                    face.texture = texture;
                    for (int c : {0, 1, 2})
                    {
                        MLOD::WriterVertex v;
                        v.point = static_cast<int>(pointStart + f.position[c]);
                        v.normal = static_cast<int>(normalStart + f.corner[c]);
                        v.u = mesh.uvs[f.corner[c]].x;
                        v.v = mesh.uvs[f.corner[c]].y;
                        face.vertices.push_back(v);
                    }
                    lod.faces.push_back(std::move(face));
                }
            }
            for (auto& sel : lod.selections)
            {
                sel.pointWeights.resize(lod.points.size(), 0.0f);
                sel.faces.resize(lod.faces.size(), false);
            }
            std::vector<const char*> selections = {"otocvez"};
            if (isGun)
            {
                selections.push_back("otochlaven");
            }
            if (piece.role == Role::MachineGun)
            {
                selections.push_back("otocvelitele");
            }
            for (const char* name : selections)
            {
                MLOD::WriterSelection* sel = find(name);
                for (size_t f = faceStart; f < lod.faces.size(); f++)
                {
                    sel->faces[f] = true;
                    for (const auto& v : lod.faces[f].vertices)
                    {
                        sel->pointWeights[v.point] = 1;
                    }
                }
            }
        }
        replaced++;
    }

    // The texture, in the stock T-72's green: each texel keeps its brightness
    // against the texture's mean (Ghost Recon's panel lines, rivets and wear) on
    // the colour of the stock turret at the height it is drawn at (found by
    // drawing the turret's and the gun's faces into the texture), darker and
    // bluer low down as the stock turret and hull are.
    {
        const fs::path rsbPath = FindTexture(pob, FindInstallRoot(pob), gr.textures.empty() ? "" : gr.textures[0].name);
        GR::RsbImage rsb = rsbPath.empty() ? GR::RsbImage{} : GR::ReadRsb(ReadFile(rsbPath));
        if (rsb.rgba.empty())
        {
            std::cerr << "  warning: no T-72 texture, the turret is left untextured" << std::endl;
        }
        else
        {
            const int w = rsb.width, h = rsb.height;
            std::vector<float> heightSum(static_cast<size_t>(w) * h, 0), heightCount(static_cast<size_t>(w) * h, 0);
            const float top = roofAt(base.x, base.z) > -1e8f ? roofAt(base.x, base.z) : shellTop;
            auto level = [&](float y) { return std::clamp((y - deck) / (top - deck), 0.0f, 1.0f); };
            for (const GR::GeometryObject* object : {turret, gun})
            {
                for (const auto& mesh : object->meshes)
                {
                    if (mesh.textureIndex < 0)
                    {
                        continue;
                    }
                    for (const auto& f : mesh.faces)
                    {
                        float px[3], py[3], ph[3];
                        for (int c = 0; c < 3; c++)
                        {
                            const GR::Vec3 p = object == gun ? place(add(T72::GunPivot, object->positions[f.position[c]]))
                                                             : placed[f.position[c]];
                            px[c] = mesh.uvs[f.corner[c]].x * w;
                            py[c] = mesh.uvs[f.corner[c]].y * h;
                            ph[c] = level(p.y);
                        }
                        const int x0 = static_cast<int>(std::floor(std::min({px[0], px[1], px[2]})));
                        const int x1 = static_cast<int>(std::ceil(std::max({px[0], px[1], px[2]})));
                        const int y0 = static_cast<int>(std::floor(std::min({py[0], py[1], py[2]})));
                        const int y1 = static_cast<int>(std::ceil(std::max({py[0], py[1], py[2]})));
                        const float d = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
                        if (std::abs(d) < 1e-6f || x1 - x0 > 4 * w || y1 - y0 > 4 * h)
                        {
                            continue;
                        }
                        for (int y = y0; y <= y1; y++)
                        {
                            for (int x = x0; x <= x1; x++)
                            {
                                const float cx = x + 0.5f, cy = y + 0.5f;
                                const float u = ((cx - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (cy - py[0])) / d;
                                const float v = ((px[1] - px[0]) * (cy - py[0]) - (cx - px[0]) * (py[1] - py[0])) / d;
                                if (u < -0.02f || v < -0.02f || u + v > 1.02f)
                                {
                                    continue;
                                }
                                const size_t i = static_cast<size_t>(((y % h) + h) % h) * w + ((x % w) + w) % w;
                                heightSum[i] += ph[0] + u * (ph[1] - ph[0]) + v * (ph[2] - ph[0]);
                                heightCount[i] += 1;
                            }
                        }
                    }
                }
            }
            double mean = 0;
            for (size_t i = 0; i < heightSum.size(); i++)
            {
                const uint8_t* p = &rsb.rgba[i * 4];
                mean += 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
            }
            mean /= static_cast<double>(heightSum.size());
            // the stock turret's mottling (the light and dark patches of its
            // photographed paint): the brightness of the stock turret side's
            // painted band, laid over the texture
            std::vector<float> mottle;
            int mw = 0, mh = 0;
            {
                const fs::path dir = staging.parent_path() / "t72tex";
                fs::create_directories(dir);
                PboCommand::Extract((cwaDir / "DTA" / "Data.pbo").string(), dir.string(), "t72_vez_side.pac");
                const Poseidon::DecodedImage side = Poseidon::DecodePAAFile((dir / "t72_vez_side.pac").string());
                if (side.valid())
                {
                    const int r0 = side.height / 8, r1 = side.height * 7 / 8; // the band, without the background
                    mw = side.width, mh = r1 - r0;
                    double sum = 0;
                    for (int y = r0; y < r1; y++)
                    {
                        for (int x = 0; x < mw; x++)
                        {
                            const uint8_t* q = &side.rgba[(static_cast<size_t>(y) * side.width + x) * 4];
                            mottle.push_back(0.299f * q[0] + 0.587f * q[1] + 0.114f * q[2]);
                            sum += mottle.back();
                        }
                    }
                    const float m = static_cast<float>(sum / mottle.size());
                    for (auto& v : mottle)
                    {
                        v = std::pow(std::clamp(v / m, 0.4f, 1.8f), 0.8f);
                    }
                }
            }
            for (size_t i = 0; i < heightSum.size(); i++)
            {
                uint8_t* p = &rsb.rgba[i * 4];
                const float at = heightCount[i] > 0 ? heightSum[i] / heightCount[i] : 0.5f;
                float shade[3];
                T72::Shade(at, shade);
                const float lum = 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2];
                float ratio = std::clamp(static_cast<float>(lum / mean), 0.25f, 2.2f);
                if (!mottle.empty())
                {
                    const int x = static_cast<int>(i % w) % mw, y = static_cast<int>(i / w) % mh;
                    ratio *= mottle[static_cast<size_t>(y) * mw + x];
                }
                for (int k = 0; k < 3; k++)
                {
                    p[k] = static_cast<uint8_t>(std::clamp(shade[k] * ratio, 0.0f, 255.0f));
                }
            }
            fs::create_directories(staging / "v");
            const fs::path dst = staging / "v" / (ShortStem(gr.textures[0].name) + ".paa");
            auto img = Poseidon::Image::FromRGBA(w, h, rsb.rgba);
            if (!Poseidon::PAAEncoder::WritePAA(dst.string(), img, Poseidon::PixelFormat::DXT1))
            {
                throw std::runtime_error("cannot write " + dst.string());
            }
        }
    }
    // the outside view edited in Blender (the OBJ imported, <mod>\models\t72.blend)
    const fs::path editedBlend = GModelFolder.empty() ? fs::path() : GModelFolder / "t72.blend";
    MLOD::WriterLod exported = lods.front();
    const auto unedited = MLOD::WriteMlod(lods); // (the export for editing is always the original)
    if (!editedBlend.empty() && fs::exists(editedBlend))
    {
        std::map<std::string, MLOD::WriterLod::Point> sights;
        ApplyEditedLod(lods.front(), editedBlend, staging.parent_path() / "t72blend", &sights);
        // the sights modelled in it: memory points where they are struck
        // (Transport::HitSights), turning with the turret (and the cupola)
        for (const auto& [name, at] : sights)
        {
            if (!memory)
            {
                break;
            }
            const size_t index = memory->points.size();
            memory->points.push_back(at);
            for (auto& sel : memory->selections)
            {
                sel.pointWeights.resize(index + 1, 0.0f);
                if (sel.name == "otocvez" || (name == "commandersight" && sel.name == "otocvelitele"))
                {
                    sel.pointWeights[index] = 1;
                }
            }
            MLOD::WriterSelection point;
            point.name = name;
            point.pointWeights.assign(index + 1, 0.0f);
            point.pointWeights[index] = 1;
            point.faces.assign(memory->faces.size(), false);
            memory->selections.push_back(point);
        }
    }
    // the NSV in every outside view (on the turret, turning with the cupola, the
    // gun but not its mount elevating with the commander's turret's gun)
    for (auto& lod : lods)
    {
        if (nsvTris.empty() || lod.resolution >= 900)
        {
            continue;
        }
        auto sel = [&](const char* name) -> MLOD::WriterSelection&
        {
            for (auto& s : lod.selections)
            {
                if (s.name == name)
                {
                    return s;
                }
            }
            lod.selections.push_back({name, std::vector<float>(lod.points.size(), 0.0f),
                                      std::vector<bool>(lod.faces.size(), false)});
            return lod.selections.back();
        };
        sel("otocvez"), sel("otocvelitele"), sel("otochlavenvelitele"), sel("nsv_in"), sel("nsv_out");
        // The cupola as it is with the commander out at the NSV: turned half
        // round, so its hatch stands open at his back and the gun is in front
        // of him (a T-72's: the commander's sights look the other way from
        // the gun). Every face of the cupola but the crew's proxies copied
        // turned round ("cupola_out"; the hatch's in poklop_commander_out, on
        // its own axis), the cupola as modelled "cupola_in": the engine shows
        // the one for the commander's hatch.
        if (const MLOD::WriterLod::Point* axisPoint = memory ? pointOf(*memory, "osavelitele") : nullptr)
        {
            const float cx = axisPoint->x, cz = axisPoint->z;
            sel("cupola_in"), sel("cupola_out"), sel("poklop_commander"), sel("poklop_commander_out");
            auto indexOf = [&](const char* name)
            {
                for (size_t k = 0; k < lod.selections.size(); k++)
                {
                    if (lod.selections[k].name == name)
                    {
                        return static_cast<int>(k);
                    }
                }
                return -1;
            };
            const int cupola = indexOf("otocvelitele"), hatch = indexOf("poklop_commander"),
                      hatchOut = indexOf("poklop_commander_out"), cupIn = indexOf("cupola_in"),
                      cupOut = indexOf("cupola_out");
            const size_t faceCount = lod.faces.size();
            std::vector<bool> proxy(faceCount, false);
            for (const auto& s : lod.selections)
            {
                if (s.name.rfind("proxy:", 0) == 0)
                {
                    for (size_t f = 0; f < faceCount && f < s.faces.size(); f++)
                    {
                        proxy[f] = proxy[f] || s.faces[f];
                    }
                }
            }
            std::map<int, int> copied;
            int faces = 0;
            for (size_t f = 0; f < faceCount; f++)
            {
                // (nor an untextured face: a proxy's triangle hidden in the stock
                // model, shown when cupola_out is, a grey triangle over the cupola)
                if (!lod.selections[cupola].faces[f] || proxy[f] || lod.faces[f].texture.empty())
                {
                    continue;
                }
                MLOD::WriterFace face = lod.faces[f];
                for (auto& v : face.vertices)
                {
                    auto it = copied.find(v.point);
                    if (it == copied.end())
                    {
                        MLOD::WriterLod::Point p = lod.points[v.point];
                        p.x = 2 * cx - p.x;
                        p.z = 2 * cz - p.z;
                        const int np = static_cast<int>(lod.points.size());
                        lod.points.push_back(p);
                        for (size_t k = 0; k < lod.selections.size(); k++)
                        {
                            auto& weights = lod.selections[k].pointWeights;
                            weights.resize(lod.points.size(), 0.0f);
                            const int s = static_cast<int>(k);
                            const float w = weights[v.point];
                            weights[np] = s == hatch || s == cupIn ? 0.0f
                                          : s == hatchOut          ? lod.selections[hatch].pointWeights[v.point]
                                          : s == cupOut            ? 1.0f
                                                                   : w;
                        }
                        lod.selections[cupIn].pointWeights[v.point] = 1;
                        it = copied.emplace(v.point, np).first;
                    }
                    v.point = it->second;
                    MLOD::WriterLod::Normal n = lod.normals[v.normal];
                    n.x = -n.x;
                    n.z = -n.z;
                    v.normal = static_cast<int>(lod.normals.size());
                    lod.normals.push_back(n);
                }
                lod.faces.push_back(face);
                for (size_t k = 0; k < lod.selections.size(); k++)
                {
                    auto& sf = lod.selections[k].faces;
                    sf.resize(lod.faces.size(), false);
                    const int s = static_cast<int>(k);
                    sf.back() = s == hatch || s == cupIn ? false
                                : s == hatchOut          ? static_cast<bool>(lod.selections[hatch].faces[f])
                                : s == cupOut            ? true
                                                         : static_cast<bool>(sf[f]);
                }
                lod.selections[cupIn].faces[f] = true;
                faces++;
            }
            for (auto& s : lod.selections)
            {
                s.pointWeights.resize(lod.points.size(), 0.0f);
                s.faces.resize(lod.faces.size(), false);
            }
            if (lod.resolution < 0.6f)
            {
                std::cout << "  T-72: the cupola turned round for the commander out (" << faces << " faces)" << std::endl;
            }
        }
        for (const auto& tri : nsvTris)
        {
            MLOD::WriterFace face;
            face.texture = tri.texture;
            for (int c = 0; c < 3; c++)
            {
                MLOD::WriterVertex v;
                v.point = static_cast<int>(lod.points.size());
                v.normal = static_cast<int>(lod.normals.size());
                v.u = tri.u[c];
                v.v = tri.v[c];
                lod.points.push_back(tri.p[c]);
                lod.normals.push_back(tri.n[c]);
                face.vertices.push_back(v);
            }
            lod.faces.push_back(face);
            for (auto& s : lod.selections)
            {
                const bool in = s.name == "otocvez" || s.name == "otocvelitele" ||
                                (tri.elevates && s.name == "otochlavenvelitele") ||
                                s.name == (tri.out ? "nsv_out" : "nsv_in");
                s.pointWeights.resize(lod.points.size(), 0.0f);
                s.faces.resize(lod.faces.size(), false);
                if (in)
                {
                    s.faces.back() = true;
                    for (size_t k = lod.points.size() - 3; k < lod.points.size(); k++)
                    {
                        s.pointWeights[k] = 1;
                    }
                }
            }
        }
    }
    // the memory points: the NSV's muzzle and bore ("usti nsv", "konec nsv"),
    // the commander's gun's elevation on its mount ("osahlavnevelitele"), the
    // searchlights ("ir commander", "ir gunner")
    if (memory)
    {
        auto addPoint = [&](const char* name, const MLOD::WriterLod::Point& at, std::initializer_list<const char*> with)
        {
            const size_t index = memory->points.size();
            memory->points.push_back(at);
            for (auto& s : memory->selections)
            {
                s.pointWeights.resize(index + 1, 0.0f);
                for (const char* w : with)
                {
                    if (s.name == w)
                    {
                        s.pointWeights[index] = 1;
                    }
                }
            }
            MLOD::WriterSelection point;
            point.name = name;
            point.pointWeights.assign(index + 1, 0.0f);
            point.pointWeights[index] = 1;
            point.faces.assign(memory->faces.size(), false);
            memory->selections.push_back(point);
        };
        if (!nsvTris.empty())
        {
            addPoint("usti nsv", nsvMuzzle, {"otocvez", "otocvelitele", "otochlavenvelitele"});
            addPoint("konec nsv", {nsvMuzzle.x, nsvMuzzle.y, nsvMuzzle.z + 0.8f, 0},
                     {"otocvez", "otocvelitele", "otochlavenvelitele"});
            if (MLOD::WriterLod::Point* axis = pointOf(*memory, "osahlavnevelitele"))
            {
                *axis = nsvPivot;
            }
        }
        // the turned-round cupola's hatch axis: the hatch's, turned round
        if (const MLOD::WriterLod::Point* axisPoint = !nsvTris.empty() ? pointOf(*memory, "osavelitele") : nullptr)
        {
            const float cx = axisPoint->x, cz = axisPoint->z;
            std::vector<MLOD::WriterLod::Point> hinge;
            for (const auto& s : memory->selections)
            {
                if (s.name == "osa_poklop_commander")
                {
                    for (size_t p = 0; p < s.pointWeights.size(); p++)
                    {
                        if (s.pointWeights[p] > 0)
                        {
                            hinge.push_back(memory->points[p]);
                        }
                    }
                }
            }
            MLOD::WriterSelection axis;
            axis.name = "osa_poklop_commander_out";
            for (const auto& h : hinge)
            {
                memory->points.push_back({2 * cx - h.x, h.y, 2 * cz - h.z, 0});
            }
            for (auto& s : memory->selections)
            {
                s.pointWeights.resize(memory->points.size(), 0.0f);
            }
            axis.pointWeights.assign(memory->points.size(), 0.0f);
            for (size_t k = 0; k < hinge.size(); k++)
            {
                axis.pointWeights[memory->points.size() - hinge.size() + k] = 1;
            }
            axis.faces.assign(memory->faces.size(), false);
            memory->selections.push_back(axis);
        }
        if (hasIrCommander)
        {
            addPoint("ir commander", irCommander, {"otocvez", "otocvelitele", "otochlavenvelitele"});
        }
        if (hasIrGunner)
        {
            addPoint("ir gunner", irGunner, {"otocvez", "otochlaven"});
        }
    }
    auto bytes = MLOD::WriteMlod(lods);
    if (!GModelFolder.empty())
    {
        // for editing, like the weapons: <mod>\models\default\t72.p3d (every
        // LOD), its outside view as OBJ with PNG textures; an edited
        // <mod>\models\t72.p3d goes into the mod instead
        fs::create_directories(GModelFolder / "default" / "obj");
        std::ofstream(GModelFolder / "default" / "t72.p3d", std::ios::binary)
            .write(reinterpret_cast<const char*>(unedited.data()), static_cast<std::streamsize>(unedited.size()));
        const fs::path stockTextures = staging.parent_path() / "t72tex";
        PboCommand::Extract((cwaDir / "DTA" / "Data.pbo").string(), stockTextures.string(), "t72");
        WriteMlodObj(exported, GModelFolder / "default" / "obj" / "t72.obj",
                     [&](const std::string& texture) -> fs::path
                     {
                         const std::string lower = Lower(texture);
                         if (lower.rfind("data\\", 0) == 0)
                         {
                             return stockTextures / texture.substr(5);
                         }
                         if (lower.rfind("gr\\", 0) == 0)
                         {
                             return staging / texture.substr(3);
                         }
                         return {};
                     });
        const fs::path edited = GModelFolder / "t72.p3d";
        if (fs::exists(edited))
        {
            bytes = ReadFile(edited);
            std::cout << "  model t72: using " << edited.string() << std::endl;
        }
    }
    std::ofstream(stock, std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::cout << "T-72: Ghost Recon's turret and gun in " << replaced << " of " << lods.size()
              << " LODs, its roof raised to the stock roof (" << raised << " vertices), " << keptRoof
              << " stock cupola, hatch and sight faces and " << keptInside << " stock interior faces kept" << std::endl;
}

// The Mi-8 (data3d\gr_mi8.p3d, GR_Mi8): the stock Mi-17 (Hip) with the user's
// door NSV from <mod>\models\mi8_hip.blend, a Mi-17 imported with its LODs
// (re-centred: the first LOD's box about the origin; Blender's (x, y, z) the
// file's (x, z, y)) and the objects NSV (its origin the swivel point),
// GunMount, AmmoBox and Round<N>. The gun, its box and its belt turn
// ("otocnsv") and elevate ("otochlavennsv") about the NSV's origin, together,
// as they hang off the gun; the mount stays. The box ("ammobox") and the
// belt's rounds ("round<N>") are hidden as on the other NSVs
// (Helicopter::Animate). The gunner (the copilot's seat, as the stock Mi-17's
// gunner has it) stands at the gun facing out, turning with it. Memory points:
// the swivel ("osa_nsv", "osa_hlaven_nsv"), the muzzle and breech ("usti
// nsv", "konec nsv"). Its textures go to gr\v. False when there is no blend.
namespace Mi8
{
const char* DumpScript = R"PY(
import bpy, sys
out = sys.argv[sys.argv.index("--") + 1]
lines = []
textures = {}
def texture(mat):
    if mat and mat.use_nodes:
        for n in mat.node_tree.nodes:
            if n.type == 'TEX_IMAGE' and n.image:
                path = bpy.path.abspath(n.image.filepath) if n.image.filepath else ""
                key = (n.image.name, path)
                if key not in textures:
                    textures[key] = len(textures)
                    lines.append("T %d %s|%s" % (textures[key], n.image.name.rsplit(".", 1)[0], path))
                return textures[key]
    return -1
dg = bpy.context.evaluated_depsgraph_get()
for ob in bpy.data.objects:
    if ob.type != 'MESH':
        continue
    m = ob.matrix_world
    name = ob.name
    if name.startswith("mi17_hip_LOD0"):
        vs = [m @ v.co for v in ob.data.vertices]
        lines.append("B %r %r %r %r %r %r" % tuple([min(v[i] for v in vs) for i in range(3)] + [max(v[i] for v in vs) for i in range(3)]))
        # (its faces: each one's texture and middle, for what the user took off)
        for p in ob.data.polygons:
            mat = ob.material_slots[p.material_index].material if p.material_index < len(ob.material_slots) else None
            tex = ""
            if mat and mat.use_nodes:
                for n in mat.node_tree.nodes:
                    if n.type == 'TEX_IMAGE' and n.image:
                        tex = n.image.name.lower().split(".")[0]
                        break
            # (each corner: a stock face stays if all of its corners are here, with
            # its texture, however the faces were split)
            for i in p.vertices:
                c = m @ ob.data.vertices[i].co
                lines.append("C %s %r %r %r" % (tex or "-", c.x, c.y, c.z))
        continue
    low = name.lower().split(".")[0]
    if not (low in ("nsv", "gunmount", "ammobox") or low.startswith("round")):
        continue
    ev = ob.evaluated_get(dg)
    me = ev.to_mesh()
    me.calc_loop_triangles()
    nm = m.to_3x3().inverted().transposed()
    lines.append("O %s" % low)
    lines.append("P %r %r %r" % tuple(m.translation))
    for v in me.vertices:
        p = m @ v.co
        lines.append("V %r %r %r" % (p.x, p.y, p.z))
    flash = ob.vertex_groups.get("zasleh")
    if flash:
        for v in me.vertices:
            if any(g.group == flash.index and g.weight > 0 for g in v.groups):
                lines.append("Z %d" % v.index)
    uv = me.uv_layers.active.data if me.uv_layers.active else None
    texs = [texture(s.material) for s in ev.material_slots]
    flip = m.determinant() < 0
    for t in me.loop_triangles:
        loops = list(t.loops)
        if flip:
            loops = [loops[0], loops[2], loops[1]]
        parts = [texs[t.material_index] if t.material_index < len(texs) else -1]
        for l in loops:
            u, v = uv[l].uv if uv else (0.0, 0.0)
            n = (nm @ me.corner_normals[l].vector).normalized()
            parts += [me.loops[l].vertex_index, u, v, n.x, n.y, n.z]
        lines.append("F " + " ".join(repr(x) for x in parts))
    ev.to_mesh_clear()
with open(out, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
)PY";

struct Part
{
    std::string name;
    float origin[3] = {0, 0, 0};
    std::vector<std::array<float, 3>> positions;
    std::set<int> flash;
    struct Corner
    {
        int position;
        float u, v, n[3];
    };
    struct Tri
    {
        int texture;
        Corner c[3];
    };
    std::vector<Tri> tris;
};
} // namespace Mi8

// The TOW's and the Shturm's missile with its two side nozzles (data3d\tow2.p3d,
// from the stock "TOW" missile the Hellfire also flies): the plume out of its
// tail (its rocketflame faces) taken off, two shorter ones from its sides at
// mid-body, canted TowJetCant out. Their smoke (AmmoType exhausts[]) from there
// too, in the engine's frame (the stock model is turned round as it loads: x
// and z the other way): GTowJets, the config's line. True if made.
constexpr float TowJetCant = 20.0f; // degrees
std::string GTowJets;
bool BuildTowJets(const fs::path& data3d)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    const fs::path stock = data3d / "tow.p3d";
    if (!fs::exists(stock))
    {
        return false;
    }
    std::vector<MLOD::WriterLod> lods = MLOD::OdolToMlod(stock.string());
    if (lods.empty())
    {
        return false;
    }
    auto isFlame = [](const MLOD::WriterFace& f) { return Lower(f.texture).find("rocketflame") != std::string::npos; };
    float body[2][3] = {{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
    float jetPos[2][3] = {}, jetDir[2][3] = {};
    for (auto& lod : lods)
    {
        if (lod.resolution >= 900)
        {
            continue;
        }
        // the body's extent and the plume's root (its nearest end)
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        float flameLo = 1e9f, flameHi = -1e9f;
        for (const auto& f : lod.faces)
        {
            for (const auto& v : f.vertices)
            {
                const auto& p = lod.points[v.point];
                if (isFlame(f))
                {
                    flameLo = std::min(flameLo, p.z), flameHi = std::max(flameHi, p.z);
                    continue;
                }
                const float c[3] = {p.x, p.y, p.z};
                for (int k = 0; k < 3; k++)
                {
                    lo[k] = std::min(lo[k], c[k]), hi[k] = std::max(hi[k], c[k]);
                }
            }
        }
        if (flameHi < flameLo || hi[0] < lo[0])
        {
            continue;
        }
        // (the plume goes out of the end of the body it is at)
        const float aft = std::fabs(flameLo - hi[2]) < std::fabs(flameHi - lo[2]) ? 1.0f : -1.0f;
        const float tail = aft > 0 ? hi[2] : lo[2];
        const float cx = (lo[0] + hi[0]) / 2, cy = (lo[1] + hi[1]) / 2, mid = (lo[2] + hi[2]) / 2;
        const float radius = std::min(hi[0] - lo[0], hi[1] - lo[1]) * 0.25f + 0.02f;
        std::vector<MLOD::WriterFace> kept, flames;
        for (const auto& f : lod.faces)
        {
            (isFlame(f) ? flames : kept).push_back(f);
        }
        const float c = std::cos(TowJetCant * 3.14159265f / 180), s = std::sin(TowJetCant * 3.14159265f / 180);
        std::vector<MLOD::WriterFace> jets;
        for (const float side : {-1.0f, 1.0f})
        {
            for (MLOD::WriterFace f : flames)
            {
                for (auto& v : f.vertices)
                {
                    const auto p = lod.points[v.point];
                    // (from the tail's middle, aft along +aft z; shorter, turned out)
                    const float lx = p.x - cx, ly = p.y - cy, lz = (p.z - tail) * aft * 0.5f;
                    const float rx = lx * c + side * lz * s, rz = -side * lx * s + lz * c;
                    v.point = static_cast<int>(lod.points.size());
                    lod.points.push_back({cx + side * radius + rx, cy + ly, mid + aft * rz, 0});
                    const auto n = lod.normals[v.normal];
                    v.normal = static_cast<int>(lod.normals.size());
                    lod.normals.push_back({n.x * c + side * n.z * aft * s, n.y, (-side * n.x * s + n.z * aft * c) * aft});
                }
                jets.push_back(f);
            }
            if (&lod == &lods.front())
            {
                const int k = side < 0 ? 0 : 1;
                jetPos[k][0] = cx + side * radius, jetPos[k][1] = cy, jetPos[k][2] = mid;
                jetDir[k][0] = side * s, jetDir[k][1] = 0, jetDir[k][2] = aft * c;
            }
        }
        kept.insert(kept.end(), jets.begin(), jets.end());
        // (selections: none of the stock's on its plume; all kept faces as they were)
        for (auto& sel : lod.selections)
        {
            std::vector<bool> faces;
            for (size_t f = 0; f < lod.faces.size() && f < sel.faces.size(); f++)
            {
                if (!isFlame(lod.faces[f]))
                {
                    faces.push_back(sel.faces[f]);
                }
            }
            faces.resize(kept.size(), false);
            sel.faces = faces;
            sel.pointWeights.resize(lod.points.size(), 0.0f);
        }
        lod.faces = kept;
        if (&lod == &lods.front())
        {
            for (int k = 0; k < 3; k++)
            {
                body[0][k] = lo[k], body[1][k] = hi[k];
            }
        }
    }
    if (body[1][0] < body[0][0])
    {
        return false;
    }
    const auto bytes = MLOD::WriteMlod(lods);
    std::ofstream(data3d / "tow2.p3d", std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    // the smoke's nozzles in the engine's frame: about the first LOD's middle,
    // turned round (x and z negated)
    const float centre[3] = {(body[0][0] + body[1][0]) / 2, (body[0][1] + body[1][1]) / 2, (body[0][2] + body[1][2]) / 2};
    std::ostringstream line;
    line << "\t\texhausts[]={";
    for (int k = 0; k < 2; k++)
    {
        line << (k ? "," : "") << -(jetPos[k][0] - centre[0]) << "," << jetPos[k][1] - centre[1] << ","
             << -(jetPos[k][2] - centre[2]) << "," << -jetDir[k][0] << "," << jetDir[k][1] << "," << -jetDir[k][2];
    }
    line << "};\n";
    GTowJets = line.str();
    std::cout << "TOW missile: two side jets canted " << TowJetCant << " degrees (tow2.p3d); " << GTowJets;
    return true;
}

// The BMP-1's Malyutka on its rail (data3d\bmp.p3d): the stock model has none.
// The missile's own model (AT1, the AT3's) put on the rail, between the memory
// points "konec rakety" and "spice rakety" (its tail and tip), in the outside
// views, turning and elevating with the gun; the selection "load_round" (Tank
// Animate: gone once fired, back when the next is loaded). True if made.
bool BuildBmpMalyutka(const fs::path& data3d)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    const fs::path bmp = data3d / "bmp.p3d", missile = data3d / "at1.p3d";
    if (!fs::exists(bmp) || !fs::exists(missile))
    {
        return false;
    }
    std::vector<MLOD::WriterLod> lods = MLOD::OdolToMlod(bmp.string());
    const std::vector<MLOD::WriterLod> round = MLOD::OdolToMlod(missile.string());
    if (lods.empty() || round.empty())
    {
        return false;
    }
    auto pointOf = [](const MLOD::WriterLod& lod, const char* name) -> const MLOD::WriterLod::Point*
    {
        for (const auto& s : lod.selections)
        {
            if (Lower(s.name) != name)
            {
                continue;
            }
            for (size_t p = 0; p < s.pointWeights.size() && p < lod.points.size(); p++)
            {
                if (s.pointWeights[p] > 0)
                {
                    return &lod.points[p];
                }
            }
        }
        return nullptr;
    };
    const MLOD::WriterLod* memory = nullptr;
    for (const auto& lod : lods)
    {
        if (std::fabs(lod.resolution - 1e15f) < 1e13f)
        {
            memory = &lod;
        }
    }
    const MLOD::WriterLod::Point* tip = memory ? pointOf(*memory, "spice rakety") : nullptr;
    const MLOD::WriterLod::Point* tail = memory ? pointOf(*memory, "konec rakety") : nullptr;
    if (!tip || !tail)
    {
        std::cout << "BMP: no missile rail (spice rakety, konec rakety), the Malyutka left off" << std::endl;
        return false;
    }
    // the missile's first LOD, its length along Z, its middle at the rail's
    const MLOD::WriterLod& m = round.front();
    // (the missile's own bounds: not its flame's, a plume well behind it, which
    // put its middle far back and the missile on the barrel ahead of the rail)
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (const auto& face : m.faces)
    {
        if (Lower(face.texture).find("flame") != std::string::npos)
        {
            continue;
        }
        for (const auto& v : face.vertices)
        {
            const auto& p = m.points[v.point];
            const float c[3] = {p.x, p.y, p.z};
            for (int k = 0; k < 3; k++)
            {
                lo[k] = std::min(lo[k], c[k]), hi[k] = std::max(hi[k], c[k]);
            }
        }
    }
    const float mid[3] = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
    // the rail itself (its top, bmp_rocketramp_t: above the barrel, shorter,
    // angled up towards the front): the missile lies along it, on it; else
    // between the memory points
    MLOD::WriterLod::Point railFront{0, 0, 0, 0}, railRear{0, 0, 0, 0};
    bool onRail = false;
    {
        const MLOD::WriterLod& first = lods.front();
        float zMin = 1e9f, zMax = -1e9f;
        std::vector<MLOD::WriterLod::Point> top;
        for (const auto& face : first.faces)
        {
            if (Lower(face.texture).find("rocketramp_t") == std::string::npos)
            {
                continue;
            }
            for (const auto& v : face.vertices)
            {
                top.push_back(first.points[v.point]);
                zMin = std::min(zMin, first.points[v.point].z), zMax = std::max(zMax, first.points[v.point].z);
            }
        }
        int nf = 0, nr = 0;
        for (const auto& p : top)
        {
            if (p.z < zMin + 0.02f)
            {
                railFront.x += p.x, railFront.y += p.y, railFront.z += p.z, nf++;
            }
            if (p.z > zMax - 0.02f)
            {
                railRear.x += p.x, railRear.y += p.y, railRear.z += p.z, nr++;
            }
        }
        if (nf > 0 && nr > 0 && zMax - zMin > 0.2f)
        {
            railFront.x /= nf, railFront.y /= nf, railFront.z /= nf;
            railRear.x /= nr, railRear.y /= nr, railRear.z /= nr;
            onRail = true;
        }
    }
    if (onRail)
    {
        tip = &railFront;
        tail = &railRear;
    }
    // (the stock missile models are turned round as they load: its file's +Z is
    // its tail, so +Z goes from the rail's tip to its tail)
    float dir[3] = {tail->x - tip->x, tail->y - tip->y, tail->z - tip->z};
    const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (len < 1e-3f)
    {
        return false;
    }
    for (float& d : dir)
    {
        d /= len;
    }
    // (the missile's frame: Z along the rail, Y as near up as it goes, X across)
    float up[3] = {0, 1, 0};
    const float along = up[0] * dir[0] + up[1] * dir[1] + up[2] * dir[2];
    for (int k = 0; k < 3; k++)
    {
        up[k] -= along * dir[k];
    }
    const float ul = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    for (float& u : up)
    {
        u /= ul;
    }
    const float side[3] = {up[1] * dir[2] - up[2] * dir[1], up[2] * dir[0] - up[0] * dir[2], up[0] * dir[1] - up[1] * dir[0]};
    // (its middle over the rail's, lying on its top: its body's half-height up)
    const float lift = onRail ? std::min(hi[0] - lo[0], hi[1] - lo[1]) * 0.5f : 0.0f;
    const float at[3] = {(tip->x + tail->x) / 2 + up[0] * lift, (tip->y + tail->y) / 2 + up[1] * lift,
                         (tip->z + tail->z) / 2 + up[2] * lift};
    auto place = [&](float x, float y, float z, bool vector)
    {
        if (!vector)
        {
            x -= mid[0], y -= mid[1], z -= mid[2];
        }
        MLOD::WriterLod::Point p{side[0] * x + up[0] * y + dir[0] * z, side[1] * x + up[1] * y + dir[1] * z,
                                 side[2] * x + up[2] * y + dir[2] * z, 0};
        if (!vector)
        {
            p.x += at[0], p.y += at[1], p.z += at[2];
        }
        return p;
    };
    int put = 0;
    for (auto& lod : lods)
    {
        if (lod.resolution >= 900)
        {
            continue; // (the outside views only)
        }
        const int base = static_cast<int>(lod.points.size());
        for (const auto& p : m.points)
        {
            lod.points.push_back(place(p.x, p.y, p.z, false));
        }
        const size_t firstFace = lod.faces.size();
        for (MLOD::WriterFace face : m.faces)
        {
            // (not the flame it flies with: a missile on its rail is not burning)
            if (Lower(face.texture).find("flame") != std::string::npos)
            {
                continue;
            }
            for (auto& v : face.vertices)
            {
                const auto n = m.normals[v.normal];
                const auto r = place(n.x, n.y, n.z, true);
                v.point += base;
                v.normal = static_cast<int>(lod.normals.size());
                lod.normals.push_back({r.x, r.y, r.z});
            }
            lod.faces.push_back(face);
        }
        bool hasRound = false;
        for (const auto& s : lod.selections)
        {
            hasRound = hasRound || s.name == "load_round";
        }
        if (!hasRound)
        {
            lod.selections.push_back({"load_round", {}, {}});
        }
        for (auto& s : lod.selections)
        {
            s.pointWeights.resize(lod.points.size(), 0.0f);
            s.faces.resize(lod.faces.size(), false);
            const std::string n = Lower(s.name);
            if (n == "load_round" || n == "otocvez" || n == "otochlaven")
            {
                std::fill(s.pointWeights.begin() + base, s.pointWeights.end(), 1.0f);
                std::fill(s.faces.begin() + firstFace, s.faces.end(), true);
            }
        }
        put++;
    }
    const auto bytes = MLOD::WriteMlod(lods);
    std::ofstream(bmp, std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::cout << "BMP: the Malyutka on its rail in " << put << " LODs (" << m.faces.size() << " faces, the rail "
              << len << " m)" << std::endl;
    return true;
}

// A helicopter's centre of mass put under its main rotor (the memory's "velka
// osa", its axis): the geometry LOD's masses tilted along the hull (each
// point's times e^(a x + b z), the whole weight kept) until their middle is
// on the axis across and along. The user's edits (the pylons, the nose gun
// off; a door gun on) had moved it back. Its weight, its height kept.
void CentreUnderRotor(std::vector<Poseidon::Asset::Formats::MLOD::WriterLod>& lods, const char* label)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    MLOD::WriterLod* geometry = nullptr;
    const MLOD::WriterLod* memory = nullptr;
    for (auto& lod : lods)
    {
        if (std::fabs(lod.resolution - MLOD::LodGeometry) < 1e11f)
        {
            geometry = &lod;
        }
        if (std::fabs(lod.resolution - MLOD::LodMemory) < 1e13f)
        {
            memory = &lod;
        }
    }
    if (!geometry || !memory || geometry->mass.size() != geometry->points.size() || geometry->points.empty())
    {
        return;
    }
    float axis[2] = {0, 0};
    int n = 0;
    for (const auto& s : memory->selections)
    {
        if (Lower(s.name) != "velka osa")
        {
            continue;
        }
        for (size_t p = 0; p < s.pointWeights.size() && p < memory->points.size(); p++)
        {
            if (s.pointWeights[p] > 0)
            {
                axis[0] += memory->points[p].x, axis[1] += memory->points[p].z, n++;
            }
        }
    }
    if (n == 0)
    {
        return;
    }
    axis[0] /= n, axis[1] /= n;
    const std::vector<float> base = geometry->mass;
    double total = 0;
    for (float m : base)
    {
        total += m;
    }
    if (total <= 0)
    {
        return;
    }
    auto centre = [&](const std::vector<float>& m, double& cx, double& cz)
    {
        double sum = 0;
        cx = cz = 0;
        for (size_t i = 0; i < m.size(); i++)
        {
            cx += m[i] * geometry->points[i].x, cz += m[i] * geometry->points[i].z, sum += m[i];
        }
        cx /= sum, cz /= sum;
    };
    double cx0, cz0;
    centre(base, cx0, cz0);
    double a = 0, b = 0;
    std::vector<float> m = base;
    for (int it = 0; it < 60; it++)
    {
        double cx, cz;
        centre(m, cx, cz);
        const double ex = axis[0] - cx, ez = axis[1] - cz;
        if (std::fabs(ex) < 0.005 && std::fabs(ez) < 0.005)
        {
            break;
        }
        // (the spread of the points along each way: how far a tilt moves it)
        double vx = 0, vz = 0, sum = 0;
        for (size_t i = 0; i < m.size(); i++)
        {
            vx += m[i] * (geometry->points[i].x - cx) * (geometry->points[i].x - cx);
            vz += m[i] * (geometry->points[i].z - cz) * (geometry->points[i].z - cz);
            sum += m[i];
        }
        vx /= sum, vz /= sum;
        a += vx > 1e-6 ? ex / vx : 0;
        b += vz > 1e-6 ? ez / vz : 0;
        double newTotal = 0;
        for (size_t i = 0; i < m.size(); i++)
        {
            m[i] = static_cast<float>(base[i] * std::exp(a * geometry->points[i].x + b * geometry->points[i].z));
            newTotal += m[i];
        }
        for (float& v : m)
        {
            v = static_cast<float>(v * total / newTotal);
        }
    }
    double cx, cz;
    centre(m, cx, cz);
    geometry->mass = m;
    std::cout << label << ": the centre of mass from (" << cx0 << ", " << cz0 << ") to (" << cx << ", " << cz
              << "), under the rotor at (" << axis[0] << ", " << axis[1] << ")" << std::endl;
}

// How far a view's frame sits from the first LOD's in a model converted from
// a stock one (the Mi-17's views from inside came out of it offset, the cargo
// view some 4 m along): the mean of the moves of the crew proxies both have
// (not the copilot's, which the door gunner's seat becomes).
Poseidon::Asset::Formats::MLOD::WriterLod::Point Mi8LodShift(const Poseidon::Asset::Formats::MLOD::WriterLod& first,
                                                             const Poseidon::Asset::Formats::MLOD::WriterLod& lod)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    MLOD::WriterLod::Point shift{0, 0, 0, 0};
    if (&first == &lod)
    {
        return shift;
    }
    auto middle = [](const MLOD::WriterLod& l, const MLOD::WriterSelection& s, MLOD::WriterLod::Point& at)
    {
        int n = 0;
        at = {0, 0, 0, 0};
        for (size_t p = 0; p < s.pointWeights.size() && p < l.points.size(); p++)
        {
            if (s.pointWeights[p] > 0)
            {
                at.x += l.points[p].x, at.y += l.points[p].y, at.z += l.points[p].z;
                n++;
            }
        }
        if (n > 0)
        {
            at.x /= n, at.y /= n, at.z /= n;
        }
        return n > 0;
    };
    int n = 0;
    for (const auto& s : lod.selections)
    {
        if (s.name.rfind("proxy:", 0) != 0 || s.name == "proxy:mi17copilot.01")
        {
            continue;
        }
        for (const auto& f : first.selections)
        {
            MLOD::WriterLod::Point a, b;
            if (f.name == s.name && middle(first, f, a) && middle(lod, s, b))
            {
                shift.x += b.x - a.x, shift.y += b.y - a.y, shift.z += b.z - a.z;
                n++;
                break;
            }
        }
    }
    if (n > 0)
    {
        shift.x /= n, shift.y /= n, shift.z /= n;
    }
    return shift;
}

bool BuildMi8(const fs::path& data3d, const fs::path& staging)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    const fs::path stock = data3d / "mi17_hip.p3d";
    const fs::path blend = GModelFolder.empty() ? fs::path() : GModelFolder / "mi8_hip.blend";
    if (!fs::exists(stock) || blend.empty() || !fs::exists(blend))
    {
        std::cout << "Mi-8: no mi8_hip.blend in the models folder, left out" << std::endl;
        return false;
    }
    const fs::path blender = FindBlender();
    if (blender.empty())
    {
        std::cerr << "  warning: Blender not found, the Mi-8 is left out" << std::endl;
        return false;
    }
    const fs::path work = staging.parent_path() / "mi8parts";
    fs::create_directories(work);
    const fs::path script = work / "mi8_dump.py", dump = work / "mi8.txt";
    std::ofstream(script) << Mi8::DumpScript;
    fs::remove(dump);
    const std::string command = "\"\"" + blender.string() + "\" -b \"" + blend.string() + "\" --python \"" + script.string() +
                                "\" -- \"" + dump.string() + "\" > \"" + (work / "blender.log").string() + "\" 2>&1\"";
    if (std::system(command.c_str()) != 0 || !fs::exists(dump))
    {
        std::cerr << "  warning: Blender could not read " << blend.string() << ", the Mi-8 is left out" << std::endl;
        return false;
    }
    // the dump: the first LOD's box, the parts, their textures
    std::vector<Mi8::Part> parts;
    std::map<int, std::pair<std::string, std::string>> images;
    float boxLo[3] = {0, 0, 0}, boxHi[3] = {0, 0, 0};
    bool hasBox = false;
    // (the user's first LOD's faces: texture, middle in Blender's frame)
    std::vector<std::pair<std::string, std::array<float, 3>>> kept0;
    {
        std::ifstream in(dump);
        std::string line;
        while (std::getline(in, line))
        {
            std::istringstream s(line.size() > 2 ? line.substr(2) : std::string());
            const char kind = line.empty() ? ' ' : line[0];
            if (kind == 'B')
            {
                s >> boxLo[0] >> boxLo[1] >> boxLo[2] >> boxHi[0] >> boxHi[1] >> boxHi[2];
                hasBox = true;
            }
            else if (kind == 'C')
            {
                std::string tex;
                std::array<float, 3> c{};
                s >> tex >> c[0] >> c[1] >> c[2];
                kept0.push_back({tex, c});
            }
            else if (kind == 'T')
            {
                int n = 0;
                s >> n;
                std::string rest;
                std::getline(s >> std::ws, rest);
                const size_t bar = rest.find('|');
                images[n] = {rest.substr(0, bar), bar == std::string::npos ? "" : rest.substr(bar + 1)};
            }
            else if (kind == 'O')
            {
                parts.push_back({});
                parts.back().name = line.substr(2);
            }
            else if (kind == 'P' && !parts.empty())
            {
                s >> parts.back().origin[0] >> parts.back().origin[1] >> parts.back().origin[2];
            }
            else if (kind == 'V' && !parts.empty())
            {
                std::array<float, 3> p{};
                s >> p[0] >> p[1] >> p[2];
                parts.back().positions.push_back(p);
            }
            else if (kind == 'Z' && !parts.empty())
            {
                int v = 0;
                s >> v;
                parts.back().flash.insert(v);
            }
            else if (kind == 'F' && !parts.empty())
            {
                Mi8::Part::Tri tri{};
                s >> tri.texture;
                for (auto& c : tri.c)
                {
                    s >> c.position >> c.u >> c.v >> c.n[0] >> c.n[1] >> c.n[2];
                }
                parts.back().tris.push_back(tri);
            }
        }
    }
    const Mi8::Part* gun = nullptr;
    for (const auto& p : parts)
    {
        gun = p.name == "nsv" ? &p : gun;
    }
    if (!gun || !hasBox)
    {
        std::cerr << "  warning: " << blend.string() << " has no NSV (or no Mi-17 LOD), the Mi-8 is left out" << std::endl;
        return false;
    }
    std::vector<MLOD::WriterLod> lods = MLOD::OdolToMlod(stock.string());
    // the views from inside brought back into the first LOD's frame (they came
    // out of the stock model offset, the cargo view some 4 m along: the guns'
    // turning about the memory's axes, which are in the first LOD's frame, went
    // wrong in them)
    for (auto& lod : lods)
    {
        if (lod.resolution < 1000 || lod.resolution > 1300)
        {
            continue;
        }
        const MLOD::WriterLod::Point shift = Mi8LodShift(lods.front(), lod);
        for (auto& p : lod.points)
        {
            p.x -= shift.x, p.y -= shift.y, p.z -= shift.z;
        }
        std::cout << "Mi-8: the view " << lod.resolution << " moved back by (" << shift.x << ", " << shift.y << ", "
                  << shift.z << ")" << std::endl;
    }
    // Blender's frame to the file's: the first LOD's box centres (the import's
    // re-centring), Blender's (x, y, z) the file's (x, z, y)
    float offset[3] = {0, 0, 0};
    {
        // (the import's LOD has its proxies apart: their points left out here)
        std::vector<bool> proxy(lods.front().points.size(), false);
        for (const auto& s : lods.front().selections)
        {
            for (size_t p = 0; s.name.rfind("proxy:", 0) == 0 && p < s.pointWeights.size() && p < proxy.size(); p++)
            {
                proxy[p] = proxy[p] || s.pointWeights[p] > 0;
            }
        }
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (size_t i = 0; i < lods.front().points.size(); i++)
        {
            if (proxy[i])
            {
                continue;
            }
            const auto& p = lods.front().points[i];
            const float c[3] = {p.x, p.y, p.z};
            for (int k = 0; k < 3; k++)
            {
                lo[k] = std::min(lo[k], c[k]);
                hi[k] = std::max(hi[k], c[k]);
            }
        }
        // (by the tops: the import's LOD lacks the wheels, so its bottom is
        // not the stock one's; its top, the rotor head, and sides are)
        const float blendHi[3] = {boxHi[0], boxHi[2], boxHi[1]};
        for (int k = 0; k < 3; k++)
        {
            offset[k] = hi[k] - blendHi[k];
        }
    }
    auto toFile = [&](const float b[3]) { return MLOD::WriterLod::Point{b[0] + offset[0], b[2] + offset[1], b[1] + offset[2], 0}; };
    const MLOD::WriterLod::Point pivot = toFile(gun->origin);
    // the gun's muzzle: its point furthest out along the way it points (from
    // its swivel, level)
    MLOD::WriterLod::Point muzzle = pivot;
    float boreY = pivot.y;
    {
        float best = -1;
        for (const auto& b : gun->positions)
        {
            const MLOD::WriterLod::Point p = toFile(b.data());
            const float d = std::hypot(p.x - pivot.x, p.z - pivot.z);
            if (d > best)
            {
                best = d;
                muzzle = p;
            }
        }
        boreY = muzzle.y;
        muzzle.y = pivot.y;
    }
    // the gunner's eye when he aims down the gun: behind its rear end, a little
    // above the bore (the sight line), turning and elevating with it
    MLOD::WriterLod::Point eye = pivot;
    {
        const float len = std::hypot(muzzle.x - pivot.x, muzzle.z - pivot.z);
        const float ux = len > 0 ? (muzzle.x - pivot.x) / len : 1, uz = len > 0 ? (muzzle.z - pivot.z) / len : 0;
        float rear = 0;
        for (const auto& b : gun->positions)
        {
            const MLOD::WriterLod::Point p = toFile(b.data());
            rear = std::min(rear, (p.x - pivot.x) * ux + (p.z - pivot.z) * uz);
        }
        const float back = rear - 0.12f;
        eye = {pivot.x + ux * back, boreY + 0.09f, pivot.z + uz * back, 0};
    }
    // textures to gr\v
    std::map<int, std::string> textureOf;
    auto partTexture = [&](int index) -> std::string
    {
        if (textureOf.count(index))
        {
            return textureOf[index];
        }
        std::string result;
        if (images.count(index))
        {
            fs::path path = images[index].second;
            if (path.empty() || !fs::exists(path))
            {
                path = blend.parent_path() / fs::path(images[index].second).filename();
            }
            const std::string stem = Lower(images[index].first);
            const Poseidon::Image img = fs::exists(path) ? Poseidon::Image::FromFile(path.string()).ToRGBA() : Poseidon::Image();
            if (img.valid())
            {
                fs::create_directories(staging / "v");
                Poseidon::PAAEncoder::WritePAA((staging / "v" / ("mi8_" + stem + ".paa")).string(), img,
                                               Poseidon::PixelFormat::DXT1);
                result = std::string(R"(gr\v\mi8_)") + stem + ".paa";
            }
            else
            {
                // (a stock Mi-17 texture: the model's own)
                for (const auto& lod : lods)
                {
                    for (const auto& f : lod.faces)
                    {
                        std::string t = Lower(f.texture);
                        std::replace(t.begin(), t.end(), '\\', '/');
                        if (result.empty() && fs::path(t).stem().string() == stem)
                        {
                            result = f.texture;
                        }
                    }
                }
                if (result.empty())
                {
                    std::cerr << "  warning: Mi-8 texture " << path.string() << " not found" << std::endl;
                }
            }
        }
        textureOf[index] = result;
        return result;
    };
    // the Mi-17's armament off, as it is off mi8_hip.blend's first LOD: its
    // rocket pods, their pylons and its nose gun, in every view (the outside
    // ones, the cockpit's, the cargo's)
    {
        static const char* const removed[] = {"raketomet", "hind_reketm_usti", "hind_reketm_zadek", "kanon2",
                                              "zavesnik_s", "hip_zavesnik_f", "hip_zavesnik_t", "hip_zavesnik_roury_s"};
        int gone = 0;
        auto stemOfFace = [](const MLOD::WriterFace& face)
        {
            std::string t = Lower(face.texture);
            std::replace(t.begin(), t.end(), '\\', '/');
            return fs::path(t).stem().string();
        };
        auto middleOf = [](const MLOD::WriterLod& lod, const MLOD::WriterFace& face)
        {
            MLOD::WriterLod::Point c{0, 0, 0, 0};
            for (const auto& v : face.vertices)
            {
                const auto& p = lod.points[v.point];
                c.x += p.x / face.vertices.size(), c.y += p.y / face.vertices.size(), c.z += p.z / face.vertices.size();
            }
            return c;
        };
        // the stock first LOD's faces the user's edited one no longer has (the
        // pylons' struts, painted as the hull): each by its texture and middle;
        // in the other views a face goes if the nearest of the first LOD's faces
        // of its texture went
        std::map<std::string, std::vector<std::pair<MLOD::WriterLod::Point, bool>>> firstFaces;
        if (!kept0.empty())
        {
            std::map<std::string, std::vector<MLOD::WriterLod::Point>> mine;
            for (const auto& [tex, c] : kept0)
            {
                mine[tex].push_back(toFile(c.data()));
            }
            const auto& first = lods.front();
            int edited = 0;
            for (const auto& face : first.faces)
            {
                const std::string stem = stemOfFace(face);
                if (stem.empty() || face.vertices.size() < 3)
                {
                    continue;
                }
                const auto c = middleOf(first, face);
                // (there: every one of its corners a corner of the user's, of its
                // texture, however the user's faces were split)
                bool there = true;
                const auto& corners = mine[stem];
                for (const auto& v : face.vertices)
                {
                    const auto& q = first.points[v.point];
                    bool found = false;
                    for (const auto& p : corners)
                    {
                        if (std::hypot(p.x - q.x, p.y - q.y, p.z - q.z) < 0.03f)
                        {
                            found = true;
                            break;
                        }
                    }
                    if (!found)
                    {
                        there = false;
                        break;
                    }
                }
                firstFaces[stem].push_back({c, !there});
                edited += !there;
            }
            std::cout << "Mi-8: " << edited << " of the stock first LOD's faces not in the user's" << std::endl;
        }
        for (auto& lod : lods)
        {
            if (lod.resolution >= 1e10f)
            {
                continue;
            }
            std::vector<bool> drop(lod.faces.size(), false);
            const bool isFirst = &lod == &lods.front();
            // (a view from inside in its own frame: compared in the first LOD's)
            const MLOD::WriterLod::Point shift = Mi8LodShift(lods.front(), lod);
            for (size_t f = 0; f < lod.faces.size(); f++)
            {
                const std::string stem = stemOfFace(lod.faces[f]);
                for (const char* r : removed)
                {
                    drop[f] = drop[f] || stem == r;
                }
                if (drop[f] || !firstFaces.count(stem) || lod.faces[f].vertices.size() < 3)
                {
                    continue;
                }
                auto c = middleOf(lod, lod.faces[f]);
                c.x -= shift.x, c.y -= shift.y, c.z -= shift.z;
                float nearest = 1e9f;
                bool nearestGone = false;
                for (const auto& [p, wasGone] : firstFaces[stem])
                {
                    const float d = std::hypot(p.x - c.x, p.y - c.y, p.z - c.z);
                    if (d < nearest)
                    {
                        nearest = d, nearestGone = wasGone;
                    }
                }
                drop[f] = nearestGone && nearest < (isFirst ? 0.01f : 0.6f);
            }
            std::vector<MLOD::WriterFace> kept;
            for (size_t f = 0; f < lod.faces.size(); f++)
            {
                if (!drop[f])
                {
                    kept.push_back(lod.faces[f]);
                }
                else
                {
                    gone++;
                }
            }
            for (auto& s : lod.selections)
            {
                std::vector<bool> faces;
                for (size_t f = 0; f < s.faces.size() && f < drop.size(); f++)
                {
                    if (!drop[f])
                    {
                        faces.push_back(s.faces[f]);
                    }
                }
                s.faces = faces;
                s.faces.resize(kept.size(), false);
            }
            lod.faces = kept;
        }
        std::cout << "Mi-8: the rocket pods, pylons and nose gun taken off (" << gone << " faces)" << std::endl;
    }
    // the parts in the outside views (all of them) and the views from inside
    // (the cockpit's, the cargo's)
    int added = 0;
    for (auto& lod : lods)
    {
        const bool visual = lod.resolution < 900 && lod.resolution < 10;
        const bool inside = lod.resolution > 1050 && lod.resolution < 1250;
        if (!visual && !inside)
        {
            continue;
        }
        // (the views from inside sit in frames of their own, offset from the
        // first LOD's, as they came out of the stock model (the cargo view
        // some 4 m along): by how much, from the crew's seats both have)
        const MLOD::WriterLod::Point shift = Mi8LodShift(lods.front(), lod);
        auto inLod = [&](MLOD::WriterLod::Point p)
        {
            p.x += shift.x, p.y += shift.y, p.z += shift.z;
            return p;
        };
        auto sel = [&](const std::string& name) -> MLOD::WriterSelection&
        {
            for (auto& s : lod.selections)
            {
                if (s.name == name)
                {
                    return s;
                }
            }
            lod.selections.push_back({name, std::vector<float>(lod.points.size(), 0.0f), std::vector<bool>(lod.faces.size(), false)});
            return lod.selections.back();
        };
        sel("otocnsv"), sel("otochlavennsv"), sel("ammobox");
        for (const auto& part : parts)
        {
            const bool mount = part.name == "gunmount";
            const std::string own = part.name == "ammobox" ? "ammobox" : part.name.rfind("round", 0) == 0 ? part.name : "";
            if (!own.empty())
            {
                sel(own);
            }
            for (const auto& t : part.tris)
            {
                if (part.flash.count(t.c[0].position) || part.flash.count(t.c[1].position) || part.flash.count(t.c[2].position))
                {
                    continue; // (a muzzle flash it came with)
                }
                const std::string texture = partTexture(t.texture);
                if (texture.empty())
                {
                    continue;
                }
                MLOD::WriterFace face;
                face.texture = texture;
                for (const auto& c : t.c)
                {
                    MLOD::WriterVertex v;
                    v.point = static_cast<int>(lod.points.size());
                    v.normal = static_cast<int>(lod.normals.size());
                    v.u = c.u;
                    v.v = 1 - c.v;
                    lod.points.push_back(inLod(toFile(part.positions[c.position].data())));
                    lod.normals.push_back({c.n[0], c.n[2], c.n[1]});
                    face.vertices.push_back(v);
                }
                lod.faces.push_back(face);
                added++;
                for (auto& s : lod.selections)
                {
                    s.pointWeights.resize(lod.points.size(), 0.0f);
                    s.faces.resize(lod.faces.size(), false);
                    const bool in = !mount && (s.name == "otocnsv" || s.name == "otochlavennsv" || s.name == own);
                    if (in)
                    {
                        s.faces.back() = true;
                        for (size_t k = lod.points.size() - 3; k < lod.points.size(); k++)
                        {
                            s.pointWeights[k] = 1;
                        }
                    }
                }
            }
        }
        // the gunner (the copilot's seat): at the gun, inboard of it on the
        // cabin floor, facing out the way it points, turning with it
        float floor = 1e9f;
        for (const auto& s : lod.selections)
        {
            if (s.name.rfind("proxy:cargo", 0) == 0)
            {
                for (size_t p = 0; p < s.pointWeights.size() && p < lod.points.size(); p++)
                {
                    floor = s.pointWeights[p] > 0 ? std::min(floor, lod.points[p].y) : floor;
                }
            }
        }
        for (auto& s : lod.selections)
        {
            if (s.name != "proxy:mi17copilot.01")
            {
                continue;
            }
            std::vector<size_t> idx;
            for (size_t p = 0; p < s.pointWeights.size() && p < lod.points.size(); p++)
            {
                if (s.pointWeights[p] > 0)
                {
                    idx.push_back(p);
                }
            }
            if (idx.size() != 3)
            {
                continue;
            }
            // its origin: the right-angled corner
            size_t corner = idx[0];
            float bestDot = 1e9f;
            for (size_t k = 0; k < 3; k++)
            {
                const auto& o = lod.points[idx[k]];
                const auto& a = lod.points[idx[(k + 1) % 3]];
                const auto& b = lod.points[idx[(k + 2) % 3]];
                const float dot = std::fabs((a.x - o.x) * (b.x - o.x) + (a.y - o.y) * (b.y - o.y) + (a.z - o.z) * (b.z - o.z));
                if (dot < bestDot)
                {
                    bestDot = dot;
                    corner = idx[k];
                }
            }
            const MLOD::WriterLod::Point origin = lod.points[corner];
            // facing forward (-z) turned to face the gun's way out (dx, dz)
            const float len = std::hypot(muzzle.x - pivot.x, muzzle.z - pivot.z);
            const float dx = len > 0 ? (muzzle.x - pivot.x) / len : 1, dz = len > 0 ? (muzzle.z - pivot.z) / len : 0;
            const float c = -dz, sn = dx;
            // (as the static NSV's gunner sits at his gun, turned with it; else
            // standing on the floor 0.9 m behind it)
            MLOD::WriterLod::Point stand{pivot.x - dx * 0.9f, floor < 1e8f ? floor : origin.y, pivot.z - dz * 0.9f, 0};
            if (GNsvSeatFromPivot)
            {
                const GR::Vec3 o = *GNsvSeatFromPivot;
                stand = {pivot.x + o.x * c - o.z * sn, pivot.y + o.y, pivot.z + o.x * sn + o.z * c, 0};
                if (lod.resolution < 1.5f)
                {
                    std::cout << "Mi-8: the door gunner seated as the NSV's, " << (pivot.y + o.y - floor)
                              << " m above the cabin floor" << std::endl;
                }
                stand.y += shift.y; // (the cabin floor is this view's own already)
            }
            stand.x += shift.x, stand.z += shift.z;
            for (size_t p : idx)
            {
                const float rx = lod.points[p].x - origin.x, rz = lod.points[p].z - origin.z;
                // rotated so (0, -1) goes to (dx, dz)
                const float nx = rx * c - rz * sn, nz = rx * sn + rz * c;
                lod.points[p] = {stand.x + nx, stand.y + (lod.points[p].y - origin.y), stand.z + nz, lod.points[p].flags};
            }
            // (he stays where he sits as the gun turns, as the UH-60's door
            // gunner: the gun would take him through the cabin's walls)
        }
    }
    // the view from inside the cabin (the cargo's, which the door gunner looks
    // from out of his sight): the stock one has no gunner, so his view was the
    // helicopter's middle, facing ahead; his seat at the door from the first LOD
    {
        auto proxyFaceOf = [](const MLOD::WriterLod& lod, const char* name) -> int
        {
            for (const auto& s : lod.selections)
            {
                if (s.name != name)
                {
                    continue;
                }
                for (size_t f = 0; f < s.faces.size() && f < lod.faces.size(); f++)
                {
                    if (s.faces[f])
                    {
                        return static_cast<int>(f);
                    }
                }
            }
            return -1;
        };
        const MLOD::WriterLod* first = nullptr;
        for (const auto& lod : lods)
        {
            if (lod.resolution < 900 && (!first || lod.resolution < first->resolution) &&
                proxyFaceOf(lod, "proxy:mi17copilot.01") >= 0)
            {
                first = &lod;
            }
        }
        const int from = first ? proxyFaceOf(*first, "proxy:mi17copilot.01") : -1;
        for (auto& lod : lods)
        {
            if (from < 0 || std::fabs(lod.resolution - 1200.0f) > 1.0f || proxyFaceOf(lod, "proxy:mi17copilot.01") >= 0)
            {
                continue;
            }
            MLOD::WriterFace face = first->faces[from];
            // (in this view's own frame: Mi8LodShift)
            const MLOD::WriterLod::Point shift = Mi8LodShift(*first, lod);
            for (auto& v : face.vertices)
            {
                auto p = first->points[v.point];
                p.x += shift.x, p.y += shift.y, p.z += shift.z;
                v.point = static_cast<int>(lod.points.size());
                v.normal = static_cast<int>(lod.normals.size());
                lod.points.push_back(p);
                lod.normals.push_back({0, 1, 0});
            }
            lod.faces.push_back(face);
            for (auto& s : lod.selections)
            {
                s.pointWeights.resize(lod.points.size(), 0.0f);
                s.faces.resize(lod.faces.size(), false);
            }
            MLOD::WriterSelection own{"proxy:mi17copilot.01", std::vector<float>(lod.points.size(), 0.0f),
                                      std::vector<bool>(lod.faces.size(), false)};
            for (size_t k = lod.points.size() - face.vertices.size(); k < lod.points.size(); k++)
            {
                own.pointWeights[k] = 1;
            }
            own.faces.back() = true;
            lod.selections.push_back(own);
            std::cout << "Mi-8: the door gunner put in the cabin's view (LOD 1200)" << std::endl;
        }
    }
    // the memory points
    for (auto& lod : lods)
    {
        if (std::fabs(lod.resolution - 1e15f) > 1e13f)
        {
            continue;
        }
        auto addPoint = [&](const char* name, const MLOD::WriterLod::Point& at, std::initializer_list<const char*> with)
        {
            const size_t index = lod.points.size();
            lod.points.push_back(at);
            for (auto& s : lod.selections)
            {
                s.pointWeights.resize(index + 1, 0.0f);
            }
            for (const char* w : with)
            {
                bool found = false;
                for (auto& s : lod.selections)
                {
                    if (s.name == w)
                    {
                        s.pointWeights[index] = 1;
                        found = true;
                    }
                }
                if (!found)
                {
                    lod.selections.push_back({w, std::vector<float>(index + 1, 0.0f), std::vector<bool>(lod.faces.size(), false)});
                    lod.selections.back().pointWeights[index] = 1;
                }
            }
            lod.selections.push_back({name, std::vector<float>(index + 1, 0.0f), std::vector<bool>(lod.faces.size(), false)});
            lod.selections.back().pointWeights[index] = 1;
        };
        addPoint("osa_nsv", pivot, {});
        addPoint("osa_hlaven_nsv", pivot, {"otocnsv"});
        addPoint("usti nsv", muzzle, {"otocnsv", "otochlavennsv"});
        addPoint("konec nsv", pivot, {"otocnsv", "otochlavennsv"});
        addPoint("gunnerview", eye, {"otocnsv", "otochlavennsv"});
    }
    CentreUnderRotor(lods, "Mi-8");
    const auto bytes = MLOD::WriteMlod(lods);
    std::ofstream(data3d / "gr_mi8.p3d", std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::cout << "Mi-8: the door NSV (" << added << " faces in all) at (" << pivot.x << ", " << pivot.y << ", " << pivot.z
              << "), its muzzle (" << muzzle.x << ", " << muzzle.y << ", " << muzzle.z << "); Blender's frame offset ("
              << offset[0] << ", " << offset[1] << ", " << offset[2] << ")" << std::endl;
    return true;
}

namespace Mi24
{
// What mi24_P.blend changed from mi24_hind.blend (the stock Hind as imported),
// written for BuildMi24:
//   B lo hi            the first LOD's box (Blender's frame)
//   R tex x y z        a face of the first LOD taken off: its texture, middle
//   T n stem|path      a texture
//   A obj tex (x y z u v nx ny nz)*3   a triangle put on (the first LOD's
//                      new faces, the 30 mm barrels)
//   G lo hi            a barrel's box
//   H x y z x y z      a point of the pilot's view moved (from, to)
const char* DumpScript = R"PY(
import bpy, sys, os, re
from collections import defaultdict
argv = sys.argv[sys.argv.index("--") + 1:]
stock_path, out = argv[0], argv[1]
lines = []
textures = {}
def tex_of(mat):
    if mat and mat.use_nodes:
        for n in mat.node_tree.nodes:
            if n.type == 'TEX_IMAGE' and n.image:
                path = bpy.path.abspath(n.image.filepath) if n.image.filepath else ""
                key = (n.image.name, path)
                if key not in textures:
                    textures[key] = len(textures)
                    lines.append("T %d %s|%s" % (textures[key], stem(mat), path))
                return textures[key]
    return -1
def stem(mat):
    if mat and mat.use_nodes:
        for n in mat.node_tree.nodes:
            if n.type == 'TEX_IMAGE' and n.image:
                s = re.sub(r"\.\d{3}$", "", n.image.name.lower())
                for ext in (".paa", ".pac", ".png", ".tga", ".jpg"):
                    if s.endswith(ext):
                        s = s[:-4]
                return s
    return (mat.name.lower() if mat else "-")
def faces(ob):
    m = ob.matrix_world
    res = []
    for p in ob.data.polygons:
        mat = ob.material_slots[p.material_index].material if p.material_index < len(ob.material_slots) else None
        c = m @ p.center
        res.append((stem(mat), round(c.x, 3), round(c.y, 3), round(c.z, 3)))
    return res
edited = {o.name: o for o in bpy.data.objects}
with bpy.data.libraries.load(stock_path) as (src, dst):
    wanted = [n for n in src.objects if n.startswith("mi24_hind_LOD0") or n.startswith("mi24_hind_LOD8")]
    dst.objects = list(wanted)
stock = dict(zip(wanted, dst.objects))
lod0 = edited["mi24_hind_LOD0_1m"]
vs = [lod0.matrix_world @ v.co for v in lod0.data.vertices]
lines.append("B %r %r %r %r %r %r" % tuple([min(v[i] for v in vs) for i in range(3)] + [max(v[i] for v in vs) for i in range(3)]))
def near(lst, c, tol=0.004):
    return any(abs(a[0]-c[0]) < tol and abs(a[1]-c[1]) < tol and abs(a[2]-c[2]) < tol for a in lst)
idx = defaultdict(list)
for f in faces(lod0):
    idx[f[0]].append(f[1:])
sidx = defaultdict(list)
for f in faces(stock["mi24_hind_LOD0_1m"]):
    sidx[f[0]].append(f[1:])
    lines.append("R %s %r %r %r %d" % (f + (0 if near(idx[f[0]], f[1:]) else 1,)))
def dump_tris(ob, only_new):
    m = ob.matrix_world
    nm = m.to_3x3().inverted().transposed()
    me = ob.data
    me.calc_loop_triangles()
    uv = me.uv_layers.active.data if me.uv_layers.active else None
    flip = m.determinant() < 0
    for t in me.loop_triangles:
        mat = ob.material_slots[t.material_index].material if t.material_index < len(ob.material_slots) else None
        if only_new:
            c = m @ me.polygons[t.polygon_index].center
            if near(sidx[stem(mat)], (round(c.x, 3), round(c.y, 3), round(c.z, 3))):
                continue
        parts = [tex_of(mat)]
        loops = list(t.loops)
        if flip:
            loops = [loops[0], loops[2], loops[1]]
        for l in loops:
            v = m @ me.vertices[me.loops[l].vertex_index].co
            u, w = uv[l].uv if uv else (0.0, 0.0)
            n = (nm @ me.corner_normals[l].vector).normalized()
            parts += [v.x, v.y, v.z, u, w, n.x, n.y, n.z]
        lines.append("A %s %s" % (ob.name.split(".")[0], " ".join(repr(x) for x in parts)))
dump_tris(lod0, True)
for ob in bpy.data.objects:
    if ob.type == 'MESH' and ob.name.lower().startswith("30mmbarrel"):
        dump_tris(ob, False)
        vs = [ob.matrix_world @ v.co for v in ob.data.vertices]
        lines.append("G %r %r %r %r %r %r" % tuple([min(v[i] for v in vs) for i in range(3)] + [max(v[i] for v in vs) for i in range(3)]))
ec, sc = edited.get("mi24_hind_LOD8_1100m"), stock.get("mi24_hind_LOD8_1100m")
if sc:
    vs = [sc.matrix_world @ v.co for v in sc.data.vertices]
    lines.append("C %r %r %r %r %r %r" % tuple([min(v[i] for v in vs) for i in range(3)] + [max(v[i] for v in vs) for i in range(3)]))
if ec and sc and len(ec.data.vertices) == len(sc.data.vertices):
    for a, b in zip(sc.data.vertices, ec.data.vertices):
        pa, pb = sc.matrix_world @ a.co, ec.matrix_world @ b.co
        if (pa - pb).length > 0.0005:
            lines.append("H %r %r %r %r %r %r" % (pa.x, pa.y, pa.z, pb.x, pb.y, pb.z))
with open(out, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
)PY";
} // namespace Mi24

// The Mi-24s from the stock Hind (data3d\mi24_hind.p3d) and Yev's
// mi24_P.blend (the models folder; mi24_hind.blend beside it, the stock as
// imported, to see what changed): gr_mi24v.p3d, the stock Hind (the Mi-24V)
// with the pilot's HUD glass where mi24_P.blend's cockpit has it; gr_mi24p.p3d,
// the Mi-24P: the chin turret taken off in every view (the first LOD's faces
// taken off, the other LODs' faces of their textures about them), the first
// LOD's new faces and the 30 mm barrels put on, the gun's muzzle and breech
// (usti hlavne, konec hlavne) at the barrels. Both true if made.
bool BuildMi24(const fs::path& data3d, const fs::path& staging, bool& builtP)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    builtP = false;
    const fs::path stock = data3d / "mi24_hind.p3d";
    const fs::path blend = GModelFolder.empty() ? fs::path() : GModelFolder / "mi24_P.blend";
    // (the stock as imported: mi24_stock.blend, else mi24_hind.blend; the
    // Mi-24V's own edits, if any: mi24_V.blend)
    fs::path stockBlend = GModelFolder.empty() ? fs::path() : GModelFolder / "mi24_stock.blend";
    if (!stockBlend.empty() && !fs::exists(stockBlend))
    {
        stockBlend = GModelFolder / "mi24_hind.blend";
    }
    const fs::path blendV = GModelFolder.empty() ? fs::path() : GModelFolder / "mi24_V.blend";
    if (!fs::exists(stock) || blend.empty() || !fs::exists(blend) || !fs::exists(stockBlend))
    {
        std::cout << "Mi-24: no mi24_P.blend and mi24_hind.blend in the models folder, the stock Hind kept" << std::endl;
        return false;
    }
    const fs::path blender = FindBlender();
    if (blender.empty())
    {
        std::cerr << "  warning: Blender not found, the stock Hind kept" << std::endl;
        return false;
    }
    const fs::path work = staging.parent_path() / "mi24parts";
    fs::create_directories(work);
    const fs::path script = work / "mi24_dump.py", dump = work / "mi24.txt";
    std::ofstream(script) << Mi24::DumpScript;
    fs::remove(dump);
    const std::string command = "\"\"" + blender.string() + "\" -b \"" + blend.string() + "\" --python \"" + script.string() +
                                "\" -- \"" + stockBlend.string() + "\" \"" + dump.string() + "\" > \"" +
                                (work / "blender.log").string() + "\" 2>&1\"";
    if (std::system(command.c_str()) != 0 || !fs::exists(dump))
    {
        std::cerr << "  warning: Blender could not read " << blend.string() << ", the stock Hind kept" << std::endl;
        return false;
    }
    struct Removed
    {
        std::string texture;
        float p[3];
        bool gone = false;
    };
    struct Corner
    {
        float p[3], u, v, n[3];
    };
    struct Tri
    {
        std::string object;
        int texture;
        Corner c[3];
    };
    std::vector<Removed> removed;
    std::vector<Tri> added;
    std::map<int, std::string> stems;
    std::vector<std::array<float, 6>> barrels, moves;
    float boxHi[3] = {0, 0, 0}, viewHi[3] = {0, 0, 0};
    bool hasBox = false, hasViewBox = false;
    {
        std::ifstream in(dump);
        std::string line;
        while (std::getline(in, line))
        {
            if (line.size() < 2)
            {
                continue;
            }
            std::istringstream s(line.substr(2));
            switch (line[0])
            {
                case 'B':
                {
                    float lo[3];
                    s >> lo[0] >> lo[1] >> lo[2] >> boxHi[0] >> boxHi[1] >> boxHi[2];
                    hasBox = true;
                    break;
                }
                case 'R':
                {
                    Removed r;
                    int flag = 0;
                    s >> r.texture >> r.p[0] >> r.p[1] >> r.p[2] >> flag;
                    r.gone = flag != 0;
                    removed.push_back(r);
                    break;
                }
                case 'T':
                {
                    int n = 0;
                    s >> n;
                    std::string rest;
                    std::getline(s >> std::ws, rest);
                    stems[n] = Lower(rest.substr(0, rest.find('|')));
                    break;
                }
                case 'A':
                {
                    Tri t;
                    s >> t.object >> t.texture;
                    for (auto& c : t.c)
                    {
                        s >> c.p[0] >> c.p[1] >> c.p[2] >> c.u >> c.v >> c.n[0] >> c.n[1] >> c.n[2];
                    }
                    added.push_back(t);
                    break;
                }
                case 'C':
                {
                    float lo[3];
                    s >> lo[0] >> lo[1] >> lo[2] >> viewHi[0] >> viewHi[1] >> viewHi[2];
                    hasViewBox = true;
                    break;
                }
                case 'G':
                case 'H':
                {
                    std::array<float, 6> a{};
                    for (auto& x : a)
                    {
                        s >> x;
                    }
                    (line[0] == 'G' ? barrels : moves).push_back(a);
                    break;
                }
                default:
                    break;
            }
        }
    }
    if (!hasBox)
    {
        std::cerr << "  warning: " << blend.string() << " has no mi24_hind_LOD0_1m, the stock Hind kept" << std::endl;
        return false;
    }
    // the Mi-24V's edits (mi24_V.blend against the stock): what it took off and
    // put on
    std::vector<Removed> removedV;
    std::vector<Tri> addedV;
    std::map<int, std::string> stemsV;
    if (!blendV.empty() && fs::exists(blendV))
    {
        const fs::path dumpV = work / "mi24v.txt";
        fs::remove(dumpV);
        const std::string commandV = "\"\"" + blender.string() + "\" -b \"" + blendV.string() + "\" --python \"" +
                                     script.string() + "\" -- \"" + stockBlend.string() + "\" \"" + dumpV.string() +
                                     "\" > \"" + (work / "blenderv.log").string() + "\" 2>&1\"";
        if (std::system(commandV.c_str()) == 0 && fs::exists(dumpV))
        {
            std::ifstream in(dumpV);
            std::string line;
            while (std::getline(in, line))
            {
                if (line.size() < 2)
                {
                    continue;
                }
                std::istringstream s(line.substr(2));
                if (line[0] == 'R')
                {
                    Removed r;
                    int flag = 0;
                    s >> r.texture >> r.p[0] >> r.p[1] >> r.p[2] >> flag;
                    r.gone = flag != 0;
                    removedV.push_back(r);
                }
                else if (line[0] == 'T')
                {
                    int n = 0;
                    s >> n;
                    std::string rest;
                    std::getline(s >> std::ws, rest);
                    stemsV[n] = Lower(rest.substr(0, rest.find('|')));
                }
                else if (line[0] == 'A')
                {
                    Tri t;
                    s >> t.object >> t.texture;
                    for (auto& c : t.c)
                    {
                        s >> c.p[0] >> c.p[1] >> c.p[2] >> c.u >> c.v >> c.n[0] >> c.n[1] >> c.n[2];
                    }
                    addedV.push_back(t);
                }
            }
        }
        else
        {
            std::cerr << "  warning: Blender could not read " << blendV.string() << ", the Mi-24V as the stock" << std::endl;
        }
    }
    // Blender's frame to the file's: as the Mi-8's (the first LOD's box tops)
    float offset[3] = {0, 0, 0};
    {
        const std::vector<MLOD::WriterLod> probe = MLOD::OdolToMlod(stock.string());
        std::vector<bool> proxy(probe.front().points.size(), false);
        for (const auto& s : probe.front().selections)
        {
            for (size_t p = 0; s.name.rfind("proxy:", 0) == 0 && p < s.pointWeights.size() && p < proxy.size(); p++)
            {
                proxy[p] = proxy[p] || s.pointWeights[p] > 0;
            }
        }
        float hi[3] = {-1e9f, -1e9f, -1e9f};
        for (size_t i = 0; i < probe.front().points.size(); i++)
        {
            if (!proxy[i])
            {
                const auto& p = probe.front().points[i];
                hi[0] = std::max(hi[0], p.x), hi[1] = std::max(hi[1], p.y), hi[2] = std::max(hi[2], p.z);
            }
        }
        const float blendHi[3] = {boxHi[0], boxHi[2], boxHi[1]};
        for (int k = 0; k < 3; k++)
        {
            offset[k] = hi[k] - blendHi[k];
        }
    }
    auto toFile = [&](const float* b) { return MLOD::WriterLod::Point{b[0] + offset[0], b[2] + offset[1], b[1] + offset[2], 0}; };
    auto stemOf = [](const std::string& texture)
    {
        std::string t = Lower(texture);
        std::replace(t.begin(), t.end(), '\\', '/');
        return fs::path(t).stem().string();
    };
    // the pilot's view's points moved (the HUD's glass): each nearest the
    // stock's, within 3 mm (the import re-centred each LOD: the view's own
    // frame, by its box's tops)
    auto moveHud = [&](std::vector<MLOD::WriterLod>& lods)
    {
        int moved = 0;
        for (auto& lod : lods)
        {
            if (std::fabs(lod.resolution - 1100) > 1 || !hasViewBox)
            {
                continue;
            }
            std::vector<bool> proxy(lod.points.size(), false);
            for (const auto& s : lod.selections)
            {
                for (size_t p = 0; s.name.rfind("proxy:", 0) == 0 && p < s.pointWeights.size() && p < proxy.size(); p++)
                {
                    proxy[p] = proxy[p] || s.pointWeights[p] > 0;
                }
            }
            float hi[3] = {-1e9f, -1e9f, -1e9f};
            for (size_t i = 0; i < lod.points.size(); i++)
            {
                if (!proxy[i])
                {
                    hi[0] = std::max(hi[0], lod.points[i].x), hi[1] = std::max(hi[1], lod.points[i].y),
                    hi[2] = std::max(hi[2], lod.points[i].z);
                }
            }
            float view[3] = {hi[0] - viewHi[0], hi[1] - viewHi[2], hi[2] - viewHi[1]};
            // (the tops are only near: the view's file has parts its import has
            // not; the frame the moved points' stock places fit best, within 2 m)
            if (!moves.empty())
            {
                auto fits = [&](const float* off, const float* b)
                {
                    const float f[3] = {b[0] + off[0], b[2] + off[1], b[1] + off[2]};
                    for (const auto& q : lod.points)
                    {
                        if (std::fabs(q.x - f[0]) < 0.003f && std::fabs(q.y - f[1]) < 0.003f && std::fabs(q.z - f[2]) < 0.003f)
                        {
                            return true;
                        }
                    }
                    return false;
                };
                int best = 0;
                float bestOff[3] = {view[0], view[1], view[2]};
                const auto& h0 = moves.front();
                for (const auto& p : lod.points)
                {
                    const float cand[3] = {p.x - h0[0], p.y - h0[2], p.z - h0[1]};
                    if (std::fabs(cand[0] - view[0]) > 2 || std::fabs(cand[1] - view[1]) > 2 || std::fabs(cand[2] - view[2]) > 2)
                    {
                        continue;
                    }
                    int count = 0;
                    for (const auto& m : moves)
                    {
                        count += fits(cand, m.data()) ? 1 : 0;
                    }
                    if (count > best)
                    {
                        best = count, bestOff[0] = cand[0], bestOff[1] = cand[1], bestOff[2] = cand[2];
                    }
                }
                view[0] = bestOff[0], view[1] = bestOff[1], view[2] = bestOff[2];
            }
            auto inView = [&](const float* b) { return MLOD::WriterLod::Point{b[0] + view[0], b[2] + view[1], b[1] + view[2], 0}; };
            for (const auto& m : moves)
            {
                const auto from = inView(m.data()), to = inView(m.data() + 3);
                for (auto& p : lod.points)
                {
                    if (std::fabs(p.x - from.x) < 0.003f && std::fabs(p.y - from.y) < 0.003f && std::fabs(p.z - from.z) < 0.003f)
                    {
                        p.x = to.x, p.y = to.y, p.z = to.z;
                        moved++;
                    }
                }
            }
        }
        return moved;
    };
    auto write = [&](std::vector<MLOD::WriterLod> lods, const char* name)
    {
        CentreUnderRotor(lods, name);
        const auto bytes = MLOD::WriteMlod(lods);
        std::ofstream(data3d / name, std::ios::binary | std::ios::trunc)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    // (a stem's texture in the game: the stock models', else data\)
    std::map<std::string, std::string> textureOf;
    for (const fs::path& model : {stock, data3d / "mi17_hip.p3d"})
    {
        if (!fs::exists(model))
        {
            continue;
        }
        for (const auto& lod : MLOD::OdolToMlod(model.string()))
        {
            for (const auto& f : lod.faces)
            {
                if (!f.texture.empty())
                {
                    textureOf.emplace(stemOf(f.texture), f.texture);
                }
            }
        }
    }
    // A blend's edits put on a model: what goes, a face of a texture some of
    // whose faces were taken off, if the nearest of the stock import's faces
    // of its texture is one taken off (the import's geometry is not quite the
    // game's, nor are the lower LODs); what it put on, in the first LOD only
    // (everywhere: in every view; the 30 mm barrels always so)
    auto applyEdits = [&](std::vector<MLOD::WriterLod>& lods, const std::vector<Removed>& taken,
                          const std::vector<Tri>& put, std::map<int, std::string>& stemsOf, bool everywhere, int& gone,
                          int& putOn)
    {
        auto gameTexture = [&](int index)
        {
            const std::string stem = stemsOf.count(index) ? stemsOf[index] : std::string();
            return textureOf.count(stem) ? textureOf[stem] : std::string("data\\") + stem + ".pac";
        };
        std::set<std::string> removedTextures;
        std::map<std::string, std::vector<std::pair<MLOD::WriterLod::Point, bool>>> stockFaces;
        for (const auto& r : taken)
        {
            if (r.gone)
            {
                removedTextures.insert(Lower(r.texture));
            }
            stockFaces[Lower(r.texture)].push_back({toFile(r.p), r.gone});
        }
        for (auto& lod : lods)
        {
            const bool visual = lod.resolution < 100;
            const bool inside = lod.resolution > 950 && lod.resolution < 1300;
            if (!visual && !inside)
            {
                continue;
            }
            const bool first = &lod == &lods.front();
            std::vector<bool> drop(lod.faces.size(), false);
            for (size_t f = 0; f < lod.faces.size(); f++)
            {
                const auto& face = lod.faces[f];
                if (face.vertices.empty() || !removedTextures.count(stemOf(face.texture)))
                {
                    continue;
                }
                MLOD::WriterLod::Point c{0, 0, 0, 0};
                for (const auto& v : face.vertices)
                {
                    const auto& p = lod.points[v.point];
                    c.x += p.x / face.vertices.size(), c.y += p.y / face.vertices.size(), c.z += p.z / face.vertices.size();
                }
                float nearest = 1e9f;
                bool nearestGone = false;
                for (const auto& [p, wasGone] : stockFaces[stemOf(face.texture)])
                {
                    const float d = std::hypot(p.x - c.x, p.y - c.y, p.z - c.z);
                    if (d < nearest)
                    {
                        nearest = d, nearestGone = wasGone;
                    }
                }
                drop[f] = nearestGone && nearest < (first ? 0.3f : 0.6f);
            }
            std::vector<MLOD::WriterFace> kept;
            for (size_t f = 0; f < lod.faces.size(); f++)
            {
                if (!drop[f])
                {
                    kept.push_back(lod.faces[f]);
                }
                else
                {
                    gone++;
                }
            }
            for (auto& s : lod.selections)
            {
                std::vector<bool> faces;
                for (size_t f = 0; f < s.faces.size() && f < drop.size(); f++)
                {
                    if (!drop[f])
                    {
                        faces.push_back(s.faces[f]);
                    }
                }
                faces.resize(kept.size(), false);
                s.faces = faces;
            }
            lod.faces = kept;
            for (const auto& t : put)
            {
                if (!first && !everywhere && t.object.rfind("30mmBarrel", 0) != 0)
                {
                    continue;
                }
                MLOD::WriterFace face;
                face.texture = gameTexture(t.texture);
                for (const auto& c : t.c)
                {
                    MLOD::WriterVertex v;
                    v.point = static_cast<int>(lod.points.size());
                    v.normal = static_cast<int>(lod.normals.size());
                    v.u = c.u;
                    v.v = 1 - c.v;
                    lod.points.push_back(toFile(c.p));
                    lod.normals.push_back({c.n[0], c.n[2], c.n[1]});
                    face.vertices.push_back(v);
                }
                lod.faces.push_back(face);
                putOn++;
                for (auto& s : lod.selections)
                {
                    s.pointWeights.resize(lod.points.size(), 0.0f);
                    s.faces.resize(lod.faces.size(), false);
                }
            }
        }
    };
    // its rocket pods' mouths (the first LOD's faces textured hind_reketm_usti,
    // in groups along the wings) as the memory's "rocket pod <n>": the salvo
    // leaves from each (HelicopterAuto::FireWeapon)
    auto addPods = [&](std::vector<MLOD::WriterLod>& lods)
    {
        std::vector<std::array<float, 4>> mouths; // (x, y, z, faces)
        const MLOD::WriterLod& first = lods.front();
        for (const auto& face : first.faces)
        {
            if (stemOf(face.texture) != "hind_reketm_usti" || face.vertices.empty())
            {
                continue;
            }
            float c[3] = {0, 0, 0};
            for (const auto& v : face.vertices)
            {
                const auto& p = first.points[v.point];
                c[0] += p.x / face.vertices.size(), c[1] += p.y / face.vertices.size(), c[2] += p.z / face.vertices.size();
            }
            bool joined = false;
            for (auto& m : mouths)
            {
                if (std::fabs(m[0] / m[3] - c[0]) < 0.4f)
                {
                    m[0] += c[0], m[1] += c[1], m[2] += c[2], m[3] += 1;
                    joined = true;
                    break;
                }
            }
            if (!joined)
            {
                mouths.push_back({c[0], c[1], c[2], 1});
            }
        }
        std::sort(mouths.begin(), mouths.end(), [](const auto& a, const auto& b) { return a[0] / a[3] < b[0] / b[3]; });
        for (auto& lod : lods)
        {
            if (std::fabs(lod.resolution - 1e15f) > 1e13f)
            {
                continue;
            }
            for (size_t n = 0; n < mouths.size(); n++)
            {
                const auto& m = mouths[n];
                lod.points.push_back({m[0] / m[3], m[1] / m[3], m[2] / m[3], 0});
                lod.normals.push_back({0, 1, 0});
                for (auto& s : lod.selections)
                {
                    s.pointWeights.resize(lod.points.size(), 0.0f);
                }
                MLOD::WriterSelection s{"rocket pod " + std::to_string(n + 1), std::vector<float>(lod.points.size(), 0.0f),
                                        std::vector<bool>(lod.faces.size(), false)};
                s.pointWeights.back() = 1;
                lod.selections.push_back(s);
            }
        }
        return static_cast<int>(mouths.size());
    };
    // the Mi-24V: the stock Hind, its HUD as the Mi-24P's, its own edits
    // (mi24_V.blend: the inner Shturms' rails off, rocket pods on) in every view
    {
        std::vector<MLOD::WriterLod> lods = MLOD::OdolToMlod(stock.string());
        const int moved = moveHud(lods);
        int goneV = 0, putV = 0;
        if (!removedV.empty() || !addedV.empty())
        {
            applyEdits(lods, removedV, addedV, stemsV, true, goneV, putV);
        }
        std::cout << "Mi-24V: " << addPods(lods) << " rocket pods" << std::endl;
        write(lods, "gr_mi24v.p3d");
        std::cout << "Mi-24V: its HUD's glass moved (" << moved << " points); " << goneV << " faces taken off, " << putV
                  << " put on" << std::endl;
    }
    // the Mi-24P
    std::vector<MLOD::WriterLod> lods = MLOD::OdolToMlod(stock.string());
    moveHud(lods);
    int gone = 0, put = 0;
    applyEdits(lods, removed, added, stems, false, gone, put);
    // the gun at the barrels: its muzzle their front, its breech their back
    if (!barrels.empty())
    {
        float front[3] = {0, 0, 0}, back[3] = {0, 0, 0};
        for (const auto& b : barrels)
        {
            const float x = (b[0] + b[3]) * 0.5f / barrels.size(), z = (b[2] + b[5]) * 0.5f / barrels.size();
            front[0] += x, front[2] += z, back[0] += x, back[2] += z;
            front[1] += b[1] / barrels.size(), back[1] += b[4] / barrels.size();
        }
        const auto muzzle = toFile(front), breech = toFile(back);
        for (auto& lod : lods)
        {
            if (std::fabs(lod.resolution - 1e15f) > 1e13f)
            {
                continue;
            }
            for (const auto& s : lod.selections)
            {
                const bool isMuzzle = Lower(s.name) == "usti hlavne", isBreech = Lower(s.name) == "konec hlavne";
                for (size_t p = 0; (isMuzzle || isBreech) && p < s.pointWeights.size() && p < lod.points.size(); p++)
                {
                    if (s.pointWeights[p] > 0)
                    {
                        const auto& to = isMuzzle ? muzzle : breech;
                        lod.points[p].x = to.x, lod.points[p].y = to.y, lod.points[p].z = to.z;
                    }
                }
            }
        }
        std::cout << "Mi-24P: the 30 mm's muzzle at (" << muzzle.x << ", " << muzzle.y << ", " << muzzle.z << ")" << std::endl;
    }
    std::cout << "Mi-24P: " << addPods(lods) << " rocket pods" << std::endl;
    write(lods, "gr_mi24p.p3d");
    std::cout << "Mi-24P: the chin turret taken off (" << gone << " faces), " << put << " faces put on" << std::endl;
    builtP = true;
    return true;
}

namespace Brdm2
{
// Every mesh of brdm2.blend, as Blender has it:
//   T n stem|path          a texture
//   O name                 a mesh, then its
//   F tex (x y z u v nx ny nz flash)*3   triangles (flash: the corner is in
//                          its "zasleh" group)
//   E name x y z           an empty
const char* DumpScript = R"PY(
import bpy, sys, re
out = sys.argv[sys.argv.index("--") + 1]
lines = []
textures = {}
def stem_of(mat):
    if mat and mat.use_nodes:
        for n in mat.node_tree.nodes:
            if n.type == 'TEX_IMAGE' and n.image:
                s = re.sub(r"\.\d{3}$", "", n.image.name.lower())
                for ext in (".paa", ".pac", ".png", ".tga", ".jpg"):
                    if s.endswith(ext):
                        s = s[:-4]
                return s, (bpy.path.abspath(n.image.filepath) if n.image.filepath else "")
    return "", ""
def tex_of(mat):
    stem, path = stem_of(mat)
    if not stem:
        return -1
    key = (stem, path)
    if key not in textures:
        textures[key] = len(textures)
        lines.append("T %d %s|%s" % (textures[key], stem, path))
    return textures[key]
for ob in bpy.data.objects:
    if ob.type == 'EMPTY':
        p = ob.matrix_world.translation
        lines.append("E %s %r %r %r" % (ob.name, p.x, p.y, p.z))
        continue
    if ob.type != 'MESH':
        continue
    m = ob.matrix_world
    nm = m.to_3x3().inverted().transposed()
    me = ob.data
    me.calc_loop_triangles()
    uv = me.uv_layers.active.data if me.uv_layers.active else None
    flip = m.determinant() < 0
    flash = ob.vertex_groups.get("zasleh")
    lines.append("O %s" % ob.name)
    lines.append("P %r %r %r" % tuple(m.translation))
    for t in me.loop_triangles:
        mat = ob.material_slots[t.material_index].material if t.material_index < len(ob.material_slots) else None
        parts = [tex_of(mat)]
        loops = list(t.loops)
        if flip:
            loops = [loops[0], loops[2], loops[1]]
        for l in loops:
            vi = me.loops[l].vertex_index
            v = m @ me.vertices[vi].co
            u, w = uv[l].uv if uv else (0.0, 0.0)
            n = (nm @ me.corner_normals[l].vector).normalized()
            f = 1 if flash and any(g.group == flash.index and g.weight > 0 for g in me.vertices[vi].groups) else 0
            parts += [v.x, v.y, v.z, u, w, n.x, n.y, n.z, f]
        lines.append("F " + " ".join(repr(x) for x in parts))
with open(out, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
)PY";
} // namespace Brdm2

// The AH-64D (gr_ah64d.p3d): the stock AH-64 (AddOns\Apac.pbo, apac.p3d)
// with its pilot's front panel the Longbow's, the two MFDs the addon's own
// textures carry (apach_kokpit1, apach_kokpit2: the coaming's frame was
// already cut from them): the A's panel in the pilot's view (its screens,
// gauges, the HSI) taken off, the two textures put up as the panel in its
// place, the left MFD's glass a face of its own (its own copy of the
// texture, gr\ah64d\mfd_l.paa) for the gunner's sight's picture (pipScreen),
// the right MFD the moving map (mapScreen, on apach_kokpit2). True if made.
bool BuildAh64d(const fs::path& cwaDir, const fs::path& data3d, const fs::path& staging)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    const fs::path addon = cwaDir / "AddOns" / "Apac.pbo";
    if (!fs::exists(addon))
    {
        std::cout << "AH-64D: no Apac.pbo, left out" << std::endl;
        return false;
    }
    const fs::path work = staging.parent_path() / "ah64dparts";
    fs::create_directories(work);
    PboCommand::Extract(addon.string(), work.string(), "apac.p3d");
    PboCommand::Extract(addon.string(), work.string(), "apach_kokpit1.paa");
    PboCommand::Extract(addon.string(), work.string(), "apach_kokpit2.paa");
    fs::path stock, mfd, right;
    for (const auto& e : fs::recursive_directory_iterator(work))
    {
        const std::string name = Lower(e.path().filename().string());
        if (name == "apac.p3d")
        {
            stock = e.path();
        }
        else if (name == "apach_kokpit1.paa")
        {
            mfd = e.path();
        }
        else if (name == "apach_kokpit2.paa")
        {
            right = e.path();
        }
    }
    // (the panel's pictures: where they show its background, left out)
    const Poseidon::DecodedImage kokpit1 = mfd.empty() ? Poseidon::DecodedImage() : Poseidon::DecodePAAFile(mfd.string());
    const Poseidon::DecodedImage kokpit2 = right.empty() ? Poseidon::DecodedImage() : Poseidon::DecodePAAFile(right.string());
    if (stock.empty() || mfd.empty())
    {
        std::cerr << "  warning: no apac.p3d or apach_kokpit1.paa in " << addon.string() << ", the AH-64D is left out"
                  << std::endl;
        return false;
    }
    std::vector<MLOD::WriterLod> lods = MLOD::OdolToMlod(stock.string());
    // the panel: the textures' u across (kokpit1 the left half, kokpit2 the
    // right, mirrored about the cockpit's middle, x -0.5785), v down it, on
    // the A's panel's plane (leaning back 0.28 m a metre), a little behind it
    // so the frame stands proud of it
    // (the pilot's left the model's +x: kokpit1 on that side, read left to
    // right as he sees it; the coaming's own strips are the other way round,
    // which showed the panel mirrored)
    const float seam = -0.5785f;
    auto xLeft = [seam](float u) { return 2 * seam - (-1.002f + (u - 0.034f) / 2.236f); };
    auto xRight = [seam](float u) { return 2 * seam - (-0.176f - (0.919f - u) / 2.236f); };
    auto yOf = [](float v) { return 2.330f - 0.391f * v; };
    auto zOf = [](float y, float ahead) { return -0.02f + ahead - (y - 2.085f) * 0.28f; };
    const char* panelTextures[] = {"apach_podsvit", "cobra_palubka_rucky", "cobra_kokpit_pristr", "apach_kokp3",
                                   "apach_kokp4", "apach_pal_pil", "blck_sum"};
    int taken = 0, put = 0;
    for (auto& lod : lods)
    {
        if (std::fabs(lod.resolution - MLOD::LodViewPilot) > 1)
        {
            continue;
        }
        std::vector<bool> drop(lod.faces.size(), false);
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            const auto& face = lod.faces[f];
            const std::string tex = Lower(face.texture);
            bool panel = false;
            for (const char* t : panelTextures)
            {
                panel = panel || tex.find(t) != std::string::npos;
            }
            if (!panel || face.vertices.empty())
            {
                continue;
            }
            float c[3] = {0, 0, 0};
            for (const auto& v : face.vertices)
            {
                const auto& p = lod.points[v.point];
                c[0] += p.x, c[1] += p.y, c[2] += p.z;
            }
            for (float& x : c)
            {
                x /= static_cast<float>(face.vertices.size());
            }
            if (c[0] > -1.0f && c[0] < -0.17f && c[1] > 1.98f && c[1] < 2.36f && c[2] > -0.13f && c[2] < 0.05f)
            {
                drop[f] = true;
                taken++;
            }
        }
        std::vector<MLOD::WriterFace> kept;
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            if (!drop[f])
            {
                kept.push_back(lod.faces[f]);
            }
        }
        for (auto& s : lod.selections)
        {
            std::vector<bool> faces;
            for (size_t f = 0; f < s.faces.size() && f < drop.size(); f++)
            {
                if (!drop[f])
                {
                    faces.push_back(s.faces[f]);
                }
            }
            faces.resize(kept.size(), false);
            s.faces = faces;
        }
        lod.faces = kept;
        // a quad (u0..u1, v0..v1 of the texture), both ways round
        const float nl = std::sqrt(1 + 0.28f * 0.28f);
        auto quad = [&](const std::string& texture, float u0, float u1, float v0, float v1, bool left, float ahead)
        {
            const float us[4] = {u0, u1, u1, u0}, vs[4] = {v0, v0, v1, v1};
            for (int side = 0; side < 2; side++)
            {
                MLOD::WriterFace face;
                face.texture = texture;
                for (int k = 0; k < 4; k++)
                {
                    const int i = side ? 3 - k : k;
                    const float y = yOf(vs[i]);
                    MLOD::WriterVertex v;
                    v.point = static_cast<int>(lod.points.size());
                    v.normal = static_cast<int>(lod.normals.size());
                    v.u = us[i];
                    v.v = vs[i];
                    lod.points.push_back({left ? xLeft(us[i]) : xRight(us[i]), y, zOf(y, ahead), 0});
                    const float s = side ? -1.0f : 1.0f;
                    lod.normals.push_back({0, s * 0.28f / nl, s * 1 / nl});
                    face.vertices.push_back(v);
                }
                lod.faces.push_back(face);
                put++;
            }
        };
        const float uSeamLeft = 0.034f + (1.002f + seam) * 2.236f, uSeamRight = 0.919f - (-0.176f - seam) * 2.236f;
        // each half as a grid of small quads, the cells outside the panel's
        // own outline left out: the flat grey background and the canopy's post
        // drawn round the coaming's curve at its outer top corner. Found on
        // kokpit1's picture (flooding from its outer edge and top over smooth
        // cells; the coaming's bright, shaded tube stops it), kokpit2's the
        // same mirrored (its u 0.953 less kokpit1's)
        constexpr int Cells = 32;
        std::vector<char> outside(Cells * Cells, 0);
        if (kokpit1.valid())
        {
            std::vector<double> sd(Cells * Cells, 1.0);
            for (int j = 0; j < Cells; j++)
            {
                for (int i = 0; i < Cells; i++)
                {
                    const int x0 = i * kokpit1.width / Cells, x1 = std::max(x0 + 1, (i + 1) * kokpit1.width / Cells);
                    const int y0 = j * kokpit1.height / Cells, y1 = std::max(y0 + 1, (j + 1) * kokpit1.height / Cells);
                    double sum = 0, sum2 = 0;
                    int n = 0;
                    for (int y = y0; y < y1; y++)
                    {
                        for (int x = x0; x < x1; x++)
                        {
                            const uint8_t* p = &kokpit1.rgba[(static_cast<size_t>(y) * kokpit1.width + x) * 4];
                            const double l = (0.3 * p[0] + 0.59 * p[1] + 0.11 * p[2]) / 255.0;
                            sum += l, sum2 += l * l, n++;
                        }
                    }
                    const double mean = sum / std::max(n, 1);
                    sd[j * Cells + i] = std::sqrt(std::max(0.0, sum2 / std::max(n, 1) - mean * mean));
                }
            }
            auto smooth = [&](int i, int j) { return j < Cells * 6 / 10 && sd[j * Cells + i] < 0.07; };
            std::vector<int> stack;
            for (int j = 0; j < Cells; j++)
            {
                if (smooth(0, j))
                {
                    stack.push_back(j * Cells);
                }
            }
            for (int i = 0; i < Cells / 3; i++)
            {
                if (smooth(i, 0))
                {
                    stack.push_back(i);
                }
            }
            while (!stack.empty())
            {
                const int c = stack.back();
                stack.pop_back();
                if (outside[c])
                {
                    continue;
                }
                outside[c] = 1;
                const int i = c % Cells, j = c / Cells;
                const int next[4][2] = {{i - 1, j}, {i + 1, j}, {i, j - 1}, {i, j + 1}};
                for (const auto& nb : next)
                {
                    if (nb[0] >= 0 && nb[0] < Cells && nb[1] >= 0 && nb[1] < Cells && smooth(nb[0], nb[1]) &&
                        !outside[nb[1] * Cells + nb[0]])
                    {
                        stack.push_back(nb[1] * Cells + nb[0]);
                    }
                }
            }
        }
        (void)kokpit2;
        auto outsideAt = [&](float u1, int j)
        {
            const int i = static_cast<int>(std::floor(u1 * Cells));
            return i >= 0 && i < Cells && outside[j * Cells + i];
        };
        auto panel = [&](const std::string& texture, float u0, float u1, bool left)
        {
            const int n = std::max(1, static_cast<int>(std::lround((u1 - u0) * Cells)));
            for (int j = 0; j < Cells; j++)
            {
                for (int i = 0; i < n; i++)
                {
                    const float a0 = u0 + (u1 - u0) * i / n, a1 = u0 + (u1 - u0) * (i + 1) / n;
                    const float mid = (a0 + a1) * 0.5f;
                    if (outsideAt(left ? mid : 0.953f - mid, j))
                    {
                        continue;
                    }
                    const float b0 = static_cast<float>(j) / Cells, b1 = static_cast<float>(j + 1) / Cells;
                    quad(texture, a0, a1, b0, b1, left, 0);
                }
            }
        };
        panel("apac\\apach_kokpit1.paa", 0, uSeamLeft, true);
        panel("apac\\apach_kokpit2.paa", uSeamRight, 1, false);
        quad("gr\\ah64d\\mfd_l.paa", 0.555f, 0.879f, 0.426f, 0.793f, true, 0.002f);
        for (auto& s : lod.selections)
        {
            s.pointWeights.resize(lod.points.size(), 0.0f);
            s.faces.resize(lod.faces.size(), false);
        }
    }
    if (taken == 0 || put == 0)
    {
        std::cerr << "  warning: the AH-64's pilot's panel not found, the AH-64D is left out" << std::endl;
        return false;
    }
    fs::create_directories(staging / "ah64d");
    fs::copy_file(mfd, staging / "ah64d" / "mfd_l.paa", fs::copy_options::overwrite_existing);
    CentreUnderRotor(lods, "AH-64D");
    const auto bytes = MLOD::WriteMlod(lods);
    std::ofstream(data3d / "gr_ah64d.p3d", std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::cout << "AH-64D: gr_ah64d.p3d (the A's panel's " << taken << " faces off, the Longbow's MFDs on)" << std::endl;
    return true;
}

// The BRDM-2 with its BPU turret (gr_brdm2.p3d): Yev's brdm2.blend (the
// models folder: one LOD, the game's frame) its outside, with the stock
// BRDM's (AddOns\Brmd.pbo, brmd.p3d) proxies; its view from inside the stock
// one with the turret's parts put in; its geometries the stock ones with a
// box for the turret. The turret (Turret and all on it: OtocVez) turns about
// its origin; the cradle, the KPVT and the PKT, their boxes and rounds
// (OtocHlaven) elevate about the cradle's. The rounds (Round<n>: the PKT's,
// round<n>; Round<n>.001: the KPVT's, round<n>_2) go as the belts run out.
// The sight's eye (gunnerview) at the empty Sight_View, moving with the guns
// (the 1PZ's mirror is linked to them). True if made.
bool BuildBrdm2(const fs::path& cwaDir, const fs::path& data3d, const fs::path& staging)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    const fs::path blend = GModelFolder.empty() ? fs::path() : GModelFolder / "brdm2.blend";
    const fs::path addon = cwaDir / "AddOns" / "Brmd.pbo";
    if (blend.empty() || !fs::exists(blend) || !fs::exists(addon))
    {
        std::cout << "BRDM-2: no brdm2.blend in the models folder (or no Brmd.pbo), left out" << std::endl;
        return false;
    }
    const fs::path blender = FindBlender();
    if (blender.empty())
    {
        std::cerr << "  warning: Blender not found, the BRDM-2 is left out" << std::endl;
        return false;
    }
    const fs::path work = staging.parent_path() / "brdm2parts";
    fs::create_directories(work);
    PboCommand::Extract(addon.string(), work.string(), "brmd.p3d");
    fs::path stock = work / "brmd.p3d";
    if (!fs::exists(stock))
    {
        for (const auto& e : fs::recursive_directory_iterator(work))
        {
            if (Lower(e.path().filename().string()) == "brmd.p3d")
            {
                stock = e.path();
            }
        }
    }
    if (!fs::exists(stock))
    {
        std::cerr << "  warning: no brmd.p3d in " << addon.string() << ", the BRDM-2 is left out" << std::endl;
        return false;
    }
    const fs::path script = work / "brdm2_dump.py", dump = work / "brdm2.txt";
    std::ofstream(script) << Brdm2::DumpScript;
    fs::remove(dump);
    const std::string command = "\"\"" + blender.string() + "\" -b \"" + blend.string() + "\" --python \"" + script.string() +
                                "\" -- \"" + dump.string() + "\" > \"" + (work / "blender.log").string() + "\" 2>&1\"";
    if (std::system(command.c_str()) != 0 || !fs::exists(dump))
    {
        std::cerr << "  warning: Blender could not read " << blend.string() << ", the BRDM-2 is left out" << std::endl;
        return false;
    }
    struct Corner
    {
        float p[3], u, v, n[3];
        bool flash;
    };
    struct Tri
    {
        int texture;
        Corner c[3];
    };
    struct Part
    {
        std::string name;
        float origin[3] = {0, 0, 0};
        std::vector<Tri> tris;
    };
    std::vector<Part> parts;
    std::map<int, std::pair<std::string, std::string>> images;
    std::map<std::string, std::array<float, 3>> empties;
    {
        std::ifstream in(dump);
        std::string line;
        while (std::getline(in, line))
        {
            if (line.size() < 2)
            {
                continue;
            }
            std::istringstream s(line.substr(2));
            if (line[0] == 'T')
            {
                int n = 0;
                s >> n;
                std::string rest;
                std::getline(s >> std::ws, rest);
                const size_t bar = rest.find('|');
                images[n] = {Lower(rest.substr(0, bar)), bar == std::string::npos ? "" : rest.substr(bar + 1)};
            }
            else if (line[0] == 'O')
            {
                parts.push_back({line.substr(2), {0, 0, 0}, {}});
            }
            else if (line[0] == 'P' && !parts.empty())
            {
                s >> parts.back().origin[0] >> parts.back().origin[1] >> parts.back().origin[2];
            }
            else if (line[0] == 'E')
            {
                std::string name;
                std::array<float, 3> p{};
                s >> name >> p[0] >> p[1] >> p[2];
                empties[name] = p;
            }
            else if (line[0] == 'F' && !parts.empty())
            {
                Tri t{};
                s >> t.texture;
                for (auto& c : t.c)
                {
                    int f = 0;
                    s >> c.p[0] >> c.p[1] >> c.p[2] >> c.u >> c.v >> c.n[0] >> c.n[1] >> c.n[2] >> f;
                    c.flash = f != 0;
                }
                parts.back().tris.push_back(t);
            }
        }
    }
    // Blender's frame (the OBJ import's: x, -z, y) to the game's
    auto toFile = [](const float* b) { return MLOD::WriterLod::Point{b[0], b[2], -b[1], 0}; };
    auto toFileV = [](const std::array<float, 3>& b) { return MLOD::WriterLod::Point{b[0], b[2], -b[1], 0}; };
    std::vector<MLOD::WriterLod> lods = MLOD::OdolToMlod(stock.string());
    // textures: the stock model's own, else the blend's picture as gr\v\brdm2_<stem>.paa
    std::map<std::string, std::string> textureOf;
    auto stemOf = [](const std::string& texture)
    {
        std::string t = Lower(texture);
        std::replace(t.begin(), t.end(), '\\', '/');
        return fs::path(t).stem().string();
    };
    for (const auto& lod : lods)
    {
        for (const auto& f : lod.faces)
        {
            if (!f.texture.empty())
            {
                textureOf.emplace(stemOf(f.texture), f.texture);
            }
        }
    }
    auto gameTexture = [&](int index) -> std::string
    {
        if (!images.count(index))
        {
            return std::string();
        }
        const auto& [stem, path] = images[index];
        if (textureOf.count(stem))
        {
            return textureOf[stem];
        }
        fs::path file = path;
        if (file.empty() || !fs::exists(file))
        {
            file = blend.parent_path() / fs::path(path).filename();
        }
        const Poseidon::Image img = fs::exists(file) ? Poseidon::Image::FromFile(file.string()).ToRGBA() : Poseidon::Image();
        if (!img.valid())
        {
            std::cerr << "  warning: BRDM-2 texture " << stem << " (" << path << ") not found" << std::endl;
            textureOf[stem] = std::string();
            return std::string();
        }
        fs::create_directories(staging / "v");
        // (a face's texture name: 31 characters at most; gr\v\b2_<stem>.paa)
        const std::string shortName = "b2_" + stem.substr(0, 31 - 12);
        Poseidon::PAAEncoder::WritePAA((staging / "v" / (shortName + ".paa")).string(), img, Poseidon::PixelFormat::DXT1);
        textureOf[stem] = std::string(R"(gr\v\)") + shortName + ".paa";
        return textureOf[stem];
    };
    // which part is what: the turret and all on it turn; the cradle, the guns,
    // their boxes and rounds elevate too
    auto lowerName = [](std::string n) { return Lower(n); };
    auto onTurret = [&](const std::string& name)
    {
        const std::string n = lowerName(name);
        return n == "turret" || n == "cradle" || n == "kpvt" || n == "pkt" || n.rfind("ammobox", 0) == 0 || n.rfind("round", 0) == 0;
    };
    auto onCradle = [&](const std::string& name) { return onTurret(name) && lowerName(name) != "turret"; };
    auto ownSelection = [&](const std::string& name) -> std::string
    {
        const std::string n = lowerName(name);
        if (n == "ammoboxpkt")
        {
            return "ammobox";
        }
        if (n == "ammoboxkpv")
        {
            return "ammobox_2";
        }
        if (n.rfind("round", 0) == 0)
        {
            const size_t dot = n.find('.');
            return dot == std::string::npos ? n : n.substr(0, dot) + "_2";
        }
        return std::string();
    };
    auto sel = [](MLOD::WriterLod& lod, const std::string& name) -> MLOD::WriterSelection&
    {
        for (auto& s : lod.selections)
        {
            if (s.name == name)
            {
                return s;
            }
        }
        lod.selections.push_back({name, std::vector<float>(lod.points.size(), 0.0f), std::vector<bool>(lod.faces.size(), false)});
        return lod.selections.back();
    };
    auto growSelections = [](MLOD::WriterLod& lod)
    {
        for (auto& s : lod.selections)
        {
            s.pointWeights.resize(lod.points.size(), 0.0f);
            s.faces.resize(lod.faces.size(), false);
        }
        if (!lod.mass.empty())
        {
            lod.mass.resize(lod.points.size(), 0.0f);
        }
    };
    // puts a part's triangles in `lod`, in its selections; `wheel` names a
    // wheel's selection for a triangle (or none)
    auto putPart = [&](MLOD::WriterLod& lod, const Part& part, const std::function<std::string(const Tri&)>& wheel)
    {
        const bool turret = onTurret(part.name), cradle = onCradle(part.name);
        const std::string own = ownSelection(part.name);
        const bool gun = lowerName(part.name) == "pkt" || lowerName(part.name) == "kpvt";
        for (const auto& t : part.tris)
        {
            const bool flash = t.c[0].flash && t.c[1].flash && t.c[2].flash;
            if (flash && !gun)
            {
                continue; // (a muzzle flash it came with)
            }
            MLOD::WriterFace face;
            face.texture = gameTexture(t.texture);
            if (face.texture.empty())
            {
                continue; // (untextured: the stock model's old proxy triangles it came with)
            }
            // (the frame a turn, not a mirror: the corners the other way round, as
            // the game winds its faces)
            for (const int k : {0, 2, 1})
            {
                const auto& c = t.c[k];
                MLOD::WriterVertex v;
                v.point = static_cast<int>(lod.points.size());
                v.normal = static_cast<int>(lod.normals.size());
                v.u = c.u;
                v.v = 1 - c.v;
                lod.points.push_back(toFile(c.p));
                lod.normals.push_back({c.n[0], c.n[2], -c.n[1]});
                face.vertices.push_back(v);
            }
            lod.faces.push_back(face);
            std::vector<std::string> in;
            if (turret)
            {
                in.push_back("OtocVez");
            }
            if (cradle)
            {
                in.push_back("OtocHlaven");
            }
            if (!own.empty())
            {
                in.push_back(own);
            }
            if (flash)
            {
                in.push_back("zasleh");
            }
            const std::string w = wheel ? wheel(t) : std::string();
            if (!w.empty())
            {
                in.push_back(w);
            }
            for (const auto& name : in)
            {
                sel(lod, name);
            }
            growSelections(lod);
            for (const auto& name : in)
            {
                auto& s = sel(lod, name);
                s.faces.back() = true;
                for (size_t k = lod.points.size() - 3; k < lod.points.size(); k++)
                {
                    s.pointWeights[k] = 1;
                }
            }
        }
    };
    // the outside: the blend's parts, the stock first LOD's proxies and its
    // wheels' selections (the blend's wheel faces given to the nearest stock wheel)
    MLOD::WriterLod outside;
    outside.resolution = lods.front().resolution;
    std::map<std::string, MLOD::WriterLod::Point> wheels;
    {
        const MLOD::WriterLod& first = lods.front();
        for (const auto& s : first.selections)
        {
            const std::string n = Lower(s.name);
            if (n == "levy predni" || n == "levy zadni" || n == "pravy predni" || n == "pravy zadni")
            {
                float c[3] = {0, 0, 0};
                int k = 0;
                for (size_t p = 0; p < s.pointWeights.size() && p < first.points.size(); p++)
                {
                    if (s.pointWeights[p] > 0)
                    {
                        c[0] += first.points[p].x, c[1] += first.points[p].y, c[2] += first.points[p].z;
                        k++;
                    }
                }
                if (k > 0)
                {
                    wheels[s.name] = {c[0] / k, c[1] / k, c[2] / k, 0};
                }
            }
        }
        // (the proxies: their triangles and selections)
        for (const auto& s : first.selections)
        {
            if (s.name.rfind("proxy:", 0) != 0)
            {
                continue;
            }
            for (size_t f = 0; f < s.faces.size() && f < first.faces.size(); f++)
            {
                if (!s.faces[f])
                {
                    continue;
                }
                MLOD::WriterFace face = first.faces[f];
                for (auto& v : face.vertices)
                {
                    const int p = v.point;
                    v.point = static_cast<int>(outside.points.size());
                    v.normal = static_cast<int>(outside.normals.size());
                    outside.points.push_back(first.points[p]);
                    outside.normals.push_back({0, 1, 0});
                }
                outside.faces.push_back(face);
                auto& own = sel(outside, s.name);
                growSelections(outside);
                own.faces.back() = true;
                for (size_t k = outside.points.size() - face.vertices.size(); k < outside.points.size(); k++)
                {
                    own.pointWeights[k] = 1;
                }
            }
        }
    }
    auto wheelOf = [&](const Tri& t) -> std::string
    {
        const std::string stem = images.count(t.texture) ? images[t.texture].first : std::string();
        if (stem.rfind("brmdkolo", 0) != 0 || stem == "brmdkolokolo")
        {
            return std::string();
        }
        MLOD::WriterLod::Point c{0, 0, 0, 0};
        for (const auto& k : t.c)
        {
            const auto p = toFile(k.p);
            c.x += p.x / 3, c.y += p.y / 3, c.z += p.z / 3;
        }
        std::string best;
        float bestD = 0.8f;
        for (const auto& [name, w] : wheels)
        {
            const float d = std::hypot(c.x - w.x, c.y - w.y, c.z - w.z);
            if (d < bestD)
            {
                bestD = d, best = name;
            }
        }
        return best;
    };
    for (const auto& part : parts)
    {
        putPart(outside, part, wheelOf);
    }
    // the LODs: the outside the first, no other outside ones; the view from
    // inside the stock one with the turret's parts; the geometries with a box
    // for the turret; the memory with the turret's points
    std::vector<MLOD::WriterLod> out;
    out.push_back(outside);
    MLOD::WriterFace gunnerProxy;
    std::string gunnerProxyName;
    std::vector<MLOD::WriterLod::Point> gunnerProxyPoints;
    MLOD::WriterLod::Point turretLo{1e9f, 1e9f, 1e9f, 0}, turretHi{-1e9f, -1e9f, -1e9f, 0};
    for (const auto& part : parts)
    {
        if (lowerName(part.name) != "turret")
        {
            continue;
        }
        for (const auto& t : part.tris)
        {
            for (const auto& c : t.c)
            {
                const auto p = toFile(c.p);
                turretLo.x = std::min(turretLo.x, p.x), turretLo.y = std::min(turretLo.y, p.y), turretLo.z = std::min(turretLo.z, p.z);
                turretHi.x = std::max(turretHi.x, p.x), turretHi.y = std::max(turretHi.y, p.y), turretHi.z = std::max(turretHi.z, p.z);
            }
        }
    }
    auto addBox = [&](MLOD::WriterLod& lod)
    {
        const size_t first = lod.points.size();
        for (int i = 0; i < 8; i++)
        {
            lod.points.push_back({i & 1 ? turretHi.x : turretLo.x, i & 2 ? turretHi.y : turretLo.y, i & 4 ? turretHi.z : turretLo.z, 0});
            lod.normals.push_back({0, 1, 0});
        }
        static const int quads[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};
        const size_t firstFace = lod.faces.size();
        for (const auto& q : quads)
        {
            MLOD::WriterFace face;
            for (int k : q)
            {
                MLOD::WriterVertex v;
                v.point = static_cast<int>(first + k);
                v.normal = static_cast<int>(first + k);
                face.vertices.push_back(v);
            }
            lod.faces.push_back(face);
        }
        int component = 1;
        for (const auto& s : lod.selections)
        {
            if (Lower(s.name).rfind("component", 0) == 0)
            {
                component = std::max(component, std::atoi(s.name.c_str() + 9) + 1);
            }
        }
        char name[16];
        snprintf(name, sizeof(name), "Component%02d", component);
        std::vector<std::string> in = {"OtocVez", name};
        for (const auto& n : in)
        {
            sel(lod, n);
        }
        growSelections(lod);
        if (!lod.mass.empty())
        {
            for (size_t p = first; p < lod.points.size(); p++)
            {
                lod.mass[p] = 25; // (the turret: 200 kg)
            }
        }
        for (const auto& n : in)
        {
            auto& s = sel(lod, n);
            for (size_t f = firstFace; f < lod.faces.size(); f++)
            {
                s.faces[f] = true;
            }
            for (size_t p = first; p < lod.points.size(); p++)
            {
                s.pointWeights[p] = 1;
            }
        }
    };
    for (auto& lod : lods)
    {
        if (lod.resolution < 100)
        {
            continue; // (the outside ones: the blend's one instead)
        }
        if (lod.resolution > 950 && lod.resolution < 1300)
        {
            for (const auto& part : parts)
            {
                if (onTurret(part.name))
                {
                    putPart(lod, part, nullptr);
                }
            }
            // the gunner (the stock interior's zsugunner, unused there): his head
            // at the sight's ocular (the empty Sight_Ocular; his seat GunnerHead
            // below it), turning with the turret; the outside view gets him too
            if (empties.count("Sight_Ocular"))
            {
                constexpr float GunnerHead = 0.8f;
                const auto ocular = toFileV(empties["Sight_Ocular"]);
                // (the stock zsugunner has no triangle: his made from the driver's,
                // which faces ahead as the turret does at rest)
                auto pointsOf = [&](const MLOD::WriterSelection& s)
                {
                    std::vector<size_t> idx;
                    for (size_t p = 0; p < s.pointWeights.size() && p < lod.points.size(); p++)
                    {
                        if (s.pointWeights[p] > 0)
                        {
                            idx.push_back(p);
                        }
                    }
                    return idx;
                };
                bool hasGunner = false;
                const MLOD::WriterSelection* driver = nullptr;
                for (const auto& s : lod.selections)
                {
                    const std::string n = Lower(s.name);
                    if (n.rfind("proxy:zsugunner", 0) == 0 && pointsOf(s).size() == 3)
                    {
                        hasGunner = true;
                    }
                    if (n.rfind("proxy:v3sdriver", 0) == 0 && pointsOf(s).size() == 3)
                    {
                        driver = &s;
                    }
                }
                if (!hasGunner && driver)
                {
                    const std::vector<size_t> from = pointsOf(*driver);
                    int driverFace = -1;
                    for (size_t f = 0; f < driver->faces.size() && f < lod.faces.size(); f++)
                    {
                        if (driver->faces[f])
                        {
                            driverFace = static_cast<int>(f);
                        }
                    }
                    if (driverFace >= 0)
                    {
                        MLOD::WriterFace face = lod.faces[driverFace];
                        for (auto& v : face.vertices)
                        {
                            const int p = v.point;
                            v.point = static_cast<int>(lod.points.size());
                            v.normal = static_cast<int>(lod.normals.size());
                            lod.points.push_back(lod.points[p]);
                            lod.normals.push_back({0, 1, 0});
                        }
                        lod.faces.push_back(face);
                        // (an empty zsugunner selection the stock one left: dropped)
                        lod.selections.erase(std::remove_if(lod.selections.begin(), lod.selections.end(),
                                                            [](const MLOD::WriterSelection& s)
                                                            { return Lower(s.name).rfind("proxy:zsugunner", 0) == 0; }),
                                             lod.selections.end());
                        auto& own = sel(lod, "proxy:zsugunner.01");
                        growSelections(lod);
                        own.faces.back() = true;
                        for (size_t k = lod.points.size() - face.vertices.size(); k < lod.points.size(); k++)
                        {
                            own.pointWeights[k] = 1;
                        }
                    }
                }
                for (auto& s : lod.selections)
                {
                    if (Lower(s.name).rfind("proxy:zsugunner", 0) != 0)
                    {
                        continue;
                    }
                    std::vector<size_t> idx;
                    for (size_t p = 0; p < s.pointWeights.size() && p < lod.points.size(); p++)
                    {
                        if (s.pointWeights[p] > 0)
                        {
                            idx.push_back(p);
                        }
                    }
                    if (idx.size() != 3)
                    {
                        break;
                    }
                    // (its origin: the right-angled corner)
                    size_t corner = idx[0];
                    float bestDot = 1e9f;
                    for (size_t k = 0; k < 3; k++)
                    {
                        const auto& o = lod.points[idx[k]];
                        const auto& a = lod.points[idx[(k + 1) % 3]];
                        const auto& b = lod.points[idx[(k + 2) % 3]];
                        const float dot =
                            std::fabs((a.x - o.x) * (b.x - o.x) + (a.y - o.y) * (b.y - o.y) + (a.z - o.z) * (b.z - o.z));
                        if (dot < bestDot)
                        {
                            bestDot = dot, corner = idx[k];
                        }
                    }
                    const float dx = ocular.x - lod.points[corner].x, dy = ocular.y - GunnerHead - lod.points[corner].y,
                                dz = ocular.z - lod.points[corner].z;
                    for (size_t p : idx)
                    {
                        lod.points[p].x += dx, lod.points[p].y += dy, lod.points[p].z += dz;
                    }
                    auto& turretSel = sel(lod, "OtocVez");
                    growSelections(lod);
                    for (size_t p : idx)
                    {
                        turretSel.pointWeights[p] = 1;
                    }
                    for (size_t f = 0; f < s.faces.size() && f < lod.faces.size(); f++)
                    {
                        if (s.faces[f])
                        {
                            turretSel.faces[f] = true;
                            gunnerProxy = lod.faces[f];
                            gunnerProxyName = s.name;
                            gunnerProxyPoints.clear();
                            for (const auto& v : lod.faces[f].vertices)
                            {
                                gunnerProxyPoints.push_back(lod.points[v.point]);
                            }
                        }
                    }
                    std::cout << "BRDM-2: the gunner seated, his head at (" << ocular.x << ", " << ocular.y << ", " << ocular.z
                              << ")" << std::endl;
                    break;
                }
            }
        }
        else if (std::fabs(lod.resolution - 1e13f) < 1e11f || std::fabs(lod.resolution - 7e15f) < 1e14f)
        {
            addBox(lod);
        }
        else if (std::fabs(lod.resolution - 1e15f) < 1e13f)
        {
            auto addPoint = [&](const char* name, const MLOD::WriterLod::Point& at, std::initializer_list<const char*> with)
            {
                lod.points.push_back(at);
                lod.normals.push_back({0, 1, 0});
                std::vector<std::string> in(with.begin(), with.end());
                in.push_back(name);
                for (const auto& n : in)
                {
                    sel(lod, n);
                }
                growSelections(lod);
                for (const auto& n : in)
                {
                    sel(lod, n).pointWeights.back() = 1;
                }
            };
            std::array<float, 3> turretOrigin = {turretLo.x, 0, 0}, cradleOrigin{}, muzzle{}, breech{};
            bool haveCradle = false, haveGun = false;
            if (empties.count("TurretAxis"))
            {
                turretOrigin = empties["TurretAxis"];
            }
            // (the parts' own origins: the dump's empties, else the boxes)
            MLOD::WriterLod::Point turretAt{(turretLo.x + turretHi.x) * 0.5f, turretLo.y, (turretLo.z + turretHi.z) * 0.5f, 0};
            MLOD::WriterLod::Point cradleAt = turretAt, muzzleAt = turretAt, breechAt = turretAt;
            for (const auto& part : parts)
            {
                const std::string n = lowerName(part.name);
                if (n != "cradle" && n != "kpvt")
                {
                    continue;
                }
                MLOD::WriterLod::Point lo{1e9f, 1e9f, 1e9f, 0}, hi{-1e9f, -1e9f, -1e9f, 0};
                for (const auto& t : part.tris)
                {
                    for (const auto& c : t.c)
                    {
                        const auto p = toFile(c.p);
                        lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y), lo.z = std::min(lo.z, p.z);
                        hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y), hi.z = std::max(hi.z, p.z);
                    }
                }
                if (n == "cradle")
                {
                    haveCradle = true;
                    if (empties.count("CradleOrigin"))
                    {
                        cradleAt = toFileV(empties["CradleOrigin"]);
                    }
                    else
                    {
                        cradleAt = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f, 0};
                    }
                }
                else
                {
                    // (its muzzle: its front, forward being -z; its breech its back)
                    haveGun = true;
                    muzzleAt = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, lo.z, 0};
                    breechAt = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, hi.z, 0};
                }
            }
            (void)turretOrigin;
            (void)cradleOrigin;
            (void)muzzle;
            (void)breech;
            // (the turret turns about its own origin, the guns elevate about the
            // cradle's: the parts' origins in the blend)
            for (const auto& part : parts)
            {
                if (lowerName(part.name) == "turret")
                {
                    turretAt = toFile(part.origin);
                }
                else if (lowerName(part.name) == "cradle")
                {
                    cradleAt = toFile(part.origin);
                }
            }
            addPoint("OsaVeze", turretAt, {});
            addPoint("OsaVeze", {turretAt.x, turretAt.y + 1, turretAt.z, 0}, {});
            addPoint("OsaHlavne", {cradleAt.x - 0.3f, cradleAt.y, cradleAt.z, 0}, {"OtocVez"});
            addPoint("OsaHlavne", {cradleAt.x + 0.3f, cradleAt.y, cradleAt.z, 0}, {"OtocVez"});
            if (haveGun)
            {
                addPoint("usti hlavne", muzzleAt, {"OtocVez", "OtocHlaven"});
                addPoint("konec hlavne", breechAt, {"OtocVez", "OtocHlaven"});
            }
            if (empties.count("Sight_View"))
            {
                const auto eye = toFileV(empties["Sight_View"]);
                addPoint("gunnerview", eye, {"OtocVez", "OtocHlaven"});
                addPoint("gunnersight", eye, {"OtocVez", "OtocHlaven"});
            }
            // (the gunner gets in where the cargo does)
            for (const auto& s : lod.selections)
            {
                if (s.name != "pos cargo")
                {
                    continue;
                }
                for (size_t p = 0; p < s.pointWeights.size() && p < lod.points.size(); p++)
                {
                    if (s.pointWeights[p] > 0)
                    {
                        const auto at = lod.points[p];
                        addPoint("pos gunner", at, {});
                        break;
                    }
                }
                break;
            }
            std::cout << "BRDM-2: the turret about (" << turretAt.x << ", " << turretAt.z << "), the cradle at ("
                      << cradleAt.x << ", " << cradleAt.y << ", " << cradleAt.z << ")" << (haveCradle ? "" : " (no cradle)")
                      << ", the KPVT's muzzle at (" << muzzleAt.x << ", " << muzzleAt.y << ", " << muzzleAt.z << ")" << std::endl;
        }
        out.push_back(lod);
    }
    // (the gunner in the outside view too, turning with the turret)
    if (!gunnerProxyPoints.empty())
    {
        MLOD::WriterLod& outer = out.front();
        MLOD::WriterFace face = gunnerProxy;
        const size_t first = outer.points.size();
        for (size_t k = 0; k < face.vertices.size() && k < gunnerProxyPoints.size(); k++)
        {
            face.vertices[k].point = static_cast<int>(outer.points.size());
            face.vertices[k].normal = static_cast<int>(outer.normals.size());
            outer.points.push_back(gunnerProxyPoints[k]);
            outer.normals.push_back({0, 1, 0});
        }
        outer.faces.push_back(face);
        for (const char* name : {gunnerProxyName.c_str(), "OtocVez"})
        {
            sel(outer, name);
        }
        growSelections(outer);
        for (const char* name : {gunnerProxyName.c_str(), "OtocVez"})
        {
            auto& s = sel(outer, name);
            s.faces.back() = true;
            for (size_t p = first; p < outer.points.size(); p++)
            {
                s.pointWeights[p] = 1;
            }
        }
    }
    // (the gunner sits down in the turret, out of sight from outside: no proxy
    // for him in the outside views, where the ZSU gunner's pose put him under
    // the hull)
    for (auto& lod : out)
    {
        if (lod.resolution >= 100)
        {
            continue;
        }
        std::vector<bool> drop(lod.faces.size(), false);
        for (const auto& s : lod.selections)
        {
            if (Lower(s.name).rfind("proxy:zsugunner", 0) == 0)
            {
                for (size_t f = 0; f < s.faces.size() && f < drop.size(); f++)
                {
                    drop[f] = drop[f] || s.faces[f];
                }
            }
        }
        lod.selections.erase(std::remove_if(lod.selections.begin(), lod.selections.end(),
                                            [](const MLOD::WriterSelection& s)
                                            { return Lower(s.name).rfind("proxy:zsugunner", 0) == 0; }),
                             lod.selections.end());
        std::vector<MLOD::WriterFace> kept;
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            if (!drop[f])
            {
                kept.push_back(lod.faces[f]);
            }
        }
        for (auto& s : lod.selections)
        {
            std::vector<bool> faces;
            for (size_t f = 0; f < s.faces.size() && f < drop.size(); f++)
            {
                if (!drop[f])
                {
                    faces.push_back(s.faces[f]);
                }
            }
            faces.resize(kept.size(), false);
            s.faces = faces;
        }
        lod.faces = kept;
    }
    const auto bytes = MLOD::WriteMlod(out);
    std::ofstream(data3d / "gr_brdm2.p3d", std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::cout << "BRDM-2: " << outside.faces.size() << " faces outside, " << wheels.size() << " wheels" << std::endl;
    return true;
}

// The M1's and the M60's gunner sight without its printed reticle: the stock
// tank gunner's overlay (optika_tank_gunner) keeping only its eyepiece
// (puskohled_lh), as data3d\optika_tank_fc.p3d. The engine draws the fire
// control's reticle over it (TransportFireControl.cpp).
bool BuildTankSightOverlay(const fs::path& data3d)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    const fs::path stock = data3d / "optika_tank_gunner.p3d";
    if (!fs::exists(stock))
    {
        std::cerr << "  warning: no optika_tank_gunner.p3d, the tank fire control keeps the stock sight" << std::endl;
        return false;
    }
    std::vector<MLOD::WriterLod> lods = MLOD::OdolToMlod(stock.string());
    int dropped = 0;
    for (auto& lod : lods)
    {
        std::vector<bool> keep(lod.faces.size(), true);
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            keep[f] = Lower(lod.faces[f].texture).find("puskohled") != std::string::npos;
            dropped += keep[f] ? 0 : 1;
        }
        std::vector<MLOD::WriterFace> faces;
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            if (keep[f])
            {
                faces.push_back(lod.faces[f]);
            }
        }
        for (auto& s : lod.selections)
        {
            std::vector<bool> sf;
            for (size_t f = 0; f < s.faces.size() && f < keep.size(); f++)
            {
                if (keep[f])
                {
                    sf.push_back(s.faces[f]);
                }
            }
            sf.resize(faces.size(), false);
            s.faces = sf;
        }
        lod.faces = faces;
    }
    const auto bytes = MLOD::WriteMlod(lods);
    std::ofstream(data3d / "optika_tank_fc.p3d", std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::cout << "Tank sight: optika_tank_fc (" << dropped << " reticle faces left out)" << std::endl;
    return true;
}

// The map's order panel's little soldiers (UIMapMain DrawSoldier): the user's
// <mod>\models\SoldierStances.png, four black silhouettes on white facing
// right (standing with the rifle lowered, standing with it raised, kneeling
// along the top; prone below), each cut out and written as a white figure on
// clear (its alpha its darkness), 256 by 128, its feet on the bottom:
// gr\ui\stance_lowered, _raised, _kneel, _prone (.paa). True if made.
bool BuildStanceIcons(const fs::path& staging)
{
    const fs::path png = GModelFolder.empty() ? fs::path() : GModelFolder / "SoldierStances.png";
    if (png.empty() || !fs::exists(png))
    {
        return false;
    }
    const Poseidon::Image img = Poseidon::Image::FromFile(png.string()).ToRGBA();
    if (!img.valid())
    {
        return false;
    }
    const int w = img.width(), h = img.height();
    const std::vector<uint8_t>& px = img.data();
    auto darkness = [&](int x, int y)
    {
        const uint8_t* p = &px[(static_cast<size_t>(y) * w + x) * 4];
        const float l = (0.3f * p[0] + 0.59f * p[1] + 0.11f * p[2]) / 255.0f;
        // (its background clear, not white: dark only as far as it is opaque)
        return std::clamp((0.85f - l) / 0.5f, 0.0f, 1.0f) * (p[3] / 255.0f);
    };
    struct Box
    {
        int x0, y0, x1, y1;
        int label;
    };
    // (the figures: the dark texels' connected pieces (a raised rifle reaching
    // over the next figure's columns, faint specks on the floor between them),
    // the four largest; three along the top by their left edges, one below)
    std::vector<int> labels(static_cast<size_t>(w) * h, -1);
    std::vector<Box> pieces;
    std::vector<int> sizes;
    for (int y0 = 0; y0 < h; y0++)
    {
        for (int x0 = 0; x0 < w; x0++)
        {
            if (labels[static_cast<size_t>(y0) * w + x0] >= 0 || darkness(x0, y0) <= 0.5f)
            {
                continue;
            }
            const int label = static_cast<int>(pieces.size());
            Box box{x0, y0, x0, y0, label};
            int count = 0;
            std::vector<std::pair<int, int>> stack{{x0, y0}};
            labels[static_cast<size_t>(y0) * w + x0] = label;
            while (!stack.empty())
            {
                const auto [x, y] = stack.back();
                stack.pop_back();
                count++;
                box.x0 = std::min(box.x0, x), box.x1 = std::max(box.x1, x);
                box.y0 = std::min(box.y0, y), box.y1 = std::max(box.y1, y);
                for (int dy = -1; dy <= 1; dy++)
                {
                    for (int dx = -1; dx <= 1; dx++)
                    {
                        const int nx = x + dx, ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                        {
                            continue;
                        }
                        int& l = labels[static_cast<size_t>(ny) * w + nx];
                        if (l < 0 && darkness(nx, ny) > 0.5f)
                        {
                            l = label;
                            stack.push_back({nx, ny});
                        }
                    }
                }
            }
            pieces.push_back(box);
            sizes.push_back(count);
        }
    }
    std::vector<int> order(pieces.size());
    for (size_t i = 0; i < order.size(); i++)
    {
        order[i] = static_cast<int>(i);
    }
    std::sort(order.begin(), order.end(), [&](int p, int q) { return sizes[p] > sizes[q]; });
    std::vector<Box> top, bottom;
    for (size_t i = 0; i < order.size() && i < 4; i++)
    {
        const Box& p = pieces[order[i]];
        ((p.y0 + p.y1) / 2 < h / 2 ? top : bottom).push_back(p);
    }
    std::sort(top.begin(), top.end(), [](const Box& p, const Box& q) { return p.x0 < q.x0; });
    if (top.size() < 3 || bottom.empty())
    {
        std::cerr << "  warning: " << png.string() << ": " << top.size() << " + " << bottom.size()
                  << " figures (wanted 3 + 1), the stick figures kept" << std::endl;
        return false;
    }
    const Box boxes[4] = {top[0], top[1], top[2], bottom[0]};
    const char* names[4] = {"stance_lowered", "stance_raised", "stance_kneel", "stance_prone"};
    constexpr int W = 256, H = 128;
    fs::create_directories(staging / "ui");
    // (one scale for all four, the tallest standing figure's height, so they
    // keep their sizes against each other; the prone one smaller if too wide)
    int tallest = 1;
    for (int k = 0; k < 3; k++)
    {
        tallest = std::max(tallest, boxes[k].y1 - boxes[k].y0 + 1);
    }
    for (int k = 0; k < 4; k++)
    {
        const Box& b = boxes[k];
        const int bw = b.x1 - b.x0 + 1, bh = b.y1 - b.y0 + 1;
        float scale = static_cast<float>(H - 6) / tallest;
        scale = std::min(scale, static_cast<float>(W - 6) / bw);
        const float ox = (W - bw * scale) * 0.5f, oy = H - 3 - bh * scale;
        std::vector<uint8_t> out(static_cast<size_t>(W) * H * 4, 0);
        for (int y = 0; y < H; y++)
        {
            for (int x = 0; x < W; x++)
            {
                const float sx = b.x0 + (x + 0.5f - ox) / scale, sy = b.y0 + (y + 0.5f - oy) / scale;
                uint8_t* d = &out[(static_cast<size_t>(y) * W + x) * 4];
                d[0] = d[1] = d[2] = 255;
                if (sx < b.x0 || sy < b.y0 || sx > b.x1 || sy > b.y1)
                {
                    continue;
                }
                const int ix = std::min(static_cast<int>(sx), w - 1), iy = std::min(static_cast<int>(sy), h - 1);
                const int l = labels[static_cast<size_t>(iy) * w + ix];
                if (l >= 0 && l != b.label)
                {
                    continue;
                }
                d[3] = static_cast<uint8_t>(std::lround(darkness(ix, iy) * 255));
            }
        }
        Poseidon::PAAEncoder::WritePAA((staging / "ui" / (std::string(names[k]) + ".paa")).string(),
                                       Poseidon::Image::FromRGBA(W, H, std::move(out)), Poseidon::PixelFormat::DXT5);
    }
    std::cout << "Map order panel: its soldiers from " << png.filename().string() << " (gr\\ui\\stance_*.paa)" << std::endl;
    return true;
}

// The night vision goggles every soldier wears on his nvg_proxy (data3d's
// nvg_proxy.p3d) from the user's PVS-7 (<mod>\models\pvs7.blend, built in that
// proxy's frame, Blender's (x, y, z) the file's (x, z, y)): its two states as
// selections, "pvs-7raised" on the helmet and "pvs-7deployed" over the eyes,
// shown by the engine as they are carried or on (Man::ShowGoggles; CfgModels
// nvg_proxy). Its textures go to the gr addon (`staging`). False when there
// is no PVS-7 (the stock goggles stay).
bool BuildGoggles(const fs::path& data3d, const fs::path& staging)
{
    const fs::path blend = GModelFolder.empty() ? fs::path() : GModelFolder / "pvs7.blend";
    if (blend.empty() || !fs::exists(blend))
    {
        return false;
    }
    std::vector<std::pair<std::string, std::string>> images;
    const GR::Model model = ReadBlend(blend, staging.parent_path() / "blend", images);
    std::vector<std::string> paths;
    for (const auto& [stem, path] : images)
    {
        const std::string engine = "gr\\nvg_" + Lower(stem) + ".paa";
        if (engine.size() > 31)
        {
            throw std::runtime_error("texture path longer than 31 characters: " + engine);
        }
        const Poseidon::Image img = Poseidon::Image::FromFile(path).ToRGBA();
        if (!img.valid())
        {
            throw std::runtime_error("cannot read " + path + " (" + blend.string() + ")");
        }
        Poseidon::PAAEncoder::WritePAA((staging / ("nvg_" + Lower(stem) + ".paa")).string(), img,
                                       Poseidon::PixelFormat::DXT1);
        paths.push_back(engine);
    }
    GR::ConvertOptions options;
    options.objectSelections = true;
    options.texturePath = [&](const std::string& name)
    {
        for (size_t t = 0; t < model.textures.size(); t++)
        {
            if (model.textures[t].name == name)
            {
                return paths[t];
            }
        }
        return std::string();
    };
    options.textureHasAlpha.assign(model.textures.size(), false);
    const auto bytes = Poseidon::Asset::Formats::MLOD::WriteMlod({GR::ToVisualLod(model, options)});
    std::ofstream(data3d / "nvg_proxy.p3d", std::ios::binary | std::ios::trunc)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::cout << "Goggles: " << blend.filename().string() << " (" << model.objects.size() << " parts)" << std::endl;
    return true;
}

// Builds <mod>\Dta\data3d.pbo; foliage textures go to the gr addon's \f\.
void BuildFoliage(const fs::path& grDir, const fs::path& cwaDir, const fs::path& stagingRoot, const fs::path& staging,
                  const fs::path& mod)
{
    fs::path base = cwaDir / "DTA" / "Data3D.pbo";
    if (!fs::exists(base))
    {
        std::cerr << "  warning: no " << base.string() << ", vegetation skipped" << std::endl;
        return;
    }
    fs::path data3d = stagingRoot / "data3d";
    if (PboCommand::Extract(base.string(), data3d.string(), "") != 0)
    {
        throw std::runtime_error("cannot extract " + base.string());
    }
    std::map<std::string, GR::Model> levels;
    int replaced = 0;
    for (const FoliagePlan& plan : FoliagePlans)
    {
        fs::path stock = data3d / (std::string(plan.stock) + ".p3d");
        if (!fs::exists(stock))
        {
            continue;
        }
        fs::path levelPath = grDir / "Mods" / "Origmiss" / "Map" / (std::string(plan.level) + ".map");
        auto it = levels.find(plan.level);
        if (it == levels.end())
        {
            it = levels.emplace(plan.level, GR::ReadMap(ReadFile(levelPath))).first;
        }
        const GR::Model& level = it->second;
        const GR::GeometryObject* full = nullptr;
        const GR::GeometryObject* distant = nullptr;
        for (const auto& obj : level.objects)
        {
            if (!full && obj.name == plan.object)
            {
                full = &obj;
            }
            if (!distant && plan.distant && obj.name == plan.distant)
            {
                distant = &obj;
            }
        }
        if (!full)
        {
            std::cerr << "  warning: no " << plan.object << " in " << plan.level << std::endl;
            continue;
        }
        // the level's textures this object uses
        GR::Model used;
        used.materials = level.materials;
        for (const auto* obj : {full, distant})
        {
            if (!obj)
            {
                continue;
            }
            for (const auto& mesh : obj->meshes)
            {
                if (mesh.textureIndex >= 0 && mesh.textureIndex < static_cast<int>(level.textures.size()))
                {
                    used.textures.push_back(level.textures[mesh.textureIndex]);
                }
            }
        }
        ConvertTextures(used, levelPath, (staging / "f").string(), "", true, "foliage");

        GR::ConvertOptions options;
        options.texturePath = [](const std::string& name)
        { return "gr\\f\\" + Lower(fs::path(name).stem().string()) + ".paa"; };
        // see-through textures (leaves): their faces go after the solid ones
        // (trunks, branches), as on the ghillie-covered M24, or the leaves hide
        // the trunk behind them and the ground shows through
        options.textureHasAlpha.assign(level.textures.size(), false);
        {
            static std::map<std::string, bool> alphaOf;
            const fs::path root = FindInstallRoot(levelPath);
            for (const auto* obj : {full, distant})
            {
                for (size_t m = 0; obj && m < obj->meshes.size(); m++)
                {
                    const int t = obj->meshes[m].textureIndex;
                    if (t < 0 || t >= static_cast<int>(level.textures.size()))
                    {
                        continue;
                    }
                    const std::string name = Lower(level.textures[t].name);
                    auto it = alphaOf.find(name);
                    if (it == alphaOf.end())
                    {
                        bool alpha = false;
                        const fs::path src = FindTexture(levelPath, root, level.textures[t].name);
                        const GR::RsbImage image = src.empty() ? GR::RsbImage{} : GR::ReadRsb(ReadFile(src));
                        for (size_t i = 3; i < image.rgba.size() && !alpha; i += 4)
                        {
                            alpha = image.rgba[i] < 250;
                        }
                        it = alphaOf.emplace(name, alpha).first;
                    }
                    options.textureHasAlpha[t] = it->second;
                }
            }
        }
        auto lods = GR::ToFoliageLods(level, *full, distant, options, StockFit(stock, plan.bush));
        auto bytes = Poseidon::Asset::Formats::MLOD::WriteMlod(lods);
        std::ofstream(stock, std::ios::binary | std::ios::trunc)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        replaced++;
    }
    // Forest blocks (whole stands of trees in one model): Nogova's, from the
    // game's O.pbo, in place of Everon's, Malden's and Kolgujev's. Both sets
    // are the same 50 m blocks; the Nogova models reference O.pbo's textures,
    // which the game always loads.
    struct BlockPlan
    {
        const char* stock;
        const char* nogova; // in O.pbo
    };
    static const BlockPlan blocks[] = {
        {"les ctverec", "tree\\les_nw_jehl_ctver"},
        {"les ctverec dark", "tree\\les_nw_jehl_ctver"},
        {"les ctverec mlazi", "tree\\les_nw_jehl_mlaz"},
        {"les ctverec pruchozi_t1", "tree\\les_nw_jehl_t1"},
        {"les ctverec pruchozi_t2", "tree\\les_nw_jehl_t2"},
        {"les trojuhelnik", "tree\\les_nw_jehl_trojuhelnik"},
        {"les trojuhelnik pruchozi", "tree\\les_nw_jehl_trojuhelnik"},
        {"les_su_ctver", "tree\\les_nw_ctver"},
        {"les_su_ctver_pruhozi", "tree\\les_nw_ctver_pruhozi"},
        {"les_su_ctver_pruhozi_t1", "tree\\les_nw_ctver_pruhozi_t1"},
        {"les_su_ctver_pruhozi_t2", "tree\\les_nw_ctver_pruhozi_t2"},
        {"les_su_trojuhelnik", "tree\\les_nw_trojuhelnik"},
    };
    fs::path addon = cwaDir / "AddOns" / "O.pbo";
    fs::path nogova = stagingRoot / "o";
    int blocksReplaced = 0;
    if (fs::exists(addon) && PboCommand::Extract(addon.string(), nogova.string(), "les_nw") == 0)
    {
        for (const BlockPlan& block : blocks)
        {
            fs::path stock = data3d / (std::string(block.stock) + ".p3d");
            fs::path source = nogova / (std::string(block.nogova) + ".p3d");
            if (!fs::exists(stock) || !fs::exists(source))
            {
                continue;
            }
            const GR::FoliageFit a = StockFit(stock, false), b = StockFit(source, false);
            std::cout << "  " << block.stock << " (" << a.height << " m high, base " << a.baseY << ") <- "
                      << block.nogova << " (" << b.height << " m high, base " << b.baseY << ")" << std::endl;
            fs::copy_file(source, stock, fs::copy_options::overwrite_existing);
            blocksReplaced++;
        }
    }
    std::cout << "Forest blocks: " << blocksReplaced << " replaced with Nogova's" << std::endl;
    if (blocksReplaced > 0)
    {
        ToneDownNogovaForests(addon, data3d, stagingRoot, staging, blocks, sizeof(blocks) / sizeof(blocks[0]));
    }

    BuildT72(grDir, cwaDir, data3d, staging);
    GMi8Built = BuildMi8(data3d, staging);
    BuildBmpMalyutka(data3d);
    BuildTowJets(data3d);
    GMi24Built = BuildMi24(data3d, staging, GMi24PBuilt);
    GBrdm2Built = BuildBrdm2(cwaDir, data3d, staging);
    GAh64dBuilt = BuildAh64d(cwaDir, data3d, staging);
    GTankSightBuilt = BuildTankSightOverlay(data3d);
    BuildGoggles(data3d, staging);
    BuildStanceIcons(staging);

    fs::create_directories(mod / "Dta");
    if (PboCommand::Pack(data3d.string(), (mod / "Dta" / "data3d.pbo").string(), false) != 0)
    {
        throw std::runtime_error("cannot pack data3d.pbo");
    }
    std::cout << "Vegetation: " << replaced << " stock trees and bushes replaced" << std::endl;
}

// Ghost Recon voices for the radio (engine: AI/GhostReconVoice): each voice's
// lines of the categories the radio uses, copied to \gr\v\ and listed per
// category in CfgGhostReconVoices.
struct VoiceSet
{
    const char* mod;    // under Mods: Origmiss, Mp2 (Desert Siege)
    const char* folder; // under its Sound
    const char* prefix; // file prefix, also the voice's name
};
const VoiceSet VoiceSets[] = {{"Origmiss", "M_Voice_1", "tm1"},
                              {"Origmiss", "M_Voice_2", "tm2"},
                              {"Origmiss", "M_Voice_3", "tmp"},
                              {"Origmiss", "Russian_Voice", "em1"},
                              {"Mp2", "Russian_voice", "ec1"}};
// Voices soldiers get, by squad slot (engine side): the three men of the US
// squad, and the Russian.
const char* const USVoices = "\t\tgrVoices[]={\"tm1\",\"tm2\",\"tmp\"};\n";
const char* const RussianVoices = "\t\tgrVoices[]={\"em1\",\"ec1\"};\n";

std::string BuildVoices(const fs::path& grDir, const fs::path& staging)
{
    static const char* categories[] = {"orders_generic",
                                       "path_new",
                                       "path_end",
                                       "path_off",
                                       "blocked_water",
                                       "detected",
                                       "detect_generic",
                                       "underfire_light",
                                       "underfire_heavy",
                                       "enemy_killed_generic",
                                       "killed_team",
                                       "wounded_self",
                                       "grenade",
                                       "roe_recon",
                                       "roe_acc",
                                       "roe_aac",
                                       "roe_suppress",
                                       "roe_hold",
                                       "start",
                                       "curse",
                                       "wounded",
                                       "killed",
                                       "taunt",
                                       "suppressed",
                                       "enemy_killed_all",
                                       "rock_and_roll",
                                       "lock_and_load",
                                       "killed_self",
                                       "detect_guard"};
    fs::create_directories(staging / "v");
    std::ostringstream cfg;
    cfg << "class CfgGhostReconVoices\n{\n";
    for (const VoiceSet& voice : VoiceSets)
    {
        fs::path folder = grDir / "Mods" / voice.mod / "Sound" / voice.folder;
        if (!fs::is_directory(folder))
        {
            continue;
        }
        std::map<std::string, std::vector<std::string>> lines;
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(folder))
        {
            files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& path : files)
        {
            std::string name = Lower(path.filename().string());
            const std::string prefix = std::string(voice.prefix) + "_";
            if (Ext(name) != ".wav" || name.rfind(prefix, 0) != 0)
            {
                continue;
            }
            // tm1_orders_generic3.wav -> orders_generic
            std::string category = name.substr(prefix.size(), name.size() - prefix.size() - 4);
            while (!category.empty() && (std::isdigit(static_cast<unsigned char>(category.back())) ||
                                         category.back() == '-' || category.back() == '_'))
            {
                category.pop_back();
            }
            if (std::find(std::begin(categories), std::end(categories), category) == std::end(categories))
            {
                continue;
            }
            // written fresh: a copy would keep the install file's read-only attribute
            auto sound = ReadFile(path);
            std::ofstream(staging / "v" / name, std::ios::binary)
                .write(reinterpret_cast<const char*>(sound.data()), static_cast<std::streamsize>(sound.size()));
            lines[category == "roe_aac" ? "roe_acc" : category].push_back("\\gr\\v\\" + name);
        }
        cfg << "\tclass " << voice.prefix << "\n\t{\n";
        for (const auto& [category, files] : lines)
        {
            cfg << "\t\t" << category << "[]={";
            for (size_t i = 0; i < files.size(); i++)
            {
                cfg << (i ? "," : "") << "\"" << files[i] << "\"";
            }
            cfg << "};\n";
        }
        cfg << "\t};\n";
    }
    cfg << "};\n";
    return cfg.str();
}

// Ghost Recon's music stings for a fallen soldier, as CfgMusic tracks
// GR_Death1..6: the game plays one when the player's soldier dies and he goes on
// in the next one of his squad (Squad::ContinueAfterDeath).
std::string BuildMusic(const fs::path& grDir, const fs::path& staging)
{
    fs::create_directories(staging / "m");
    std::ostringstream cfg;
    cfg << "class CfgMusic\n{\n";
    for (int i = 1; i <= 6; i++)
    {
        const std::string name = "death" + std::to_string(i) + ".wav";
        fs::path src = grDir / "Mods" / "Origmiss" / "Sound" / "Music" / name;
        if (!fs::exists(src))
        {
            continue;
        }
        // written fresh: a copy would keep the install file's read-only attribute
        auto sound = ReadFile(src);
        std::ofstream(staging / "m" / name, std::ios::binary)
            .write(reinterpret_cast<const char*>(sound.data()), static_cast<std::streamsize>(sound.size()));
        cfg << "\tclass GR_Death" << i << "\n\t{\n\t\tname=\"Ghost Recon: fallen soldier " << i
            << "\";\n\t\tsound[]={\"\\gr\\m\\" << name << "\",1,1};\n\t};\n";
    }
    cfg << "};\n";
    return cfg.str();
}

// The dynamic campaign's radio: stock Cold War Assault radio lines, as CfgRadio
// (sent with sideRadio / groupRadio) and CfgSounds (said aloud) classes GP_*.
// The sounds stay where they are: the game mounts Campaigns\1985.pbo and
// Campaigns\resistance.pbo every session (as campaigns\1985\ and
// campaigns\resistance\), and a leading backslash names a full bank path. The
// subtitles are written out here: the campaigns' $STRM_ keys are only loaded in
// their own campaigns. Only lines that name no callsign but the campaign's own
// (the stock campaign's): the team Alpha (the player Alpha One), the fire teams
// Bravo and Charlie, HQ Papa Bear.
struct StockLine
{
    const char* className;
    const char* sound; // under \campaigns\ (forward slashes, written as backslashes)
    const char* title; // empty: none (the enemy's Russian)
};
const StockLine StockRadio[] = {
    // HQ
    {"GP_HqReport", "1985/missions/35searchanddestroy.cain/sound/35r01.ogg",
     "Papa Bear to all units. Please report. Over."},
    {"GP_HqRadioCheck", "resistance/missions/16chaseforrabbit.noe/sound/m16r01.ogg",
     "All units, this is Papa Bear. Radio check. You ready? Over."},
    {"GP_HqHold", "1985/missions/07holdmalden.abel/sound/07r10.ogg",
     "Hold your position, soldier. We can beat these guys, but we need every man to give it all he's got. Papa "
     "Bear out."},
    {"GP_HqTownSeized", "resistance/missions/16chaseforrabbit.noe/sound/m16r17.ogg",
     "All units. It looks like we've seized the town. Congratulations, everyone. Well done. Out."},
    {"GP_HqPositions", "1985/missions/05bstrangemeeting.eden/sound/05br11.ogg",
     "Papa Bear to all squads, report your positions. Over."},
    {"GP_HqStatus","1985/missions/36reddawn.cain/sound/36r19.ogg", "Alpha One, this is Papa Bear. What's your status, over?"},
    {"GP_HqGoodLuck", "1985/missions/19turningthetide.abel/sound/19r05.ogg", "Received, Alpha One. Good luck, boys. Out."},
    {"GP_HqBeCareful", "1985/missions/13pathfinder.abel/sound/13r04c.ogg",
     "Received, Alpha One. Be careful now. Papa Bear out."},
    {"GP_HqUnderstood", "1985/missions/18scouting.abel/sound/18r06.ogg", "Understood, Alpha One. Papa Bear out."},
    {"GP_HqComeBack", "1985/missions/18scouting.abel/sound/18r08.ogg",
     "Received, Alpha One. Do not engage. Get yourselves back here. Papa Bear out."},
    {"GP_HqOffCourse", "1985/missions/19turningthetide.abel/sound/19r08.ogg",
     "Alpha One, this is Papa Bear. Are you sure you're reading your map right? Looks like you're way off the "
     "mission plan."},
    {"GP_ConvoyStop", "1985/missions/21guardian.abel/sound/21r14.ogg", "Convoy, this is Guardian One. Stop. Repeat, stop."},
    {"GP_HqHurry", "1985/missions/04montignacmustfall.eden/sound/04r11.ogg",
     "Alpha, eliminate them quickly, time is running out! Out."},
    {"GP_HqContactsNorth", "1985/missions/32counterstrike.cain/sound/32r06.ogg",
     "Alpha, this is Papa Bear. Heads up! Recon reports multiple infantry contacts closing on your position from "
     "the north."},
    {"GP_HqGreatWork", "1985/missions/36reddawn.cain/sound/36r13.ogg", "Great work, Alpha One. Great work. Papa Bear out."},
    {"GP_HqIntoTheTrees", "1985/missions/30wakeupcall.cain/sound/30r07.ogg",
     "Copy that, Alpha One. Nice going. Now get yourself into the trees before the sun comes up. We'll contact you "
     "later with further orders. Out."},
    // the player (Alpha One) to HQ
    {"GP_CallHq", "1985/missions/36reddawn.cain/sound/36r18.ogg", "Papa Bear, this is Alpha One, come in Papa Bear, over."},
    {"GP_InPosition", "1985/missions/30wakeupcall.cain/sound/30r01.ogg", "Papa Bear, this is Alpha One. We're in position. Over."},
    {"GP_AlphaAwaiting", "1985/missions/17takingcommand.abel/sound/17r07.ogg",
     "Alpha squad in position, sir. We're awaiting your orders."},
    {"GP_ReadyToEngage","1985/missions/32counterstrike.cain/sound/32r15.ogg",
     "Alpha One here. Alpha is in position and ready to engage."},
    {"GP_HostilesSpotted", "1985/missions/03acamping.eden/sound/03ar4.ogg",
     "Papa Bear, come in. Alpha squad reporting in. Hostiles spotted, over."},
    {"GP_FirstObjective", "1985/missions/32counterstrike.cain/sound/32r08.ogg",
     "Papa Bear, this is Alpha. We've taken our first objective. What are our orders?"},
    {"GP_HoldTheHill", "1985/missions/22returntoeden.eden/sound/22r02.ogg",
     "This is Alpha One. Looks like we got 'em all. Just a load of dead Ruskies up here. Bravo, cover us while we "
     "hold the hill. Out."},
    {"GP_Bloodbath", "1985/missions/05bstrangemeeting.eden/sound/05br24.ogg",
     "Papa Bear, come in. This is Alpha. It's a bloodbath! The team's been wiped out! I'm the only one left. Over."},
    {"GP_BravoDown", "1985/missions/22returntoeden.eden/sound/22r33.ogg",
     "Alpha to Bravo, Alpha to Bravo, do you copy? Bravo, come in, over? ... Damn, Bravo's down."},
    {"GP_CharlieDown", "1985/missions/22returntoeden.eden/sound/22r34.ogg",
     "Alpha to Charlie, come in, over? Alpha to Charlie, do you copy? ... Hell, we've lost Charlie squad."},
    // the player's orders to the fire teams
    {"GP_EngageWhenReady", "1985/missions/19turningthetide.abel/sound/19r02.ogg",
     "Alpha One to Bravo One, engage when ready. Engage when ready. Do you copy?"},
    {"GP_WeaponsFree", "1985/missions/22returntoeden.eden/sound/22r32.ogg",
     "Alpha to Bravo and Charlie. You are weapons free. Kill them all! Go! Go! Go!"},
    // the fire teams
    {"GP_BravoInPosition", "1985/missions/22returntoeden.eden/sound/22r30.ogg", "Bravo to Alpha. We are in position."},
    {"GP_BravoAwaiting", "1985/missions/19turningthetide.abel/sound/19r01.ogg",
     "Bravo One to Alpha One. We are in position. Awaiting your signal to go."},
    {"GP_BravoReady", "1985/missions/32counterstrike.cain/sound/32r14.ogg",
     "This is Bravo. We're just about ready to kick things off here."},
    {"GP_CharlieReady","1985/missions/22returntoeden.eden/sound/22r31.ogg", "Charlie to Alpha. Ready for attack."},
    {"GP_CharlieInPlace", "1985/missions/32counterstrike.cain/sound/32r11.ogg",
     "This is Charlie. We're in place. Ready to engage."},
    {"GP_BravoAttacking", "1985/missions/19turningthetide.abel/sound/19r03.ogg",
     "We copy you, Alpha. Commencing attack. See you round the campfire. Bravo out."},
    {"GP_BravoContacts", "1985/missions/18scouting.abel/sound/18r03.ogg",
     "This is Bravo. I've got multiple infantry contacts. All units, engage!"},
    {"GP_BravoCampAhead", "1985/missions/19turningthetide.abel/sound/19r09.ogg", "Bravo to Alpha. Enemy camp ahead. Attacking!"},
    {"GP_BravoAreaSecure", "1985/missions/18scouting.abel/sound/18r04.ogg",
     "Alpha One, this is Bravo. Nice going, boys. The area's secure. Thanks for your assistance, lieutenant."},
    // the player's orders to the fire teams (no callsign)
    {"GP_PlanA", "resistance/missions/05scrap.noe/sound/m05r01.ogg",
     "All units. We're proceeding with plan A. Get into position and wait for my orders. Out."},
    {"GP_MoveOut", "resistance/missions/05scrap.noe/sound/m05r03.ogg", "All units. Move out. Repeat: move, move, move!"},
    // the fire teams' answers
    {"GP_WilcoOnWay", "resistance/missions/03bsecondservice.noe/sound/m03br18.ogg", "Wilco. On way. Out."},
    {"GP_Wilco", "resistance/missions/18firefight.noe/sound/m18r04.ogg", "Wilco. Out."},
    {"GP_Roger", "resistance/missions/04ammolow.noe/sound/m04r11.ogg", "Roger. Out."},
    {"GP_Roger2", "resistance/missions/16chaseforrabbit.noe/sound/m16r15.ogg", "Roger. Out."},
    {"GP_YesSir", "1985/missions/10battleofhoudan.abel/sound/10r14.ogg", "Yes, sir."},
    {"GP_Acknowledged", "1985/missions/17takingcommand.abel/sound/17r18.ogg", "Acknowledged."},
    // contact
    {"GP_Ruskies", "1985/missions/05bstrangemeeting.eden/sound/05br23.ogg", "Here come the damn Ruskies. Kill 'em all!"},
    {"GP_PatrolContact", "1985/missions/03acamping.eden/sound/03ar3.ogg",
     "Three, no, four infantry contacts ahead. Looks like a Russian patrol. All units, return fire!"},
    {"GP_GuardAhead", "1985/missions/06bundercover.eden/sound/06br16.ogg", "Look out! Russian guard ahead!"},
    {"GP_MoreRussians", "1985/missions/06arescue.eden/sound/06ar07.ogg", "Damn! More Russians. Attack!"},
    {"GP_BitesTheDust", "1985/missions/11interdiction.abel/sound/11r05.ogg",
     "Another bunch of bad guys bites the dust. Am I good, or am I good?"},
};
const StockLine StockSounds[] = {
    // the player to himself, leaving the mission area
    {"GP_CheckPlan", "1985/dtaext/sound/l06.ogg", "This is all wrong. I really should check my mission plan..."},
    {"GP_CheckMap", "resistance/dtaext/sound/playeraway.ogg", "Damn, where am I going? I should check my map."},
    // Soviet soldiers chatting (33 Escape's camp), heard close by
    {"GP_Rus1", "1985/missions/33escape.cain/sound/x33_110.ogg", ""},
    {"GP_Rus2", "1985/missions/33escape.cain/sound/x33_111.ogg", ""},
    {"GP_Rus3", "1985/missions/33escape.cain/sound/x33_112.ogg", ""},
    {"GP_Rus4", "1985/missions/33escape.cain/sound/x33_113.ogg", ""},
    {"GP_Rus5", "1985/missions/33escape.cain/sound/x33_115.ogg", ""},
    {"GP_Rus6", "1985/missions/33escape.cain/sound/x33_116.ogg", ""},
    {"GP_Rus7", "1985/missions/33escape.cain/sound/x33_117.ogg", ""},
    {"GP_Rus8", "1985/missions/33escape.cain/sound/x33_118.ogg", ""},
    {"GP_Rus9", "1985/missions/33escape.cain/sound/x33_120.ogg", ""},
    {"GP_Rus10", "1985/missions/33escape.cain/sound/x33_121.ogg", ""},
    {"GP_Rus11", "1985/missions/33escape.cain/sound/x33_133.ogg", ""},
    {"GP_Rus12", "1985/missions/33escape.cain/sound/x33_134.ogg", ""},
    {"GP_Rus13", "1985/missions/33escape.cain/sound/x33_136.ogg", ""},
};

std::string BuildRadio()
{
    auto bank = [](const char* path)
    {
        std::string s = "\\campaigns\\";
        for (const char* c = path; *c; c++)
        {
            s += *c == '/' ? '\\' : *c;
        }
        return s;
    };
    auto quoted = [](const char* text)
    {
        std::string s;
        for (const char* c = text; *c; c++)
        {
            s += *c == '"' ? std::string("\"\"") : std::string(1, *c);
        }
        return s;
    };
    std::ostringstream cfg;
    cfg << "class CfgRadio\n{\n";
    for (const StockLine& line : StockRadio)
    {
        cfg << "\tclass " << line.className << "\n\t{\n\t\tname=\"\";\n\t\tsound[]={\"" << bank(line.sound)
            << "\",db-40,1.0};\n\t\ttitle=\"" << quoted(line.title) << "\";\n\t};\n";
    }
    cfg << "};\nclass CfgSounds\n{\n";
    for (const StockLine& line : StockSounds)
    {
        cfg << "\tclass " << line.className << "\n\t{\n\t\tname=\"\";\n\t\tsound[]={\"" << bank(line.sound)
            << "\",db-5,1.0};\n\t\ttitles[]={";
        if (*line.title)
        {
            cfg << "0,\"" << quoted(line.title) << "\"";
        }
        cfg << "};\n\t};\n";
    }
    cfg << "};\n";
    return cfg.str();
}

// Island Thunder's SOPMOD M4 without its suppressor: the suppressor is the
// accessory part past the handguard (the barrel and its flash hider stay, in
// the rifle's own body). Ghost Recon space: grip at the origin, barrel +Y.
void StripSuppressor(GR::Model& model)
{
    for (auto& obj : model.objects)
    {
        for (auto& mesh : obj.meshes)
        {
            const bool accessory = mesh.textureIndex >= 0 && mesh.textureIndex < static_cast<int>(model.textures.size()) &&
                                   Lower(model.textures[mesh.textureIndex].name).find("accesor") != std::string::npos;
            if (!accessory)
            {
                continue;
            }
            std::vector<GR::Mesh::Face> kept;
            for (const auto& f : mesh.faces)
            {
                float y = 0;
                for (int k = 0; k < 3; k++)
                {
                    y += obj.positions[f.position[k]].y / 3;
                }
                if (y < 0.42f)
                {
                    kept.push_back(f);
                }
            }
            mesh.faces = kept;
        }
    }
}

// The weapon select screen's weapon icons: <mod>\icons\<class>.png (empty: none).
fs::path GIconFolder;

// The briefing's gear picture of a weapon (the config's picture): its icon
// fitted into 128x64, as the stock pictures are.
bool WriteGearPicture(const fs::path& icon, const fs::path& paa)
{
    const Poseidon::Image image = Poseidon::Image::FromFile(icon.string()).ToRGBA();
    if (!image.valid())
    {
        return false;
    }
    const int w = 128, h = 64, margin = 4;
    const float scale = std::min(float(w - 2 * margin) / image.width(), float(h - 2 * margin) / image.height());
    const int sw = std::max(1, int(image.width() * scale)), sh = std::max(1, int(image.height() * scale));
    const int x0 = (w - sw) / 2, y0 = (h - sh) / 2;
    std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
    const std::vector<uint8_t>& src = image.data();
    for (int y = 0; y < sh; y++)
    {
        for (int x = 0; x < sw; x++)
        {
            // box filter over the source texels this pixel covers
            const int ax = int(x / scale), bx = std::max(ax + 1, int((x + 1) / scale));
            const int ay = int(y / scale), by = std::max(ay + 1, int((y + 1) / scale));
            int sum = 0, n = 0;
            for (int sy = ay; sy < by && sy < image.height(); sy++)
            {
                for (int sx = ax; sx < bx && sx < image.width(); sx++)
                {
                    sum += src[(size_t(sy) * image.width() + sx) * 4 + 3];
                    n++;
                }
            }
            uint8_t* p = &rgba[(size_t(y0 + y) * w + x0 + x) * 4];
            p[0] = p[1] = p[2] = 255;
            p[3] = uint8_t(n ? sum / n : 0);
        }
    }
    return Poseidon::PAAEncoder::WritePAA(paa.string(), Poseidon::Image::FromRGBA(w, h, rgba),
                                          Poseidon::PixelFormat::ARGB4444);
}

// --- Projected textures and stock weapons ---------------------------------
//
// Stock weapon textures are side views laid flat on the model; a texture can
// be taken from one weapon to another of the same kind by looking at the
// source from the side and from above (RenderView) and painting each texel of
// the target's own texture with what those views show at the point of the
// target the texel lies on (BakeFaces), the two models laid over each other
// by length (Alignment).

namespace MLODW = Poseidon::Asset::Formats::MLOD;

struct Picture
{
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
    bool valid() const { return width > 0 && height > 0 && rgba.size() == size_t(width) * height * 4; }
};

// Bilinear colour at (u, v), the picture repeated (wrap) or its edge held.
void SamplePicture(const Picture& p, float u, float v, bool wrap, float out[4])
{
    if (wrap)
    {
        u -= std::floor(u);
        v -= std::floor(v);
    }
    const float x = u * p.width - 0.5f, y = v * p.height - 0.5f;
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const float fx = x - x0, fy = y - y0;
    auto at = [&](int xx, int yy)
    {
        if (wrap)
        {
            xx = ((xx % p.width) + p.width) % p.width;
            yy = ((yy % p.height) + p.height) % p.height;
        }
        else
        {
            xx = std::clamp(xx, 0, p.width - 1);
            yy = std::clamp(yy, 0, p.height - 1);
        }
        return &p.rgba[(size_t(yy) * p.width + xx) * 4];
    };
    const uint8_t *a = at(x0, y0), *b = at(x0 + 1, y0), *c = at(x0, y0 + 1), *d = at(x0 + 1, y0 + 1);
    for (int k = 0; k < 4; k++)
    {
        out[k] = (a[k] * (1 - fx) + b[k] * fx) * (1 - fy) + (c[k] * (1 - fx) + d[k] * fx) * fy;
    }
}

// Fills the empty (alpha 0) pixels with the colour of the nearest filled one
// (flood outwards, up to `reach` pixels); whatever is still empty then takes
// the mean colour. All opaque after.
void FillEmpty(Picture& p, int reach)
{
    const int w = p.width, h = p.height;
    std::vector<int> dist(size_t(w) * h, -1);
    std::vector<size_t> queue;
    double mean[3] = {0, 0, 0};
    for (size_t i = 0; i < dist.size(); i++)
    {
        if (p.rgba[i * 4 + 3] > 0)
        {
            dist[i] = 0;
            queue.push_back(i);
            for (int k = 0; k < 3; k++)
            {
                mean[k] += p.rgba[i * 4 + k];
            }
        }
    }
    const size_t filled = queue.size();
    for (size_t head = 0; head < queue.size(); head++)
    {
        const size_t i = queue[head];
        if (dist[i] >= reach)
        {
            continue;
        }
        const int x = int(i % w), y = int(i / w);
        const int nx[4] = {x - 1, x + 1, x, x}, ny[4] = {y, y, y - 1, y + 1};
        for (int n = 0; n < 4; n++)
        {
            if (nx[n] < 0 || ny[n] < 0 || nx[n] >= w || ny[n] >= h)
            {
                continue;
            }
            const size_t j = size_t(ny[n]) * w + nx[n];
            if (dist[j] >= 0)
            {
                continue;
            }
            dist[j] = dist[i] + 1;
            std::copy_n(&p.rgba[i * 4], 3, &p.rgba[j * 4]);
            queue.push_back(j);
        }
    }
    for (size_t i = 0; i < dist.size(); i++)
    {
        uint8_t* q = &p.rgba[i * 4];
        if (dist[i] < 0)
        {
            for (int k = 0; k < 3; k++)
            {
                q[k] = filled ? uint8_t(mean[k] / filled) : 64;
            }
        }
        q[3] = 255;
    }
}

bool IsTextured(const MLODW::WriterFace& face)
{
    return !face.texture.empty() && face.vertices.size() >= 3;
}

// Bounds (file frame) of the LOD's textured faces.
void TexturedBounds(const MLODW::WriterLod& lod, float lo[3], float hi[3])
{
    for (int k = 0; k < 3; k++)
    {
        lo[k] = 1e9f, hi[k] = -1e9f;
    }
    for (const auto& face : lod.faces)
    {
        if (!IsTextured(face))
        {
            continue;
        }
        for (const auto& v : face.vertices)
        {
            const auto& p = lod.points[v.point];
            const float c[3] = {p.x, p.y, p.z};
            for (int k = 0; k < 3; k++)
            {
                lo[k] = std::min(lo[k], c[k]);
                hi[k] = std::max(hi[k], c[k]);
            }
        }
    }
}

// Area-weighted centre of the LOD's textured faces.
void TexturedCentre(const MLODW::WriterLod& lod, float centre[3])
{
    double sum[3] = {0, 0, 0}, total = 0;
    for (const auto& face : lod.faces)
    {
        if (!IsTextured(face))
        {
            continue;
        }
        for (size_t k = 1; k + 1 < face.vertices.size(); k++)
        {
            const auto& a = lod.points[face.vertices[0].point];
            const auto& b = lod.points[face.vertices[k].point];
            const auto& c = lod.points[face.vertices[k + 1].point];
            const float e1[3] = {b.x - a.x, b.y - a.y, b.z - a.z}, e2[3] = {c.x - a.x, c.y - a.y, c.z - a.z};
            const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                                e1[0] * e2[1] - e1[1] * e2[0]};
            const double area = 0.5 * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            sum[0] += area * (a.x + b.x + c.x) / 3;
            sum[1] += area * (a.y + b.y + c.y) / 3;
            sum[2] += area * (a.z + b.z + c.z) / 3;
            total += area;
        }
    }
    for (int k = 0; k < 3; k++)
    {
        centre[k] = total > 0 ? float(sum[k] / total) : 0.0f;
    }
}

// A view of a model straight from the side (seen from +Z, Y up the picture)
// or from above (seen from +Y, Z up), file X across; empty background filled
// from the edges of the model.
// An icon's picture written: the weapon's colours (`rgb`, 0-255, per pixel)
// as a grey picture (the gear screen tints it), its shades stretched so a
// black rifle shows its detail, its outline bright; `cover` (0-1) its alpha.
void WriteShadedIcon(int w, int h, const std::vector<float>& rgb, const std::vector<float>& cover,
                     const fs::path& file)
{
    std::vector<float> lum(size_t(w) * h, 0);
    std::vector<float> seen;
    for (size_t i = 0; i < lum.size(); i++)
    {
        lum[i] = (0.3f * rgb[i * 3] + 0.59f * rgb[i * 3 + 1] + 0.11f * rgb[i * 3 + 2]) / 255.0f;
        if (cover[i] > 0.5f)
        {
            seen.push_back(lum[i]);
        }
    }
    float lo = 0, hi = 1;
    if (seen.size() > 16)
    {
        std::sort(seen.begin(), seen.end());
        lo = seen[seen.size() * 5 / 100];
        hi = seen[seen.size() * 95 / 100];
    }
    const float range = std::max(0.25f, hi - lo); // (a flat grey model stays grey)
    std::vector<uint8_t> out(size_t(w) * h * 4, 0);
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            const size_t i = size_t(y) * w + x;
            float v = 0.3f + 0.7f * std::clamp((lum[i] - lo) / range, 0.0f, 1.0f);
            // the edge: where a neighbour is (mostly) clear
            bool edge = false;
            for (const auto [dx, dy] : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}})
            {
                const int nx = x + dx, ny = y + dy;
                edge = edge || nx < 0 || ny < 0 || nx >= w || ny >= h || cover[size_t(ny) * w + nx] < 0.5f;
            }
            if (edge && cover[i] > 0)
            {
                v = std::max(v, 0.95f);
            }
            const uint8_t g = uint8_t(std::clamp(v, 0.0f, 1.0f) * 255);
            uint8_t* q = &out[i * 4];
            q[0] = q[1] = q[2] = g;
            q[3] = uint8_t(std::clamp(cover[i], 0.0f, 1.0f) * 255);
        }
    }
    fs::create_directories(file.parent_path());
    Poseidon::Image::FromRGBA(w, h, out).Save(file.string());
}

// The side view's bounds of a Ghost Recon weapon model (barrel along +Y, up +Z).
struct IconFrame
{
    float minY = 1e9f, maxY = -1e9f, minZ = 1e9f, maxZ = -1e9f;
    bool valid() const { return maxY > minY && maxZ > minZ; }
};

IconFrame ModelFrame(const GR::Model& model)
{
    IconFrame f;
    for (const auto& obj : model.objects)
    {
        for (const auto& mesh : obj.meshes)
        {
            for (const auto& face : mesh.faces)
            {
                for (int k = 0; k < 3; k++)
                {
                    const GR::Vec3& p = obj.positions[face.position[k]];
                    f.minY = std::min(f.minY, p.y);
                    f.maxY = std::max(f.maxY, p.y);
                    f.minZ = std::min(f.minZ, p.z);
                    f.maxZ = std::max(f.maxZ, p.z);
                }
            }
        }
    }
    return f;
}

// Where each part of a model landed in its icon: pixels (x0, y0, x1, y1).
struct IconLayout
{
    int width = 0, height = 0;
    std::map<std::string, std::array<int, 4>> parts;
};

// A weapon's icon, as Ghost Recon's kit pictures draw them: from the side
// (barrel to the right), `width` pixels wide, in its textures' shades
// (`textures` by the model's texture index; none: flat grey), lit from the
// viewer and above. `frame` keeps the scale and place of a weapon's other
// combinations (its attachments) the same.
IconLayout WriteWeaponIcon(const GR::Model& model, const fs::path& file, int width = 320,
                           const std::vector<Picture>* textures = nullptr, const IconFrame* frame = nullptr)
{
    IconLayout layout;
    const IconFrame f = frame ? *frame : ModelFrame(model);
    if (!f.valid())
    {
        return layout;
    }
    const int ss = 3; // supersampling
    const int margin = 4;
    const float scale = (width - 2 * margin) * ss / (f.maxY - f.minY);
    const int w = width * ss, h = static_cast<int>((f.maxZ - f.minZ) * scale) + 2 * margin * ss;
    std::vector<float> depth(size_t(w) * h, -1e9f);
    std::vector<float> colour(size_t(w) * h * 3, 0);
    std::vector<int16_t> part(size_t(w) * h, -1);
    for (size_t oi = 0; oi < model.objects.size(); oi++)
    {
        const auto& obj = model.objects[oi];
        for (const auto& mesh : obj.meshes)
        {
            const Picture* tex = textures && mesh.textureIndex >= 0 && mesh.textureIndex < int(textures->size()) &&
                                         (*textures)[mesh.textureIndex].valid()
                                     ? &(*textures)[mesh.textureIndex]
                                     : nullptr;
            for (const auto& face : mesh.faces)
            {
                float x[3], y[3], d[3], u[3] = {}, v[3] = {};
                for (int k = 0; k < 3; k++)
                {
                    const GR::Vec3& p = obj.positions[face.position[k]];
                    x[k] = margin * ss + (p.y - f.minY) * scale;
                    y[k] = margin * ss + (f.maxZ - p.z) * scale;
                    d[k] = p.x;
                    if (face.corner[k] < mesh.uvs.size())
                    {
                        u[k] = mesh.uvs[face.corner[k]].x;
                        v[k] = mesh.uvs[face.corner[k]].y;
                    }
                }
                const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
                if (std::fabs(area) < 1e-6f)
                {
                    continue;
                }
                // flat shading: lit from the viewer (+X), a little from above
                const GR::Vec3& a = obj.positions[face.position[0]];
                const GR::Vec3& b = obj.positions[face.position[1]];
                const GR::Vec3& c = obj.positions[face.position[2]];
                const float e1[3] = {b.x - a.x, b.y - a.y, b.z - a.z}, e2[3] = {c.x - a.x, c.y - a.y, c.z - a.z};
                const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                                    e1[0] * e2[1] - e1[1] * e2[0]};
                const float len = std::max(1e-9f, std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]));
                const float shade = 0.5f + 0.4f * std::fabs(n[0]) / len + 0.2f * std::max(0.0f, n[2] / len);
                const int x0 = std::max(0, static_cast<int>(std::floor(std::min({x[0], x[1], x[2]}))));
                const int x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max({x[0], x[1], x[2]}))));
                const int y0 = std::max(0, static_cast<int>(std::floor(std::min({y[0], y[1], y[2]}))));
                const int y1 = std::min(h - 1, static_cast<int>(std::ceil(std::max({y[0], y[1], y[2]}))));
                for (int py = y0; py <= y1; py++)
                {
                    for (int px = x0; px <= x1; px++)
                    {
                        const float sx = px + 0.5f, sy = py + 0.5f;
                        float bc[3];
                        bc[0] = ((x[1] - sx) * (y[2] - sy) - (x[2] - sx) * (y[1] - sy)) / area;
                        bc[1] = ((x[2] - sx) * (y[0] - sy) - (x[0] - sx) * (y[2] - sy)) / area;
                        bc[2] = 1 - bc[0] - bc[1];
                        if (bc[0] < -1e-4f || bc[1] < -1e-4f || bc[2] < -1e-4f)
                        {
                            continue;
                        }
                        const size_t i = size_t(py) * w + px;
                        const float dd = bc[0] * d[0] + bc[1] * d[1] + bc[2] * d[2];
                        if (dd <= depth[i])
                        {
                            continue;
                        }
                        float texel[4] = {110, 110, 110, 255};
                        if (tex)
                        {
                            SamplePicture(*tex, bc[0] * u[0] + bc[1] * u[1] + bc[2] * u[2],
                                          bc[0] * v[0] + bc[1] * v[1] + bc[2] * v[2], true, texel);
                        }
                        if (texel[3] < 128)
                        {
                            continue; // see-through
                        }
                        depth[i] = dd;
                        for (int k = 0; k < 3; k++)
                        {
                            colour[i * 3 + k] = std::min(255.0f, texel[k] * shade);
                        }
                        part[i] = int16_t(oi);
                    }
                }
            }
        }
    }
    const int ow = w / ss, oh = h / ss;
    std::vector<float> rgb(size_t(ow) * oh * 3, 0), cover(size_t(ow) * oh, 0);
    for (int oy = 0; oy < oh; oy++)
    {
        for (int ox = 0; ox < ow; ox++)
        {
            int covered = 0;
            float sum[3] = {0, 0, 0};
            for (int sy = 0; sy < ss; sy++)
            {
                for (int sx = 0; sx < ss; sx++)
                {
                    const size_t i = size_t(oy * ss + sy) * w + ox * ss + sx;
                    if (part[i] < 0)
                    {
                        continue;
                    }
                    covered++;
                    for (int k = 0; k < 3; k++)
                    {
                        sum[k] += colour[i * 3 + k];
                    }
                    const std::string name = Lower(model.objects[part[i]].name);
                    auto [it, fresh] = layout.parts.try_emplace(name, std::array<int, 4>{ox, oy, ox, oy});
                    if (!fresh)
                    {
                        auto& box = it->second;
                        box = {std::min(box[0], ox), std::min(box[1], oy), std::max(box[2], ox), std::max(box[3], oy)};
                    }
                }
            }
            const size_t o = size_t(oy) * ow + ox;
            cover[o] = float(covered) / (ss * ss);
            for (int k = 0; k < 3; k++)
            {
                rgb[o * 3 + k] = covered ? sum[k] / covered : 0;
            }
        }
    }
    WriteShadedIcon(ow, oh, rgb, cover, file);
    layout.width = ow, layout.height = oh;
    return layout;
}

// A model's textures as pictures, by its texture index (none: invalid).
std::vector<Picture> IconTextures(const std::vector<GR::RsbImage>& images)
{
    std::vector<Picture> pictures;
    for (const auto& image : images)
    {
        Picture p;
        if (image.width > 0 && image.height > 0 && image.rgba.size() == size_t(image.width) * image.height * 4)
        {
            p.width = image.width, p.height = image.height, p.rgba = image.rgba;
        }
        pictures.push_back(std::move(p));
    }
    return pictures;
}

// Each attachment slot's place on its weapon's icons (the parts of its
// options, as fractions of the icon: x0, y0, x1, y1), by weapon and slot: the
// attachment window puts the slot's buttons there.
std::map<std::string, std::map<std::string, std::array<float, 4>>> GIconSlotBoxes;

struct OrthoView
{
    Picture picture;
    std::vector<uint8_t> covered; // pixels the model covers
    int axis = 1;                 // up the picture: 1 (Y, side view) or 2 (Z, top view)
    float x0 = 0, x1 = 1, a0 = 0, a1 = 1;
};

using TextureLookup = std::function<const Picture*(const std::string&)>;

OrthoView RenderView(const MLODW::WriterLod& lod, int axis, const TextureLookup& texture, int width)
{
    float lo[3], hi[3];
    TexturedBounds(lod, lo, hi);
    OrthoView view;
    view.axis = axis;
    view.x0 = lo[0], view.x1 = hi[0], view.a0 = lo[axis], view.a1 = hi[axis];
    const int depthAxis = axis == 1 ? 2 : 1;
    const int w = width;
    const int h = std::max(8, static_cast<int>(width * (view.a1 - view.a0) / std::max(1e-3f, view.x1 - view.x0)));
    view.picture.width = w, view.picture.height = h;
    view.picture.rgba.assign(size_t(w) * h * 4, 0);
    view.covered.assign(size_t(w) * h, 0);
    std::vector<float> depth(size_t(w) * h, -1e9f);
    for (const auto& face : lod.faces)
    {
        if (!IsTextured(face))
        {
            continue;
        }
        const Picture* tex = texture(face.texture);
        for (size_t k = 1; k + 1 < face.vertices.size(); k++)
        {
            const MLODW::WriterVertex* corner[3] = {&face.vertices[0], &face.vertices[k], &face.vertices[k + 1]};
            float px[3], py[3], pd[3], pu[3], pv[3];
            for (int c = 0; c < 3; c++)
            {
                const auto& p = lod.points[corner[c]->point];
                const float at[3] = {p.x, p.y, p.z};
                px[c] = (at[0] - view.x0) / (view.x1 - view.x0) * w;
                py[c] = (view.a1 - at[axis]) / (view.a1 - view.a0) * h;
                pd[c] = at[depthAxis];
                pu[c] = corner[c]->u, pv[c] = corner[c]->v;
            }
            const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
            if (std::fabs(area) < 1e-6f)
            {
                continue;
            }
            const int xa = std::max(0, static_cast<int>(std::floor(std::min({px[0], px[1], px[2]}))));
            const int xb = std::min(w - 1, static_cast<int>(std::ceil(std::max({px[0], px[1], px[2]}))));
            const int ya = std::max(0, static_cast<int>(std::floor(std::min({py[0], py[1], py[2]}))));
            const int yb = std::min(h - 1, static_cast<int>(std::ceil(std::max({py[0], py[1], py[2]}))));
            for (int y = ya; y <= yb; y++)
            {
                for (int x = xa; x <= xb; x++)
                {
                    const float sx = x + 0.5f, sy = y + 0.5f;
                    float b[3];
                    b[0] = ((px[1] - sx) * (py[2] - sy) - (px[2] - sx) * (py[1] - sy)) / area;
                    b[1] = ((px[2] - sx) * (py[0] - sy) - (px[0] - sx) * (py[2] - sy)) / area;
                    b[2] = 1 - b[0] - b[1];
                    if (b[0] < -1e-4f || b[1] < -1e-4f || b[2] < -1e-4f)
                    {
                        continue;
                    }
                    const size_t i = size_t(y) * w + x;
                    const float d = b[0] * pd[0] + b[1] * pd[1] + b[2] * pd[2];
                    if (d <= depth[i])
                    {
                        continue;
                    }
                    float colour[4] = {90, 90, 90, 255};
                    if (tex)
                    {
                        SamplePicture(*tex, b[0] * pu[0] + b[1] * pu[1] + b[2] * pu[2],
                                      b[0] * pv[0] + b[1] * pv[1] + b[2] * pv[2], true, colour);
                    }
                    if (colour[3] < 128)
                    {
                        continue; // see-through texel
                    }
                    depth[i] = d;
                    uint8_t* q = &view.picture.rgba[i * 4];
                    q[0] = uint8_t(colour[0]), q[1] = uint8_t(colour[1]), q[2] = uint8_t(colour[2]), q[3] = 255;
                    view.covered[i] = 1;
                }
            }
        }
    }
    FillEmpty(view.picture, 4096); // the whole background, from the model's edges
    return view;
}

// Target points to the source's frame: the two laid over each other, front
// ends together and scaled to the same length, centred alike up and across.
struct Alignment
{
    float k = 1;
    float tx0 = 0, sx0 = 0;
    float tc[3] = {0, 0, 0}, sc[3] = {0, 0, 0};

    Alignment(const MLODW::WriterLod& target, const MLODW::WriterLod& source)
    {
        float tlo[3], thi[3], slo[3], shi[3];
        TexturedBounds(target, tlo, thi);
        TexturedBounds(source, slo, shi);
        k = (shi[0] - slo[0]) / std::max(1e-3f, thi[0] - tlo[0]);
        tx0 = tlo[0], sx0 = slo[0];
        TexturedCentre(target, tc);
        TexturedCentre(source, sc);
    }
    void Map(const float p[3], float out[3]) const
    {
        out[0] = sx0 + (p[0] - tx0) * k;
        out[1] = sc[1] + (p[1] - tc[1]) * k;
        out[2] = sc[2] + (p[2] - tc[2]) * k;
    }
};

// A texture for the target's faces textured `name` (any LOD), `w` by `h`:
// each texel the colour the source's views show where it lies on the target
// (faces facing up or down from above, the rest from the side).
Picture BakeFaces(const std::vector<MLODW::WriterLod>& lods, const std::string& name, int w, int h,
                  const OrthoView& side, const OrthoView& top, const Alignment& align)
{
    Picture out;
    out.width = w, out.height = h;
    out.rgba.assign(size_t(w) * h * 4, 0);
    const std::string wanted = Lower(name);
    for (const auto& lod : lods)
    {
        if (lod.resolution >= 1e4f)
        {
            continue; // not a visual LOD
        }
        for (const auto& face : lod.faces)
        {
            if (!IsTextured(face) || Lower(face.texture) != wanted)
            {
                continue;
            }
            for (size_t k = 1; k + 1 < face.vertices.size(); k++)
            {
                const MLODW::WriterVertex* corner[3] = {&face.vertices[0], &face.vertices[k], &face.vertices[k + 1]};
                float pu[3], pv[3], pos[3][3];
                for (int c = 0; c < 3; c++)
                {
                    const auto& p = lod.points[corner[c]->point];
                    pos[c][0] = p.x, pos[c][1] = p.y, pos[c][2] = p.z;
                    pu[c] = corner[c]->u * w, pv[c] = corner[c]->v * h;
                }
                const float e1[3] = {pos[1][0] - pos[0][0], pos[1][1] - pos[0][1], pos[1][2] - pos[0][2]};
                const float e2[3] = {pos[2][0] - pos[0][0], pos[2][1] - pos[0][1], pos[2][2] - pos[0][2]};
                const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                                    e1[0] * e2[1] - e1[1] * e2[0]};
                const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                const OrthoView& view = len > 0 && std::fabs(n[1]) > 0.7f * len ? top : side;
                const float area = (pu[1] - pu[0]) * (pv[2] - pv[0]) - (pu[2] - pu[0]) * (pv[1] - pv[0]);
                if (std::fabs(area) < 1e-6f)
                {
                    continue;
                }
                const int xa = std::max(0, static_cast<int>(std::floor(std::min({pu[0], pu[1], pu[2]}))) - 1);
                const int xb = std::min(w - 1, static_cast<int>(std::ceil(std::max({pu[0], pu[1], pu[2]}))) + 1);
                const int ya = std::max(0, static_cast<int>(std::floor(std::min({pv[0], pv[1], pv[2]}))) - 1);
                const int yb = std::min(h - 1, static_cast<int>(std::ceil(std::max({pv[0], pv[1], pv[2]}))) + 1);
                for (int y = ya; y <= yb; y++)
                {
                    for (int x = xa; x <= xb; x++)
                    {
                        const float sx = x + 0.5f, sy = y + 0.5f;
                        float b[3];
                        b[0] = ((pu[1] - sx) * (pv[2] - sy) - (pu[2] - sx) * (pv[1] - sy)) / area;
                        b[1] = ((pu[2] - sx) * (pv[0] - sy) - (pu[0] - sx) * (pv[2] - sy)) / area;
                        b[2] = 1 - b[0] - b[1];
                        if (b[0] < -0.02f || b[1] < -0.02f || b[2] < -0.02f)
                        {
                            continue; // (a texel's width outside: no seams)
                        }
                        float p[3], s[3];
                        for (int c = 0; c < 3; c++)
                        {
                            p[c] = b[0] * pos[0][c] + b[1] * pos[1][c] + b[2] * pos[2][c];
                        }
                        align.Map(p, s);
                        const float u = (s[0] - view.x0) / (view.x1 - view.x0);
                        const float v = (view.a1 - s[view.axis]) / (view.a1 - view.a0);
                        float colour[4];
                        SamplePicture(view.picture, u, v, false, colour);
                        uint8_t* q = &out.rgba[(size_t(y) * w + x) * 4];
                        q[0] = uint8_t(colour[0]), q[1] = uint8_t(colour[1]), q[2] = uint8_t(colour[2]), q[3] = 255;
                    }
                }
            }
        }
    }
    FillEmpty(out, 16);
    return out;
}

// The LOD without its muzzle flash (the "zasleh" selection's faces made
// untextured): not part of the weapon's look or length.
MLODW::WriterLod WithoutFlash(const MLODW::WriterLod& lod)
{
    MLODW::WriterLod out = lod;
    for (const auto& sel : lod.selections)
    {
        if (Lower(sel.name) != "zasleh")
        {
            continue;
        }
        for (size_t f = 0; f < sel.faces.size() && f < out.faces.size(); f++)
        {
            if (sel.faces[f])
            {
                out.faces[f].texture.clear();
            }
        }
    }
    return out;
}

// The first visual LOD (the most detailed).
const MLODW::WriterLod* FirstVisualLod(const std::vector<MLODW::WriterLod>& lods)
{
    for (const auto& lod : lods)
    {
        if (lod.resolution < 1e4f)
        {
            return &lod;
        }
    }
    return nullptr;
}

// Textures of the stock models (Data.pbo), by their paths in the models.
class StockTextures
{
  public:
    StockTextures(const fs::path& cwaDir, const fs::path& dir) : _cwaDir(cwaDir), _dir(dir)
    {
        fs::create_directories(dir);
    }
    const Picture* Get(const std::string& path)
    {
        const std::string key = Lower(path);
        auto it = _cache.find(key);
        if (it == _cache.end())
        {
            std::string file = key;
            std::replace(file.begin(), file.end(), '\\', '/');
            file = fs::path(file).filename().string();
            fs::path found = Find(file);
            if (found.empty())
            {
                PboCommand::Extract((_cwaDir / "DTA" / "Data.pbo").string(), _dir.string(), file);
                found = Find(file);
            }
            Picture picture;
            if (!found.empty())
            {
                const Poseidon::DecodedImage image = Poseidon::DecodePAAFile(found.string());
                if (image.valid())
                {
                    picture.width = image.width, picture.height = image.height, picture.rgba = image.rgba;
                }
            }
            if (!picture.valid())
            {
                std::cerr << "  warning: stock texture " << path << " not found" << std::endl;
            }
            it = _cache.emplace(key, std::move(picture)).first;
        }
        return it->second.valid() ? &it->second : nullptr;
    }

  private:
    fs::path Find(const std::string& file) const
    {
        for (auto e = fs::recursive_directory_iterator(_dir); e != fs::recursive_directory_iterator(); ++e)
        {
            if (e->is_regular_file() && Lower(e->path().filename().string()) == file)
            {
                return e->path();
            }
        }
        return {};
    }
    fs::path _cwaDir, _dir;
    std::map<std::string, Picture> _cache;
};

// A stock weapon model (Data3D.pbo, without ".p3d") as editable LODs.
std::vector<MLODW::WriterLod> ReadStockModel(const fs::path& cwaDir, const fs::path& dir, const std::string& name)
{
    fs::create_directories(dir);
    const fs::path file = dir / (name + ".p3d");
    if (!fs::exists(file))
    {
        PboCommand::Extract((cwaDir / "DTA" / "Data3D.pbo").string(), dir.string(), name + ".p3d");
    }
    if (!fs::exists(file))
    {
        return {};
    }
    return MLODW::OdolToMlod(file.string());
}

// The weapon's side view as its icon (shaded, as WriteWeaponIcon's).
void WriteViewIcon(const OrthoView& view, const fs::path& file)
{
    const int w = view.picture.width / 2, h = view.picture.height / 2;
    std::vector<float> rgb(size_t(w) * h * 3, 0), cover(size_t(w) * h, 0);
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            int n = 0;
            float sum[3] = {0, 0, 0};
            for (int dy = 0; dy < 2; dy++)
            {
                for (int dx = 0; dx < 2; dx++)
                {
                    const size_t i = size_t(y * 2 + dy) * view.picture.width + x * 2 + dx;
                    if (view.covered[i])
                    {
                        n++;
                        for (int k = 0; k < 3; k++)
                        {
                            sum[k] += view.picture.rgba[i * 4 + k];
                        }
                    }
                }
            }
            const size_t o = size_t(y) * w + x;
            cover[o] = n / 4.0f;
            for (int k = 0; k < 3; k++)
            {
                rgb[o * 3 + k] = n ? sum[k] / n : 0;
            }
        }
    }
    WriteShadedIcon(w, h, rgb, cover, file);
}

// A projected texture written as a weapon texture: exposed for editing as
// <mod>\textures\default\weapons\<raw>.png, the user's picture of that name
// used instead when there is one.
void WriteBakedTexture(const Picture& baked, const fs::path& paa, const std::string& raw)
{
    Picture picture = baked;
    if (!GTextureFolder.empty())
    {
        const fs::path exposed = GTextureFolder / "default" / "weapons" / (raw + ".png");
        fs::create_directories(exposed.parent_path());
        Poseidon::Image::FromRGBA(baked.width, baked.height, baked.rgba).Save(exposed.string());
    }
    if (const fs::path mine = TextureOverride(raw, ""); !mine.empty())
    {
        const Poseidon::Image img = Poseidon::Image::FromFile(mine.string()).ToRGBA();
        if (img.valid())
        {
            picture.width = img.width(), picture.height = img.height(), picture.rgba = img.data();
            std::cout << "  " << raw << ": using " << mine.filename().string() << std::endl;
        }
    }
    if (!Poseidon::PAAEncoder::WritePAA(paa.string(), Poseidon::Image::FromRGBA(picture.width, picture.height,
                                                                              picture.rgba),
                                        Poseidon::PixelFormat::DXT1))
    {
        throw std::runtime_error("cannot write " + paa.string());
    }
    std::cout << "  projected texture -> " << paa.string() << std::endl;
}

// Paints the target LODs' faces textured `name` with the source model's look
// (BakeFaces), at `w` by `h`.
Picture ProjectTexture(const std::vector<MLODW::WriterLod>& target, const std::string& name, int w, int h,
                       const std::vector<MLODW::WriterLod>& source, const TextureLookup& sourceTextures)
{
    const MLODW::WriterLod* tl = FirstVisualLod(target);
    const MLODW::WriterLod* sl = FirstVisualLod(source);
    if (!tl || !sl)
    {
        return {};
    }
    const MLODW::WriterLod t = WithoutFlash(*tl), s = WithoutFlash(*sl);
    const OrthoView side = RenderView(s, 1, sourceTextures, 2048);
    const OrthoView top = RenderView(s, 2, sourceTextures, 2048);
    if (const char* debug = std::getenv("GR_PROJECT_DEBUG"))
    {
        std::string stem = Lower(name);
        std::replace(stem.begin(), stem.end(), '\\', '_');
        Poseidon::Image::FromRGBA(side.picture.width, side.picture.height, side.picture.rgba)
            .Save((fs::path(debug) / (stem + "_side.png")).string());
        Poseidon::Image::FromRGBA(top.picture.width, top.picture.height, top.picture.rgba)
            .Save((fs::path(debug) / (stem + "_top.png")).string());
    }
    return BakeFaces(target, name, w, h, side, top, Alignment(t, s));
}

// Cold War Assault's own weapons, brought back at their real size: the stock
// models are about half as big again as the weapons, which shows in Ghost
// Recon's soldiers' hands; each is scaled about its grip (where the hand
// holds it) to the real weapon's length.
struct StockWeaponPlan
{
    const char* model; // in Data3D.pbo
    const char* className;
    const char* base;
    const char* displayName;
    float length; // real overall length, metres
    int count;    // rounds per magazine
    const char* extra = nullptr;
    // a Ghost Recon weapon whose look is projected onto the stock model
    // (its textures replaced), or null to keep the stock textures
    const char* lookOf = nullptr;
};

const StockWeaponPlan StockWeaponPlans[] = {
    {"m21_proxy", "GR_M21", "M21", "M21", 1.118f, 20},
    {"svd_dragunov_proxy", "GR_SVDS", "SVDDragunov", "SVD (classic)", 1.225f, 10, nullptr, "GR_SVD"},
};

// Looks of converted Ghost Recon weapons (their LODs and textures), for
// StockWeaponPlan::lookOf.
struct WeaponLook
{
    std::vector<MLODW::WriterLod> lods;
    std::map<std::string, Picture> textures; // by engine path, lower case
};
std::map<std::string, WeaponLook> GWeaponLooks;

std::string BuildStockWeapons(const fs::path& cwaDir, const fs::path& staging)
{
    std::ostringstream cfg;
    const fs::path dir = staging.parent_path() / "stockweapons";
    StockTextures stockTextures(cwaDir, dir / "tex");
    std::map<std::string, Picture> bakedPictures; // (by engine path: the icons' textures)
    for (const auto& plan : StockWeaponPlans)
    {
        std::vector<MLODW::WriterLod> lods = ReadStockModel(cwaDir, dir, plan.model);
        const MLODW::WriterLod* visual = FirstVisualLod(lods);
        if (!visual)
        {
            std::cerr << "  warning: stock model " << plan.model << " not found, skipped" << std::endl;
            continue;
        }
        float lo[3], hi[3];
        TexturedBounds(WithoutFlash(*visual), lo, hi);
        const float k = plan.length / std::max(1e-3f, hi[0] - lo[0]);
        for (auto& lod : lods)
        {
            for (auto& p : lod.points)
            {
                p.x = GR::StockRifleGrip[0] + (p.x - GR::StockRifleGrip[0]) * k;
                p.y = GR::StockRifleGrip[1] + (p.y - GR::StockRifleGrip[1]) * k;
                p.z = GR::StockRifleGrip[2] + (p.z - GR::StockRifleGrip[2]) * k;
            }
        }
        const std::string file = Lower(std::string(plan.className).substr(3)) + "s";

        // another weapon's look: each opaque stock texture of the model
        // replaced by one projected from it
        if (plan.lookOf)
        {
            auto look = GWeaponLooks.find(plan.lookOf);
            if (look == GWeaponLooks.end())
            {
                std::cerr << "  warning: " << plan.lookOf << " not converted: " << plan.className
                          << " keeps the stock textures" << std::endl;
            }
            else
            {
                const TextureLookup source = [&](const std::string& path) -> const Picture*
                {
                    auto it = look->second.textures.find(Lower(path));
                    return it == look->second.textures.end() || !it->second.valid() ? nullptr : &it->second;
                };
                std::vector<std::string> names;
                for (const auto& lod : lods)
                {
                    for (const auto& face : lod.faces)
                    {
                        if (lod.resolution < 1e4f && IsTextured(face) &&
                            std::find(names.begin(), names.end(), Lower(face.texture)) == names.end())
                        {
                            names.push_back(Lower(face.texture));
                        }
                    }
                }
                int index = 0;
                for (const std::string& name : names)
                {
                    const Picture* stock = stockTextures.Get(name);
                    bool seeThrough = false;
                    for (size_t i = 3; stock && i < stock->rgba.size() && !seeThrough; i += 4)
                    {
                        seeThrough = stock->rgba[i] < 250;
                    }
                    if (seeThrough)
                    {
                        continue; // glass, sights: kept
                    }
                    const int w = std::clamp(stock ? stock->width * 2 : 512, 256, 1024);
                    const int h = std::clamp(stock ? stock->height * 2 : 512, 64, 1024);
                    const Picture baked = ProjectTexture(lods, name, w, h, look->second.lods, source);
                    if (!baked.valid())
                    {
                        continue;
                    }
                    const std::string raw = file + "_" + std::to_string(index++);
                    WriteBakedTexture(baked, staging / "w" / (raw + ".paa"), raw);
                    bakedPictures[Lower("gr\\w\\" + raw + ".paa")] = baked;
                    const std::string path = "gr\\w\\" + raw + ".paa";
                    for (auto& lod : lods)
                    {
                        for (auto& face : lod.faces)
                        {
                            if (Lower(face.texture) == name)
                            {
                                face.texture = path;
                            }
                        }
                    }
                }
            }
        }

        const auto data = MLODW::WriteMlod(lods);
        std::ofstream(staging / "w" / (file + ".p3d"), std::ios::binary)
            .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));

        // the icon and the briefing's picture, from the side
        bool picture = false;
        if (!GIconFolder.empty())
        {
            const TextureLookup textured = [&](const std::string& path) -> const Picture*
            {
                const auto it = bakedPictures.find(Lower(path));
                if (it != bakedPictures.end())
                {
                    return &it->second;
                }
                const Picture* stock = stockTextures.Get(path);
                return stock && stock->valid() ? stock : nullptr;
            };
            const OrthoView side = RenderView(WithoutFlash(*FirstVisualLod(lods)), 1, textured, 960);
            const fs::path icon = GIconFolder / (std::string(plan.className) + ".png");
            WriteViewIcon(side, icon);
            picture = WriteGearPicture(icon, staging / "w" / (file + "_pic.paa"));
        }

        const std::string name = std::string("\"") + plan.displayName + "\"";
        cfg << "\tclass " << plan.className << ": " << plan.base << "\n\t{\n"
            << "\t\tscopeWeapon=2;\n\t\tscopeMagazine=2;\n"
            << "\t\tmodel=\"\\gr\\w\\" << file << "\";\n"
            << "\t\tdisplayName=" << name << ";\n"
            << "\t\tdisplayNameMagazine=" << name << ";\n"
            << "\t\tshortNameMagazine=" << name << ";\n"
            << "\t\tmagazines[]={" << MagazineList(plan.className) << "};\n"
            << "\t\tcount=" << plan.count << ";\n";
        if (picture)
        {
            cfg << "\t\tpicture=\"\\gr\\w\\" << file << "_pic.paa\";\n";
        }
        if (float moa = WeaponGroupMoa(plan.className); moa > 0)
        {
            cfg << "\t\tdispersion=" << moa * DispersionPerMoa << ";\n";
        }
        if (const ScopeSpec* scope = WeaponScope(plan.className))
        {
            cfg << "\t\topticsZoomMin=" << UnmagnifiedZoom / scope->magnification << ";\n\t\topticsZoomMax="
                << UnmagnifiedZoom / scope->magnification << ";\n";
        }
        if (plan.extra)
        {
            cfg << plan.extra;
        }
        cfg << "\t};\n";
        std::cout << "  " << plan.model << " -> " << plan.className << " (scaled " << k << ")" << std::endl;
    }
    return cfg.str();
}

// Bullet wounds (the engine's HitDecals): blood stains laid on a soldier where
// bullets strike, as Ghost Recon has them. Each is a quad a metre across in its
// XY plane (scaled down by the engine), seen from both sides, with a stain
// painted here: a dark entry hole, wet blood round it, and an irregular patch
// soaked into the cloth, thin and see-through at its edge. Exposed for editing as
// <mod>\textures\default\fx\wound<N>.png.
Picture PaintWound(uint32_t seed)
{
    const int size = 256;
    Picture p;
    p.width = p.height = size;
    p.rgba.assign(size_t(size) * size * 4, 0);
    uint32_t state = seed * 2654435761u + 12345u;
    auto random = [&]()
    {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) / 16777216.0f;
    };
    // smooth value noise over the picture (a few octaves): the weave the blood
    // soaks along, breaking up its edge and its depth
    auto makeGrid = [&](int n)
    {
        std::vector<float> g(size_t(n + 1) * (n + 1));
        for (auto& v : g)
        {
            v = random();
        }
        return g;
    };
    const int octaves[3] = {5, 13, 31};
    std::vector<float> grids[3] = {makeGrid(octaves[0]), makeGrid(octaves[1]), makeGrid(octaves[2])};
    auto noise = [&](float u, float v)
    {
        float sum = 0, weight = 0, amp = 1;
        for (int o = 0; o < 3; o++)
        {
            const int n = octaves[o];
            const float x = u * n, y = v * n;
            const int x0 = std::min(int(x), n - 1), y0 = std::min(int(y), n - 1);
            float fx = x - x0, fy = y - y0;
            fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
            const std::vector<float>& g = grids[o];
            auto at = [&](int i, int j) { return g[size_t(j) * (n + 1) + i]; };
            const float a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * fx;
            const float b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * fx;
            sum += (a + (b - a) * fy) * amp;
            weight += amp;
            amp *= 0.5f;
        }
        return sum / weight; // 0..1
    };
    // the patch: a main blot and a few lobes round it where the blood ran
    // further into the cloth
    struct Blot
    {
        float x, y, r;
    };
    std::vector<Blot> blots{{0, 0, 0.2f + 0.05f * random()}};
    const int lobes = 2 + int(random() * 3);
    for (int k = 0; k < lobes; k++)
    {
        const float a = random() * 6.2832f, d = 0.12f + 0.12f * random();
        blots.push_back({std::cos(a) * d, std::sin(a) * d, 0.06f + 0.07f * random()});
    }
    for (int y = 0; y < size; y++)
    {
        for (int x = 0; x < size; x++)
        {
            const float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            const float cu = u - 0.5f, cv = v - 0.5f;
            const float r = std::sqrt(cu * cu + cv * cv);
            const float n = noise(u, v), fine = noise(v * 0.7f + 0.13f, u * 0.7f + 0.29f);
            // how far inside the patch (positive inside), its edge broken by the weave
            float inside = -1;
            for (const Blot& b : blots)
            {
                const float d = std::sqrt((cu - b.x) * (cu - b.x) + (cv - b.y) * (cv - b.y));
                inside = std::max(inside, b.r - d);
            }
            inside += 0.17f * (n - 0.5f) + 0.07f * (fine - 0.5f);
            // never past the quad's edge
            inside = std::min(inside, 0.48f - r);
            if (inside <= -0.015f)
            {
                continue;
            }
            // soaked: thin and soft at the edge, heavier and darker inwards
            const float soak = std::clamp(inside / 0.12f, 0.0f, 1.0f);
            const float edge = std::clamp((inside + 0.015f) / 0.025f, 0.0f, 1.0f);
            float alpha = edge * (0.45f + 0.35f * soak) * (0.75f + 0.5f * fine);
            float red = 105 - 55 * soak, green = 14 - 9 * soak, blue = 12 - 8 * soak;
            // the hole, and the wet blood right round it
            const float hole = std::clamp((0.05f - r) / 0.015f, 0.0f, 1.0f);
            const float wet = std::clamp((0.11f - r) / 0.06f, 0.0f, 1.0f);
            alpha = std::max(alpha, 0.75f * wet);
            red = red + (40 - red) * wet;
            green = green + (4 - green) * wet;
            blue = blue + (4 - blue) * wet;
            alpha = std::max(alpha, 0.95f * hole);
            red = red + (18 - red) * hole, green = green + (5 - green) * hole, blue = blue + (5 - blue) * hole;
            const float shade = 0.85f + 0.3f * fine;
            uint8_t* q = &p.rgba[(size_t(y) * size + x) * 4];
            q[0] = uint8_t(std::clamp(red * shade, 0.0f, 255.0f));
            q[1] = uint8_t(std::clamp(green * shade, 0.0f, 255.0f));
            q[2] = uint8_t(std::clamp(blue * shade, 0.0f, 255.0f));
            q[3] = uint8_t(std::clamp(alpha, 0.0f, 1.0f) * 255);
        }
    }
    return p;
}

// Smooth value noise (a few octaves, 0..1) over the unit square, from a seed.
class ValueNoise
{
  public:
    ValueNoise(uint32_t seed, std::initializer_list<int> octaves) : _octaves(octaves)
    {
        uint32_t state = seed * 2246822519u + 374761393u;
        for (int n : _octaves)
        {
            std::vector<float> g(size_t(n + 1) * (n + 1));
            for (auto& v : g)
            {
                state = state * 1664525u + 1013904223u;
                v = (state >> 8) / 16777216.0f;
            }
            _grids.push_back(std::move(g));
        }
    }
    float operator()(float u, float v) const
    {
        float sum = 0, weight = 0, amp = 1;
        for (size_t o = 0; o < _octaves.size(); o++)
        {
            const int n = _octaves[o];
            const float x = std::clamp(u, 0.0f, 1.0f) * n, y = std::clamp(v, 0.0f, 1.0f) * n;
            const int x0 = std::min(int(x), n - 1), y0 = std::min(int(y), n - 1);
            float fx = x - x0, fy = y - y0;
            fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
            const std::vector<float>& g = _grids[o];
            auto at = [&](int i, int j) { return g[size_t(j) * (n + 1) + i]; };
            const float a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * fx;
            const float b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * fx;
            sum += (a + (b - a) * fy) * amp;
            weight += amp;
            amp *= 0.5f;
        }
        return sum / weight;
    }

  private:
    std::vector<int> _octaves;
    std::vector<std::vector<float>> _grids;
};

// A blast's burn: a large irregular patch, faint (scorched and bloodied cloth)
// inside, blackened and charred at its ragged edge, peppered with small dark
// holes from the shrapnel.
Picture PaintBurn(uint32_t seed)
{
    const int size = 512;
    Picture p;
    p.width = p.height = size;
    p.rgba.assign(size_t(size) * size * 4, 0);
    uint32_t state = seed * 2654435761u + 977u;
    auto random = [&]()
    {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) / 16777216.0f;
    };
    const ValueNoise shape(seed * 7 + 1, {4, 9, 21}), grain(seed * 7 + 2, {24, 61}), char_(seed * 7 + 3, {11, 29});
    struct Blot
    {
        float x, y, r;
    };
    std::vector<Blot> blots{{0, 0, 0.22f + 0.05f * random()}};
    const int lobes = 4 + int(random() * 4);
    for (int k = 0; k < lobes; k++)
    {
        const float a = random() * 6.2832f, d = 0.1f + 0.15f * random();
        blots.push_back({std::cos(a) * d, std::sin(a) * d, 0.08f + 0.1f * random()});
    }
    struct Hole
    {
        float x, y, r;
    };
    std::vector<Hole> holes;
    const int nHoles = 25 + int(random() * 30);
    for (int k = 0; k < nHoles; k++)
    {
        const float a = random() * 6.2832f, d = 0.42f * std::sqrt(random());
        holes.push_back({0.5f + std::cos(a) * d, 0.5f + std::sin(a) * d, 0.004f + 0.009f * random()});
    }
    for (int y = 0; y < size; y++)
    {
        for (int x = 0; x < size; x++)
        {
            const float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            const float cu = u - 0.5f, cv = v - 0.5f;
            const float r = std::sqrt(cu * cu + cv * cv);
            float inside = -1;
            for (const Blot& b : blots)
            {
                inside = std::max(inside, b.r - std::sqrt((cu - b.x) * (cu - b.x) + (cv - b.y) * (cv - b.y)));
            }
            inside += 0.2f * (shape(u, v) - 0.5f);
            inside = std::min(inside, 0.48f - r);
            float red = 0, green = 0, blue = 0, alpha = 0;
            if (inside > -0.02f)
            {
                const float g = grain(u, v);
                const float edge = std::clamp((inside + 0.02f) / 0.03f, 0.0f, 1.0f);
                // the charred band along the edge, its width broken up
                const float band = 0.035f + 0.05f * char_(u, v);
                const float burnt = std::clamp(1 - inside / band, 0.0f, 1.0f);
                // inside: faint, blood soaked into scorched cloth
                red = 68 * (0.8f + 0.4f * g), green = 12 * (0.8f + 0.4f * g), blue = 10 * (0.8f + 0.4f * g);
                alpha = 0.28f + 0.2f * g;
                // towards the edge: blackened
                red = red + (14 - red) * burnt, green = green + (10 - green) * burnt, blue = blue + (8 - blue) * burnt;
                alpha = alpha + (0.92f - alpha) * burnt * (0.7f + 0.3f * g);
                alpha *= edge;
            }
            // the shrapnel's holes, inside the patch and round it
            for (const Hole& h : holes)
            {
                const float d = std::sqrt((u - h.x) * (u - h.x) + (v - h.y) * (v - h.y));
                const float hole = std::clamp((h.r - d) / 0.003f, 0.0f, 1.0f);
                const float ring = std::clamp((h.r * 1.8f - d) / 0.004f, 0.0f, 1.0f) * 0.5f;
                if (hole > 0 || ring > 0)
                {
                    const float a = std::max(hole * 0.95f, ring);
                    red = red + ((hole > 0 ? 20 : 60) - red) * a;
                    green = green + (6 - green) * a;
                    blue = blue + (6 - blue) * a;
                    alpha = std::max(alpha, a);
                }
            }
            if (alpha <= 0)
            {
                continue;
            }
            uint8_t* q = &p.rgba[(size_t(y) * size + x) * 4];
            q[0] = uint8_t(std::clamp(red, 0.0f, 255.0f));
            q[1] = uint8_t(std::clamp(green, 0.0f, 255.0f));
            q[2] = uint8_t(std::clamp(blue, 0.0f, 255.0f));
            q[3] = uint8_t(std::clamp(alpha, 0.0f, 1.0f) * 255);
        }
    }
    return p;
}

// A shrapnel wound: a small dark puncture, a ragged ring of blood round it.
Picture PaintSpeck(uint32_t seed)
{
    const int size = 64;
    Picture p;
    p.width = p.height = size;
    p.rgba.assign(size_t(size) * size * 4, 0);
    const ValueNoise rag(seed * 11 + 5, {5, 13});
    for (int y = 0; y < size; y++)
    {
        for (int x = 0; x < size; x++)
        {
            const float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            const float r = std::sqrt((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f));
            const float n = rag(u, v);
            const float outer = 0.3f + 0.14f * (n - 0.5f);
            const float hole = std::clamp((0.11f + 0.04f * (n - 0.5f) - r) / 0.03f, 0.0f, 1.0f);
            const float ring = std::clamp((outer - r) / 0.08f, 0.0f, 1.0f);
            const float alpha = std::max(hole * 0.95f, ring * 0.6f);
            if (alpha <= 0)
            {
                continue;
            }
            uint8_t* q = &p.rgba[(size_t(y) * size + x) * 4];
            q[0] = uint8_t(55 + (16 - 55) * hole);
            q[1] = uint8_t(8 + (5 - 8) * hole);
            q[2] = uint8_t(7 + (5 - 7) * hole);
            q[3] = uint8_t(alpha * 255);
        }
    }
    return p;
}

// The wound stains: quads a metre across in their XY plane (scaled down by the
// engine), seen from both sides. Bullet wounds, a blast's burns and its
// shrapnel's speckles, listed in CfgGRWounds; each texture exposed for editing
// as <mod>\textures\default\fx\<name>.png.
std::string BuildWounds(const fs::path& staging)
{
    fs::create_directories(staging / "fx");
    std::ostringstream cfg;
    cfg << "class CfgGRWounds\n{\n";
    struct Kind
    {
        const char* name;   // file name stem
        const char* prefix; // of the config entries
        int variants;
        float sizeMin, sizeMax;
        Picture (*paint)(uint32_t);
    };
    const Kind kinds[] = {
        {"wound", "", 3, 0.16f, 0.24f, PaintWound},
        {"burn", "blast", 2, 0.7f, 0.9f, PaintBurn},
        {"speck", "speck", 3, 0.04f, 0.08f, PaintSpeck},
    };
    int written = 0;
    for (const Kind& kind : kinds)
    {
        std::ostringstream models;
        for (int n = 0; n < kind.variants; n++)
        {
            const std::string raw = kind.name + std::to_string(n);
            Picture picture = kind.paint(n + 1);
            if (!GTextureFolder.empty())
            {
                const fs::path exposed = GTextureFolder / "default" / "fx" / (raw + ".png");
                fs::create_directories(exposed.parent_path());
                Poseidon::Image::FromRGBA(picture.width, picture.height, picture.rgba).Save(exposed.string());
            }
            if (const fs::path mine = TextureOverride(raw, ""); !mine.empty())
            {
                const Poseidon::Image img = Poseidon::Image::FromFile(mine.string()).ToRGBA();
                if (img.valid())
                {
                    picture.width = img.width(), picture.height = img.height(), picture.rgba = img.data();
                    std::cout << "  " << raw << ": using " << mine.filename().string() << std::endl;
                }
            }
            if (!Poseidon::PAAEncoder::WritePAA((staging / "fx" / (raw + ".paa")).string(),
                                                Poseidon::Image::FromRGBA(picture.width, picture.height, picture.rgba),
                                                Poseidon::PixelFormat::ARGB4444))
            {
                throw std::runtime_error("cannot write " + raw + ".paa");
            }

            MLODW::WriterLod lod;
            lod.resolution = 1;
            const float c[4][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
            for (const auto& xy : c)
            {
                lod.points.push_back({xy[0], xy[1], 0, 0});
            }
            lod.normals.push_back({0, 0, 1});
            lod.normals.push_back({0, 0, -1});
            const std::string texture = "gr\\fx\\" + raw + ".paa";
            for (int side = 0; side < 2; side++)
            {
                MLODW::WriterFace face;
                face.texture = texture;
                for (int k = 0; k < 4; k++)
                {
                    const int i = side == 0 ? k : 3 - k;
                    MLODW::WriterVertex v;
                    v.point = i;
                    v.normal = side;
                    v.u = c[i][0] + 0.5f, v.v = 0.5f - c[i][1];
                    face.vertices.push_back(v);
                }
                lod.faces.push_back(face);
            }
            lod.properties.push_back({"autocenter", "0"});
            const auto data = MLODW::WriteMlod({lod});
            std::ofstream(staging / "fx" / (raw + ".p3d"), std::ios::binary)
                .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            models << (n ? "," : "") << "\"\\gr\\fx\\" << raw << "\"";
            written++;
        }
        const std::string prefix = kind.prefix;
        auto key = [&](const char* tail)
        {
            std::string k = prefix.empty() ? std::string(tail) : prefix + tail;
            if (!prefix.empty())
            {
                k[prefix.size()] = char(std::toupper(static_cast<unsigned char>(k[prefix.size()])));
            }
            return k;
        };
        cfg << "\t" << key("models") << "[]={" << models.str() << "};\n"
            << "\t" << key("sizeMin") << "=" << kind.sizeMin << ";\n"
            << "\t" << key("sizeMax") << "=" << kind.sizeMax << ";\n";
    }
    cfg << "};\n";
    std::cout << "Wounds: " << written << std::endl;
    return cfg.str();
}

// A weapon with attachments (its model from a .blend, every attachment a part
// of it): one class per combination, one option from each slot. The base
// class (the weapon's own) is the combination of every slot's first option
// but the optic's `baseOptic`; each other combination is <class>_<codes>.
struct AttachmentOption
{
    const char* code;               // in the class name ("" for a slot's first option)
    const char* label;              // in the display name and the attachment menu
    std::vector<const char*> parts; // the parts it shows
    const char* config = nullptr;   // more lines for the classes with it (handling)
    // who may pick it in the weapon select ("East,Spetsnaz": sides and kit
    // classes; null: anyone)
    const char* forWho = nullptr;
};
struct AttachmentSlot
{
    const char* name; // the attachment menu's row
    std::vector<AttachmentOption> options;
};
struct AttachmentFamily
{
    const char* weapon;     // the base class (GR_M4)
    const char* baseOptic;  // its optic's code
    const char* body;       // the part every combination shows
    std::vector<AttachmentSlot> slots;
    // other classes that are a combination of this weapon's (by its codes):
    // shown as it in the menus
    std::vector<std::pair<const char*, const char*>> aliases = {};
    // parts shown only with another (a scope's cover, with that scope)
    std::vector<std::pair<const char*, const char*>> needs = {};
    // a magnified optic, an underbarrel launcher or a double magazine makes it
    // handle heavier (rifleAttached; not the sniper rifles and machine guns,
    // which handle as they do)
    bool heavyHandling = true;
    // its underbarrel launcher ("g"): the stock weapon and muzzle class it is fired as
    const char* launcherWeapon = "M16GrenadeLauncher";
    const char* launcherMuzzle = "M203Muzzle";
    // optics of its own (by code): the sight picture drawn, and its name
    std::vector<std::pair<const char*, std::pair<GR::SightKind, const char*>>> ownOptics = {};
    // suppressed, its own report muffled (WriteSuppressedReport) rather than a
    // subsonic suppressor's: its rounds stay supersonic
    bool supersonicSuppressed = false;
};
// An optic's sights set for range by the player (iron sights as far as
// their rear sight goes, a plain scope 1000 m), or not (the marked optics
// and red dots)
const char* const SightRange800 = "\t\tsightRangeMax=800;\n";
const char* const SightRange1000 = "\t\tsightRangeMax=1000;\n";
const char* const NoSightRange = "\t\tsightRangeMax=0;\n";
// (the AKS-74U's flip sight: 200 and 400 m, nothing between)
const char* const AksSightRanges = "\t\tsightRangeMax=400;\n\t\tsightRanges[]={200,400};\n";
// The M4A1 and the M16A4 (the user's M4.blend and M16.blend), with the same
// rails: the heat shields cover those nothing is mounted on (the M203, with its
// leaf sight on the top front rail, takes both the lower and the top front).
const std::vector<AttachmentSlot> RifleSlots = {
    {"Optic",
     {{"i", "Iron sights", {"att_carryhandle"}, SightRange800},
      {"r", "Reflex", {"att_optic_reflex"}, NoSightRange},
      {"c", "Aimpoint", {"att_optic_cco"}, NoSightRange},
      {"a", "ACOG", {"att_optic_acog"}, NoSightRange},
      {"n", "AN/PVS-4", {"att_optic_anpvs4"}, NoSightRange}}},
    {"Muzzle", {{"", "None", {}}, {"s", "Suppressor", {"att_muzzle_sd"}}}},
    {"Underbarrel",
     {{"", "None", {"att_ub_heatshield", "att_ob_heatshield"}},
      {"f", "Foregrip", {"att_ub_foregrip", "att_ob_heatshield"}},
      {"g", "M203", {"att_ub_m203"}},
      // (special forces only)
      {"k", "MasterKey", {"att_ub_masterkey", "att_ob_heatshield"}, nullptr, "BlackOps"}}},
    {"Rail", {{"", "None", {"att_leftbarrel_heatshield"}}, {"l", "PEQ-2", {"att_leftbarrel_peq"}}}},
    {"Magazine", {{"", "Single", {"magazine_stanag"}}, {"d", "Double", {"magazine_doublemag"}}}}};
// The scoped rifles and the M240 (the user's M24, SR-25, M82A1 and M240
// .blends): their own sights or an ACOG or AN/PVS-4; the M24's and SR-25's
// ghillie covers (cosmetic), the scope's only on their own scope.
const AttachmentSlot ScopeOptics = {"Optic",
                                    {{"o", "Scope", {"scope"}, SightRange1000},
                                     {"a", "ACOG", {"att_optic_acog"}, NoSightRange},
                                     {"n", "AN/PVS-4", {"att_optic_anpvs4"}, NoSightRange}}};
const AttachmentSlot Covers = {"Covers", {{"", "None", {}}, {"v", "Covers", {"riflecover", "scopecover"}}}};
const AttachmentFamily AttachmentFamilies[] = {
    {"GR_M4", "r", "m4_rifle_body", RifleSlots, {{"GR_M4CCO", "c"}}},     // (Island Thunder's Aimpoint M4)
    {"GR_M16", "r", "m16_rifle_body", RifleSlots, {{"GR_M16GL", "ig"}}}, // (Ghost Recon's M16A2 / M203)
    {"GR_M24", "o", "scene root.001", {ScopeOptics, Covers}, {}, {{"scopecover", "scope"}}, false},
    {"GR_SR25",
     "o",
     "scene root",
     {ScopeOptics,
      {"Muzzle", {{"", "None", {}}, {"s", "Suppressor", {"suppressor"}}}},
      // the bipod or a foregrip: the bipod steadies it resting (prone, on
      // cover) and makes it heavier offhand; the foregrip steadies it offhand
      {"Underbarrel",
       {{"", "Bipod", {"bipodbase", "bipodleft", "bipodright", "bipodleftopen", "bipodrightopen"},
         "\t\tbipod=1;\n\t\thandheldSwayCoef=1.2;\n\t\thandheldRecoilCoef=1.15;\n"},
        {"f", "Foregrip", {"att_ub_foregrip"}, "\t\tbipod=0;\n\t\thandheldSwayCoef=0.85;\n\t\thandheldRecoilCoef=0.85;\n"},
        {"p", "None", {}, "\t\tbipod=0;\n"}}},
      {"Rail", {{"", "None", {}}, {"l", "PEQ-2", {"att_leftbarrel_peq"}}}},
      Covers},
     {},
     {{"scopecover", "scope"}},
     false},
    {"GR_M82", "o", "scene root", {ScopeOptics}, {}, {}, false},
    {"GR_M240",
     "o",
     "scene root.001",
     {{"Optic",
       {{"o", "Iron sights", {}, SightRange1000},
        {"a", "ACOG", {"att_optic_acog"}, NoSightRange},
        {"n", "AN/PVS-4", {"att_optic_anpvs4"}, NoSightRange}}}},
     {{"GR_M240NV", "n"}}, // (Island Thunder's M240G with its night sight)
     {},
     false},
    // The AK-74 (the user's ak_74.blend): Russian optics on the side rail, the
    // PBS-1 suppressor, the GP-25, and three sets of furniture (cosmetic:
    // AK-74 wood, AKS-74 folding stock, AK-74M polymer)
    {"GR_AK74",
     "i",
     "ak_74_proxy_lod5_1100m",
     {{"Optic",
       {{"i", "Iron sights", {}, SightRange1000},
        {"r", "OKP-7", {"sight_okp-7"}, NoSightRange},
        {"p", "1P78", {"sight_1p78"}, NoSightRange},
        {"n", "1PN58", {"sight_1pn58"}, NoSightRange}}},
      {"Muzzle", {{"", "Muzzle brake", {}}, {"s", "PBS-1", {"suppressor_pbs-1"}}}},
      {"Underbarrel", {{"", "None", {}}, {"g", "GP-25", {"gp25"}}}},
      {"Furniture",
       {{"", "AK-74", {"furniture_74wood", "furniture_74wood_mag"}},
        {"x", "AKS-74", {"furniture_s74wood", "furniture_s74wood_mag"}},
        {"m", "AK-74M", {"furniture_74mpolymer", "furniture_74mpolymer_mag"}}}}},
     {{"GR_AK74GL", "ig"}}, // (Ghost Recon's AK-74 / GP-25)
     {},
     true,
     "AK74GrenadeLauncher",
     "GrenadesMuzzle",
     {{"r", {GR::SightKind::OKP7, "okp7"}}, {"p", {GR::SightKind::Kashtan, "1p78"}}, {"n", {GR::SightKind::PN58, "1pn58"}}},
     true},
    // The RPK-74 (the user's RPK_74.blend): the AK-74's side-rail optics, and
    // its 45-round magazines or drums (the weapon's own magazine either way:
    // what is loaded shows, MagazineParts)
    {"GR_RPK74",
     "i",
     "ak_74_proxy_lod5_1100m",
     {{"Optic",
       {{"i", "Iron sights", {}, SightRange1000},
        {"p", "1P78", {"sight_1p78"}, NoSightRange},
        {"n", "1PN58", {"sight_1pn58"}, NoSightRange}}},
      {"Magazine",
       {{"", "45-round", {}},
        {"y", "Drum",
         {},
         "\t\tmagazines[]={\"GR_RPK74Drum\",\"GR_RPK74\",\"GR_AK74\",\"GR_AKS74U\",\"GR_AN94\",\"AK74\"};\n"}}}},
     {},
     {},
     false,
     "AK74GrenadeLauncher",
     "GrenadesMuzzle",
     {{"p", {GR::SightKind::Kashtan, "1p78"}}, {"n", {GR::SightKind::PN58, "1pn58"}}}},
    // The AKM (the user's akm.blend): the AK-74's Russian optics and the SVD's
    // PSO-1 ("q") on the side rail, the PBS-1, the GP-25, the AKMS's folding
    // stock, and its rounds: regular or subsonic (AkmSubsonic, with or
    // without the suppressor). The PBS-1 on regular rounds muffles the report but their crack
    // still carries; on subsonic ones it is quiet; subsonic rounds without it
    // do not cycle the action. The Resistance gets only the GP-25 and the
    // PSO-1, the Spetsnaz everything.
    {"GR_AK47",
     "i",
     "ak_74_proxy_lod5_1100m",
     {{"Optic",
       {{"i", "Iron sights", {}, SightRange1000},
        {"r", "OKP-7", {"sight_okp-7"}, NoSightRange, "East"},
        {"p", "1P78", {"sight_1p78"}, NoSightRange, "East"},
        {"n", "1PN58", {"sight_1pn58"}, NoSightRange, "East"},
        {"q", "PSO-1", {"sight_pso-1"}, NoSightRange, "East,Resistance"}}},
      {"Muzzle", {{"", "None", {}}, {"s", "PBS-1", {"suppressor_pbs-1"}, nullptr, "Spetsnaz"}}},
      {"Underbarrel", {{"", "None", {}}, {"g", "GP-25", {"gp25"}}}},
      {"Stock", {{"", "AKM", {"woodenstock"}}, {"x", "AKMS", {"collapsiblestock"}, nullptr, "Spetsnaz"}}},
      {"Ammunition",
       {{"", "Regular", {}},
        {"u", "Subsonic", {}, "\t\tmagazines[]={\"GR_AK47SD\",\"GR_AK47\",\"AK47\"};\n", "Spetsnaz"}}}},
     {},
     {},
     true,
     "AK74GrenadeLauncher",
     "GrenadesMuzzle",
     {{"r", {GR::SightKind::OKP7, "okp7"}}, {"p", {GR::SightKind::Kashtan, "1p78"}}, {"n", {GR::SightKind::PN58, "1pn58"}}}},
    // The AKS-74U (the user's aks_74u.blend): the OKP-7, the 1PN58 and the
    // PBS-1 (its rounds stay supersonic: its own report muffled)
    {"GR_AKS74U",
     "i",
     "ak_74_proxy_lod5_1100m",
     {{"Optic",
       {{"i", "Iron sights", {}, AksSightRanges},
        {"r", "OKP-7", {"sight_okp-7"}, NoSightRange},
        {"n", "1PN58", {"sight_1pn58"}, NoSightRange}}},
      {"Muzzle", {{"", "Muzzle brake", {}}, {"s", "PBS-1", {"suppressor_pbs-1"}}}}},
     {},
     {},
     true,
     "AK74GrenadeLauncher",
     "GrenadesMuzzle",
     {{"r", {GR::SightKind::OKP7, "okp7"}}, {"n", {GR::SightKind::PN58, "1pn58"}}},
     true},
    // The SVD (the user's svd_dragunov_proxy.blend, the stock ArmA SVD): its
    // PSO-1 (the rifle's own sight), its iron sights (to 1200 m), the AK-74's
    // 1P78 and 1PN58 on the side rail; a bipod (steadier resting, heavier
    // offhand); and covers (cosmetic), the scope's only on the PSO-1
    {"GR_SVD",
     "q",
     "rifle",
     {{"Optic",
       {{"q", "PSO-1", {"pso-1"}, SightRange1000},
        {"i", "Iron sights", {}, "\t\tsightRangeMax=1200;\n"},
        {"p", "1P78", {"sight_1p78"}, NoSightRange},
        {"n", "1PN58", {"sight_1pn58"}, NoSightRange}}},
      {"Underbarrel",
       {{"", "None", {}, "\t\tbipod=0;\n"},
        {"b", "Bipod", {"bipod", "bipodopen"}, "\t\tbipod=1;\n\t\thandheldSwayCoef=1.15;\n\t\thandheldRecoilCoef=1.1;\n"}}},
      Covers},
     {},
     {{"scopecover", "pso-1"}},
     false,
     "AK74GrenadeLauncher",
     "GrenadesMuzzle",
     {{"i", {GR::SightKind::AK, "svdiron"}}, {"p", {GR::SightKind::Kashtan, "1p78"}}, {"n", {GR::SightKind::PN58, "1pn58"}}}},
    // The MP5 (the user's MP-5.blend: the stock ArmA MP5SD6 with Ghost Recon's
    // fixed stock and barrel): the standard barrel or the integrated
    // suppressor (the MP5SD's report and subsonic magazines), the fixed or
    // collapsible stock, and the IR laser (the Black Ops'). Its own iron sights.
    {"GR_MP5",
     "",
     "hkm5_sd6_proxy_lod5_1100m",
     {{"Barrel",
       {{"", "Standard", {"standard.001"}, "\t\tsightRangeMax=400;\n"},
        {"s", "Suppressed", {"integratedsuppressor"},
         "\t\tsightRangeMax=400;\n\t\tmagazines[]={\"GR_MP5SD\",\"GR_MP5\"};\n"}}},
      {"Stock", {{"", "Fixed", {"fixed_stock"}}, {"x", "Collapsible", {"collapsible_stock"}}}},
      {"Rail", {{"", "None", {}}, {"l", "IR laser", {"laser"}, nullptr, "BlackOps"}}}},
     {{"GR_MP5SD", "s"}}, // (Ghost Recon's MP5SD: as the suppressed MP5 in the menus)
     {},
     false},
};

// Weapons Ghost Recon made in versions with and without an attachment, each its
// own model and class: one weapon in the menus, its attachment menu choosing
// between the classes (one option per slot; `classes` the class of each
// combination, by its codes; the first the weapon's own).
struct ClassFamily
{
    const char* slot;
    std::vector<std::pair<const char*, const char*>> options; // code, label
    std::vector<std::pair<const char*, const char*>> classes; // code, class
};
const ClassFamily ClassFamilies[] = {
    {"Underbarrel", {{"", "None"}, {"g", "20 mm"}}, {{"", "GR_OICW"}, {"g", "GR_OICWGL"}}},
    {"Underbarrel", {{"", "None"}, {"g", "GP-25"}}, {{"", "GR_AK74"}, {"g", "GR_AK74GL"}}},
    {"Underbarrel", {{"", "None"}, {"g", "GP-25"}}, {{"", "GR_AN94"}, {"g", "GR_AN94GL"}}},
    {"Muzzle", {{"", "None"}, {"s", "Suppressor"}}, {{"", "GR_MP5"}, {"s", "GR_MP5SD"}}},
    {"Muzzle", {{"", "None"}, {"s", "Suppressor"}}, {{"", "GR_M9"}, {"s", "GR_M9SD"}}},
    {"Muzzle", {{"", "None"}, {"s", "Suppressor"}}, {{"", "GR_M92FS"}, {"s", "GR_M92FSSD"}}},
};

const AttachmentFamily* FamilyOf(const std::string& weapon)
{
    for (const auto& f : AttachmentFamilies)
    {
        if (weapon == f.weapon)
        {
            return &f;
        }
    }
    return nullptr;
}

// The parts a combination hides (of the model's `parts`).
std::vector<std::string> HiddenParts(const AttachmentFamily& family, const std::vector<const AttachmentOption*>& pick,
                                     const std::vector<std::string>& parts)
{
    // the parts some option shows (the rest, the body, bipods, a belt, always
    // show; but attachments no option names never do)
    std::set<std::string> optional;
    for (const auto& slot : family.slots)
    {
        for (const auto& o : slot.options)
        {
            optional.insert(o.parts.begin(), o.parts.end());
        }
    }
    std::set<std::string> shown{family.body};
    for (const AttachmentOption* o : pick)
    {
        for (const char* p : o->parts)
        {
            shown.insert(p);
        }
    }
    for (const auto& [part, need] : family.needs)
    {
        if (!shown.count(need))
        {
            shown.erase(part);
        }
    }
    std::vector<std::string> hidden;
    for (const auto& p : parts)
    {
        if (!shown.count(p) && (optional.count(p) || p.rfind("att_", 0) == 0))
        {
            hidden.push_back(p);
        }
    }
    return hidden;
}

// A mono sound as a 16-bit WAV, at full level.
void WriteMonoWav(const fs::path& path, int rate, const std::vector<float>& s)
{
    float peak = 1e-6f;
    for (float x : s)
    {
        peak = std::max(peak, std::fabs(x));
    }
    std::ofstream out(path, std::ios::binary);
    auto u32 = [&out](uint32_t x) { out.write(reinterpret_cast<const char*>(&x), 4); };
    auto u16 = [&out](uint16_t x) { out.write(reinterpret_cast<const char*>(&x), 2); };
    const uint32_t bytes = static_cast<uint32_t>(s.size() * 2);
    out.write("RIFF", 4);
    u32(36 + bytes);
    out.write("WAVEfmt ", 8);
    u32(16), u16(1), u16(1), u32(rate), u32(rate * 2), u16(2), u16(16);
    out.write("data", 4);
    u32(bytes);
    for (float x : s)
    {
        u16(static_cast<uint16_t>(static_cast<int16_t>(std::clamp(x / peak, -1.0f, 1.0f) * 30000)));
    }
}

// The crack of a supersonic round passing close by (neither Ghost Recon nor the
// stock game has one): an N-wave (the shock front's sudden rise, a straight fall
// through zero, and the snap back, under a millisecond), a burst of bright
// noise ringing off the ground for a few tens of milliseconds, and a faint
// echo. Each file a little different. Written as 16-bit mono WAV; returns the
// engine paths (CfgGRBullets crack[]).
// A 16-bit mono WAV's samples, or none.
std::vector<float> ReadMonoWav(const fs::path& path, int& rate)
{
    const std::vector<uint8_t> file = fs::exists(path) ? ReadFile(path) : std::vector<uint8_t>();
    std::vector<float> out;
    for (size_t at = 12; at + 8 <= file.size();)
    {
        const uint32_t size = file[at + 4] | file[at + 5] << 8 | file[at + 6] << 16 | static_cast<uint32_t>(file[at + 7]) << 24;
        if (!std::memcmp(&file[at], "fmt ", 4) && at + 16 <= file.size())
        {
            rate = file[at + 12] | file[at + 13] << 8 | file[at + 14] << 16;
        }
        if (!std::memcmp(&file[at], "data", 4))
        {
            for (size_t i = at + 8; i + 1 < at + 8 + size && i + 1 < file.size(); i += 2)
            {
                out.push_back(static_cast<int16_t>(file[i] | file[i + 1] << 8) / 32768.0f);
            }
            break;
        }
        at += 8 + size + (size & 1);
    }
    return out;
}

// `s` played `speed` times as fast.
std::vector<float> Pitched(const std::vector<float>& s, float speed)
{
    std::vector<float> out;
    for (float at = 0; at + 1 < s.size(); at += speed)
    {
        const size_t a = static_cast<size_t>(at);
        out.push_back(s[a] + (s[a + 1] - s[a]) * (at - a));
    }
    return out;
}

// The sample index the sound starts at (a little before it passes a fifth of its peak).
size_t OnsetOf(const std::vector<float>& s, int rate)
{
    float peak = 1e-6f;
    for (float x : s)
    {
        peak = std::max(peak, std::fabs(x));
    }
    for (size_t i = 0; i < s.size(); i++)
    {
        if (std::fabs(s[i]) > peak * 0.2f)
        {
            return i > static_cast<size_t>(rate / 200) ? i - rate / 200 : 0;
        }
    }
    return 0;
}

// A whip or bullet crack made harder and snappier: from its first moment, no
// low end, a very fast fall, driven hard.
std::vector<float> SnapFrom(const std::vector<float>& dry, int rate)
{
    const size_t from = OnsetOf(dry, rate);
    const size_t n = std::min(dry.size() - from, static_cast<size_t>(rate * 0.09f));
    std::vector<float> out(n);
    const float a = std::exp(-6.2831853f * 1300.0f / rate);
    float low = 0;
    for (size_t i = 0; i < n; i++)
    {
        low = a * low + (1 - a) * dry[from + i];
        const float t = static_cast<float>(i) / rate;
        out[i] = std::tanh((dry[from + i] - low) * std::exp(-t / 0.016f) * 7.0f);
    }
    return out;
}

std::vector<std::string> WriteCrackSounds(const fs::path& folder)
{
    constexpr int Rate = 44100;
    std::vector<std::string> names;
    // the user's examples, if they are there (<mod>\Sounds\wav)
    if (!GSightFolder.empty())
    {
        const fs::path dir = GSightFolder.parent_path() / "Sounds" / "wav";
        int rate = Rate;
        const std::vector<float> crack = ReadMonoWav(dir / "freesound_community-bullet-crack-80190.wav", rate);
        const std::vector<float> whip = ReadMonoWav(dir / "koiroylers-crackling-whip-356003.wav", rate);
        if (!crack.empty() && !whip.empty())
        {
            const std::vector<std::vector<float>> snaps = {SnapFrom(crack, rate), SnapFrom(whip, rate),
                                                           SnapFrom(Pitched(whip, 1.2f), rate), SnapFrom(Pitched(crack, 1.15f), rate)};
            for (size_t v = 0; v < snaps.size(); v++)
            {
                const std::string file = "crack" + std::to_string(v + 1) + ".wav";
                WriteMonoWav(folder / file, rate, snaps[v]);
                names.push_back("\\gr\\s\\" + file);
            }
            return names;
        }
    }
    uint32_t seed = 12345;
    auto noise = [&seed]()
    {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / static_cast<float>(1 << 24) * 2 - 1;
    };
    for (int v = 0; v < 3; v++)
    {
        const int length = static_cast<int>(Rate * 0.14f);
        std::vector<float> s(length, 0.0f);
        // the N-wave, and the same off the ground a few milliseconds later
        const auto nWave = [&](int start, int samples, float gain)
        {
            for (int i = 0; i <= samples && start + i < length; i++)
            {
                s[start + i] += gain * (1 - 2.0f * i / samples);
            }
        };
        const int n = std::max(8, static_cast<int>((0.30f + 0.12f * v) * 1e-3f * Rate));
        nWave(0, n, 1.0f);
        nWave(static_cast<int>((0.0032f + 0.0014f * v) * Rate), n + 3, 0.55f);
        // what makes it a snap: the bright ring of the shock, a little body
        // under it, and a hiss dying away in tens of milliseconds
        float hp = 0, prev = 0;
        for (int i = 0; i < length; i++)
        {
            const float t = static_cast<float>(i) / Rate;
            const float x = noise();
            hp = 0.85f * (hp + x - prev);
            prev = x;
            s[i] += 0.55f * std::sin(6.2831853f * (3200.0f + 350.0f * v) * t) * std::exp(-t / 0.0035f);
            s[i] += 0.3f * std::sin(6.2831853f * (5600.0f - 300.0f * v) * t) * std::exp(-t / 0.0022f);
            s[i] += 0.35f * std::sin(6.2831853f * (1050.0f + 120.0f * v) * t) * std::exp(-t / 0.009f);
            s[i] += 0.3f * hp * std::exp(-t / (0.014f + 0.004f * v));
        }
        for (float& x : s)
        {
            x = std::tanh(x * 2.2f); // driven hard: it is the loudest thing for a moment
        }
        const std::string file = "crack" + std::to_string(v + 1) + ".wav";
        WriteMonoWav(folder / file, Rate, s);
        names.push_back("\\gr\\s\\" + file);
    }
    return names;
}

// One echo: what was heard (`dry`) come back off the hills and tree lines:
// a few distinct reflections, then many fainter ones dying away over
// `seconds`, the high frequencies gone (they do not carry).
std::vector<float> EchoOf(const std::vector<float>& dry, int rate, float seconds, float firstTap, float lowpassHz,
                          uint32_t seed)
{
    auto random = [&seed]()
    {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / static_cast<float>(1 << 24);
    };
    const int length = static_cast<int>(rate * seconds);
    std::vector<float> out(length, 0.0f);
    const auto tap = [&](float at, float gain)
    {
        const int start = static_cast<int>(at * rate);
        for (size_t i = 0; i < dry.size() && start + static_cast<int>(i) < length; i++)
        {
            out[start + i] += gain * dry[i];
        }
    };
    float at = firstTap;
    float gain = 1.0f;
    for (int k = 0; k < 7 && at < seconds; k++)
    {
        tap(at, gain * (0.7f + 0.3f * random()));
        at += 0.09f + 0.22f * random();
        gain *= 0.72f;
    }
    for (int k = 0; k < 260; k++)
    {
        const float when = firstTap + random() * (seconds - firstTap);
        const float fall = std::exp(-(when - firstTap) / (seconds * 0.28f));
        tap(when, 0.12f * fall * (random() * 2 - 1));
    }
    const float a = 1 - std::exp(-6.2831853f * lowpassHz / rate);
    float low = 0, lower = 0;
    float peak = 1e-6f;
    for (int i = 0; i < length; i++)
    {
        low += a * (out[i] - low);
        lower += a * (low - lower);
        out[i] = lower;
        peak = std::max(peak, std::fabs(out[i]));
    }
    const int fade = rate / 5; // (no click at the end)
    for (int i = 0; i < length; i++)
    {
        out[i] /= peak;
        if (i > length - fade)
        {
            out[i] *= static_cast<float>(length - i) / fade;
        }
    }
    return out;
}

// The YakB-12.7's burst (the Mi-24V's nose gun, 4,000 to 4,500 rounds a
// minute): one report of the stock 12.7 mm (Weapons\m2-50-loop, its first
// shot) laid down every 14 ms, a little louder or softer each time, over a
// second, the end running into the start, as one looped recording
// (soundContinuous) for the gun's bursts: the stock report restarted at every
// round was cut to its first 14 ms and buzzed. Written to `folder`
// (\gr\s\yakb_burst.wav); false if the stock sound is not there.
bool GYakbBurst = false; // (WriteYakbBurst wrote it)
bool WriteYakbBurst(const fs::path& cwaDir, const fs::path& work, const fs::path& folder)
{
    fs::create_directories(work);
    PboCommand::Extract((cwaDir / "DTA" / "Sound.pbo").string(), work.string(), "m2-50-loop");
    std::vector<float> shot;
    int rate = 22050;
    for (auto e = fs::recursive_directory_iterator(work); e != fs::recursive_directory_iterator(); ++e)
    {
        const std::string name = Lower(e->path().filename().string());
        if (!e->is_regular_file() || name.rfind("m2-50-loop", 0) != 0)
        {
            continue;
        }
        const std::vector<uint8_t> file = ReadFile(e->path());
        if (Poseidon::WaveStream* ws = Poseidon::SoundLoadMemory(file.data(), file.size(), e->path().extension().string().c_str()))
        {
            Poseidon::WAVEFORMATEX format{};
            ws->GetFormat(format);
            std::vector<int16_t> in(std::max(0, ws->GetUncompressedSize()) / 2);
            ws->GetData(in.data(), 0, static_cast<int>(in.size() * 2));
            delete ws;
            if (format.wBitsPerSample == 16 && !in.empty())
            {
                rate = static_cast<int>(format.nSamplesPerSec);
                const int channels = std::max<int>(1, format.nChannels);
                for (size_t i = 0; i + channels - 1 < in.size(); i += channels)
                {
                    float sum = 0;
                    for (int c = 0; c < channels; c++)
                    {
                        sum += in[i + c] / 32768.0f;
                    }
                    shot.push_back(sum / channels);
                }
            }
        }
        break;
    }
    if (shot.size() < static_cast<size_t>(rate / 20))
    {
        std::cerr << "  warning: no stock 12.7 mm report (m2-50-loop), the YakB keeps the stock sound" << std::endl;
        return false;
    }
    // one report: from its onset, 80 ms, faded out over its last half
    const size_t from = OnsetOf(shot, rate);
    const size_t length = std::min(shot.size() - from, static_cast<size_t>(rate * 0.08f));
    std::vector<float> one(length);
    for (size_t i = 0; i < length; i++)
    {
        const float tail = i > length / 2 ? static_cast<float>(length - i) / (length - length / 2) : 1.0f;
        one[i] = shot[from + i] * tail;
    }
    // laid every 14 ms over a second, wrapping round so the loop is seamless
    const size_t total = static_cast<size_t>(rate);
    const size_t step = static_cast<size_t>(rate * 0.014f);
    std::vector<float> burst(total, 0.0f);
    uint32_t seed = 12345;
    auto random = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
    for (size_t at = 0; at < total; at += step)
    {
        const float gain = 0.8f + 0.4f * random();
        for (size_t i = 0; i < one.size(); i++)
        {
            burst[(at + i) % total] += one[i] * gain;
        }
    }
    float peak = 1e-6f;
    for (float x : burst)
    {
        peak = std::max(peak, std::fabs(x));
    }
    for (float& x : burst)
    {
        x = std::tanh(x / peak * 1.6f) * 0.9f;
    }
    fs::create_directories(folder);
    WriteMonoWav(folder / "yakb_burst.wav", rate, burst);
    std::cout << "YakB-12.7: its burst, the stock 12.7 mm report every 14 ms (\\gr\\s\\yakb_burst.wav)" << std::endl;
    return true;
}

// The echoes heard behind distant shots and explosions (CfgGRBullets), from
// the stock M60's report, slowed for the heavy guns; a burst of low noise for
// explosions. Written as 16-bit mono WAV; `work` holds the stock file.
std::string WriteEchoSounds(const fs::path& cwaDir, const fs::path& work, const fs::path& folder)
{
    std::vector<float> report;
    int rate = 44100;
    fs::create_directories(work);
    PboCommand::Extract((cwaDir / "DTA" / "Sound.pbo").string(), work.string(), "m60mgun.wss");
    for (auto e = fs::recursive_directory_iterator(work); e != fs::recursive_directory_iterator(); ++e)
    {
        if (!e->is_regular_file() || Lower(e->path().filename().string()) != "m60mgun.wss")
        {
            continue;
        }
        const std::vector<uint8_t> file = ReadFile(e->path());
        if (Poseidon::WaveStream* ws = Poseidon::SoundLoadMemory(file.data(), file.size(), ".wss"))
        {
            Poseidon::WAVEFORMATEX format{};
            ws->GetFormat(format);
            std::vector<int16_t> in(std::max(0, ws->GetUncompressedSize()) / 2);
            ws->GetData(in.data(), 0, static_cast<int>(in.size() * 2));
            delete ws;
            if (format.wBitsPerSample == 16 && format.nChannels == 1 && !in.empty())
            {
                rate = static_cast<int>(format.nSamplesPerSec);
                for (int16_t x : in)
                {
                    report.push_back(x / 32768.0f);
                }
            }
        }
        break;
    }
    // the user's distant sounds (<mod>\Sounds\wav), recut: from their start, as
    // long as they ring, quiet ones brought up
    {
        struct Source
        {
            const char* file;
            float speed;
            float maxSeconds;
        };
        struct Set
        {
            const char* key;
            std::vector<Source> sources;
        };
        const std::string Gun = "freesound_community-distant-gunshot-";
        const Set sets[] = {
            {"echoPistol", {{"3-80287", 1.15f, 1.0f}, {"1-101939", 1.2f, 1.0f}}},
            {"echoRifle", {{"1-101939", 1.0f, 1.3f}, {"3-80287", 1.0f, 1.1f}}},
            {"echoMedium", {{"2-mono-80285", 1.0f, 1.5f}, {"4-mono-80286", 1.0f, 1.5f}}},
            {"echoHeavy", {{"2-mono-80285", 0.78f, 2.0f}, {"4-mono-80286", 0.78f, 2.0f}}},
        };
        const Set others[] = {
            {"echoCannon",
             {{"freesound_community-artillery-gunfire-14607", 1.0f, 3.5f},
              {"flutie8211-loud-bang-and-echo-559147", 1.0f, 3.5f},
              {"freesound_community-distant-cannon-fire-simulated-36464", 1.0f, 2.0f}}},
            {"echoBoomSmall",
             {{"biww-quick-explosion-pop-sound-effect-561895", 1.0f, 1.2f},
              {"biww-small-explosion-blast-impact-561896", 1.0f, 1.2f},
              {"biww-sharp-explosion-impact-hit-561897", 1.0f, 1.0f}}},
            {"echoBoomLarge",
             {{"freesound_community-distant-explosion-47562", 1.0f, 5.0f},
              {"freesound_community-distant-explosion-90743", 1.0f, 4.0f},
              {"flutie8211-bomb-and-echo-2-540400", 1.0f, 4.0f},
              {"flutie8211-bomb-and-echo-3-590449", 1.0f, 4.5f},
              {"youssefmizani-echo-of-a-distant-explosion-510623", 1.0f, 5.0f},
              {"biww-massive-explosion-sound-effect-561903", 1.0f, 3.0f}}},
        };
        const fs::path dir = GSightFolder.empty() ? fs::path() : GSightFolder.parent_path() / "Sounds" / "wav";
        std::ostringstream fromFiles;
        int written = 0;
        const auto recut = [&](const Set& set, const std::string& prefix)
        {
            std::vector<std::string> names;
            int v = 0;
            for (const Source& source : set.sources)
            {
                int srcRate = 44100;
                std::vector<float> dry = ReadMonoWav(dir / (prefix + source.file + ".wav"), srcRate);
                if (dry.empty())
                {
                    continue;
                }
                if (source.speed != 1.0f)
                {
                    dry = Pitched(dry, source.speed);
                }
                const size_t from = OnsetOf(dry, srcRate);
                float peak = 1e-6f;
                for (float x : dry)
                {
                    peak = std::max(peak, std::fabs(x));
                }
                size_t last = from;
                for (size_t i = from; i < dry.size(); i++)
                {
                    if (std::fabs(dry[i]) > peak * 0.03f)
                    {
                        last = i;
                    }
                }
                const size_t length =
                    std::min(last - from + srcRate / 8, static_cast<size_t>(source.maxSeconds * srcRate));
                std::vector<float> out(std::min(length, dry.size() - from));
                const size_t fade = out.size() * 3 / 10;
                for (size_t i = 0; i < out.size(); i++)
                {
                    const float tail = i + fade > out.size() ? static_cast<float>(out.size() - i) / fade : 1.0f;
                    out[i] = std::tanh(dry[from + i] / peak * 1.8f) * tail;
                }
                const std::string file = std::string(set.key) + std::to_string(++v) + ".wav";
                WriteMonoWav(folder / file, srcRate, out);
                names.push_back("\\gr\\s\\" + file);
                written++;
            }
            if (!names.empty())
            {
                fromFiles << "\t" << set.key << "[]={";
                for (size_t n = 0; n < names.size(); n++)
                {
                    fromFiles << (n ? ",\"" : "\"") << names[n] << "\"";
                }
                fromFiles << "};\n";
            }
        };
        for (const Set& set : sets)
        {
            recut(set, Gun);
        }
        for (const Set& set : others)
        {
            recut(set, "");
        }
        // the seeker's tones (a shouldered Stinger or Strela): a growl while it
        // sees something hot, a steady higher tone once locked; a second each,
        // every frequency a whole number of cycles in it, so they loop
        {
            const int toneRate = 22050;
            constexpr double H_PI = 3.14159265358979323846;
            std::vector<float> search(toneRate), locked(toneRate);
            for (int i = 0; i < toneRate; i++)
            {
                const double t = static_cast<double>(i) / toneRate;
                const double growl = 0.55 + 0.45 * std::sin(2 * H_PI * 23 * t) * std::sin(2 * H_PI * 7 * t);
                const double buzz = std::tanh(3.0 * std::sin(2 * H_PI * 820 * t + 0.6 * std::sin(2 * H_PI * 31 * t)));
                search[i] = static_cast<float>(0.35 * growl * buzz);
                const double steady = std::sin(2 * H_PI * 1600 * t) * 0.8 + std::sin(2 * H_PI * 3200 * t) * 0.15;
                locked[i] = static_cast<float>(0.4 * steady * (0.85 + 0.15 * std::sin(2 * H_PI * 12 * t)));
            }
            WriteMonoWav(folder / "seeker_search.wav", toneRate, search);
            WriteMonoWav(folder / "seeker_lock.wav", toneRate, locked);
            fromFiles << "\tseekerSearch=\"\\gr\\s\\seeker_search.wav\";\n\tseekerLock=\"\\gr\\s\\seeker_lock.wav\";\n";
        }
        // a helicopter from afar: a stretch of the user's, its ends blended to loop
        {
            int srcRate = 44100;
            const std::vector<float> heli = ReadMonoWav(dir / "freesound_community-003007_la-distant-news-helicopter-02wav-52559.wav", srcRate);
            const size_t length = static_cast<size_t>(srcRate * 14), blend = static_cast<size_t>(srcRate * 1.5f);
            if (heli.size() > srcRate * 25)
            {
                const size_t from = heli.size() / 2 - length / 2;
                std::vector<float> loop(length);
                for (size_t i = 0; i < length; i++)
                {
                    const float in = i < blend ? static_cast<float>(i) / blend : 1.0f;
                    loop[i] = heli[from + i] * in + (i < blend ? heli[from + length + i] * (1 - in) : 0.0f);
                }
                WriteMonoWav(folder / "heli_far.wav", srcRate, loop);
                fromFiles << "\theliFar=\"\\gr\\s\\heli_far.wav\";\n";
            }
        }
        if (written > 0)
        {
            std::cout << "  Echoes: " << written << " sounds from " << dir.string() << std::endl;
            return fromFiles.str();
        }
    }
    uint32_t seed = 4242;
    auto noise = [&seed]()
    {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / static_cast<float>(1 << 24) * 2 - 1;
    };
    if (report.empty())
    {
        std::cerr << "  warning: no stock report for the echoes, using noise" << std::endl;
        for (int i = 0; i < rate / 10; i++)
        {
            report.push_back(noise() * std::exp(-static_cast<float>(i) / rate / 0.02f));
        }
    }
    std::vector<float> heavy; // a quarter slower: lower
    for (float at = 0; at + 1 < report.size(); at += 0.75f)
    {
        const size_t a = static_cast<size_t>(at);
        heavy.push_back(report[a] + (report[a + 1] - report[a]) * (at - a));
    }
    std::vector<float> boom;
    float low = 0;
    for (int i = 0; i < rate / 4; i++)
    {
        low += 0.03f * (noise() - low);
        boom.push_back(low * 12 * std::exp(-static_cast<float>(i) / rate / 0.09f));
    }
    std::ostringstream cfg;
    const auto write = [&](const char* key, const std::vector<float>& dry, int count, float seconds, float first, float hz)
    {
        std::vector<std::string> names;
        for (int v = 0; v < count; v++)
        {
            const std::string file = std::string(key) + std::to_string(v + 1) + ".wav";
            std::vector<float> echo = EchoOf(dry, rate, seconds + 0.2f * v, first + 0.03f * v, hz, 90001u * (v + 1) + dry.size());
            for (float& x : echo)
            {
                x = std::tanh(x * 3.0f);
            }
            WriteMonoWav(folder / file, rate, echo);
            names.push_back("\\gr\\s\\" + file);
        }
        cfg << "\t" << key << "[]={";
        for (size_t n = 0; n < names.size(); n++)
        {
            cfg << (n ? ",\"" : "\"") << names[n] << "\"";
        }
        cfg << "};\n";
    };
    // (driven, to hold its level through the tail)
    write("echoRifle", report, 3, 1.7f, 0.12f, 2200.0f);
    write("echoHeavy", heavy, 2, 2.4f, 0.14f, 1500.0f);
    write("echoBoomLarge", boom, 3, 3.4f, 0.16f, 800.0f);
    return cfg.str();
}

// The M240's report from the stock M60's (Sound.pbo's weapons\m60mgun.wss, a
// tenth of a second): deeper and snappier than the M249's. Played a quarter
// slower (lower; the length that adds taken back by a faster fall after the
// blast's front), a short low thump under the front (the heavier round), and
// driven a little into saturation (punch). Written as 16-bit mono WAV; false
// when the stock sound is not found. `work` holds the stock file.
bool WriteHeavyMgReport(const fs::path& cwaDir, const fs::path& work, const fs::path& out)
{
    fs::create_directories(work);
    PboCommand::Extract((cwaDir / "DTA" / "Sound.pbo").string(), work.string(), "m60mgun.wss");
    fs::path stock;
    for (auto e = fs::recursive_directory_iterator(work); e != fs::recursive_directory_iterator(); ++e)
    {
        if (e->is_regular_file() && Lower(e->path().filename().string()) == "m60mgun.wss")
        {
            stock = e->path();
        }
    }
    if (stock.empty())
    {
        return false;
    }
    const std::vector<uint8_t> file = ReadFile(stock);
    Poseidon::WaveStream* ws = Poseidon::SoundLoadMemory(file.data(), file.size(), ".wss");
    if (!ws)
    {
        return false;
    }
    Poseidon::WAVEFORMATEX format{};
    ws->GetFormat(format);
    std::vector<int16_t> in(std::max(0, ws->GetUncompressedSize()) / 2);
    ws->GetData(in.data(), 0, static_cast<int>(in.size() * 2));
    delete ws;
    const int rate = static_cast<int>(format.nSamplesPerSec);
    if (format.wBitsPerSample != 16 || format.nChannels != 1 || in.empty() || rate <= 0)
    {
        return false;
    }
    constexpr float Pitch = 0.75f;     // played this fast (lower)
    constexpr float Front = 0.012f;    // the blast's front, kept whole (seconds)
    constexpr float Fall = 0.035f;     // then falling this fast (time constant, seconds)
    constexpr float ThumpHz = 65.0f;   // the low thump: its pitch,
    constexpr float ThumpLevel = 0.5f; // its share of the peak,
    constexpr float ThumpFall = 0.03f; // and how fast it dies away
    constexpr float Drive = 1.8f;      // into saturation
    const int length = static_cast<int>(in.size() / Pitch);
    std::vector<float> s(length);
    float peak = 1e-6f;
    for (int i = 0; i < length; i++)
    {
        const float at = i * Pitch;
        const int a = static_cast<int>(at);
        const float f = at - a;
        const float x = in[a] * (1 - f) + (a + 1 < static_cast<int>(in.size()) ? in[a + 1] : 0) * f;
        const float t = static_cast<float>(i) / rate;
        s[i] = x / 32768.0f * (t < Front ? 1 : std::exp(-(t - Front) / Fall));
        peak = std::max(peak, std::fabs(s[i]));
    }
    for (int i = 0; i < length; i++)
    {
        const float t = static_cast<float>(i) / rate;
        const float attack = std::min(1.0f, t / 0.002f); // (no click)
        s[i] += peak * ThumpLevel * attack * std::exp(-t / ThumpFall) * std::sin(2 * 3.14159265f * ThumpHz * t);
        s[i] = std::tanh(Drive * s[i] / peak);
    }
    float top = 1e-6f;
    for (float x : s)
    {
        top = std::max(top, std::fabs(x));
    }
    fs::create_directories(out.parent_path());
    std::ofstream o(out, std::ios::binary);
    auto u32 = [&o](uint32_t x) { o.write(reinterpret_cast<const char*>(&x), 4); };
    auto u16 = [&o](uint16_t x) { o.write(reinterpret_cast<const char*>(&x), 2); };
    o.write("RIFF", 4);
    u32(36 + length * 2);
    o.write("WAVEfmt ", 8);
    u32(16), u16(1), u16(1), u32(rate), u32(rate * 2), u16(2), u16(16);
    o.write("data", 4);
    u32(length * 2);
    for (float x : s)
    {
        u16(static_cast<uint16_t>(static_cast<int16_t>(x / top * 30000)));
    }
    return true;
}

// A suppressed rifle's report from its plain one (16-bit PCM WAV): a suppressor
// takes the muzzle blast's sharp front and much of its loudness, but a rifle
// round stays supersonic, its crack still sharp: the recording low-passed
// (two poles at about 1.5 kHz) under a little of the original. Played at
// SuppressedRifleVolume, between the plain report and a subsonic suppressor's.
// False when the file is not a WAV this reads.
constexpr float SuppressedRifleVolume = 0.6f;
bool WriteSuppressedReport(const fs::path& in, const fs::path& out)
{
    std::vector<uint8_t> data = ReadFile(in);
    auto u16 = [&](size_t at) { return static_cast<uint32_t>(data[at] | data[at + 1] << 8); };
    auto u32 = [&](size_t at) { return u16(at) | u16(at + 2) << 16; };
    if (data.size() < 44 || std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "WAVE", 4) != 0)
    {
        return false;
    }
    int channels = 0, bits = 0, rate = 0;
    size_t samples = 0, length = 0;
    for (size_t at = 12; at + 8 <= data.size();)
    {
        const uint32_t size = u32(at + 4);
        if (std::memcmp(data.data() + at, "fmt ", 4) == 0 && at + 24 <= data.size())
        {
            channels = static_cast<int>(u16(at + 10));
            rate = static_cast<int>(u32(at + 12));
            bits = static_cast<int>(u16(at + 22));
            if (u16(at + 8) != 1)
            {
                return false; // not PCM
            }
        }
        else if (std::memcmp(data.data() + at, "data", 4) == 0)
        {
            samples = at + 8;
            length = std::min<size_t>(size, data.size() - samples);
        }
        at += 8 + size + (size & 1);
    }
    if (bits != 16 || channels < 1 || rate <= 0 || samples == 0)
    {
        return false;
    }
    const float k = 1 - std::exp(-2 * 3.14159265f * 1500.0f / rate);
    for (int c = 0; c < channels; c++)
    {
        float a = 0, b = 0;
        for (size_t at = samples + c * 2; at + 1 < samples + length; at += channels * 2)
        {
            const float x = static_cast<int16_t>(u16(at)) / 32768.0f;
            a += (x - a) * k;
            b += (a - b) * k;
            const float y = std::clamp(0.8f * b + 0.2f * x, -1.0f, 1.0f);
            const auto s = static_cast<uint16_t>(static_cast<int16_t>(y * 32767));
            data[at] = static_cast<uint8_t>(s & 0xff);
            data[at + 1] = static_cast<uint8_t>(s >> 8);
        }
    }
    std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(data.data()),
                                               static_cast<std::streamsize>(data.size()));
    return true;
}

// A foregrip: recoil on full auto times this (recoilAutoCoef).
constexpr float ForegripRecoil = 0.6f;

// The MasterKey: a 12-gauge pump shotgun under the barrel, 3 shells in its
// tube and one chambered, firing 00 buckshot (9 pellets of 8.4 mm at about
// 400 m/s, spreading about 3 cm per metre). Its own class (and magazine), the
// muzzle of the weapons fitted with it (MasterKeyMuzzle); the Dragunov's report
// pitched down for the bang.
const char* MasterKeyConfig =
    "\tclass GR_MasterKey: Riffle\n\t{\n"
    "\t\tscopeWeapon=0;\n\t\tscopeMagazine=2;\n\t\tdisplayName=\"MasterKey\";\n"
    "\t\tdisplayNameMagazine=\"12 ga 00 buck\";\n\t\tshortNameMagazine=\"12 ga\";\n"
    "\t\tmagazines[]={\"GR_MasterKey\"};\n\t\tammo=\"GR_Buckshot\";\n\t\tcount=4;\n\t\tinitSpeed=400;\n"
    "\t\treloadTime=1.1;\n\t\tmagazineReloadTime=6;\n\t\tdispersion=0.004;\n\t\tautoFire=0;\n\t\tburst=1;\n"
    "\t\tmodes[]={\"this\"};\n\t\tsound[]={\"\\gr\\s\\w_dragunov_ss.wav\",1,0.8};\n\t\tsoundContinuous=0;\n"
    "\t\trecoil=\"riffleSingle\";\n\t\tmuzzlePos=\"usti masterkey\";\n\t\tmuzzleEnd=\"konec masterkey\";\n"
    "\t\taiRateOfFire=2;\n\t\taiRateOfFireDistance=40;\n\t\tminRange=1;\n\t\tminRangeProbab=0.8;\n"
    "\t\tmidRange=15;\n\t\tmidRangeProbab=0.6;\n\t\tmaxRange=50;\n\t\tmaxRangeProbab=0.05;\n\t};\n";
const char* BuckshotConfig = "class CfgAmmo\n{\n\tclass Default\n\t{\n\t};\n\tclass BulletSingle: Default\n\t{\n\t};\n"
                             "\tclass BulletSingleW: BulletSingle\n\t{\n\t};\n"
                             "\tclass GR_Buckshot: BulletSingleW\n\t{\n\t\thit=4;\n\t\tindirectHit=0;\n"
                             "\t\tpellets=9;\n\t\tpelletSpread=0.03;\n\t\ttracerColor[]={0,0,0,0};\n"
                             "\t\ttracerColorR[]={0,0,0,0};\n\t};\n"
                             // the M203's buckshot (M576: 20 pellets, wider, each hitting harder)
                             // and smoke rounds (the hand smoke's, launched)
                             "\tclass GR_M576: GR_Buckshot\n\t{\n\t\thit=7;\n\t\tpellets=20;\n\t\tpelletSpread=0.05;\n\t};\n"
                             // (Grenade and GrenadeHand: declared in this CfgAmmo before it)
                             "\tclass SmokeShell: GrenadeHand\n\t{\n\t};\n"
                             "\tclass GR_M203SmokeAmmo: SmokeShell\n\t{\n\t};\n};\n";
// The M203's own rounds besides frag and the flares (the gear screen's round
// mix: WeaponSelect ExtraRounds): smoke, and buckshot, one round a load, its
// pellets at 270 m/s.
// Command-guided anti-tank missiles (GuidedAmmoConfig): the AH-1's TOW; the
// T-72's and T-80's 9M119 Svir fired from the 120 mm gun (four with the
// gun's rounds).
const char* GuidedWeaponsConfig =
    "\tclass HellfireLauncherCobra: HellfireLauncher\n\t{\n\t\tammo=\"GR_TOWAmmo\";\n\t\tdisplayName=\"TOW\";\n"
    "\t\tdisplayNameMagazine=\"TOW\";\n\t\tshortNameMagazine=\"TOW\";\n\t};\n"
    "\tclass Shell73: Default\n\t{\n\t};\n\tclass Shell105: Shell73\n\t{\n\t};\n\tclass Shell120: Shell105\n\t{\n\t};\n"
    "\tclass Heat120: Shell120\n\t{\n\t};\n\tclass Gun73: Default\n\t{\n\t};\n\tclass Gun105: Gun73\n\t{\n\t};\n"
    "\tclass Gun120: Gun105\n\t{\n\t\tmagazines[]={\"Heat120\",\"Shell120\",\"GR_Svir120\"};\n\t};\n"
    "\tclass GR_Svir120: Heat120\n\t{\n\t\tscopeWeapon=0;\n\t\tscopeMagazine=2;\n\t\tammo=\"GR_SvirAmmo\";\n"
    "\t\tcount=4;\n\t\tinitSpeed=150;\n\t\tdisplayName=\"9M119 Svir\";\n\t\tdisplayNameMagazine=\"9M119 Svir\";\n"
    "\t\tshortNameMagazine=\"Svir\";\n\t};\n";

// Their rounds (CfgAmmo): SACLOS, wire or radio command (manualControl: the
// player gunner's sight line steers it, Tank::AimWeapon; an AI gunner's homes
// on his target while he can guide it): the TOW, the Shturm (the Mi-24's AT6),
// the Spigot (the BMP-2's), the Svir; MCLOS, the Malyutka (the BMP-1's AT3:
// the turret held, the gunner's aim alone steering it).
const char* GuidedAmmoConfig =
    "\tclass Hellfire: AT3\n\t{\n\t\tmclos=0;\n\t};\n"
    "\tclass GR_MalyutkaAmmo: AT3\n\t{\n\t\tmclos=1;\n\t\tmanualControl=1;\n\t\tirLock=0;\n\t\tmaxControlRange=3000;\n"
    "\t\tmaxSpeed=120;\n\t\tmaneuvrability=4;\n\t};\n"
    "\tclass GR_SpigotAmmo: AT3\n\t{\n\t\thit=600;\n\t\tmclos=0;\n\t\tmanualControl=1;\n\t\tirLock=0;\n"
    "\t\tmaxControlRange=2500;\n\t\tmaxSpeed=185;\n\t\tmaneuvrability=8;\n\t};\n"
    "\tclass GR_TOWAmmo: Hellfire\n\t{\n\t\tirLock=0;\n\t\tlaserLock=0;\n\t\tmanualControl=1;\n\t\tmaxControlRange=3750;\n"
    // (steered gently: at 10 it weaved up and down about the sight line)
    "\t\tmaxSpeed=280;\n\t\tmaneuvrability=8;\n\t};\n"
    "\tclass GR_SvirAmmo: Hellfire\n\t{\n\t\thit=700;\n\t\tirLock=0;\n\t\tlaserLock=0;\n\t\tmanualControl=1;\n"
    "\t\tmaxControlRange=4000;\n\t\tmaxSpeed=350;\n\t\tmaneuvrability=10;\n\t};\n"
    "\tclass AT6: Hellfire\n\t{\n\t\tirLock=0;\n\t\tlaserLock=0;\n\t\tmanualControl=1;\n\t\tmaxControlRange=5000;\n"
    "\t\tmaxSpeed=400;\n\t\tmaneuvrability=10;\n\t};\n";

const char* M203RoundsConfig =
    "\tclass GR_M203Smoke: GrenadeLauncher\n\t{\n\t\tscopeWeapon=0;\n\t\tscopeMagazine=2;\n"
    "\t\tdisplayName=\"40 mm smoke\";\n\t\tdisplayNameMagazine=\"40 mm smoke\";\n\t\tshortNameMagazine=\"Smoke\";\n"
    "\t\tammo=\"GR_M203SmokeAmmo\";\n\t\tcount=1;\n\t};\n"
    "\tclass GR_M203Buck: GrenadeLauncher\n\t{\n\t\tscopeWeapon=0;\n\t\tscopeMagazine=2;\n"
    "\t\tdisplayName=\"40 mm buckshot\";\n\t\tdisplayNameMagazine=\"40 mm buckshot\";\n\t\tshortNameMagazine=\"Buck\";\n"
    "\t\tammo=\"GR_M576\";\n\t\tcount=1;\n\t\tinitSpeed=270;\n\t\tdispersion=0.004;\n\t};\n";

std::string QuotedList(const std::vector<std::string>& items)
{
    std::string list;
    for (const auto& i : items)
    {
        list += (list.empty() ? "\"" : ",\"") + i + "\"";
    }
    return list;
}

// Every slot's first option, the base optic for the optic slot.
std::vector<const AttachmentOption*> BaseCombination(const AttachmentFamily& family)
{
    std::vector<const AttachmentOption*> pick;
    for (const auto& slot : family.slots)
    {
        const AttachmentOption* o = &slot.options.front();
        if (std::string(slot.name) == "Optic")
        {
            for (const auto& opt : slot.options)
            {
                if (std::string(opt.code) == family.baseOptic)
                {
                    o = &opt;
                }
            }
        }
        pick.push_back(o);
    }
    return pick;
}

// The other combinations' classes (on the base class: its data, magazines and
// firing modes), and CfgGRAttachments, the attachment menu's table.
std::string BuildAttachmentFamilies(const fs::path& staging, const std::vector<std::string>& gameConfig,
                                    std::string& menu)
{
    std::ostringstream cfg, table;
    table << "class CfgGRAttachments\n{\n";
    bool masterKey = false;
    for (const auto& family : AttachmentFamilies)
    {
        const auto partsIt = GBlendParts.find(family.weapon);
        if (partsIt == GBlendParts.end())
        {
            continue; // no .blend: the weapon as Ghost Recon made it
        }
        const std::vector<std::string>& parts = partsIt->second;
        const std::string weapon = family.weapon;
        const auto base = BaseCombination(family);
        std::string baseName = weapon, baseClass = "M4";
        for (const auto& plan : WeaponPlans)
        {
            if (weapon == plan.className)
            {
                baseName = plan.displayName;
                baseClass = plan.base;
            }
        }
        std::string zoom = InheritedValue(gameConfig, baseClass, "opticsZoomMin");
        // (a scoped base, the SVD's: its iron sights and red dots unmagnified)
        if (!zoom.empty() && std::stof(zoom) <= Poseidon::WeaponHandling::ScopeZoomMax)
        {
            std::ostringstream z;
            z << UnmagnifiedSightZoom;
            zoom = z.str();
        }
        // sight pictures by optic: the iron sights the stock M16's (its carry
        // handle), the reflex the weapon's own, the Aimpoint the Aimpoint M4's,
        // the AN/PVS-4 the M240's; the ACOG drawn here
        const std::string acog = WriteSight(staging, GR::SightKind::ACOG, Sight(GR::SightKind::ACOG).zoom, "m4acog_sight");
        auto opticLines = [&](const std::string& code)
        {
            std::ostringstream o;
            // the red dots are aimed through night vision goggles
            o << "\t\topticsGoggles=" << (code == "r" || code == "c" ? 1 : 0) << ";\n";
            auto unmagnified = [&](const std::string& picture)
            {
                o << "\t\tmodelOptics=\"" << picture << "\";\n\t\topticsZoomMin=" << zoom << ";\n\t\topticsZoomMax=" << zoom
                  << ";\n";
            };
            const auto own = std::find_if(family.ownOptics.begin(), family.ownOptics.end(),
                                          [&](const auto& o) { return code == o.first; });
            if (code == family.baseOptic)
            {
                unmagnified("\\gr\\w\\" + Lower(weapon.substr(3)) + "_sight"); // the weapon's own
            }
            else if (own != family.ownOptics.end())
            {
                // drawn for it, named after the sight (its own zoom, or the
                // weapon's for a red dot)
                const auto [kind, name] = own->second;
                const float z = Sight(kind).zoom;
                static std::map<std::string, std::string> drawn; // (once each)
                std::string& picture = drawn[name];
                if (picture.empty())
                {
                    picture = WriteSight(staging, kind, z > 0 ? z : std::stof(zoom), std::string(name) + "_sight");
                }
                if (z <= 0)
                {
                    unmagnified(picture);
                }
                else
                {
                    o << "\t\tmodelOptics=\"" << picture << "\";\n\t\topticsZoomMin=" << z << ";\n\t\topticsZoomMax=" << z
                      << ";\n";
                    // (the 1P78's chevron at 300 m, the 1PN58's main one at 100 m)
                    if (kind == GR::SightKind::PN58)
                    {
                        o << "\t\tzeroRange=100;\n\t\topticsNightVision=1;\n\t\topticsLens[]={0.16,0.008};\n";
                    }
                    else
                    {
                        o << "\t\tzeroRange=300;\n";
                    }
                }
            }
            else if (code == "q")
            {
                // the PSO-1: the SVD's 4x picture and zoom, its reticle's
                // centre 100 m (the drop marked below it)
                o << "\t\tmodelOptics=" << InheritedValue(gameConfig, "SVDDragunov", "modelOptics")
                  << ";\n\t\topticsZoomMin=0.0875;\n\t\topticsZoomMax=0.0875;\n\t\tzeroRange=100;\n";
            }
            else if (code == "i")
            {
                unmagnified("\\gr\\w\\sight_m16");
            }
            else if (code == "c")
            {
                unmagnified("\\gr\\w\\m4cco_sight");
            }
            else if (code == "a" || code == "n")
            {
                const GR::SightKind kind = code == "a" ? GR::SightKind::ACOG : GR::SightKind::PVS4;
                o << "\t\tmodelOptics=\"" << (code == "a" ? acog : std::string("\\gr\\w\\m240nv_sight"))
                  << "\";\n\t\topticsZoomMin=" << Sight(kind).zoom << ";\n\t\topticsZoomMax=" << Sight(kind).zoom
                  << ";\n";
                if (code == "n")
                {
                    o << "\t\topticsNightVision=1;\n";
                }
                // (their reticles' centre is 100 m, the drop marked below it)
                o << "\t\tzeroRange=100;\n";
            }
            return o.str();
        };
        // the M203: the stock M16/M203's launcher, fired from the M203's tube
        std::vector<std::string> m203 = InheritedBody(gameConfig, family.launcherWeapon, family.launcherMuzzle);

        // every combination but the base's
        int classes = 0;
        std::vector<size_t> at(family.slots.size(), 0);
        for (;;)
        {
            std::vector<const AttachmentOption*> pick;
            std::string codes, label = baseName;
            for (size_t s = 0; s < family.slots.size(); s++)
            {
                const AttachmentOption& o = family.slots[s].options[at[s]];
                pick.push_back(&o);
                codes += o.code;
                if (*o.code)
                {
                    label += std::string(" / ") + o.label;
                }
            }
            if (pick != base)
            {
                const std::string name = weapon + "_" + codes;
                cfg << "\tclass " << name << ": " << weapon << "\n\t{\n"
                    << "\t\tscopeWeapon=1;\n\t\tscopeMagazine=0;\n"
                    << "\t\tdisplayName=\"" << label << "\";\n"
                    << "\t\thiddenSelections[]={" << QuotedList(HiddenParts(family, pick, parts)) << "};\n";
                auto chose = [&](const char* code)
                {
                    return std::any_of(pick.begin(), pick.end(),
                                       [&](const AttachmentOption* o) { return std::string(o->code) == code; });
                };
                const std::string optic = pick[0]->code;
                if (optic != family.baseOptic)
                {
                    cfg << opticLines(optic);
                }
                // heavier: an underbarrel launcher, a magnified optic or a double magazine
                if (family.heavyHandling && (chose("g") || chose("k") || chose("d") || optic == "a" || optic == "n" ||
                                             optic == "p" || optic == "q"))
                {
                    cfg << "\t\thandling=\"rifleAttached\";\n";
                }
                if (chose("s"))
                {
                    // fired from the suppressor's end, quietly (the MP5SD's report)
                    cfg << "\t\tmuzzlePos=\"usti hlavne sd\";\n\t\tmuzzleEnd=\"konec hlavne sd\";\n\t\tsuppressed=1;\n";
                    // each mode's report: the MP5SD's single shot or burst, quieter
                    std::string modes = GModeText[weapon];
                    // a weapon with a choice of rounds (the AKM): on its regular,
                    // supersonic ones the report is muffled like the AK-74's; on
                    // subsonic ones the MP5SD's, a little louder (a rifle's gas)
                    const bool roundsChoice = std::any_of(family.slots.begin(), family.slots.end(), [](const auto& s)
                    {
                        return std::any_of(s.options.begin(), s.options.end(),
                                           [](const AttachmentOption& o) { return std::string(o.code) == "u"; });
                    });
                    const bool subsonic = chose("u");
                    const bool muffledOwn = family.supersonicSuppressed || (roundsChoice && !subsonic);
                    const char* subsonicVolume = subsonic ? "0.45" : "0.3";
                    const std::string key = "sound[]={\"";
                    for (size_t at = modes.find(key); at != std::string::npos; at = modes.find(key, at + 1))
                    {
                        const size_t from = at + key.size(), end = modes.find("};", from);
                        if (end == std::string::npos)
                        {
                            break;
                        }
                        const std::string old = modes.substr(from, end - from);
                        const bool burst = old.find("_sf.wav") != std::string::npos;
                        std::string sd = std::string("\\gr\\s\\") + (burst ? "w_smp5_sf.wav" : "w_smp5_ss.wav") + "\"," +
                                         subsonicVolume + ",1";
                        // a rifle whose rounds stay supersonic: its own report
                        // muffled, louder than a subsonic suppressor's
                        const size_t name = old.rfind('\\'), quote = old.find('"');
                        if (muffledOwn && name != std::string::npos && quote != std::string::npos)
                        {
                            const std::string wav = old.substr(name + 1, quote - name - 1);
                            const std::string own = fs::path(wav).stem().string() + "_sd.wav";
                            if (fs::exists(staging / "s" / own) ||
                                WriteSuppressedReport(staging / "s" / wav, staging / "s" / own))
                            {
                                std::ostringstream v;
                                v << SuppressedRifleVolume;
                                sd = "\\gr\\s\\" + own + "\"," + v.str() + ",1";
                            }
                        }
                        modes.replace(from, end - from, sd);
                    }
                    cfg << modes;
                }
                for (const AttachmentOption* o : pick)
                {
                    if (o->config)
                    {
                        cfg << o->config;
                    }
                }
                if (chose("f"))
                {
                    cfg << "\t\trecoilAutoCoef=" << ForegripRecoil << ";\n";
                }
                if (chose("d"))
                {
                    cfg << "\t\tdoubleMagazine=1;\n";
                }
                if (chose("l"))
                {
                    cfg << "\t\tlaser=1;\n";
                }
                if (chose("g") && !m203.empty())
                {
                    cfg << "\t\tmuzzles[]={\"this\",\"" << family.launcherMuzzle << "\"};\n\t\tclass "
                        << family.launcherMuzzle << ": GrenadeLauncher\n\t\t{\n";
                    std::vector<std::pair<std::string, std::string>> launcherValues = {
                        {"muzzlePos", "\"usti granatometu\""}, {"muzzleEnd", "\"konec granatometu\""}};
                    const auto sight = GrenadeSightValues(staging, std::string(family.launcherWeapon) == "AK74GrenadeLauncher" ? "GP25" : "M203");
                    launcherValues.insert(launcherValues.end(), sight.begin(), sight.end());
                    if (std::string(family.launcherWeapon) == "M16GrenadeLauncher")
                    {
                        launcherValues.push_back({"magazines[]", "{\"GrenadeLauncher\",\"Flare\",\"FlareGreen\",\"FlareRed\","
                                                                 "\"FlareYellow\",\"GR_M203Smoke\",\"GR_M203Buck\"}"});
                    }
                    WriteBody(cfg, m203, launcherValues, "\t\t\t");
                    cfg << "\t\t};\n";
                }
                if (chose("k"))
                {
                    // aimed with the rifle's sights
                    cfg << "\t\tmuzzles[]={\"this\",\"MasterKeyMuzzle\"};\n\t\tclass MasterKeyMuzzle: GR_MasterKey\n\t\t{\n"
                        << opticLines(optic) << "\t\t};\n";
                    masterKey = true;
                }
                cfg << "\t};\n";
                classes++;
            }
            size_t s = 0;
            for (; s < at.size(); s++)
            {
                if (++at[s] < family.slots[s].options.size())
                {
                    break;
                }
                at[s] = 0;
            }
            if (s == at.size())
            {
                break;
            }
        }
        // the menu's table: per slot, its options' codes and labels (the class
        // of a choice: <weapon>_<codes in slot order>, the base combination the
        // weapon itself)
        table << "\tclass " << weapon << "\n\t{\n\t\tbaseCodes=\"";
        for (const AttachmentOption* o : base)
        {
            table << o->code;
        }
        table << "\";\n\t\tslots[]={";
        for (size_t s = 0; s < family.slots.size(); s++)
        {
            table << (s ? "," : "") << "\"" << family.slots[s].name << "\"";
        }
        table << "};\n";
        for (const auto& slot : family.slots)
        {
            std::vector<std::string> codes, labels, forWho;
            for (const auto& o : slot.options)
            {
                codes.push_back(o.code);
                labels.push_back(o.label);
                forWho.push_back(o.forWho ? o.forWho : "");
            }
            table << "\t\tclass " << slot.name << "\n\t\t{\n\t\t\tcodes[]={" << QuotedList(codes)
                  << "};\n\t\t\tlabels[]={" << QuotedList(labels) << "};\n\t\t\tallowed[]={" << QuotedList(forWho)
                  << "};\n";
            // (where its parts are on the weapon's icons: x0, y0, x1, y1 as fractions)
            if (const auto boxes = GIconSlotBoxes.find(weapon); boxes != GIconSlotBoxes.end())
            {
                if (const auto box = boxes->second.find(slot.name); box != boxes->second.end())
                {
                    table << "\t\t\ticonBox[]={" << box->second[0] << "," << box->second[1] << "," << box->second[2]
                          << "," << box->second[3] << "};\n";
                }
            }
            table << "\t\t};\n";
        }
        // (aliases[]: class, its codes)
        std::vector<std::string> aliases;
        for (const auto& [cls, codes] : family.aliases)
        {
            aliases.push_back(cls);
            aliases.push_back(codes);
        }
        table << "\t\taliases[]={" << QuotedList(aliases) << "};\n\t};\n";
        std::cout << "  " << weapon << ": " << classes << " attachment combinations" << std::endl;
    }
    // the weapons made in versions: classes[] (codes, class) the class of each
    // combination
    for (const auto& family : ClassFamilies)
    {
        // (a weapon now made from the user's .blend: its attachment menu above)
        if (const std::string first = family.classes.front().second; FamilyOf(first) && GBlendParts.count(first))
        {
            continue;
        }
        std::vector<std::string> codes, labels, classes;
        for (const auto& [code, label] : family.options)
        {
            codes.push_back(code);
            labels.push_back(label);
        }
        for (const auto& [code, cls] : family.classes)
        {
            classes.push_back(code);
            classes.push_back(cls);
        }
        table << "\tclass " << family.classes.front().second << "\n\t{\n\t\tbaseCodes=\"\";\n\t\tslots[]={\""
              << family.slot << "\"};\n\t\tclass " << family.slot << "\n\t\t{\n\t\t\tcodes[]={" << QuotedList(codes)
              << "};\n\t\t\tlabels[]={" << QuotedList(labels) << "};\n\t\t};\n\t\tclasses[]={" << QuotedList(classes)
              << "};\n\t};\n";
    }
    table << "};\n";
    // Each Russian squad's AK-74s in one of the three furnitures, picked per
    // squad at the mission's start (the engine's ApplySquadWeaponLooks): the
    // AK-74 / GP-25 as the user's AK-74 with its GP-25
    if (GBlendParts.count("GR_AKS74U") && GBlendParts.count("GR_AK47"))
    {
        // the Spetsnaz: AKS-74Us and AKMS; sights by day, always suppressed at
        // night, some with a night sight
        table << "class CfgGRSpetsnaz\n{\n"
              << "\tday[]={\"GR_AKS74U\",\"GR_AKS74U_r\",\"GR_AKS74U\",\"GR_AK47_ix\",\"GR_AK47_rx\",\"GR_AK47_px\"};\n"
              << "\tnight[]={\"GR_AKS74U_is\",\"GR_AKS74U_rs\",\"GR_AKS74U_ns\",\"GR_AK47_isx\",\"GR_AK47_rsx\",\"GR_AK47_nsx\"};\n"
              << "};\n";
    }
    if (GBlendParts.count("GR_AK74"))
    {
        table << "class CfgGRSquadWeapons\n{\n"
              << "\tclass GR_AK74\n\t{\n\t\tlooks[]={\"GR_AK74\",\"GR_AK74_ix\",\"GR_AK74_im\"};\n\t};\n"
              << "\tclass GR_AK74GL\n\t{\n\t\tlooks[]={\"GR_AK74_ig\",\"GR_AK74_igx\",\"GR_AK74_igm\"};\n\t};\n"
              << "};\n";
    }
    menu = table.str();
    if (masterKey)
    {
        // the MasterKey before the classes taking their muzzle from it, and its shot
        menu += BuckshotConfig;
        return MasterKeyConfig + std::string(M203RoundsConfig) + cfg.str();
    }
    return M203RoundsConfig + cfg.str();
}

// ---------------------------------------------------------------------------
// The M2 in the medium mount (GR_M2Medium), the gun the crew-served M2 team sets
// up: the user's model (<mod>\models\m2_low_mount.blend, the stock m2_mg as the
// P3D importer brings it into Blender, its gunner's view LOD, "ViewGunner",
// edited: the gun lowered on a shorter tripod, the empties GripLeft, GripRight
// and EjectionPort, belt rounds beside the import's collections) over the stock
// model, and its gunner sitting cross-legged behind it. From the edited LOD:
// every visual LOD (decimated in Blender for the distant ones) and the gunner's
// view; geometry and fire geometry as convex hulls of its tripod, cradle and
// gun; the stock memory points moved with the gun; the stock muzzle flash and
// gunner proxy moved to the gun and the seat.

// A .blend's meshes for the M2 (or one of its carried parts), Blender's space:
//   L <level>                        a LOD: 0 as modelled, then decimated
//   O <object>, V x y z, G <group>\t..., W <vertex> <group> <weight>...
//   F <texture> then per corner: <vertex> u v nx ny nz
//   T <n> <name>|<path>              a texture: its image's name and file
//   H <part>, HV x y z, HF a b c     a convex hull (tripod, cradle, gun)
//   E <name> x y z dx dy dz          an empty and its Z axis
// argv: out, "gun" (the cockpit LOD and the objects beside the import's
// collections, decimated LODs, hulls), "static" (a gun modelled on its own, the
// NSV: every mesh, decimated LODs, hulls; then the lift, below) or "part" (every
// mesh, as modelled).
const char* M2DumpScript = R"PY(
import bpy, bmesh, mathutils, os, sys
args = sys.argv[sys.argv.index("--") + 1:]
out, mode = args[0], args[1]
# "static": a gun modelled on its own (the NSV, the AGS-17): every mesh, the
# tripod (objects with "tripod" in their names) stretched up by args[2] m, its
# feet staying on the ground, the rest lifted as much, the whole turned about
# the vertical so the muzzle points -Y as the stock M2's does (args[3]: where
# the user's model points it, "+Y" or "+X")
lift = float(args[2]) if len(args) > 2 else 0.0
axis = args[3] if len(args) > 3 else "+Y"
def is_tripod(ob):
    return mode == "static" and "tripod" in ob.name.lower()
# (the TOW's: its battery box and fire control on the ground beside the tripod,
# staying put; its traversing unit turning only; parts packed for carrying,
# "<part>_Carry", not in the gun set up)
def is_fixed(ob):
    n = ob.name.lower()
    return mode == "static" and (is_tripod(ob) or n.startswith("battery") or n.startswith("fcs"))
def is_traverse(ob):
    return mode == "static" and "traverse" in ob.name.lower()
# (selections of their own: the TOW's bridge clamp open and closed, the missile
# in the launch tube: TankType's loadLockOpen, loadLockClosed, loadRound)
def own_part(ob):
    n = ob.name.lower()
    return "lock_open" if n == "lock_open" else "lock_closed" if n == "lock_closed" else \
        "load_round" if n == "tow_missile" else "fired_round" if n == "tow_missile_fired" else \
        n if n.startswith("drop_") else ""
top = max([(ob.matrix_world @ v.co).z for ob in bpy.context.scene.objects if ob.type == 'MESH' and is_tripod(ob) for v in ob.data.vertices] or [1.0])
def turn(x, y):
    return (y, -x) if axis == "+X" else (-x, -y)
def xf(p, tripod):
    if mode != "static":
        return p
    z = p.z * (top + lift) / top if tripod and top > 0 else p.z + lift
    return mathutils.Vector(turn(p.x, p.y) + (z,))
def xfn(n):
    return mathutils.Vector(turn(n.x, n.y) + (n.z,)) if mode == "static" else n
scene = bpy.context.scene
def shown(ob):
    if ob.hide_render or ob.get("cwr_proxy_path") is not None:
        return False
    if any(c.hide_render or c.name.lower() == "ignore" for c in ob.users_collection):
        return False
    if mode == "weapon":
        # the user's parts, and of the stock LODs imported beside them only the
        # first (its box gives the stock model's frame: C++ drops its faces)
        n = ob.name.lower()
        return "_proxy_lod" not in n or n.endswith("_lod0_0m")
    if mode == "gun":
        return any(c.name == "ViewGunner" or c == scene.collection for c in ob.users_collection)
    if mode.startswith("only_"):
        return ob.name == mode[5:]
    if mode == "static" and ob.name.lower().endswith("_carry"):
        return False
    return True
meshes = [ob for ob in scene.objects if ob.type == 'MESH' and shown(ob)]
lines, textures = [], {}
def texture(mat):
    name, path = (mat.name if mat else ""), ""
    if mat and mat.use_nodes:
        for n in mat.node_tree.nodes:
            if n.type == 'TEX_IMAGE' and n.image:
                name = n.image.name
                path = os.path.normpath(bpy.path.abspath(n.image.filepath, library=n.image.library)) if n.image.filepath else ""
                break
    key = (name, path)
    if key not in textures:
        textures[key] = len(textures)
        lines.append("T %d %s|%s" % (textures[key], name, path))
    return textures[key]
GROUPS = ("otocvez", "otochlaven")
def belt_round(ob):
    # "Round4" -> "round4" (a belt's round, its selection), "AmmoBox" -> "ammobox"
    # (its box, hidden while it is changed); "" for any other
    n = ob.name.lower()
    if "ammobox" in n or "beltbox" in n:
        return "ammobox" # (the AGS-17's AGS17_BeltBox)
    return n if n.startswith("round") and n[5:].isdigit() else ""
# objects with none of the moving groups (rounds added to the belt) go with
# what they sit on: the groups of the nearest grouped vertex
own = {ob.name: any(g.name in GROUPS for g in ob.vertex_groups) for ob in meshes}
grouped = []
for ob in meshes:
    if not own[ob.name]:
        continue
    names = {g.index: g.name for g in ob.vertex_groups}
    for v in ob.data.vertices:
        gs = {names[g.group]: g.weight for g in v.groups if names.get(g.group) in GROUPS and g.weight > 0}
        grouped.append((ob.matrix_world @ v.co, gs, ob.name))
def inherited(ob):
    c = ob.matrix_world @ (sum((v.co for v in ob.data.vertices), mathutils.Vector()) / max(1, len(ob.data.vertices)))
    best = min(grouped, key=lambda g: (g[0] - c).length, default=None)
    return best[1] if best else {}
levels = [(0, 1.0, 0.0)] if mode in ("part", "weapon") else [(0, 1.0, 0.0), (1, 0.6, 0.0), (2, 0.35, 0.15), (3, 0.2, 0.25)]
for level, ratio, smallest in levels:
    lines.append("L %d" % level)
    for ob in meshes:
        size = max(ob.dimensions)
        if size < smallest:
            continue
        mod = None
        if ratio < 1.0 and len(ob.data.polygons) > 12:
            mod = ob.modifiers.new("lod", 'DECIMATE')
            mod.ratio = ratio
        dg = bpy.context.evaluated_depsgraph_get()
        ev = ob.evaluated_get(dg)
        me = ev.to_mesh()
        me.calc_loop_triangles()
        m = ob.matrix_world
        nm = m.to_3x3().inverted().transposed()
        flip = m.determinant() < 0
        lines.append("O %s" % ob.name)
        tri = is_tripod(ob)
        for v in me.vertices:
            p = xf(m @ v.co, tri)
            lines.append("V %r %r %r" % (p.x, p.y, p.z))
        # the gun's barrel (an object named so) also recoils when it fires
        recoil = mode == "gun" and "barrel" in ob.name.lower()
        if own[ob.name]:
            names = [g.name for g in ob.vertex_groups]
            lines.append("G " + "\t".join(names + (["recoil"] if recoil else [])))
            for v in me.vertices:
                ws = [(g.group, g.weight) for g in v.groups if g.weight > 0]
                if recoil:
                    ws.append((len(names), 1.0))
                if ws:
                    lines.append("W %d %s" % (v.index, " ".join("%d %r" % w for w in ws)))
        elif mode == "weapon":
            # each object its own selection, by its name (the stock LOD: stocklod0)
            n = ob.name.lower()
            lines.append("G " + ("stocklod0" if "_proxy_lod" in n else n.replace(" ", "_")))
            for v in me.vertices:
                lines.append("W %d 0 1.0" % v.index)
        elif mode == "static":
            # all but the tripod turn and elevate (the gun and its cradle); a belt's
            # rounds (Round4, Round5...) also a selection each, pulled along when
            # the gun fires (Tank's beltRounds)
            if is_traverse(ob):
                lines.append("G otocvez")
                for v in me.vertices:
                    lines.append("W %d 0 1.0" % v.index)
            elif not is_fixed(ob):
                rnd = belt_round(ob) or own_part(ob)
                lines.append("G otocvez\totochlaven" + ("\t" + rnd if rnd else ""))
                for v in me.vertices:
                    lines.append("W %d 0 1.0 1 1.0" % v.index + (" 2 1.0" if rnd else ""))
        elif mode == "gun":
            gs = inherited(ob)
            if recoil:
                gs = dict(gs, recoil=1.0)
            if belt_round(ob):
                gs = dict(gs, **{belt_round(ob): 1.0})
            if gs:
                names = list(gs.keys())
                lines.append("G " + "\t".join(names))
                for v in me.vertices:
                    lines.append("W %d %s" % (v.index, " ".join("%d %r" % (i, gs[n]) for i, n in enumerate(names))))
        uv = me.uv_layers.active.data if me.uv_layers.active else None
        texs = [texture(s.material) for s in ev.material_slots]
        for t in me.loop_triangles:
            loops = list(t.loops)
            if flip:
                loops = [loops[0], loops[2], loops[1]]
            parts = [texs[t.material_index] if t.material_index < len(texs) else -1]
            for l in loops:
                u, v = uv[l].uv if uv else (0.0, 0.0)
                n = xfn((nm @ me.corner_normals[l].vector).normalized())
                parts += [me.loops[l].vertex_index, u, v, n.x, n.y, n.z]
            lines.append("F " + " ".join(repr(x) for x in parts))
        ev.to_mesh_clear()
        if mod:
            ob.modifiers.remove(mod)
if mode == "gun":
    parts = {"tripod": [], "cradle": [], "gun": []}
    for p, gs, name in grouped:
        # (not the barrel: the shots leave from its muzzle, which inside the gun's
        # hull would hit the gun itself, as the stock M2's geometry leaves it out)
        if name.lower().startswith("barrel"):
            continue
        parts["gun" if gs.get("otochlaven", 0) > 0 else "cradle" if gs.get("otocvez", 0) > 0 else "tripod"].append(p)
    for ob in meshes:
        if not own[ob.name]:
            gs = inherited(ob)
            for v in ob.data.vertices:
                parts["gun" if gs.get("otochlaven", 0) > 0 else "cradle" if gs.get("otocvez", 0) > 0 else "tripod"].append(ob.matrix_world @ v.co)
if mode == "static":
    # the tripod, and the gun but its barrel's length (its rear 0.65 m: the shots
    # leave from the muzzle, which must be outside the gun's hull)
    parts = {"tripod": [], "gun": []}
    for ob in meshes:
        tri = is_tripod(ob)
        for v in ob.data.vertices:
            parts["tripod" if is_fixed(ob) else "gun"].append(xf(ob.matrix_world @ v.co, tri))
    # (a mortar's: all but its tube's top, the round leaving its muzzle)
    mz = scene.objects.get("Mortar_Muzzle")
    if parts["gun"] and mz:
        m = xf(mz.matrix_world.translation, False)
        parts["gun"] = [p for p in parts["gun"] if (p - m).length > 0.45]
    elif parts["gun"]:
        rear = max(p.y for p in parts["gun"])
        parts["gun"] = [p for p in parts["gun"] if p.y > rear - 0.65]
if mode in ("gun", "static"):
    for name, pts in parts.items():
        if len(pts) < 4:
            continue
        bm = bmesh.new()
        for p in pts:
            bm.verts.new(p)
        res = bmesh.ops.convex_hull(bm, input=bm.verts)
        for v in [v for v in res["geom_interior"] + res["geom_unused"] if isinstance(v, bmesh.types.BMVert)]:
            if v.is_valid:
                bm.verts.remove(v)
        bmesh.ops.triangulate(bm, faces=bm.faces)
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bm.verts.index_update()
        lines.append("H %s" % name)
        for v in bm.verts:
            lines.append("HV %r %r %r" % (v.co.x, v.co.y, v.co.z))
        for f in bm.faces:
            lines.append("HF %d %d %d" % tuple(v.index for v in f.verts))
        bm.free()
for ob in scene.objects:
    if ob.type == 'EMPTY' and not ob.hide_render:
        p = xf(ob.matrix_world.translation, False)
        d = xfn((ob.matrix_world.to_3x3() @ mathutils.Vector((0, 0, 1))).normalized())
        lines.append("E %s %r %r %r %r %r %r" % (ob.name.replace(" ", "_"), p.x, p.y, p.z, d.x, d.y, d.z))
# (the TOW: no grip empties, its control grips' mesh: the hands at its ends,
# the gunner behind it facing +Y, his right +X)
if mode == "static" and not any(o.type == 'EMPTY' and o.name.lower().startswith("grip") for o in scene.objects):
    grips = [o for o in meshes if o.name.lower().startswith("control_grips")]
    if grips:
        pts = [grips[0].matrix_world @ v.co for v in grips[0].data.vertices]
        lo, hi = min(p.x for p in pts), max(p.x for p in pts)
        y = sum(p.y for p in pts) / len(pts)
        z = sum(p.z for p in pts) / len(pts)
        fwd = xfn(mathutils.Vector((0, 1, 0)))
        for name, x in (("GripRight", hi - 0.03), ("GripLeft", lo + 0.03)):
            p = xf(mathutils.Vector((x, y, z)), False)
            lines.append("E %s %r %r %r %r %r %r" % (name, p.x, p.y, p.z, fwd.x, fwd.y, fwd.z))
# a part modelled closed and open (VenturiClosed, VenturiOpen, the same mesh
# turned about its origin): the hinge, as empties: "<part>_hinge" at the
# origin with the turn's axis, "<part>_angle" its angle (radians) as its
# axis's x
if mode == "weapon":
    objects = {ob.name.lower(): ob for ob in scene.objects}
    for name, closed in objects.items():
        if not name.endswith("closed") or (name[:-6] + "open") not in objects:
            continue
        opened = objects[name[:-6] + "open"]
        q = opened.matrix_world.to_quaternion() @ closed.matrix_world.to_quaternion().inverted()
        axis, angle = q.to_axis_angle()
        p = closed.matrix_world.translation
        lines.append("E %s_hinge %r %r %r %r %r %r" % (name[:-6], p.x, p.y, p.z, axis.x, axis.y, axis.z))
        lines.append("E %s_angle 0 0 0 %r 0 0" % (name[:-6], angle))
    # a round's places (Round1 to Round4, the same round placed by turns): each
    # one's origin with its X axis, "roundN_fx", and with its Y, "roundN_fy"
    for name, ob in objects.items():
        if ob.type == 'MESH' and name.startswith("round") and name[5:].isdigit():
            p = ob.matrix_world.translation
            r = ob.matrix_world.to_3x3().normalized()
            for axis, v in (("fx", r.col[0]), ("fy", r.col[1])):
                lines.append("E %s_%s %r %r %r %r %r %r" % (name, axis, p.x, p.y, p.z, v.x, v.y, v.z))
with open(out, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
)PY";

// A mesh read from M2DumpScript, in the engine's space (Blender's with Y and Z
// swapped, then `offset` added: the P3D importer centres each LOD on its box).
struct M2Mesh
{
    struct Tri
    {
        int texture = -1;
        int vertex[3] = {0, 0, 0};
        float u[3] = {0, 0, 0}, v[3] = {0, 0, 0};
        GR::Vec3 normal[3];
    };
    std::vector<GR::Vec3> points;
    std::vector<std::map<std::string, float>> groups; // per point
    std::vector<Tri> tris;
};

struct M2Dump
{
    std::map<int, M2Mesh> levels;
    std::map<int, std::pair<std::string, std::string>> textures; // image name, file
    std::map<std::string, M2Mesh> hulls;
    std::map<std::string, std::pair<GR::Vec3, GR::Vec3>> empties; // lower-case name: position, Z axis
};

M2Dump ReadM2Dump(const fs::path& blend, const std::string& mode, const fs::path& work, const GR::Vec3& offset,
                  float lift = 0, const std::string& axis = "+Y")
{
    const fs::path dump = work / (blend.stem().string() + "_" + mode + ".txt");
    fs::remove(dump);
    RunBlender(blend, M2DumpScript, "m2_dump.py", {dump.string(), mode, std::to_string(lift), axis}, work);
    M2Dump out;
    auto toEngine = [&](float bx, float by, float bz)
    { return GR::Vec3{bx + offset.x, bz + offset.y, by + offset.z}; };
    std::ifstream in(dump);
    std::string line;
    M2Mesh* mesh = nullptr;
    int base = 0;
    std::vector<std::string> groupNames;
    while (std::getline(in, line))
    {
        std::istringstream s(line.size() > 2 ? line.substr(2) : std::string());
        const std::string key = line.substr(0, line.find(' '));
        if (key == "L")
        {
            int level = 0;
            s >> level;
            mesh = &out.levels[level];
        }
        else if (key == "O" && mesh)
        {
            base = static_cast<int>(mesh->points.size());
            groupNames.clear();
        }
        else if (key == "V" && mesh)
        {
            float x, y, z;
            s >> x >> y >> z;
            mesh->points.push_back(toEngine(x, y, z));
            mesh->groups.emplace_back();
        }
        else if (key == "G")
        {
            groupNames.clear();
            std::istringstream names(line.substr(2));
            for (std::string n; std::getline(names, n, '\t');)
            {
                groupNames.push_back(n);
            }
        }
        else if (key == "W" && mesh)
        {
            int v, g;
            float w;
            s >> v;
            while (s >> g >> w)
            {
                if (g >= 0 && static_cast<size_t>(g) < groupNames.size() &&
                    static_cast<size_t>(base + v) < mesh->groups.size())
                {
                    mesh->groups[base + v][groupNames[g]] = w;
                }
            }
        }
        else if (key == "F" && mesh)
        {
            M2Mesh::Tri t;
            s >> t.texture;
            for (int c = 0; c < 3; c++)
            {
                int p;
                float nx, ny, nz;
                s >> p >> t.u[c] >> t.v[c] >> nx >> ny >> nz;
                t.vertex[c] = base + p;
                t.v[c] = 1 - t.v[c];
                t.normal[c] = {nx, nz, ny};
            }
            mesh->tris.push_back(t);
        }
        else if (key == "T")
        {
            int n = -1;
            s >> n;
            std::string rest;
            std::getline(s >> std::ws, rest);
            const size_t bar = rest.find('|');
            out.textures[n] = {rest.substr(0, bar), bar == std::string::npos ? "" : rest.substr(bar + 1)};
        }
        else if (key == "H")
        {
            std::string name;
            s >> name;
            mesh = &out.hulls[name];
        }
        else if (key == "HV" && mesh)
        {
            std::istringstream hs(line.substr(3));
            float x, y, z;
            hs >> x >> y >> z;
            mesh->points.push_back(toEngine(x, y, z));
            mesh->groups.emplace_back();
        }
        else if (key == "HF" && mesh)
        {
            std::istringstream hs(line.substr(3));
            M2Mesh::Tri t;
            hs >> t.vertex[0] >> t.vertex[1] >> t.vertex[2];
            mesh->tris.push_back(t);
        }
        else if (key == "E")
        {
            std::string name;
            float x, y, z, dx, dy, dz;
            s >> name >> x >> y >> z >> dx >> dy >> dz;
            out.empties[Lower(name)] = {toEngine(x, y, z), GR::Vec3{dx, dz, dy}};
        }
    }
    return out;
}

GR::Vec3 Add(const GR::Vec3& a, const GR::Vec3& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
GR::Vec3 Sub(const GR::Vec3& a, const GR::Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
GR::Vec3 Scale(const GR::Vec3& a, float s)
{
    return {a.x * s, a.y * s, a.z * s};
}
float Dot(const GR::Vec3& a, const GR::Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
GR::Vec3 Cross(const GR::Vec3& a, const GR::Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float Length(const GR::Vec3& a)
{
    return std::sqrt(Dot(a, a));
}
GR::Vec3 Unit(const GR::Vec3& a)
{
    const float l = Length(a);
    return l > 1e-8f ? Scale(a, 1 / l) : GR::Vec3{0, 0, 0};
}

// A skin matrix applied to a point.
GR::Vec3 Apply(const GR::Affine& a, const GR::Vec3& p)
{
    return {a.m[0] * p.x + a.m[3] * p.y + a.m[6] * p.z + a.m[9], a.m[1] * p.x + a.m[4] * p.y + a.m[7] * p.z + a.m[10],
            a.m[2] * p.x + a.m[5] * p.y + a.m[8] * p.z + a.m[11]};
}

// The turn taking unit `from` to unit `to` (row-major 3x3).
std::array<float, 9> TurnBetween(const GR::Vec3& from, const GR::Vec3& to)
{
    const GR::Vec3 axis = Cross(from, to);
    const float s = Length(axis), c = std::clamp(Dot(from, to), -1.0f, 1.0f);
    if (s < 1e-7f)
    {
        return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    }
    const GR::Vec3 k = Scale(axis, 1 / s);
    const float t = 1 - c;
    return {t * k.x * k.x + c,       t * k.x * k.y - s * k.z, t * k.x * k.z + s * k.y,
            t * k.x * k.y + s * k.z, t * k.y * k.y + c,       t * k.y * k.z - s * k.x,
            t * k.x * k.z - s * k.y, t * k.y * k.z + s * k.x, t * k.z * k.z + c};
}

// `a` turned by `r` about `centre` (the turn after the matrix).
GR::Affine TurnAbout(const GR::Affine& a, const std::array<float, 9>& r, const GR::Vec3& centre)
{
    auto turn = [&](float x, float y, float z) -> GR::Vec3
    { return {r[0] * x + r[1] * y + r[2] * z, r[3] * x + r[4] * y + r[5] * z, r[6] * x + r[7] * y + r[8] * z}; };
    GR::Affine out;
    for (int c = 0; c < 3; c++)
    {
        const GR::Vec3 col = turn(a.m[c * 3], a.m[c * 3 + 1], a.m[c * 3 + 2]);
        out.m[c * 3] = col.x;
        out.m[c * 3 + 1] = col.y;
        out.m[c * 3 + 2] = col.z;
    }
    const GR::Vec3 p = Add(turn(a.m[9] - centre.x, a.m[10] - centre.y, a.m[11] - centre.z), centre);
    out.m[9] = p.x;
    out.m[10] = p.y;
    out.m[11] = p.z;
    return out;
}

// The seated M2 gunner (GR_M2MediumGunner): the legs of the sitting idle
// (`sit`), the upper body of the stock M2 gunner (`gun`) brought down onto the
// sitting hips (moved as SpineMid is), and both arms turned at the shoulder
// and elbow (two-bone IK, keeping the bend's plane) so the hands go `reach`
// further than the standing gunner's (`reachOf`: right hand or left, its wrist):
// to the lowered gun's grips; `wrists` gets where they were (right, left). Returns the
// pose (one frame) and in `drop` where the upper body went.
GR::RtmAnimation SeatedM2Gunner(const GR::Model& skeleton, const GR::RtmAnimation& gun, const GR::RtmAnimation& sit,
                                const std::function<GR::Vec3(bool, const GR::Vec3&)>& reachOf, GR::Vec3& drop,
                                GR::Vec3& reached, std::array<GR::Vec3, 2>* wrists = nullptr)
{
    // the joints in the animations' space (the soldier's file, raised to stand on the origin)
    const float lift = GR::SoldierLift(skeleton, GR::CharacterScale);
    const std::vector<GR::Affine> bind = GR::BindPose(skeleton);
    std::map<std::string, GR::Vec3> joint;
    std::map<std::string, std::string> grName;
    std::map<std::string, int> index;
    for (size_t i = 0; i < skeleton.bones.size(); i++)
    {
        const std::string e = GR::EngineBoneName(skeleton.bones[i].name);
        GR::Vec3 p = GR::ToEngine({bind[i].m[9], bind[i].m[10], bind[i].m[11]}, GR::CharacterScale);
        p.y += lift;
        joint[e] = p;
        grName[e] = skeleton.bones[i].name;
        index[skeleton.bones[i].name] = static_cast<int>(i);
    }
    // a bone is upper body if it or a bone above it is (fingers with the hands)
    auto under = [&](const std::string& grBone, const std::function<bool(const std::string&)>& test)
    {
        for (int i = index.count(grBone) ? index[grBone] : -1, guard = 0; i >= 0 && guard < 64; guard++)
        {
            if (test(skeleton.bones[i].name))
            {
                return true;
            }
            i = skeleton.bones[i].parent;
        }
        return false;
    };
    auto matrixOf = [](const GR::RtmAnimation& a, const std::string& bone) -> const GR::Affine*
    {
        auto at = std::find(a.bones.begin(), a.bones.end(), bone);
        if (at == a.bones.end() || a.phases.empty())
        {
            return nullptr;
        }
        const size_t i = static_cast<size_t>(at - a.bones.begin());
        return i < a.phases[0].matrices.size() ? &a.phases[0].matrices[i] : nullptr;
    };
    GR::RtmAnimation pose;
    pose.bones = gun.bones;
    pose.phases.resize(1);
    pose.phases[0].time = 0;
    const std::string anchor = GR::EngineBoneName("SpineMid");
    const GR::Affine* gunAnchor = matrixOf(gun, anchor);
    const GR::Affine* sitAnchor = matrixOf(sit, anchor);
    if (!gunAnchor || !sitAnchor || !joint.count(anchor))
    {
        throw std::runtime_error("the M2 gunner or the sitting pose has no " + anchor);
    }
    drop = Sub(Apply(*sitAnchor, joint[anchor]), Apply(*gunAnchor, joint[anchor]));
    std::vector<bool> upper(pose.bones.size());
    for (size_t b = 0; b < pose.bones.size(); b++)
    {
        const std::string& name = pose.bones[b];
        upper[b] = name == GR::WeaponBone || name == GR::LauncherBone ||
                   (grName.count(name) && under(grName[name], GR::IsUpperBody));
        const GR::Affine* g = matrixOf(gun, name);
        const GR::Affine* s = matrixOf(sit, name);
        GR::Affine m = upper[b] || !s ? (g ? *g : GR::Affine{}) : *s;
        if (upper[b])
        {
            m.m[9] += drop.x;
            m.m[10] += drop.y;
            m.m[11] += drop.z;
        }
        pose.phases[0].matrices.push_back(m);
    }
    // the arms: shoulder (bicep), elbow (forearm), wrist (hand)
    auto bone = [&](const std::string& name) -> GR::Affine&
    {
        const size_t i = static_cast<size_t>(std::find(pose.bones.begin(), pose.bones.end(), name) - pose.bones.begin());
        return pose.phases[0].matrices.at(i);
    };
    reached = {0, 0, 0};
    for (const char* side : {"R", "L"})
    {
        const std::string bicep = GR::EngineBoneName(std::string(side) + "Bicep"),
                          forearm = GR::EngineBoneName(std::string(side) + "Forearm"),
                          hand = GR::EngineBoneName(std::string(side) + "Hand");
        if (!joint.count(bicep) || !joint.count(forearm) || !joint.count(hand))
        {
            continue;
        }
        const GR::Vec3 S = Apply(bone(bicep), joint[bicep]), E = Apply(bone(forearm), joint[forearm]),
                       W = Apply(bone(hand), joint[hand]);
        const bool right = std::string(side) == "R";
        if (wrists)
        {
            (*wrists)[right ? 0 : 1] = W; // (before the turn)
        }
        const GR::Vec3 target = Add(W, reachOf(right, W));
        const float a = Length(Sub(E, S)), b = Length(Sub(W, E));
        GR::Vec3 toTarget = Sub(target, S);
        float c = Length(toTarget);
        c = std::clamp(c, std::fabs(a - b) + 1e-3f, a + b - 1e-3f);
        const GR::Vec3 t = Unit(toTarget);
        // the elbow on the side it bends to now
        GR::Vec3 side2 = Sub(Sub(E, S), Scale(t, Dot(Sub(E, S), t)));
        if (Length(side2) < 1e-4f)
        {
            side2 = {0, -1, 0};
        }
        side2 = Unit(side2);
        const float cosA = std::clamp((a * a + c * c - b * b) / (2 * a * c), -1.0f, 1.0f);
        const GR::Vec3 E2 = Add(S, Add(Scale(t, a * cosA), Scale(side2, a * std::sqrt(1 - cosA * cosA))));
        const GR::Vec3 W2 = Add(S, Scale(t, c));
        const auto r1 = TurnBetween(Unit(Sub(E, S)), Unit(Sub(E2, S)));
        // the wrist where the first turn takes it, then the elbow's turn
        auto turned = [&](const GR::Vec3& p)
        {
            const GR::Vec3 q = Sub(p, S);
            return Add(S, GR::Vec3{r1[0] * q.x + r1[1] * q.y + r1[2] * q.z, r1[3] * q.x + r1[4] * q.y + r1[5] * q.z,
                                   r1[6] * q.x + r1[7] * q.y + r1[8] * q.z});
        };
        const auto r2 = TurnBetween(Unit(Sub(turned(W), E2)), Unit(Sub(W2, E2)));
        for (size_t i = 0; i < pose.bones.size(); i++)
        {
            const std::string& name = pose.bones[i];
            const bool belowBicep =
                grName.count(name) && under(grName[name], [&](const std::string& g) { return GR::EngineBoneName(g) == bicep; });
            const bool belowElbow = (grName.count(name) && under(grName[name], [&](const std::string& g)
                                                                 { return GR::EngineBoneName(g) == forearm; })) ||
                                    (std::string(side) == "R" && name == GR::WeaponBone);
            if (!belowBicep && !belowElbow)
            {
                continue;
            }
            GR::Affine& m = pose.phases[0].matrices[i];
            m = TurnAbout(m, r1, S);
            if (belowElbow)
            {
                m = TurnAbout(m, r2, E2);
            }
        }
        reached = Add(reached, Scale(Sub(Apply(bone(hand), joint[hand]), W), 0.5f));
    }
    return pose;
}

// What the build knows of the medium mount: the stock model, the user's, and
// how they fit (engine space, the stock model's file).
struct M2MediumPlan
{
    std::vector<MLODW::WriterLod> stock;
    M2Dump mine;
    GR::Vec3 gunShift;  // the gun, from the stock's place to the user's (its grips' texture)
    GR::Vec3 seatShift; // the gunner, from the stock's seat to the seated one's
    fs::path work;
    // a gun turning on its tripod's head, not on a cradle (the NSV): the axes there
    bool hasPivot = false;
    GR::Vec3 pivot;
    bool noFlash = false; // no muzzle flash (the TOW: the stock M2's would show all the time)
    // a bore not level at rest (a mortar's tube, its Mortar_Muzzle empty's axis)
    std::optional<GR::Vec3> boreDir;
};
std::optional<M2MediumPlan> GM2Medium;

constexpr const char* M2MediumGunnerState = "GR_M2MediumGunner";
constexpr const char* M2MediumGunnerRtm = "v_m2medium.rtm";

// The user's medium-mount M2, if the mod has it, read against the stock model.
std::optional<M2MediumPlan> ReadM2Medium(const fs::path& cwaDir, const fs::path& work)
{
    fs::path blend;
    for (const char* name : {"m2_medium.blend", "m2_low_mount.blend"})
    {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(GModelFolder, ec))
        {
            if (Lower(entry.path().filename().string()) == name)
            {
                blend = entry.path();
            }
        }
        if (!blend.empty())
        {
            break;
        }
    }
    if (blend.empty() || FindBlender().empty())
    {
        return std::nullopt;
    }
    M2MediumPlan plan;
    plan.work = work;
    plan.stock = ReadStockModel(cwaDir, work / "stock", "m2_mg");
    if (plan.stock.size() < 5)
    {
        std::cerr << "  warning: no stock m2_mg.p3d, the medium-mount M2 is left out" << std::endl;
        return std::nullopt;
    }
    // the stock gunner's view LOD, which the user edited
    const MLODW::WriterLod* view = nullptr;
    for (const auto& lod : plan.stock)
    {
        if (std::fabs(lod.resolution - 1000) < 1)
        {
            view = &lod;
        }
    }
    if (!view)
    {
        return std::nullopt;
    }
    // the importer's centring of the gunner's view LOD: the box of its faces
    // but the proxies' (here: its textured faces, as the converted ODOL keeps
    // its proxies' triangles untextured)
    GR::Vec3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (size_t f = 0; f < view->faces.size(); f++)
    {
        if (view->faces[f].texture.empty())
        {
            continue;
        }
        for (const auto& v : view->faces[f].vertices)
        {
            const auto& p = view->points[v.point];
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
    }
    const GR::Vec3 offset = Scale(Add(lo, hi), 0.5f);
    plan.mine = ReadM2Dump(blend, "gun", work, offset);
    if (!plan.mine.levels.count(0) || plan.mine.levels[0].tris.empty())
    {
        std::cerr << "  warning: " << blend.string() << " has no gunner's view LOD (ViewGunner), left out" << std::endl;
        return std::nullopt;
    }
    // the gun's move: its grips' faces (m2mg_rukojet), stock and the user's
    auto gripsOf = [](const std::vector<GR::Vec3>& corners)
    {
        GR::Vec3 sum{0, 0, 0};
        for (const auto& p : corners)
        {
            sum = Add(sum, p);
        }
        return corners.empty() ? sum : Scale(sum, 1.0f / corners.size());
    };
    std::vector<GR::Vec3> stockGrips, myGrips;
    for (const auto& face : view->faces)
    {
        if (Lower(fs::path(face.texture).stem().string()) == "m2mg_rukojet")
        {
            for (const auto& v : face.vertices)
            {
                stockGrips.push_back({view->points[v.point].x, view->points[v.point].y, view->points[v.point].z});
            }
        }
    }
    const M2Mesh& l0 = plan.mine.levels[0];
    for (const auto& t : l0.tris)
    {
        const auto tex = plan.mine.textures.find(t.texture);
        if (tex != plan.mine.textures.end() && Lower(fs::path(tex->second.first).stem().string()) == "m2mg_rukojet")
        {
            for (int c = 0; c < 3; c++)
            {
                myGrips.push_back(l0.points[t.vertex[c]]);
            }
        }
    }
    if (stockGrips.empty() || myGrips.empty())
    {
        std::cerr << "  warning: no grips (m2mg_rukojet) in " << blend.string() << ", the gun taken as not moved"
                  << std::endl;
    }
    else
    {
        plan.gunShift = Sub(gripsOf(myGrips), gripsOf(stockGrips));
    }
    std::cout << "  M2 (medium mount): " << blend.filename().string() << ", the gun moved " << plan.gunShift.x << " "
              << plan.gunShift.y << " " << plan.gunShift.z << " m" << std::endl;
    return plan;
}

// The point of `lod`'s first selection named `name` (null: none).
MLODW::WriterLod::Point* SelectedPoint(MLODW::WriterLod& lod, const std::string& name, size_t which = 0)
{
    for (const auto& sel : lod.selections)
    {
        if (Lower(sel.name) != name)
        {
            continue;
        }
        for (size_t p = 0; p < sel.pointWeights.size(); p++)
        {
            if (sel.pointWeights[p] > 0 && which-- == 0)
            {
                return &lod.points[p];
            }
        }
    }
    return nullptr;
}

// Adds `mesh` to `lod` (its groups as named selections, `textureOf` its
// textures' paths in the game, "" for none), moved by `shift`.
void AddMesh(MLODW::WriterLod& lod, const M2Mesh& mesh, const std::function<std::string(int)>& textureOf,
             const GR::Vec3& shift = {})
{
    const int base = static_cast<int>(lod.points.size());
    const size_t firstFace = lod.faces.size();
    for (const auto& p : mesh.points)
    {
        lod.points.push_back({p.x + shift.x, p.y + shift.y, p.z + shift.z, 0});
    }
    for (const auto& t : mesh.tris)
    {
        MLODW::WriterFace face;
        face.texture = textureOf(t.texture);
        for (int c = 0; c < 3; c++)
        {
            MLODW::WriterVertex v;
            v.point = base + t.vertex[c];
            v.u = t.u[c];
            v.v = t.v[c];
            v.normal = static_cast<int>(lod.normals.size());
            const GR::Vec3 n = Unit(t.normal[c]);
            lod.normals.push_back({n.x, n.y, n.z});
            face.vertices.push_back(v);
        }
        lod.faces.push_back(face);
    }
    for (auto& sel : lod.selections)
    {
        sel.pointWeights.resize(lod.points.size(), 0.0f);
        sel.faces.resize(lod.faces.size(), false);
    }
    std::set<std::string> names;
    for (const auto& g : mesh.groups)
    {
        for (const auto& [n, w] : g)
        {
            names.insert(n);
        }
    }
    for (const std::string& name : names)
    {
        MLODW::WriterSelection* sel = nullptr;
        for (auto& s : lod.selections)
        {
            if (s.name == name)
            {
                sel = &s;
            }
        }
        if (!sel)
        {
            lod.selections.push_back({name, std::vector<float>(lod.points.size(), 0.0f),
                                      std::vector<bool>(lod.faces.size(), false)});
            sel = &lod.selections.back();
        }
        for (size_t p = 0; p < mesh.groups.size(); p++)
        {
            if (auto it = mesh.groups[p].find(name); it != mesh.groups[p].end() && it->second > 0)
            {
                sel->pointWeights[base + p] = std::min(1.0f, it->second);
            }
        }
        for (size_t f = firstFace; f < lod.faces.size(); f++)
        {
            bool all = true;
            for (const auto& v : lod.faces[f].vertices)
            {
                all = all && sel->pointWeights[v.point] > 0;
            }
            sel->faces[f] = all;
        }
    }
}

// Copies the faces of `from` in its selection `selection` (with their points and
// those points' other selections) into `to`, moved by `shift`.
void CopySelected(MLODW::WriterLod& to, const MLODW::WriterLod& from, const std::string& selection,
                  const GR::Vec3& shift)
{
    const MLODW::WriterSelection* sel = nullptr;
    for (const auto& s : from.selections)
    {
        if (Lower(s.name) == selection)
        {
            sel = &s;
        }
    }
    if (!sel)
    {
        return;
    }
    std::map<int, int> pointMap;
    std::vector<size_t> faces;
    for (size_t f = 0; f < from.faces.size(); f++)
    {
        // (in the selection by its flag, or by all its points)
        bool all = !from.faces[f].vertices.empty();
        for (const auto& v : from.faces[f].vertices)
        {
            all = all && static_cast<size_t>(v.point) < sel->pointWeights.size() && sel->pointWeights[v.point] > 0;
        }
        if (all || (f < sel->faces.size() && sel->faces[f]))
        {
            faces.push_back(f);
        }
    }
    for (size_t p = 0; p < sel->pointWeights.size(); p++)
    {
        if (sel->pointWeights[p] > 0)
        {
            pointMap[static_cast<int>(p)] = -1;
        }
    }
    for (auto& [src, dst] : pointMap)
    {
        dst = static_cast<int>(to.points.size());
        auto p = from.points[src];
        p.x += shift.x;
        p.y += shift.y;
        p.z += shift.z;
        to.points.push_back(p);
    }
    const size_t firstFace = to.faces.size();
    for (size_t f : faces)
    {
        MLODW::WriterFace face = from.faces[f];
        for (auto& v : face.vertices)
        {
            const auto n = from.normals.at(v.normal);
            v.normal = static_cast<int>(to.normals.size());
            to.normals.push_back(n);
            v.point = pointMap.count(v.point) ? pointMap[v.point] : 0;
        }
        to.faces.push_back(face);
    }
    for (auto& s : to.selections)
    {
        s.pointWeights.resize(to.points.size(), 0.0f);
        s.faces.resize(to.faces.size(), false);
    }
    for (const auto& s : from.selections)
    {
        MLODW::WriterSelection* mine = nullptr;
        bool any = false;
        for (const auto& [src, dst] : pointMap)
        {
            any = any || (static_cast<size_t>(src) < s.pointWeights.size() && s.pointWeights[src] > 0);
        }
        if (!any)
        {
            continue;
        }
        for (auto& t : to.selections)
        {
            if (Lower(t.name) == Lower(s.name))
            {
                mine = &t;
            }
        }
        if (!mine)
        {
            to.selections.push_back(
                {s.name, std::vector<float>(to.points.size(), 0.0f), std::vector<bool>(to.faces.size(), false)});
            mine = &to.selections.back();
        }
        for (const auto& [src, dst] : pointMap)
        {
            if (static_cast<size_t>(src) < s.pointWeights.size())
            {
                mine->pointWeights[dst] = std::max(mine->pointWeights[dst], s.pointWeights[src]);
            }
        }
        for (size_t i = 0; i < faces.size(); i++)
        {
            if (faces[i] < s.faces.size() && s.faces[faces[i]])
            {
                mine->faces[firstFace + i] = true;
            }
        }
    }
}

// Writes the medium-mount M2 (\gr\w\m2_medium.p3d) from GM2Medium; returns its
// config (CfgVehicles classes, after M2StaticMG's chain).
std::string M2MediumConfig(bool built, const std::string& optics = "")
{
    std::ostringstream cfg;
    cfg << "\tclass LandVehicle: Land\n\t{\n\t};\n\tclass Tank: LandVehicle\n\t{\n\t};\n\tclass APC: Tank\n\t{\n\t};\n"
        << "\tclass M113: APC\n\t{\n\t};\n\tclass M2StaticMG: M113\n\t{\n\t};\n"
        << "\tclass GR_M2Medium: M2StaticMG\n\t{\n"
        // 100-round boxes (a mission's gun has five; the team's, theirs: CrewServed)
        << "\t\tweapons[]={\"GR_M2HB\"};\n\t\tmagazines[]={\"GR_M2HB\",\"GR_M2HB\",\"GR_M2HB\",\"GR_M2HB\","
           "\"GR_M2HB\"};\n";
    // (without the user's model the class is the stock M2, its gunner standing)
    if (built)
    {
        cfg << "\t\tscope=2;\n\t\tmodel=\"\\gr\\w\\m2_medium\";\n\t\tdisplayName=\"M2 (medium mount)\";\n"
            << "\t\tgunnerAction=\"ManActGRM2MediumGunner\";\n\t\tgunnerInAction=\"ManActGRM2MediumGunner\";\n"
            // the barrel (and its extension) recoils about an inch a shot, at
            // its rate of fire
            << "\t\tbarrelRecoilSelection=\"recoil\";\n\t\tbarrelRecoil=0.025;\n\t\tbarrelRecoilTime=0.1;\n";
        if (!optics.empty())
        {
            // the gunner's aim through the iron sights (the leaf, the front post)
            cfg << "\t\tgunnerOpticsModel=\"" << optics << "\";\n";
            // (as a weapon's iron sights: full width, not the tank's red vignette)
            cfg << "\t\tgunnerOpticsWide=1;\n\t\tgunnerOpticsColor[]={1,1,1,1};\n";
        }
    }
    cfg << "\t};\n";
    return cfg.str();
}

// Writes a static gun's model (\gr\w\<file>.p3d) from `plan`: the user's mesh in
// every visual LOD and the gunner's view, hulls for geometry and fire geometry,
// the stock M2's memory points, muzzle flash and gunner proxy moved to it.
void WriteGunModel(const M2MediumPlan& plan, const fs::path& staging, const std::string& file,
                   const std::string& label)
{
    fs::create_directories(staging / "w");
    // textures: the stock model's by name; the user's own pictures converted
    std::map<std::string, std::string> stockTexture;
    for (const auto& lod : plan.stock)
    {
        for (const auto& face : lod.faces)
        {
            if (!face.texture.empty())
            {
                stockTexture[Lower(fs::path(face.texture).stem().string())] = face.texture;
            }
        }
    }
    std::map<int, std::string> textureCache;
    auto textureOf = [&](int n) -> std::string
    {
        if (auto c = textureCache.find(n); c != textureCache.end())
        {
            return c->second;
        }
        std::string result;
        const auto it = plan.mine.textures.find(n);
        if (it != plan.mine.textures.end())
        {
            const std::string stem = Lower(fs::path(it->second.first).stem().string());
            const std::string image = Lower(it->second.first);
            if (auto s = stockTexture.find(stem); s != stockTexture.end())
            {
                result = s->second;
            }
            else if (image.size() > 4 && (image.compare(image.size() - 4, 4, ".pac") == 0 ||
                                          image.compare(image.size() - 4, 4, ".paa") == 0))
            {
                result = "data\\" + image; // another stock model's (the PK's ammunition box)
            }
            else
            {
                // the user's picture: next to the .blend, or where the .blend points
                fs::path png = it->second.second;
                if (png.empty() || !fs::exists(png))
                {
                    png = GModelFolder / fs::path(it->second.first).filename();
                }
                if (fs::exists(png))
                {
                    std::string name = "m2m_" + stem;
                    name.erase(std::remove_if(name.begin(), name.end(), [](char ch)
                                              { return !std::isalnum(static_cast<unsigned char>(ch)) && ch != '_'; }),
                               name.end());
                    name = name.substr(0, 31 - std::string("gr\\w\\.paa").size());
                    const Poseidon::Image img = Poseidon::Image::FromFile(png.string()).ToRGBA();
                    if (Poseidon::PAAEncoder::WritePAA((staging / "w" / (name + ".paa")).string(), img,
                                                       Poseidon::PixelFormat::DXT1))
                    {
                        result = "gr\\w\\" + name + ".paa";
                    }
                }
                if (result.empty())
                {
                    std::cerr << "  warning: " << label << " texture " << it->second.first << " not found, left untextured"
                              << std::endl;
                }
            }
        }
        textureCache[n] = result;
        return result;
    };
    float stockMass = 0;
    for (const auto& lod : plan.stock)
    {
        for (float m : lod.mass)
        {
            stockMass += m;
        }
    }
    if (stockMass <= 0)
    {
        stockMass = 300;
    }
    std::vector<MLODW::WriterLod> lods;
    int visual = 0;
    for (const auto& stock : plan.stock)
    {
        MLODW::WriterLod lod;
        lod.resolution = stock.resolution;
        lod.properties = stock.properties;
        const bool isVisual = stock.resolution < 900;
        const bool isView = std::fabs(stock.resolution - 1000) < 1;
        const bool isGeometry = std::fabs(stock.resolution - MLODW::LodGeometry) < 1e10f;
        const bool isFire = std::fabs(stock.resolution - MLODW::LodFireGeometry) < 1e13f;
        const bool isMemory = std::fabs(stock.resolution - MLODW::LodMemory) < 1e12f;
        if (isVisual || isView)
        {
            int level = isView ? 0 : std::min(visual++, 3);
            while (level > 0 && !plan.mine.levels.count(level))
            {
                level--;
            }
            AddMesh(lod, plan.mine.levels.at(level), textureOf);
            if (!plan.noFlash)
            {
                CopySelected(lod, stock, "zasleh", plan.gunShift);
            }
            CopySelected(lod, stock, "proxy:m2gunner.01", plan.seatShift);
        }
        else if (isGeometry || isFire)
        {
            int component = 1;
            size_t hullPoints = 0;
            for (const auto& [name, hull] : plan.mine.hulls)
            {
                hullPoints += hull.points.size();
            }
            for (const char* part : {"tripod", "cradle", "gun"})
            {
                auto it = plan.mine.hulls.find(part);
                if (it == plan.mine.hulls.end())
                {
                    continue;
                }
                M2Mesh hull = it->second;
                char componentName[16];
                std::snprintf(componentName, sizeof(componentName), "Component%02d", component++);
                for (auto& g : hull.groups)
                {
                    g[componentName] = 1;
                    if (std::string(part) != "tripod")
                    {
                        g["otocvez"] = 1;
                    }
                    if (std::string(part) == "gun")
                    {
                        g["otochlaven"] = 1;
                    }
                }
                AddMesh(lod, hull, [](int) { return std::string(); });
                if (isGeometry)
                {
                    lod.mass.resize(lod.points.size(), stockMass / std::max<size_t>(1, hullPoints));
                }
            }
            CopySelected(lod, stock, "proxy:m2gunner.01", plan.seatShift);
            if (isGeometry)
            {
                lod.mass.resize(lod.points.size(), 0.0f);
            }
        }
        else
        {
            lod = stock;
            if (isMemory)
            {
                auto inSel = [&](size_t p, const char* name)
                {
                    for (const auto& sel : lod.selections)
                    {
                        if (Lower(sel.name) == name && p < sel.pointWeights.size() && sel.pointWeights[p] > 0)
                        {
                            return true;
                        }
                    }
                    return false;
                };
                // the turret's axis through the cradle
                GR::Vec3 cradle{0, 0, 0};
                if (auto it = plan.mine.hulls.find("cradle"); it != plan.mine.hulls.end() && !it->second.points.empty())
                {
                    for (const auto& p : it->second.points)
                    {
                        cradle = Add(cradle, Scale(p, 1.0f / it->second.points.size()));
                    }
                }
                const MLODW::WriterLod::Point stockStart =
                    SelectedPoint(lod, "nabojnicestart") ? *SelectedPoint(lod, "nabojnicestart") : MLODW::WriterLod::Point{};
                const MLODW::WriterLod::Point stockEnd =
                    SelectedPoint(lod, "nabojniceend") ? *SelectedPoint(lod, "nabojniceend") : MLODW::WriterLod::Point{};
                for (size_t p = 0; p < lod.points.size(); p++)
                {
                    auto& pt = lod.points[p];
                    if (inSel(p, "osaveze"))
                    {
                        if (plan.hasPivot)
                        {
                            pt.x = plan.pivot.x;
                            pt.z = plan.pivot.z;
                        }
                        else if (plan.mine.hulls.count("cradle"))
                        {
                            pt.x = cradle.x;
                            pt.z = cradle.z;
                        }
                    }
                    else if (plan.hasPivot && inSel(p, "osahlavne"))
                    {
                        // the gun elevates on the tripod's head
                        pt.y = plan.pivot.y;
                        pt.z = plan.pivot.z;
                    }
                    else if (inSel(p, "otocvez") || inSel(p, "otochlaven"))
                    {
                        pt.x += plan.gunShift.x;
                        pt.y += plan.gunShift.y;
                        pt.z += plan.gunShift.z;
                    }
                    else if (inSel(p, "pos driver"))
                    {
                        pt.x += plan.seatShift.x;
                        pt.z += plan.seatShift.z;
                    }
                }
                // a gun modelled on its own: its breech point just behind the muzzle
                // (shells leave from between the two, which must be outside the
                // gun's own hull: the stock M2's breech is a metre back)
                if (plan.hasPivot)
                {
                    auto* muzzle = SelectedPoint(lod, "usti hlavne");
                    auto* breech = SelectedPoint(lod, "konec hlavne");
                    if (muzzle && breech)
                    {
                        // level: the stock line tilts, and a bore 11 degrees down at
                        // rest put the AGS's first grenade into the ground 3 m out
                        // (a mortar's along its tube: its rest the tube's own elevation)
                        const GR::Vec3 back =
                            plan.boreDir ? Scale(*plan.boreDir, -1.0f)
                                         : Unit(GR::Vec3{breech->x - muzzle->x, 0.0f, breech->z - muzzle->z});
                        breech->x = muzzle->x + back.x * 0.3f;
                        breech->y = muzzle->y + back.y * 0.3f;
                        breech->z = muzzle->z + back.z * 0.3f;
                    }
                }
                if (auto port = plan.mine.empties.find("ejectionport"); port != plan.mine.empties.end())
                {
                    if (auto* start = SelectedPoint(lod, "nabojnicestart"))
                    {
                        start->x = port->second.first.x;
                        start->y = port->second.first.y;
                        start->z = port->second.first.z;
                    }
                    if (auto* end = SelectedPoint(lod, "nabojniceend"))
                    {
                        end->x = port->second.first.x + (stockEnd.x - stockStart.x);
                        end->y = port->second.first.y + (stockEnd.y - stockStart.y);
                        end->z = port->second.first.z + (stockEnd.z - stockStart.z);
                    }
                }
                // (the TOW: its sight's eye, turning and elevating with the launcher)
                auto eye = plan.mine.empties.find("tow_daysight_view");
                eye = eye != plan.mine.empties.end() ? eye : plan.mine.empties.find("sight_view");
                if (eye != plan.mine.empties.end())
                {
                    lod.points.push_back({eye->second.first.x, eye->second.first.y, eye->second.first.z, 0});
                    lod.normals.push_back({0, 1, 0});
                    for (const char* name : {"gunnerview", "otocvez", "otochlaven"})
                    {
                        bool found = false;
                        for (auto& sel : lod.selections)
                        {
                            found = found || Lower(sel.name) == name;
                        }
                        if (!found)
                        {
                            MLODW::WriterSelection sel;
                            sel.name = name;
                            lod.selections.push_back(sel);
                        }
                    }
                    for (auto& sel : lod.selections)
                    {
                        sel.pointWeights.resize(lod.points.size(), 0.0f);
                        sel.faces.resize(lod.faces.size(), false);
                        const std::string n = Lower(sel.name);
                        // (its eye the sight's alone: the stock M2's, moved with the gun to
                        // its muzzle, no longer the gunner's view)
                        if (n == "gunnerview")
                        {
                            std::fill(sel.pointWeights.begin(), sel.pointWeights.end(), 0.0f);
                        }
                        if (n == "gunnerview" || n == "otocvez" || n == "otochlaven")
                        {
                            sel.pointWeights.back() = 1.0f;
                        }
                    }
                }
            }
        }
        lods.push_back(std::move(lod));
    }
    const auto bytes = MLODW::WriteMlod(lods);
    std::ofstream(staging / "w" / (file + ".p3d"), std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::cout << "  " << label << ": \\gr\\w\\" << file << ".p3d, " << lods.size() << " LODs ("
              << plan.mine.levels.at(0).tris.size() << " triangles), the gunner seated "
              << plan.seatShift.x << " " << plan.seatShift.y << " " << plan.seatShift.z << " m from the stock seat"
              << std::endl;
}

std::string BuildM2Medium(const fs::path& staging)
{
    if (!GM2Medium)
    {
        return M2MediumConfig(false);
    }
    WriteGunModel(*GM2Medium, staging, "m2_medium", "M2 (medium mount)");
    // its iron sights: the user's picture (<mod>\sights\m2hb_sight.png), else a drawn one
    const std::string optics = WriteSight(staging, GR::SightKind::M60, UnmagnifiedSightZoom, "m2hb_sight");
    return M2MediumConfig(true, optics);
}

// The East's static machine gun (GR_NSV, the campaign's in place of the stock
// M2): the user's NSV on its tripod (<mod>\models\nsv_mg.blend, modelled on its
// own, the muzzle +Y, the empties Grip and Stock), the tripod stretched NsvLift
// higher (a seated gunner's reach: the low 6T7 is fired lying down), the gun
// turning and elevating on the tripod's head; the stock M2's memory points and
// muzzle flash moved with it (its muzzle on the NSV's), its gunner seated behind
// it as the M2's, his right hand on the grip, his left on the stock.
// The AGS-17 (GR_AGS17), the Russians' grenade launcher, the same way: the
// user's export of Ghost Recon's (<mod>\models\ags-17.blend, the muzzle +X,
// the belt box on its right), lifted AgsLift, the gunner's hands on its
// horizontal handles at the back (GripRight and GripLeft empties, else the
// back of the gun's sides).
constexpr float NsvLift = 0.30f;
constexpr float AgsLift = 0.15f;
std::optional<M2MediumPlan> GNsv, GAgs, GTow, GM252, GPodnos;
constexpr const char* NsvGunnerState = "GR_NSVGunner";
constexpr const char* NsvGunnerRtm = "v_nsv.rtm";
constexpr const char* AgsGunnerState = "GR_AGSGunner";
constexpr const char* AgsGunnerRtm = "v_ags.rtm";
// The M220 TOW on a tripod (GR_TOW, Delta's anti-tank gun): the user's
// <mod>\models\tow.blend (a stand-in to be finished: the launch tube on the
// NSV's tripod, the muzzle +Y, its sight's handles GripLeft and GripRight).
constexpr const char* TowGunnerState = "GR_TOWGunner";
constexpr const char* TowGunnerRtm = "v_tow.rtm";
// The mortars (GR_M252, the West's 81 mm; GR_Podnos, the East's 2B14 82 mm):
// the user's models (<mod>\models\M252_Mortar.blend, Podnos_Mortar.blend: the
// tube leaning forward, +X, out of its base plate, the bipod under it, the
// rounds standing beside) made ready by PrepareMortar; the gunner kneeling at
// the sight on its left, his hands on the bipod's cranks.
constexpr const char* M252GunnerState = "GR_M252Gunner";
constexpr const char* M252GunnerRtm = "v_m252.rtm";
constexpr const char* PodnosGunnerState = "GR_PodnosGunner";
constexpr const char* PodnosGunnerRtm = "v_podnos.rtm";
std::string GM252Blend, GPodnosBlend;

// A mortar's model made ready (Blender; `kind` "m252" or "podnos"): its tube
// `length` m long (the whole scaled so), the base plate on the ground with the
// tube's foot over the origin; the base plate fixed (BasePlate_Tripod), the
// bipod turning only (Bipod_Traverse), the tube and sight elevating; each round
// a selection of its own (drop_he, drop_smk, drop_ill, drop_ir) stood tail
// first in the muzzle, along the bore, a third of it in; the ammunition case
// left out; the empties Pivot (the tube's foot), Sight_View and SightOcular
// (the sight's eyepiece), GripLeft and GripRight (the bipod's cranks). The
// Podnos all in its own texture.
const char* MortarPrepScript = R"PY(
import bpy, mathutils, sys
args = sys.argv[sys.argv.index("--") + 1:]
out, kind, length = args[0], args[1], float(args[2])
scene = bpy.context.scene
objs = list(scene.objects)
def low(ob):
    return ob.name.lower()
mu = bpy.data.objects["Mortar_Muzzle"]
o = mu.matrix_world.translation.copy()
d = (mu.matrix_world.to_3x3() @ mathutils.Vector((0, 0, 1))).normalized()
meshes = [ob for ob in objs if ob.type == 'MESH']
def pts(ob):
    return [ob.matrix_world @ v.co for v in ob.data.vertices]
tube = next(ob for ob in meshes if low(ob).endswith("tube"))
mount = next(ob for ob in meshes if low(ob).endswith("_mount"))
base = next(ob for ob in meshes if low(ob) in ("baseplate", "cube"))
sight = next(ob for ob in meshes if low(ob) == "sight")
tmin = min((p - o).dot(d) for p in pts(tube))
socket = o + d * tmin
s = length / -tmin
ground = min(p.z for p in pts(base))
M = mathutils.Matrix.Scale(s, 4) @ mathutils.Matrix.Translation((-socket.x, -socket.y, -ground))
for ob in objs:
    if ob.type == 'MESH':
        if low(ob) == "ammocase":
            bpy.data.objects.remove(ob, do_unlink=True)
            continue
        me = ob.data.copy()
        me.transform(M @ ob.matrix_world)
        ob.data = me
        ob.matrix_world = mathutils.Matrix.Identity(4)
    elif ob != mu:
        bpy.data.objects.remove(ob, do_unlink=True)
mu.matrix_world = M @ mu.matrix_world
o2 = M @ o
names = {"he_m821a2": "drop_he", "smk_m819": "drop_smk", "ill_vl_m853a1": "drop_ill", "ill_ir_m816": "drop_ir",
         "he_round": "drop_he", "smk_round": "drop_smk", "ill_vl_round": "drop_ill"}
R = mathutils.Vector((0, 0, 1)).rotation_difference(d).to_matrix().to_4x4()
for ob in list(scene.objects):
    if ob.type != 'MESH' or low(ob) not in names:
        continue
    p = pts(ob)
    cx = sum(q.x for q in p) / len(p)
    cy = sum(q.y for q in p) / len(p)
    z0, z1 = min(q.z for q in p), max(q.z for q in p)
    L = z1 - z0
    ob.data.transform(mathutils.Matrix.Translation(o2 - d * (L / 3)) @ R @ mathutils.Matrix.Translation((-cx, -cy, -z0)))
    ob.name = names[low(ob)]
if kind == "podnos" and "Podnos" in bpy.data.materials:
    for ob in scene.objects:
        if ob.type == 'MESH':
            for slot in ob.material_slots:
                if slot.material and slot.material.name == "M252":
                    slot.material = bpy.data.materials["Podnos"]
base.name = "BasePlate_Tripod"
mount.name = "Bipod_Traverse"
def empty(name, at):
    e = bpy.data.objects.new(name, None)
    scene.collection.objects.link(e)
    e.matrix_world = mathutils.Matrix.Translation(at)
pv = M @ socket
empty("Pivot", pv)
sp = pts(sight)
# (the eye a little left of the sight, clear of the tube; the gunner's body
# kneeling further left, beside the bipod)
eye = mathutils.Vector((min(q.x for q in sp) - 0.05, max(q.y for q in sp) + 0.06, max(q.z for q in sp) - 0.03))
empty("Sight_View", eye)
mp0 = pts(mount)
yoke0 = max(q.z for q in mp0)
yx = sum(q.x for q in mp0 if q.z > yoke0 - 0.08) / max(1, len([q for q in mp0 if q.z > yoke0 - 0.08]))
empty("SightOcular", mathutils.Vector((yx - 0.05, eye.y + 0.25, eye.z)))
mp = pts(mount)
top = max(q.z for q in mp)
yoke = [q for q in mp if q.z > top - 0.08]
yc = mathutils.Vector((sum(q.x for q in yoke) / len(yoke), sum(q.y for q in yoke) / len(yoke), top))
empty("GripLeft", yc + mathutils.Vector((0.0, 0.14, -0.05)))
empty("GripRight", yc + mathutils.Vector((-0.15, 0.02, -0.12)))
print("MORTAR", kind, "scale", s, "pivot", tuple(pv), "muzzle", tuple(o2), "bore", tuple(d))
bpy.ops.wm.save_as_mainfile(filepath=out)
)PY";

std::string PrepareMortar(const char* source, const char* kind, float length, const fs::path& work)
{
    fs::path blend;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(GModelFolder, ec))
    {
        if (Lower(entry.path().filename().string()) == source)
        {
            blend = entry.path();
        }
    }
    if (blend.empty() || FindBlender().empty())
    {
        return "";
    }
    const fs::path out = work / (std::string(kind) + "_mortar.blend");
    fs::remove(out);
    try
    {
        RunBlender(blend, MortarPrepScript, std::string(kind) + "_prep.py", {out.string(), kind, std::to_string(length)},
                   work);
    }
    catch (const std::exception& e)
    {
        std::cerr << "  warning: " << e.what() << std::endl;
        return "";
    }
    return fs::exists(out) ? out.string() : "";
}

// A static gun modelled on its own (`file` in <mod>\models; see "static" in
// M2DumpScript), read against the stock M2 (its memory points, muzzle flash and
// gunner proxy moved to it).
std::optional<M2MediumPlan> ReadStaticGun(const fs::path& cwaDir, const fs::path& work, const char* file,
                                          float lift, const char* axis, const char* label)
{
    fs::path blend;
    std::error_code ec;
    // (a model prepared for it: by its own path, PrepareMortar's)
    if (fs::path(file).is_absolute())
    {
        blend = fs::exists(fs::path(file)) ? fs::path(file) : fs::path();
    }
    for (const auto& entry : fs::directory_iterator(GModelFolder, ec))
    {
        if (blend.empty() && Lower(entry.path().filename().string()) == file)
        {
            blend = entry.path();
        }
    }
    if (blend.empty() || FindBlender().empty())
    {
        return std::nullopt;
    }
    M2MediumPlan plan;
    plan.work = work;
    plan.stock = ReadStockModel(cwaDir, work / "stock", "m2_mg");
    MLODW::WriterLod* memory = nullptr;
    for (auto& lod : plan.stock)
    {
        if (std::fabs(lod.resolution - MLODW::LodMemory) < 1e12f)
        {
            memory = &lod;
        }
    }
    const MLODW::WriterLod::Point* stockMuzzle = memory ? SelectedPoint(*memory, "usti hlavne") : nullptr;
    if (!stockMuzzle)
    {
        std::cerr << "  warning: no stock m2_mg.p3d, the " << label << " is left out" << std::endl;
        return std::nullopt;
    }
    plan.mine = ReadM2Dump(blend, "static", work, {0, 0, 0}, lift, axis);
    // (parts shown and hidden on their own, the TOW's clamp, open and closed, and
    // its loaded missile: each its own copy of its texture, as the engine hides a
    // selection by its faces' sections, one a texture)
    for (const char* part : {"lock_open", "lock_closed", "load_round", "fired_round", "drop_he", "drop_smk",
                             "drop_ill", "drop_ir"})
    {
        std::map<int, int> copyOf;
        for (auto& [level, mesh] : plan.mine.levels)
        {
            for (auto& t : mesh.tris)
            {
                if (!mesh.groups[t.vertex[0]].count(part) || !plan.mine.textures.count(t.texture))
                {
                    continue;
                }
                auto it = copyOf.find(t.texture);
                if (it == copyOf.end())
                {
                    const int index = plan.mine.textures.rbegin()->first + 1;
                    auto source = plan.mine.textures.at(t.texture);
                    // (named for the part: WriteGunModel's "m2m_<name>", a file of its own;
                    // its picture still the original's, found where that one is)
                    if (fs::path(source.second).empty() || !fs::exists(fs::path(source.second)))
                    {
                        source.second = (GModelFolder / fs::path(source.first).filename()).string();
                    }
                    source.first = fs::path(source.first).stem().string() + "_" + part + fs::path(source.first).extension().string();
                    plan.mine.textures[index] = source;
                    it = copyOf.emplace(t.texture, index).first;
                }
                t.texture = it->second;
            }
        }
    }
    // (the stock PK ammunition box it borrows carries the PK's muzzle flash: off)
    for (auto& [level, mesh] : plan.mine.levels)
    {
        mesh.tris.erase(std::remove_if(mesh.tris.begin(), mesh.tris.end(),
                                       [&](const M2Mesh::Tri& t)
                                       {
                                           const auto tex = plan.mine.textures.find(t.texture);
                                           return tex != plan.mine.textures.end() &&
                                                  Lower(tex->second.first).rfind("zasleh", 0) == 0;
                                       }),
                        mesh.tris.end());
    }
    if (!plan.mine.levels.count(0) || plan.mine.levels[0].tris.empty() || !plan.mine.hulls.count("tripod"))
    {
        std::cerr << "  warning: " << blend.string() << " has no gun or no tripod, the " << label << " is left out" << std::endl;
        return std::nullopt;
    }
    // the muzzle: the gun's foremost points (-Z), the middle of them
    const M2Mesh& l0 = plan.mine.levels[0];
    float front = FLT_MAX;
    for (size_t p = 0; p < l0.points.size(); p++)
    {
        if (l0.groups[p].count("otochlaven"))
        {
            front = std::min(front, l0.points[p].z);
        }
    }
    GR::Vec3 muzzle{0, 0, 0};
    int n = 0;
    for (size_t p = 0; p < l0.points.size(); p++)
    {
        if (l0.groups[p].count("otochlaven") && l0.points[p].z < front + 0.02f)
        {
            muzzle = Add(muzzle, l0.points[p]);
            n++;
        }
    }
    muzzle = Scale(muzzle, 1.0f / std::max(n, 1));
    // (a mortar: its muzzle and its bore by the Mortar_Muzzle empty)
    if (const auto mz = plan.mine.empties.find("mortar_muzzle"); mz != plan.mine.empties.end())
    {
        muzzle = mz->second.first;
        plan.boreDir = Unit(mz->second.second);
    }
    plan.gunShift = Sub(muzzle, GR::Vec3{stockMuzzle->x, stockMuzzle->y, stockMuzzle->z});
    // the tripod's head: the middle of its top
    const M2Mesh& tripod = plan.mine.hulls.at("tripod");
    float top = -FLT_MAX;
    for (const auto& p : tripod.points)
    {
        top = std::max(top, p.y);
    }
    GR::Vec3 head{0, 0, 0};
    n = 0;
    for (const auto& p : tripod.points)
    {
        if (p.y > top - 0.05f)
        {
            head = Add(head, p);
            n++;
        }
    }
    plan.pivot = Scale(head, 1.0f / std::max(n, 1));
    plan.pivot.y = top;
    plan.hasPivot = true;
    // (a mortar's: its tube's foot in the base plate's socket, the Pivot empty)
    if (const auto pv = plan.mine.empties.find("pivot"); pv != plan.mine.empties.end())
    {
        plan.pivot = pv->second.first;
    }
    // no grip empties: the handles at the back of the gun's sides (the AGS-17's)
    if (!plan.mine.empties.count("grip") && !plan.mine.empties.count("gripright"))
    {
        float rear = -FLT_MAX;
        for (size_t p = 0; p < l0.points.size(); p++)
        {
            if (l0.groups[p].count("otochlaven"))
            {
                rear = std::max(rear, l0.points[p].z);
            }
        }
        float lo = FLT_MAX, hi = -FLT_MAX, height = 0;
        int k = 0;
        for (size_t p = 0; p < l0.points.size(); p++)
        {
            const auto& q = l0.points[p];
            if (l0.groups[p].count("otochlaven") && q.z > rear - 0.06f)
            {
                lo = std::min(lo, q.x);
                hi = std::max(hi, q.x);
                height += q.y;
                k++;
            }
        }
        if (k > 0)
        {
            height /= k;
            // (the soldier's right is -X)
            plan.mine.empties["gripright"] = {GR::Vec3{lo + 0.03f, height, rear - 0.02f}, GR::Vec3{0, 0, 1}};
            plan.mine.empties["gripleft"] = {GR::Vec3{hi - 0.03f, height, rear - 0.02f}, GR::Vec3{0, 0, 1}};
        }
    }
    std::cout << "  " << label << ": " << blend.filename().string() << ", the tripod " << lift << " m higher, its head at "
              << plan.pivot.x << " " << plan.pivot.y << " " << plan.pivot.z << ", the muzzle at " << muzzle.x << " "
              << muzzle.y << " " << muzzle.z << std::endl;
    return plan;
}

// The AGS-17's look when it fires (its weapon's gunCloudsTime, gunFireTime,
// gunFireDust): a puff of gun smoke larger and a little denser than a rifle's
// (EffectTuning's GunSmoke), hanging at the muzzle, gone in a few seconds, and
// no flash to speak of (GunFire, unused: gunFireTime 0); not a tank gun's cloud
// and fireball. Its sight: the stock M2's
// (looking over the gun, not through a scope).
const char* AgsFireEffects =
    "\t\tclass GunClouds\n\t\t{\n\t\t\taccess=3;\n\t\t\tcloudletDuration=0.6;\n\t\t\tcloudletAnimPeriod=1;\n"
    "\t\t\tcloudletSize=1;\n\t\t\tcloudletAlpha=0.1;\n\t\t\tcloudletGrowUp=1.5;\n\t\t\tcloudletFadeIn=0.05;\n"
    "\t\t\tcloudletFadeOut=2.5;\n\t\t\tcloudletAccY=0.15;\n\t\t\tcloudletMinYSpeed=0;\n\t\t\tcloudletMaxYSpeed=0.5;\n"
    "\t\t\tcloudletShape=\"cl_basic\";\n\t\t\tcloudletColor[]={0.8,0.8,0.78,0};\n\t\t\tinterval=0.05;\n"
    "\t\t\tsize=1.1;\n\t\t\tsourceSize=0.15;\n\t\t\ttimeToLive=0;\n\t\t\tinitT=0;\n\t\t\tdeltaT=0;\n"
    "\t\t\tclass Table\n\t\t\t{\n\t\t\t\tclass T0\n\t\t\t\t{\n\t\t\t\t\tmaxT=0;\n"
    "\t\t\t\t\tcolor[]={0.8,0.8,0.78,0};\n\t\t\t\t};\n\t\t\t};\n\t\t};\n"
    "\t\tclass GunFire\n\t\t{\n\t\t\taccess=3;\n\t\t\tcloudletDuration=0.05;\n\t\t\tcloudletAnimPeriod=1;\n"
    "\t\t\tcloudletSize=1;\n\t\t\tcloudletAlpha=0.9;\n\t\t\tcloudletGrowUp=0.03;\n\t\t\tcloudletFadeIn=0;\n"
    "\t\t\tcloudletFadeOut=0.05;\n\t\t\tcloudletAccY=0;\n\t\t\tcloudletMinYSpeed=-100;\n\t\t\tcloudletMaxYSpeed=100;\n"
    "\t\t\tcloudletShape=\"cl_fired\";\n\t\t\tcloudletColor[]={1,0.85,0.55,0};\n\t\t\tinterval=0.01;\n"
    "\t\t\tsize=0.35;\n\t\t\tsourceSize=0.02;\n\t\t\ttimeToLive=0;\n\t\t\tinitT=0;\n\t\t\tdeltaT=0;\n"
    "\t\t\tclass Table\n\t\t\t{\n\t\t\t\tclass T0\n\t\t\t\t{\n\t\t\t\t\tmaxT=0;\n"
    "\t\t\t\t\tcolor[]={1,0.85,0.55,0};\n\t\t\t\t};\n\t\t\t};\n\t\t};\n";

// A static gun's class (after M2StaticMGE), its model written: `weapon` in
// `boxes` magazines, its gunner seated (`state`, if his pose was made) behind
// `optics` (a sight picture; null: the stock M2's view over the gun), with
// `extra` lines of its own (AgsFireEffects).
std::string BuildStaticGun(const std::optional<M2MediumPlan>& plan, const fs::path& staging, const char* file,
                           const char* cls, const char* displayName, const char* weapon, int boxes,
                           const char* state, const char* action, const char* optics, const char* extra,
                           const char* parent = "M2StaticMGE")
{
    if (!plan)
    {
        return "";
    }
    WriteGunModel(*plan, staging, file, displayName);
    std::ostringstream cfg;
    cfg << "\tclass " << cls << ": " << parent << "\n\t{\n\t\tscope=2;\n\t\tmodel=\"\\gr\\w\\" << file << "\";\n"
        << "\t\tdisplayName=\"" << displayName << "\";\n\t\tweapons[]={\"" << weapon << "\"};\n\t\tmagazines[]={";
    for (int b = 0; b < boxes; b++)
    {
        cfg << (b ? "," : "") << "\"" << weapon << "\"";
    }
    cfg << "};\n";
    if (GM2MediumMoves.find(state) != std::string::npos)
    {
        cfg << "\t\tgunnerAction=\"ManAct" << action << "\";\n\t\tgunnerInAction=\"ManAct" << action << "\";\n";
    }
    // (its sight a picture of its own, else the stock M2's view over the gun)
    if (optics)
    {
        cfg << "\t\tgunnerOpticsModel=\"" << optics << "\";\n";
    }
    // (a sight of its own in `extra`, the TOW's ITAS: not across the whole screen)
    if (!std::strstr(extra, "gunnerOpticsWide"))
    {
        cfg << "\t\tgunnerOpticsWide=1;\n";
    }
    cfg << "\t\tgunnerOpticsColor[]={1,1,1,1};\n" << extra << "\t};\n";
    return cfg.str();
}

// The TOW's spent missile case (gr\w\tow_case.p3d, CfgVehicles GR_TOWCase),
// thrown out as a round is changed (TankType::_loadCasing): its launch tube's
// round ("load_round", the user's TOW_Missile) on its own, its middle the
// origin, the way the missile flies its +Z. The config's classes ("" when the
// gun has no round of its own).
std::string GTowCasing;
std::string BuildTowCase(const M2MediumPlan& plan, const fs::path& staging)
{
    if (!plan.mine.levels.count(0))
    {
        return "";
    }
    const M2Mesh& l0 = plan.mine.levels.at(0);
    M2Mesh round;
    std::map<int, int> remap;
    // (the fired missile's tube, the user's TOW_Missile_Fired, where there is
    // one; else the loaded round's)
    const char* source = "load_round";
    for (const auto& t : l0.tris)
    {
        if (l0.groups[t.vertex[0]].count("fired_round"))
        {
            source = "fired_round";
            break;
        }
    }
    for (const auto& t : l0.tris)
    {
        if (!l0.groups[t.vertex[0]].count(source))
        {
            continue;
        }
        M2Mesh::Tri c = t;
        for (int k = 0; k < 3; k++)
        {
            auto [it, added] = remap.try_emplace(t.vertex[k], static_cast<int>(round.points.size()));
            if (added)
            {
                round.points.push_back(l0.points[t.vertex[k]]);
                round.groups.emplace_back();
            }
            c.vertex[k] = it->second;
        }
        round.tris.push_back(c);
    }
    if (round.tris.empty())
    {
        return "";
    }
    GR::Vec3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (const auto& p : round.points)
    {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const GR::Vec3 middle = Scale(Add(lo, hi), 0.5f);
    // (the gun's muzzle is -Z: turned about the vertical, the flight +Z)
    for (auto& p : round.points)
    {
        p = GR::Vec3{-(p.x - middle.x), p.y - middle.y, -(p.z - middle.z)};
    }
    for (auto& t : round.tris)
    {
        for (auto& n : t.normal)
        {
            n = GR::Vec3{-n.x, n.y, -n.z};
        }
    }
    // its textures: the gun's (WriteGunModel wrote them, "m2m_<image>")
    auto textureOf = [&](int n) -> std::string
    {
        const auto it = plan.mine.textures.find(n);
        if (it == plan.mine.textures.end())
        {
            return std::string();
        }
        std::string name = "m2m_" + Lower(fs::path(it->second.first).stem().string());
        name.erase(std::remove_if(name.begin(), name.end(),
                                  [](char ch) { return !std::isalnum(static_cast<unsigned char>(ch)) && ch != '_'; }),
                   name.end());
        name = name.substr(0, 31 - std::string("gr\\w\\.paa").size());
        return fs::exists(staging / "w" / (name + ".paa")) ? "gr\\w\\" + name + ".paa" : std::string();
    };
    MLODW::WriterLod visual;
    visual.resolution = 1.0f;
    AddMesh(visual, round, textureOf);
    MLODW::WriterLod geometry;
    geometry.resolution = MLODW::LodGeometry;
    AddMesh(geometry, round, [](int) { return std::string(); });
    // (an empty case: about 5 kg)
    geometry.mass.assign(geometry.points.size(), 5.0f / std::max<size_t>(1, geometry.points.size()));
    const auto bytes = MLODW::WriteMlod({visual, geometry});
    std::ofstream(staging / "w" / "tow_case.p3d", std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    std::cout << "  TOW: its spent case \\gr\\w\\tow_case.p3d (" << round.tris.size() << " triangles, "
              << (hi.z - lo.z) << " m long)" << std::endl;
    return "\tclass GR_TOWCase: FxCartridge\n\t{\n\t\tmodel=\"\\gr\\w\\tow_case\";\n\t\tdisplayName=\"TOW case\";\n"
           "\t\ttimeToLive=60;\n\t\tdisappearAtContact=0;\n\t};\n";
}

// The East's static guns: the NSV (six 50-round boxes) and the AGS-17 (four
// 29-round belts).
std::string BuildEastGuns(const fs::path& staging)
{
    if (!GNsv && !GAgs && !GTow && !GM252 && !GPodnos)
    {
        return "";
    }
    // (the TOW's model first: its case takes the textures it writes)
    std::string towExtra;
    if (GTow)
    {
        WriteGunModel(*GTow, staging, "tow", "M220 TOW");
        GTowCasing = BuildTowCase(*GTow, staging);
        if (!GTowCasing.empty())
        {
            towExtra = "\t\tloadCasing=\"GR_TOWCase\";\n";
        }
        // its ITAS (fireControl 6: TransportFireControl's DrawITASSight): day and
        // thermal (white hot), 4x and 12x, its laser to 3750 m
        towExtra += "\t\tfireControl=6;\n\t\tlaserRangeMax=3750;\n\t\tthermalOptics=1;\n"
                    "\t\tthermalColor[]={0.92,0.92,0.92};\n\t\tgunnerOpticsModel=\"optika_empty\";\n"
                    "\t\tgunnerOpticsWide=0;\n\t\tclass ViewOptics\n\t\t{\n\t\t\tinitAngleX=0;\n\t\t\tminAngleX=-30;\n"
                    "\t\t\tmaxAngleX=30;\n\t\t\tinitAngleY=0;\n\t\t\tminAngleY=-100;\n\t\t\tmaxAngleY=100;\n"
                    "\t\t\tinitFov=0.175;\n\t\t\tminFov=0.058;\n\t\t\tmaxFov=0.175;\n\t\t\tdiscreteZoom=1;\n\t\t};\n";
    }
    // the mortars (fire control 10: laid by the range set, high; their rounds
    // dropped down the tube, fired a second after; their charges, the least
    // reaching; the tubes 45 to 85 degrees up, the models' rest 64)
    auto mortar = [&](const std::optional<M2MediumPlan>& plan, const char* file, const char* cls, const char* name,
                      const char* weapon, const char* state, const char* action, const char* parent,
                      const std::vector<std::pair<const char*, int>>& rounds, int reach) -> std::string
    {
        if (!plan)
        {
            return "";
        }
        std::ostringstream extra;
        extra << "\t\thighAngle=1;\n\t\tdropFireDelay=1.0;\n\t\tmortarCharges[]={0.32,0.5,0.66,0.83,1};\n"
              << "\t\tfireControl=10;\n\t\tlaserRangeMax=" << reach << ";\n\t\tdropRounds[]={";
        const char* drop[] = {"drop_he", "drop_smk", "drop_ill", "drop_ir"};
        for (size_t i = 0; i < rounds.size(); i++)
        {
            extra << (i ? "," : "") << "\"" << rounds[i].first << "\",\"" << drop[i] << "\"";
        }
        extra << "};\n\t\tgunnerOpticsModel=\"optika_empty\";\n\t\tgunnerOpticsWide=0;\n"
              << "\t\tclass ViewOptics\n\t\t{\n\t\t\tinitAngleX=0;\n\t\t\tminAngleX=-30;\n\t\t\tmaxAngleX=30;\n"
              << "\t\t\tinitAngleY=0;\n\t\t\tminAngleY=-100;\n\t\t\tmaxAngleY=100;\n"
              << "\t\t\tinitFov=0.175;\n\t\t\tminFov=0.175;\n\t\t\tmaxFov=0.175;\n\t\t};\n"
              << "\t\tclass Turret\n\t\t{\n\t\t\tgunAxis=\"OsaHlavne\";\n\t\t\tturretAxis=\"OsaVeze\";\n"
              << "\t\t\tgunBeg=\"usti hlavne\";\n\t\t\tgunEnd=\"konec hlavne\";\n\t\t\tsoundServo[]={};\n"
              << "\t\t\tminElev=-19;\n\t\t\tmaxElev=21;\n\t\t\tminTurn=-360;\n\t\t\tmaxTurn=360;\n"
              << "\t\t\tbody=\"OtocVez\";\n\t\t\tgun=\"OtocHlaven\";\n\t\t};\n";
        std::string cfg = BuildStaticGun(plan, staging, file, cls, name, weapon, 0, state, action, nullptr,
                                         extra.str().c_str(), parent);
        std::string magazines = "\t\tmagazines[]={";
        bool first = true;
        for (const auto& [magazine, count] : rounds)
        {
            for (int i = 0; i < count; i++)
            {
                magazines += std::string(first ? "" : ",") + "\"" + magazine + "\"";
                first = false;
            }
        }
        magazines += "};\n";
        if (const size_t at = cfg.find("\t\tmagazines[]={};\n"); at != std::string::npos)
        {
            cfg.replace(at, std::strlen("\t\tmagazines[]={};\n"), magazines);
        }
        return cfg;
    };
    const std::string mortars =
        mortar(GM252, "m252", "GR_M252", "M252 (81 mm)", "GR_M252Mortar", M252GunnerState, "GRM252Gunner",
               "M2StaticMG", {{"GR_M252_HE", 12}, {"GR_M252_SMK", 4}, {"GR_M252_ILL", 4}, {"GR_M252_IR", 2}}, 5650) +
        mortar(GPodnos, "podnos", "GR_Podnos", "2B14 Podnos (82 mm)", "GR_PodnosMortar", PodnosGunnerState,
               "GRPodnosGunner", "M2StaticMGE", {{"GR_Podnos_HE", 12}, {"GR_Podnos_SMK", 4}, {"GR_Podnos_ILL", 4}},
               3920);
    return "\tclass M2StaticMGE: M2StaticMG\n\t{\n\t};\n" + mortars +
           BuildStaticGun(GNsv, staging, "nsv", "GR_NSV", "NSV (12.7 mm)", "GR_NSVMG", 6, NsvGunnerState,
                          "GRNSVGunner", "\\gr\\w\\pkm_sight", "") +
           BuildStaticGun(GAgs, staging, "ags17", "GR_AGS17", "AGS-17 (30 mm)", "GR_AGS17GL", 4, AgsGunnerState,
                          "GRAGSGunner", nullptr, AgsFireEffects) +
           // (the West's: Delta's TOW, four missiles)
           BuildStaticGun(GTow, staging, "tow", "GR_TOW", "M220 TOW", "GR_TOWLauncher", 4, TowGunnerState,
                          "GRTOWGunner", nullptr, towExtra.c_str(), "M2StaticMG");
}

// The crew-served weapons' carried parts (<mod>\models: m2_receiver.blend,
// m2_collapsed_tripod.blend, m2_barrel_bag.blend, the Carl Gustav assistant's
// carlgammo.blend; Blender's space as the P3D
// importer has it) as launchers in the LAW's place: each laid along the LAW's
// tube (its length on Z), centred where the LAW's is. Returns the part
// classes' models by CfgWeapons class.
std::map<std::string, std::string> BuildM2Parts(const fs::path& cwaDir, const fs::path& staging, const fs::path& work)
{
    std::map<std::string, std::string> models;
    if (GModelFolder.empty() || FindBlender().empty())
    {
        return models;
    }
    const std::vector<MLODW::WriterLod> law = ReadStockModel(cwaDir, work / "stock", "law_proxy");
    if (law.empty())
    {
        return models;
    }
    // the LAW's visual middle and its length's axis
    GR::Vec3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (const auto& p : law.front().points)
    {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const GR::Vec3 lawMiddle = Scale(Add(lo, hi), 0.5f);
    // (a part in a blend of its own; or objects of a bigger blend, "<name>_Carry",
    // the TOW's, modelled standing as it is carried: turned to lie along Z)
    static const struct
    {
        const char* blend;
        const char* weapon;
        const char* file;
        const char* objects; // comma separated ("": the whole blend)
    } parts[] = {{"m2_receiver.blend", "GR_M2Receiver", "m2_receiver", ""},
                 {"m2_collapsed_tripod.blend", "GR_M2Tripod", "m2_tripod", ""},
                 {"m2_barrel_bag.blend", "GR_M2Ammo", "m2_barrelbag", ""},
                 // (and the Carl Gustav assistant's rounds case)
                 {"carlgammo.blend", "GR_CarlGustavRounds", "cg_rounds", ""},
                 // the TOW's: its traversing unit with the launch tube, its tripod,
                 // its battery box (with the sights and the fire control), its
                 // missiles
                 {"tow.blend", "GR_TOWTraverse", "tow_traverse", "TOW_Traverse_Carry,TOW_Launch_Tube_Carry"},
                 {"tow.blend", "GR_TOWTripod", "tow_tripod", "TOW_Tripod_Carry"},
                 {"tow.blend", "GR_TOWSight", "tow_sightbox", "Battery_Carry"},
                 {"tow.blend", "GR_TOWMissiles", "tow_missiles", "TOW_Missile_Carry"}};
    std::error_code ec;
    for (const auto& part : parts)
    {
        fs::path blend;
        for (const auto& entry : fs::directory_iterator(GModelFolder, ec))
        {
            if (Lower(entry.path().filename().string()) == part.blend)
            {
                blend = entry.path();
            }
        }
        if (blend.empty())
        {
            continue;
        }
        M2Dump dump;
        if (std::string(part.objects).empty())
        {
            dump = ReadM2Dump(blend, "part", work, {0, 0, 0});
        }
        else
        {
            std::stringstream names(part.objects);
            for (std::string name; std::getline(names, name, ',');)
            {
                M2Dump one = ReadM2Dump(blend, "only_" + name, work, {0, 0, 0});
                if (!one.levels.count(0))
                {
                    continue;
                }
                M2Mesh& into = dump.levels[0];
                const int base = static_cast<int>(into.points.size());
                for (const auto& p : one.levels[0].points)
                {
                    // (standing as carried: its height laid along Z)
                    into.points.push_back(GR::Vec3{p.x, -p.z, p.y});
                }
                for (auto t : one.levels[0].tris)
                {
                    for (int k = 0; k < 3; k++)
                    {
                        t.vertex[k] += base;
                        t.normal[k] = GR::Vec3{t.normal[k].x, -t.normal[k].z, t.normal[k].y};
                    }
                    into.tris.push_back(t);
                }
                for (const auto& [n, tex] : one.textures)
                {
                    dump.textures.emplace(n, tex);
                }
            }
        }
        if (!dump.levels.count(0) || dump.levels[0].tris.empty())
        {
            continue;
        }
        M2Mesh mesh = dump.levels[0];
        mesh.groups.assign(mesh.points.size(), {});
        GR::Vec3 mlo{FLT_MAX, FLT_MAX, FLT_MAX}, mhi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
        for (const auto& p : mesh.points)
        {
            mlo = {std::min(mlo.x, p.x), std::min(mlo.y, p.y), std::min(mlo.z, p.z)};
            mhi = {std::max(mhi.x, p.x), std::max(mhi.y, p.y), std::max(mhi.z, p.z)};
        }
        const GR::Vec3 shift = Sub(lawMiddle, Scale(Add(mlo, mhi), 0.5f));
        std::map<int, std::string> cache;
        auto textureOf = [&](int n) -> std::string
        {
            if (auto c = cache.find(n); c != cache.end())
            {
                return c->second;
            }
            std::string result;
            const auto it = dump.textures.find(n);
            if (it != dump.textures.end())
            {
                const std::string stem = Lower(fs::path(it->second.first).stem().string());
                const std::string image = Lower(it->second.first);
                if (stem.rfind("m2mg_", 0) == 0 || stem == "blck_sum")
                {
                    result = "data\\" + stem + ".pac";
                }
                else if (image.size() > 4 && (image.compare(image.size() - 4, 4, ".pac") == 0 ||
                                              image.compare(image.size() - 4, 4, ".paa") == 0))
                {
                    result = "data\\" + image; // another stock model's (the LAW's)
                }
                else
                {
                    fs::path picture = it->second.second;
                    if (picture.empty() || !fs::exists(picture))
                    {
                        picture = GModelFolder / fs::path(it->second.first).filename();
                    }
                    std::string name = std::string(part.file) + "_" + std::to_string(n);
                    if (fs::exists(picture))
                    {
                        const Poseidon::Image img = Poseidon::Image::FromFile(picture.string()).ToRGBA();
                        if (Poseidon::PAAEncoder::WritePAA((staging / "w" / (name + ".paa")).string(), img,
                                                           Poseidon::PixelFormat::DXT1))
                        {
                            result = "gr\\w\\" + name + ".paa";
                        }
                    }
                    else
                    {
                        // no picture yet: the canvas of the stock ammunition box
                        result = "data\\m2mg_ammobox.pac";
                        std::cout << "  " << blend.filename().string() << ": no picture for " << it->second.first
                                  << ", the M2 ammunition box's for now" << std::endl;
                    }
                }
            }
            cache[n] = result;
            return result;
        };
        std::vector<MLODW::WriterLod> lods = law;
        for (auto& lod : lods)
        {
            if (lod.resolution >= 1e12f)
            {
                continue; // geometry, memory: the LAW's
            }
            MLODW::WriterLod mine;
            mine.resolution = lod.resolution;
            mine.properties = lod.properties;
            AddMesh(mine, mesh, textureOf, shift);
            lod = std::move(mine);
        }
        fs::create_directories(staging / "w");
        const auto bytes = MLODW::WriteMlod(lods);
        std::ofstream(staging / "w" / (std::string(part.file) + ".p3d"), std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        models[part.weapon] = std::string("\\gr\\w\\") + part.file;
        std::cout << "  " << part.weapon << ": " << blend.filename().string() << " (" << mesh.tris.size()
                  << " triangles, " << (mhi.z - mlo.z) << " m long)" << std::endl;
    }
    return models;
}
std::map<std::string, std::string> GM2PartModels; // CfgWeapons class -> model

// The M72 LAW from the user's model (<mod>\models\law_updated.blend: the stock
// law_proxy imported, with LAW_Extended and LAW_Collapsed in its first-person
// LOD): each its own model, the visual LODs reduced from the user's mesh (the
// first-person LOD whole), the stock geometry and memory points. Its CfgWeapons
// lines, "" without the .blend.
std::string GLawConfig;
std::string BuildLaw(const fs::path& cwaDir, const fs::path& staging, const fs::path& work)
{
    if (GModelFolder.empty() || FindBlender().empty())
    {
        return "";
    }
    fs::path blend;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(GModelFolder, ec))
    {
        if (Lower(entry.path().filename().string()) == "law_updated.blend")
        {
            blend = entry.path();
        }
    }
    if (blend.empty())
    {
        return "";
    }
    const std::vector<MLODW::WriterLod> law = ReadStockModel(cwaDir, work / "stock", "law_proxy");
    M2Dump extended = ReadM2Dump(blend, "only_LAW_Extended", work, {0, 0, 0});
    M2Dump collapsed = ReadM2Dump(blend, "only_LAW_Collapsed", work, {0, 0, 0});
    if (law.empty() || !extended.levels.count(0) || !collapsed.levels.count(0) || extended.levels[0].tris.empty() ||
        collapsed.levels[0].tris.empty())
    {
        std::cerr << "  warning: " << blend.filename().string() << " has no LAW_Extended and LAW_Collapsed" << std::endl;
        return "";
    }
    const auto box = [](const auto& points, GR::Vec3& lo, GR::Vec3& hi)
    {
        lo = {FLT_MAX, FLT_MAX, FLT_MAX};
        hi = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
        for (const auto& p : points)
        {
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
    };
    GR::Vec3 sLo, sHi, eLo, eHi;
    box(law.front().points, sLo, sHi);
    box(extended.levels[0].points, eLo, eHi);
    // (one shift for both: the collapsed one keeps its place on the tube)
    const GR::Vec3 shift = Sub(Scale(Add(sLo, sHi), 0.5f), Scale(Add(eLo, eHi), 0.5f));
    const auto textureOf = [](const M2Dump& dump)
    {
        return [&dump](int n) -> std::string
        {
            const auto it = dump.textures.find(n);
            return it == dump.textures.end() ? std::string() : "data\\" + Lower(it->second.first);
        };
    };
    for (M2Dump* dump : {&extended, &collapsed})
    {
        for (auto& [level, mesh] : dump->levels)
        {
            mesh.groups.assign(mesh.points.size(), {});
        }
    }
    fs::create_directories(staging / "w");
    const auto write = [&](const char* file, bool folded)
    {
        std::vector<MLODW::WriterLod> lods = law;
        const M2Dump& from = folded ? collapsed : extended;
        int visual = 0;
        for (auto& lod : lods)
        {
            if (lod.resolution >= 1e12f)
            {
                continue; // geometry, memory: the stock LAW's
            }
            // (the first-person LOD whole; the others coarser and coarser, the
            // last level for any beyond it)
            const bool firstPerson = std::fabs(lod.resolution - 1100.0f) < 1.0f;
            int level = firstPerson ? 0 : visual++;
            if (!from.levels.count(level))
            {
                level = from.levels.rbegin()->first;
            }
            MLODW::WriterLod mine;
            mine.resolution = lod.resolution;
            mine.properties = lod.properties;
            AddMesh(mine, from.levels.at(level), textureOf(from), shift);
            lod = std::move(mine);
        }
        const auto bytes = MLODW::WriteMlod(lods);
        std::ofstream(staging / "w" / (std::string(file) + ".p3d"), std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    write("law_ext", false);
    write("law_col", true);
    std::cout << "  LAW: " << blend.filename().string() << " (extended and collapsed)" << std::endl;
    return "\t\tmodel=\"\\gr\\w\\law_ext\";\n\t\tmodelCollapsed=\"\\gr\\w\\law_col\";\n\t\tmodelCollapsedFor=\"\\gr\\w\\law_ext\";\n";
}

// The Carl Gustav from the user's model (<mod>\models\carlgustaf84.blend: the
// stock carlgustav84_proxy imported, with the user's parts beside its LODs):
// the parts its first LOD, each a selection by its object's name (CarlG_Body,
// VenturiClosed and VenturiOpen, Casing, Round1 to Round4: the reload's
// stages, WeaponType::AnimateLoad), in the stock model's frame (the stock
// first LOD's box, which the import centred, put back where the stock model
// has it); the stock model's other LODs and memory points, with the venturi's
// hinge ("osa venturi": the closed one turned about it, venturiAngle far,
// opens it) and the spent case's way out ("casing start", "casing end": the
// user's Casing_ejection_direction, 0.6 m along it). Its CfgWeapons lines
// (the model, its parts), "" without the .blend.
std::string GCarlGustafConfig;
std::string GCarlGustafCasing; // CfgVehicles: its spent case, thrown out
std::vector<std::string> GCarlGustafParts;
std::string BuildCarlGustaf(const fs::path& cwaDir, const fs::path& staging, const fs::path& work)
{
    if (GModelFolder.empty() || FindBlender().empty())
    {
        return "";
    }
    fs::path blend;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(GModelFolder, ec))
    {
        if (Lower(entry.path().filename().string()) == "carlgustaf84.blend")
        {
            blend = entry.path();
        }
    }
    if (blend.empty())
    {
        return "";
    }
    std::vector<MLODW::WriterLod> lods = ReadStockModel(cwaDir, work / "stock", "carlgustav84_proxy");
    const MLODW::WriterLod* stockVisual = FirstVisualLod(lods);
    M2Dump dump = ReadM2Dump(blend, "weapon", work, {0, 0, 0});
    if (!stockVisual || !dump.levels.count(0))
    {
        return "";
    }
    const M2Mesh& all = dump.levels[0];
    // the frame: the stock first LOD's box here and in the stock model
    GR::Vec3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (size_t p = 0; p < all.points.size(); p++)
    {
        if (all.groups[p].count("stocklod0"))
        {
            lo = {std::min(lo.x, all.points[p].x), std::min(lo.y, all.points[p].y), std::min(lo.z, all.points[p].z)};
            hi = {std::max(hi.x, all.points[p].x), std::max(hi.y, all.points[p].y), std::max(hi.z, all.points[p].z)};
        }
    }
    GR::Vec3 slo{FLT_MAX, FLT_MAX, FLT_MAX}, shi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (const auto& face : stockVisual->faces)
    {
        for (const auto& v : face.vertices)
        {
            const auto& p = stockVisual->points[v.point];
            slo = {std::min(slo.x, p.x), std::min(slo.y, p.y), std::min(slo.z, p.z)};
            shi = {std::max(shi.x, p.x), std::max(shi.y, p.y), std::max(shi.z, p.z)};
        }
    }
    if (lo.x > hi.x || slo.x > shi.x)
    {
        return "";
    }
    const GR::Vec3 shift = Sub(Scale(Add(slo, shi), 0.5f), Scale(Add(lo, hi), 0.5f));
    // the user's parts (not the stock LOD's faces)
    M2Mesh mesh = all;
    mesh.tris.clear();
    for (const auto& t : all.tris)
    {
        if (!all.groups[t.vertex[0]].count("stocklod0"))
        {
            mesh.tris.push_back(t);
        }
    }
    std::set<std::string> parts;
    for (auto& g : mesh.groups)
    {
        g.erase("stocklod0");
        for (const auto& [name, w] : g)
        {
            parts.insert(name);
        }
    }
    auto textureOf = [&](int n) -> std::string
    {
        const auto it = dump.textures.find(n);
        if (it == dump.textures.end())
        {
            return "";
        }
        const std::string image = Lower(it->second.first);
        if (image.size() > 4 &&
            (image.compare(image.size() - 4, 4, ".pac") == 0 || image.compare(image.size() - 4, 4, ".paa") == 0))
        {
            return "data\\" + image; // the stock model's own
        }
        // a picture of the user's (the round's): converted
        fs::path picture = it->second.second;
        if (picture.empty() || !fs::exists(picture))
        {
            picture = GModelFolder / fs::path(it->second.first).filename();
        }
        const std::string name = "carlgustaf84_" + std::to_string(n);
        if (fs::exists(picture))
        {
            const Poseidon::Image img = Poseidon::Image::FromFile(picture.string()).ToRGBA();
            if (Poseidon::PAAEncoder::WritePAA((staging / "w" / (name + ".paa")).string(), img,
                                               Poseidon::PixelFormat::DXT1))
            {
                return "gr\\w\\" + name + ".paa";
            }
        }
        return "";
    };
    fs::create_directories(staging / "w");
    // its first LOD the user's
    for (auto& lod : lods)
    {
        if (&lod == stockVisual)
        {
            MLODW::WriterLod mine;
            mine.resolution = lod.resolution;
            mine.properties = lod.properties;
            AddMesh(mine, mesh, textureOf, shift);
            lod = std::move(mine);
            break;
        }
    }
    MLODW::WriterLod* memory = nullptr;
    for (auto& lod : lods)
    {
        if (lod.resolution > 9e14f && lod.resolution < 2e15f)
        {
            memory = &lod;
        }
    }
    // a point added to the memory, in its selection
    auto addPoint = [&](const std::string& selection, const GR::Vec3& p)
    {
        memory->points.push_back({p.x, p.y, p.z, 0});
        for (auto& s : memory->selections)
        {
            s.pointWeights.resize(memory->points.size(), 0.0f);
        }
        MLODW::WriterSelection* sel = nullptr;
        for (auto& s : memory->selections)
        {
            sel = s.name == selection ? &s : sel;
        }
        if (!sel)
        {
            memory->selections.push_back({selection, std::vector<float>(memory->points.size(), 0.0f),
                                          std::vector<bool>(memory->faces.size(), false)});
            sel = &memory->selections.back();
        }
        sel->pointWeights.back() = 1;
    };
    std::ostringstream cfg;
    if (memory)
    {
        const auto hinge = dump.empties.find("venturi_hinge");
        const auto angle = dump.empties.find("venturi_angle");
        if (hinge != dump.empties.end() && angle != dump.empties.end())
        {
            const GR::Vec3 at = Add(hinge->second.first, shift);
            addPoint("osa venturi", at);
            addPoint("osa venturi", Add(at, Scale(Unit(hinge->second.second), 0.1f)));
            // (the dump's axis is Y/Z swapped like the points: a turn's sense
            // flips with the handedness)
            cfg << "\t\tventuriAngle=" << -angle->second.second.x << ";\n";
        }
        // the new round's places, as frames for it to slide through
        // ("load roundN" its origin, "load roundN x" and "load roundN y" 10 cm
        // along its axes: WeaponType::AnimateLoad)
        for (int n = 1; n <= 4; n++)
        {
            const std::string round = "round" + std::to_string(n);
            const auto fx = dump.empties.find(round + "_fx");
            const auto fy = dump.empties.find(round + "_fy");
            if (fx == dump.empties.end() || fy == dump.empties.end())
            {
                continue;
            }
            const GR::Vec3 o = Add(fx->second.first, shift);
            addPoint("load " + round, o);
            addPoint("load " + round + " x", Add(o, Scale(Unit(fx->second.second), 0.1f)));
            addPoint("load " + round + " y", Add(o, Scale(Unit(fy->second.second), 0.1f)));
        }
        const auto eject = dump.empties.find("casing_ejection_direction");
        if (eject != dump.empties.end())
        {
            const GR::Vec3 at = Add(eject->second.first, shift);
            const GR::Vec3 dir = Unit(eject->second.second);
            addPoint("casing start", at);
            addPoint("casing end", Add(at, Scale(dir, 0.6f)));
            // the spent case on its own, thrown out to fall to the ground
            // (Man::ThrowLoadedCase): in the frame it leaves the weapon in,
            // "casing start" its origin, along `dir` its Z (the engine's
            // SetDirectionAndUp: up as near the vertical, aside up x dir)
            GR::Vec3 up = Sub(GR::Vec3{0, 1, 0}, Scale(dir, Dot(GR::Vec3{0, 1, 0}, dir)));
            up = Unit(up);
            const GR::Vec3 aside = Cross(up, dir);
            auto toCase = [&](const GR::Vec3& v) { return GR::Vec3{Dot(v, aside), Dot(v, up), Dot(v, dir)}; };
            M2Mesh casing;
            std::map<int, int> remap;
            for (const auto& t : mesh.tris)
            {
                if (!mesh.groups[t.vertex[0]].count("casing"))
                {
                    continue;
                }
                M2Mesh::Tri c = t;
                for (int k = 0; k < 3; k++)
                {
                    auto [it, added] = remap.try_emplace(t.vertex[k], static_cast<int>(casing.points.size()));
                    if (added)
                    {
                        casing.points.push_back(toCase(Sub(Add(mesh.points[t.vertex[k]], shift), at)));
                        casing.groups.emplace_back();
                    }
                    c.vertex[k] = it->second;
                    c.normal[k] = toCase(t.normal[k]);
                }
                casing.tris.push_back(c);
            }
            if (!casing.tris.empty())
            {
                MLODW::WriterLod visual;
                visual.resolution = stockVisual->resolution;
                AddMesh(visual, casing, textureOf);
                // its geometry (its own shape, a kilogram: the physics it falls by)
                MLODW::WriterLod geometry;
                geometry.resolution = MLODW::LodGeometry;
                AddMesh(geometry, casing, [](int) { return std::string(); });
                geometry.mass.assign(geometry.points.size(), 1.0f / std::max<size_t>(1, geometry.points.size()));
                const auto caseBytes = MLODW::WriteMlod({visual, geometry});
                std::ofstream(staging / "w" / "cg_casing.p3d", std::ios::binary)
                    .write(reinterpret_cast<const char*>(caseBytes.data()),
                           static_cast<std::streamsize>(caseBytes.size()));
                cfg << "\t\tloadCasing=\"GR_CGCasing\";\n";
                GCarlGustafCasing = "\tclass Thing: All\n\t{\n\t};\n\tclass ThingEffect: Thing\n\t{\n\t};\n"
                                    "\tclass FxCartridge: ThingEffect\n\t{\n\t};\n"
                                    "\tclass GR_CGCasing: FxCartridge\n\t{\n\t\tmodel=\"\\gr\\w\\cg_casing\";\n"
                                    "\t\tdisplayName=\"Carl Gustav case\";\n\t\ttimeToLive=30;\n"
                                    "\t\tdisappearAtContact=0;\n\t};\n";
            }
        }
    }
    const auto bytes = MLODW::WriteMlod(lods);
    std::ofstream(staging / "w" / "carlgustaf84.p3d", std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    GCarlGustafParts.assign(parts.begin(), parts.end());
    cfg << "\t\tmodel=\"\\gr\\w\\carlgustaf84\";\n\t\tloadSequence=1;\n\t\tpartSelections[]={";
    bool first = true;
    for (const auto& p : GCarlGustafParts)
    {
        cfg << (first ? "" : ",") << "\"" << p << "\"";
        first = false;
    }
    cfg << "};\n";
    std::cout << "  CarlGustavLauncher: " << blend.filename().string() << " (" << mesh.tris.size()
              << " triangles, parts";
    for (const auto& p : GCarlGustafParts)
    {
        std::cout << " " << p;
    }
    std::cout << ")" << std::endl;
    return cfg.str();
}

// The crew-served weapons' loads, carried in the launcher slot (the engine's
// CrewServed): no magazines of their own, so they never fire, and shown
// even empty, so a soldier can take one in his hands (a part in his hands
// offers "Set up"). The M2's are the user's models where the mod has them
// (BuildM2Parts), the LAW's otherwise (stand-ins).
//  - the Carl Gustav assistant's rounds (carriesRoundsFor: the gunner's
//    launcher, roundsCarried of its rounds come with it);
//  - the M2's receiver, tripod, and the spare barrel in its bag with the
//    ammunition (4 x 100).
std::string BuildCrewServedParts()
{
    std::ostringstream cfg;
    const char* common = "\t\tscopeWeapon=2;\n\t\tscopeMagazine=0;\n\t\tmagazines[]={};\n\t\tdisposable=0;\n"
                         "\t\tshowEmpty=1;\n\t\tcanLock=0;\n";
    auto model = [](const char* weapon) -> std::string
    {
        const auto it = GM2PartModels.find(weapon);
        return it == GM2PartModels.end() ? std::string() : "\t\tmodel=\"" + it->second + "\";\n";
    };
    cfg << "\tclass GR_CarlGustavRounds: LAWLauncher\n\t{\n"
        << common << model("GR_CarlGustavRounds") << "\t\tdisplayName=\"Carl Gustav rounds (assistant gunner)\";\n"
        << "\t\tcarriesRoundsFor=\"CarlGustavLauncher\";\n\t\troundsCarried=3;\n\t};\n";
    cfg << "\tclass GR_M2Receiver: LAWLauncher\n\t{\n"
        << common << model("GR_M2Receiver") << "\t\tdisplayName=\"M2 receiver\";\n"
        << "\t\tcrewNote=\"M2 team: with the tripod's and the barrel bag's carriers near, take it in your hands to "
           "set up the gun (you are its gunner)\";\n\t};\n";
    cfg << "\tclass GR_M2Tripod: GR_M2Receiver\n\t{\n" << model("GR_M2Tripod") << "\t\tdisplayName=\"M2 tripod\";\n\t};\n";
    cfg << "\tclass GR_M2Ammo: GR_M2Receiver\n\t{\n" << model("GR_M2Ammo")
        << "\t\tdisplayName=\"M2 barrel bag and ammunition (4 x 100)\";\n"
        << "\t\tcrewNote=\"M2 team: the barrel and four 100-round boxes for the gun (it cannot be set up "
           "without them)\";\n\t};\n";
    // the TOW's (its team of four): the traversing unit with the launch tube (the
    // gunner's), the tripod, the battery box with the sights and the fire
    // control; the tripod's and the traverse's carriers a missile each, the
    // fourth man two
    if (GM2PartModels.count("GR_TOWTraverse"))
    {
        cfg << "\tclass GR_TOWTraverse: GR_M2Receiver\n\t{\n" << model("GR_TOWTraverse")
            << "\t\tdisplayName=\"TOW traversing unit and launch tube\";\n"
            << "\t\tcrewNote=\"TOW team: with the tripod's and the sights' carriers near, take it in your hands to "
               "set up the TOW (you are its gunner)\";\n\t};\n";
        cfg << "\tclass GR_TOWTripod: GR_M2Receiver\n\t{\n" << model("GR_TOWTripod")
            << "\t\tdisplayName=\"TOW tripod\";\n\t\tcrewNote=\"TOW team: the launcher's tripod\";\n\t};\n";
        cfg << "\tclass GR_TOWSight: GR_M2Receiver\n\t{\n" << model("GR_TOWSight")
            << "\t\tdisplayName=\"TOW sights, fire control and battery\";\n"
            << "\t\tcrewNote=\"TOW team: the day and night sights, the fire control and its battery box\";\n\t};\n";
        cfg << "\tclass GR_TOWMissiles: GR_M2Receiver\n\t{\n" << model("GR_TOWMissiles")
            << "\t\tdisplayName=\"TOW missiles (2)\";\n\t\tcrewNote=\"TOW team: two missiles in their tubes\";\n\t};\n";
    }
    // The set-up guns' own: in boxes, a belt change between them (the assistant
    // beside the gun makes it faster), not the stock M2's one 500-round belt.
    // The M2HB's 100-round box; the NSV's 50-round one (its 6T7 tripod's).
    cfg << "\tclass GR_M2HB: Browning\n\t{\n\t\tdisplayName=\"M2HB\";\n\t\tdisplayNameMagazine=\"M2 box (100)\";\n"
        << "\t\tshortNameMagazine=\"M2 box\";\n\t\tcount=100;\n\t\tmagazineReloadTime=8;\n"
        << "\t\tsightRangeMax=1800;\n\t};\n"; // (its leaf sight, set by its gunner: Transport::SightRangeFor)
    cfg << "\tclass GR_NSVMG: Browning\n\t{\n\t\tdisplayName=\"NSV\";\n\t\tdisplayNameMagazine=\"NSV box (50)\";\n"
        << "\t\tshortNameMagazine=\"NSV box\";\n\t\tcount=50;\n\t\treloadTime=0.087;\n\t\tmagazineReloadTime=6;\n"
        << "\t\tsightRangeMax=2000;\n\t};\n";
    // the TOW on its tripod (GR_TOW): one missile at a time (the Hellfire's
    // round, the TOW's model), a long reload; the stock vehicles' TOW launcher's
    // (its scope: a weapon a vehicle may be given, its TOW report)
    cfg << "\tclass GR_TOWLauncher: HellfireLauncher\n\t{\n"
        << "\t\tdisplayName=\"M220 TOW\";\n\t\tdisplayNameMagazine=\"TOW\";\n\t\tshortNameMagazine=\"TOW\";\n"
        << "\t\tammo=\"GR_TOWAmmo\";\n\t\tcount=1;\n\t\tinitSpeed=80;\n\t\tmagazineReloadTime=20;\n"
        << "\t\treloadTime=0.5;\n\t};\n"; // (one missile a magazine: the 20 s its reload)
    cfg << GuidedWeaponsConfig;
    // the mortars' (GR_M252, GR_Podnos): the tube and its rounds, one a
    // magazine (the next handed up as one goes; another kind by its action);
    // their speeds the full charge's (M252 250 m/s, 5.65 km; 2B14 211 m/s,
    // 3.92 km), their drag fitted to those ranges
    {
        struct Round
        {
            const char* magazine;
            const char* ammo;
            const char* name;
            const char* shortName;
        };
        auto tube = [&](const char* weapon, const char* name, float speed, float drag,
                        const std::vector<Round>& rounds)
        {
            cfg << "\tclass " << weapon << ": GrenadeLauncher\n\t{\n\t\tscopeWeapon=0;\n\t\tscopeMagazine=0;\n"
                << "\t\tdisplayName=\"" << name << "\";\n\t\tmagazines[]={";
            for (size_t i = 0; i < rounds.size(); i++)
            {
                cfg << (i ? "," : "") << "\"" << rounds[i].magazine << "\"";
            }
            cfg << "};\n\t\tcount=1;\n\t\treloadTime=1;\n\t\tmagazineReloadTime=1.5;\n\t\tautoReload=1;\n"
                << "\t\tinitSpeed=" << speed << ";\n\t\tdispersion=0.004;\n\t\tautoFire=0;\n"
                << "\t\taiRateOfFire=5;\n\t\taiRateOfFireDistance=5000;\n\t\tmuzzlePos=\"usti hlavne\";\n"
                << "\t\tmuzzleEnd=\"konec hlavne\";\n\t\tsound[]={\"Weapons\\grenade_launch\",3.16,0.6};\n\t};\n";
            for (const Round& r : rounds)
            {
                cfg << "\tclass " << r.magazine << ": " << weapon << "\n\t{\n\t\tscopeMagazine=2;\n\t\tammo=\""
                    << r.ammo << "\";\n\t\tdisplayNameMagazine=\"" << r.name << "\";\n\t\tshortNameMagazine=\""
                    << r.shortName << "\";\n\t\tmagazines[]={\"this\"};\n\t\tbulletAirFriction=" << drag
                    << ";\n\t};\n";
            }
        };
        tube("GR_M252Mortar", "M252", 250, -2.674e-05f,
             {{"GR_M252_HE", "GR_M821HE", "M821A2 HE", "HE"},
              {"GR_M252_SMK", "GR_M819Smoke", "M819 smoke", "SMK"},
              {"GR_M252_ILL", "GR_M853Illum", "M853A1 illumination", "ILL"},
              {"GR_M252_IR", "GR_M816IR", "M816 IR illumination", "IR"}});
        tube("GR_PodnosMortar", "2B14 Podnos", 211, -4.688e-05f,
             {{"GR_Podnos_HE", "GR_O832HE", "O-832DU HE", "HE"},
              {"GR_Podnos_SMK", "GR_D832Smoke", "D-832 smoke", "SMK"},
              {"GR_Podnos_ILL", "GR_S832Illum", "S-832 illumination", "ILL"}});
    }
    // the T-72 commander's NSVT on his cupola (CfgVehicles T72 commanderWeapon)
    cfg << "\tclass GR_NSVT: GR_NSVMG\n\t{\n\t\tdisplayName=\"NSVT\";\n\t\tdisplayNameMagazine=\"NSVT box (50)\";\n"
        << "\t\tshortNameMagazine=\"NSVT box\";\n\t\tmagazineReloadTime=8;\n\t};\n";
    // The AGS-17's 30 mm grenades in automatic bursts (about 400 a minute) from
    // 29-round belts, at 185 m/s (with the launchers' drag); fired from the gun's
    // own muzzle (not the rifle's grenade launcher's points), loud
    cfg << "\tclass GR_AGS17GL: GrenadeLauncher\n\t{\n\t\tscopeWeapon=0;\n\t\tscopeMagazine=0;\n"
        << "\t\tdisplayName=\"AGS-17\";\n\t\tdisplayNameMagazine=\"AGS-17 belt (29)\";\n"
        << "\t\tshortNameMagazine=\"AGS belt\";\n\t\tmagazines[]={\"this\"};\n\t\tammo=\"GR_VOG17\";\n"
        << "\t\tcount=29;\n\t\tautoFire=1;\n"
        << "\t\treloadTime=0.15;\n\t\tmagazineReloadTime=10;\n\t\tautoReload=1;\n\t\tinitSpeed=185;\n"
        << "\t\tdispersion=0.006;\n\t\taiRateOfFire=1;\n\t\taiRateOfFireDistance=500;\n"
        << "\t\tgunCloudsTime=0.12;\n\t\tgunCloudsSpeed=1.5;\n\t\tgunFireTime=0;\n\t\tgunFireDust=0;\n" // (AgsFireEffects)
        << "\t\tmuzzlePos=\"usti hlavne\";\n\t\tmuzzleEnd=\"konec hlavne\";\n"
        << "\t\tsound[]={\"Weapons\\grenade_launch\",0.1,1};\n\t};\n";
    return cfg.str();
}

std::string BuildWeapons(const fs::path& grDir, const fs::path& cwaDir, const fs::path& staging,
                         const std::vector<std::string>& gameConfig)
{
    fs::create_directories(staging / "w");
    fs::create_directories(staging / "s");
    std::ostringstream cfg;
    cfg << "class CfgWeapons\n{\n";
    for (const auto& b : WeaponBases)
    {
        if (std::string(b[0]) == PistolBase)
        {
            continue;
        }
        cfg << "\tclass " << b[0] << (b[1] ? std::string(": ") + b[1] : std::string()) << "\n\t{\n";
        if (std::string(b[0]) == "GrenadeLauncher")
        {
            // The 40 mm grenades of the M203 (M406) and the GP-25 (VOG-25)
            // leave the barrel at 76 m/s and reach about 400 m at most (the
            // game's 60 m/s and no drag: about 370 m, the curve wrong): their
            // drag (the engine's v|v| law) brings 76 m/s down to about 410 m
            // at 42 degrees, 150 m at 8.3 degrees of elevation, as the real
            // quadrant sights read
            cfg << "\t\tinitSpeed=76;\n\t\tbulletAirFriction=-0.001;\n";
        }
        if (std::string(b[0]) == "AT3Launcher")
        {
            cfg << "\t\tammo=\"GR_MalyutkaAmmo\";\n"; // (the BMP-1's: MCLOS, GuidedMissilesConfig)
        }
        cfg << "\t};\n";
    }
    // Cold War Assault has no hand gun: a base for Ghost Recon's pistols on the
    // engine's hand gun slot (weaponType 2) with hand gun magazines (32).
    cfg << "\tclass " << PistolBase << ": Riffle\n\t{\n"
        << "\t\tscopeWeapon=0;\n\t\tscopeMagazine=0;\n\t\tweaponType=2;\n\t\tmagazineType=32;\n"
        << "\t\tammo=\"BulletSingleW\";\n\t\tcount=15;\n\t\tinitSpeed=350;\n\t\treloadTime=0.15;\n"
        << "\t\tmagazineReloadTime=3;\n\t\tdispersion=0.002;\n\t\tautoFire=0;\n\t\tsoundContinuous=0;\n"
        << "\t\toptics=1;\n\t\topticsZoomMin=0.5;\n\t\topticsZoomMax=0.5;\n\t\tmodelOptics=\"\";\n"
        << "\t\trecoil=\"riffleSingle\";\n\t\taiRateOfFire=2;\n\t\taiRateOfFireDistance=50;\n"
        << "\t\tuiPicture=\"\";\n\t};\n";

    // A weapon's texture names in the mod ("it_": Island Thunder's own versions
    // of the base game's), by the weapon's file name (GR_M4CCO: m4cco)
    auto texPrefixOf = [&](const std::string& weaponFile) -> std::optional<std::string>
    {
        for (const auto& plan : WeaponPlans)
        {
            if (Lower(std::string(plan.className).substr(3)) != weaponFile)
            {
                continue;
            }
            const fs::path gunPath = FindInInstall(grDir, "Equip", plan.gun);
            if (gunPath.empty())
            {
                return std::nullopt;
            }
            auto bytes = ReadFile(gunPath);
            GR::TextNode gun = GR::ReadTextFile(std::string(bytes.begin(), bytes.end()));
            const GR::TextNode& root = gun.tag.empty() && !gun.children.empty() ? gun.children.front() : gun;
            std::string modelName = root.ChildText("ModelFileName");
            if (std::string(plan.className) == "GR_M4CCO")
            {
                modelName = "iw_rifle_m4_silenced.qob";
            }
            if (plan.model)
            {
                modelName = plan.model;
            }
            const std::string qob = Lower(FindInInstall(grDir, "Model", modelName).generic_string());
            return std::string(qob.find("/mods/mp2/") != std::string::npos ? "it_" : "");
        }
        return std::nullopt;
    };

    int converted = 0;
    for (const auto& plan : WeaponPlans)
    {
        fs::path gunPath = FindInInstall(grDir, "Equip", plan.gun);
        if (gunPath.empty())
        {
            std::cerr << "  warning: " << plan.gun << " not found, skipped" << std::endl;
            continue;
        }
        auto bytes = ReadFile(gunPath);
        GR::TextNode gun = GR::ReadTextFile(std::string(bytes.begin(), bytes.end()));
        const GR::TextNode& root = gun.tag.empty() && !gun.children.empty() ? gun.children.front() : gun;
        std::string modelName = root.ChildText("ModelFileName");
        // the Aimpoint M4: the M4's data and sounds, on Island Thunder's SOPMOD
        // model (its Aimpoint) without the suppressor (StripSuppressor)
        const bool sopmod = std::string(plan.className) == "GR_M4CCO";
        if (sopmod)
        {
            modelName = "iw_rifle_m4_silenced.qob";
        }
        if (plan.model)
        {
            modelName = plan.model;
        }
        fs::path qob = FindInInstall(grDir, "Model", modelName);
        if (qob.empty() || Ext(qob) != ".qob")
        {
            std::cerr << "  warning: model " << modelName << " for " << plan.gun << " not found, skipped" << std::endl;
            continue;
        }
        GR::Model model = GR::ReadQob(ReadFile(qob));
        if (sopmod)
        {
            StripSuppressor(model);
        }
        if (plan.strip)
        {
            for (auto& obj : model.objects)
            {
                for (auto& mesh : obj.meshes)
                {
                    if (mesh.textureIndex >= 0 && mesh.textureIndex < static_cast<int>(model.textures.size()) &&
                        Lower(model.textures[mesh.textureIndex].name).find(plan.strip) != std::string::npos)
                    {
                        mesh.faces.clear();
                    }
                }
            }
        }
        if (!GIconFolder.empty())
        {
            std::vector<Picture> iconTextures = IconTextures(LoadTextures(model, qob));
            // a texture the game never shipped: the user's, or the one
            // projected for it last time (exposed under textures\default)
            const std::string iconPrefix =
                Lower(qob.generic_string()).find("/mods/mp2/") != std::string::npos ? "it_" : "";
            for (size_t ti = 0; ti < iconTextures.size() && ti < model.textures.size(); ti++)
            {
                if (iconTextures[ti].valid())
                {
                    continue;
                }
                const std::string raw = Lower(fs::path(model.textures[ti].name).stem().string());
                for (const fs::path& candidate :
                     {TextureOverride(raw, iconPrefix),
                      GTextureFolder.empty() ? fs::path() : GTextureFolder / "default" / "weapons" / (iconPrefix + raw + ".png")})
                {
                    if (iconTextures[ti].valid() || candidate.empty() || !fs::exists(candidate))
                    {
                        continue;
                    }
                    const Poseidon::Image img = Poseidon::Image::FromFile(candidate.string()).ToRGBA();
                    if (img.valid())
                    {
                        iconTextures[ti].width = img.width(), iconTextures[ti].height = img.height();
                        iconTextures[ti].rgba = img.data();
                    }
                }
            }
            WriteWeaponIcon(model, GIconFolder / (std::string(plan.className) + ".png"), 480, &iconTextures);
        }
        GR::ConvertOptions options;
        // Island Thunder (Mp2) ships its own versions of the base game's textures
        // under the same names: its weapons' textures are kept apart (it_)
        const std::string qobPath = Lower(qob.generic_string());
        const std::string texPrefix = qobPath.find("/mods/mp2/") != std::string::npos ? "it_" : "";
        options.texturePath = [texPrefix](const std::string& name)
        {
            std::string path = "gr\\" + texPrefix + Lower(fs::path(name).stem().string()) + ".paa";
            if (path.size() > 31)
            {
                throw std::runtime_error("texture path longer than 31 characters: " + path);
            }
            return path;
        };
        // laid out like the stock weapons of its kind, so stock weapons sit in the
        // Ghost Recon soldiers' hands as these do (see GR::WeaponLayout); rifles
        // with grenade launchers (M16GrenadeLauncher...) are rifles
        const std::string base = plan.base;
        options.layout =
            base == PistolBase ? GR::WeaponLayout::Pistol
            : base.find("Launcher") != std::string::npos && base.find("GrenadeLauncher") == std::string::npos
                ? GR::WeaponLayout::Launcher
                : GR::WeaponLayout::Rifle;
        std::string file = Lower(std::string(plan.className).substr(3));
        // the briefing's gear picture, from the icon
        const bool picture = !GIconFolder.empty() &&
                             WriteGearPicture(GIconFolder / (std::string(plan.className) + ".png"),
                                              staging / "w" / (file + "_pic.paa"));
        // see-through textures (a ghillie cover): their faces go after the solid ones
        for (const auto& image : LoadTextures(model, qob))
        {
            bool alpha = false;
            for (size_t i = 3; i < image.rgba.size() && !alpha; i += 4)
            {
                alpha = image.rgba[i] < 250;
            }
            options.textureHasAlpha.push_back(alpha);
        }
        auto lods = GR::ToWeaponLods(model, options);
        auto data = Poseidon::Asset::Formats::MLOD::WriteMlod(lods);
        if (!GModelFolder.empty())
        {
            fs::create_directories(GModelFolder / "default" / "obj");
            std::ofstream(GModelFolder / "default" / (file + ".p3d"), std::ios::binary)
                .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            WriteQobObj(model, qob, GModelFolder / "default" / "obj" / (file + ".obj"), false);
            const fs::path edited = GModelFolder / (file + ".p3d");
            if (fs::exists(edited))
            {
                data = ReadFile(edited);
                std::cout << "  model " << file << ": using " << edited.string() << std::endl;
            }
            const fs::path blend = GModelFolder / (file + ".blend");
            if (fs::exists(blend))
            {
                std::vector<std::pair<std::string, std::string>> images;
                GR::Model mine = ReadBlend(blend, staging.parent_path() / "blend", images);
                // the textures: those of the Ghost Recon weapons the parts came
                // from, as `gr obj` named them (<weapon>_<texture>.png), are the
                // mod's (upscaled where the user has); any other image is converted
                std::vector<std::string> paths;
                std::vector<Picture> iconTextures; // (by texture index)
                for (const auto& [stem, path] : images)
                {
                    {
                        Picture pic;
                        const fs::path upscaled = GModelFolder / "textures" / (file + "_" + Lower(stem) + ".png");
                        for (const fs::path& candidate : {fs::path(path), upscaled})
                        {
                            if (!pic.valid() && fs::exists(candidate))
                            {
                                const Poseidon::Image img = Poseidon::Image::FromFile(candidate.string()).ToRGBA();
                                if (img.valid())
                                {
                                    pic.width = img.width(), pic.height = img.height(), pic.rgba = img.data();
                                }
                            }
                        }
                        iconTextures.push_back(std::move(pic));
                    }
                    std::string engine;
                    const std::string lower = Lower(stem);
                    // (only those `gr obj` wrote, in its obj folder: a stock ArmA
                    // texture can look the same, ak47_v58_mirtopd)
                    const bool exported = Lower(fs::path(path).parent_path().filename().string()) == "obj";
                    for (size_t cut = lower.find('_'); exported && cut != std::string::npos && engine.empty();
                         cut = lower.find('_', cut + 1))
                    {
                        if (auto prefix = texPrefixOf(lower.substr(0, cut)))
                        {
                            engine = "gr\\" + *prefix + lower.substr(cut + 1) + ".paa";
                        }
                    }
                    // a stock ArmA texture whose picture isn't beside the model here
                    // (the user's copy of the stock ones, next to the .blend where
                    // it was made): the game's own (data\<name>.pac)
                    // (the mod's own upscaled copy first, textures\<file>_<name>.png)
                    std::string picture = path;
                    if (const fs::path upscaled = GModelFolder / "textures" / (file + "_" + lower + ".png");
                        engine.empty() && !fs::exists(path) && fs::exists(upscaled))
                    {
                        picture = upscaled.string();
                    }
                    if (engine.empty() && !fs::exists(picture))
                    {
                        engine = "data\\" + lower + ".pac";
                        std::cout << "  " << blend.filename().string() << ": " << path << " not found, the stock "
                                  << engine << std::endl;
                    }
                    if (engine.empty())
                    {
                        engine = "gr\\" + file + "_" + lower + ".paa";
                        const Poseidon::Image img = Poseidon::Image::FromFile(picture).ToRGBA();
                        if (!img.valid())
                        {
                            throw std::runtime_error("cannot read " + path + " (" + blend.string() + ")");
                        }
                        // see-through only where a good share of it is: a few
                        // stray clear pixels (unused corners of a painted
                        // texture) would have the whole weapon drawn as
                        // transparent, its faces dropping out by draw order
                        size_t clear = 0;
                        for (size_t i = 3; i < img.data().size(); i += 4)
                        {
                            clear += img.data()[i] < 128;
                        }
                        const bool alpha = clear * 4 > img.data().size() / 100 * 2; // over 2% of the pixels
                        Poseidon::Image solid = img;
                        if (!alpha)
                        {
                            std::vector<uint8_t> px = img.data();
                            for (size_t i = 3; i < px.size(); i += 4)
                            {
                                px[i] = 255;
                            }
                            solid = Poseidon::Image::FromRGBA(img.width(), img.height(), px);
                        }
                        Poseidon::PAAEncoder::WritePAA((staging / (file + "_" + lower + ".paa")).string(), solid,
                                                       alpha ? Poseidon::PixelFormat::DXT5
                                                             : Poseidon::PixelFormat::DXT1);
                    }
                    if (engine.size() > 31)
                    {
                        throw std::runtime_error("texture path longer than 31 characters: " + engine);
                    }
                    paths.push_back(engine);
                }
                GR::ConvertOptions own = options;
                own.texturePath = [&](const std::string& name)
                {
                    for (size_t t = 0; t < mine.textures.size(); t++)
                    {
                        if (mine.textures[t].name == name)
                        {
                            return paths[t];
                        }
                    }
                    return std::string();
                };
                own.textureHasAlpha.assign(mine.textures.size(), false);
                own.objectSelections = true;
                // the muzzle and case ejection the Ghost Recon model's, or the
                // .blend's own empties' (a model of another make: the PKM's
                // "Muzzle", and "Ejection_Port" with "Ejection_Port_End" the way
                // the cases fly)
                GR::Model pointsModel = model;
                for (const auto& e : mine.points)
                {
                    const std::string name = Lower(e.name);
                    const char* as = name == "muzzle" || name == "muzzlestandard" ? "MuzzleFlashPoint"
                                     : name == "ejection_port"     ? "BrassEjectionPoint"
                                     : name == "ejection_port_end" ? "BrassEjectionEnd"
                                                                   : nullptr;
                    if (!as)
                    {
                        continue;
                    }
                    auto& points = pointsModel.points;
                    points.erase(std::remove_if(points.begin(), points.end(),
                                                [&](const GR::AttachPoint& p) { return Lower(p.name) == Lower(as); }),
                                 points.end());
                    GR::AttachPoint p = e;
                    p.name = as;
                    points.push_back(p);
                    if (name == "muzzle" || name == "muzzlestandard")
                    {
                        pointsModel.objects = mine.objects; // (its sights, for the eye)
                    }
                }
                own.pointsFrom = &pointsModel;
                // the Ghost Recon model's points, and the .blend's empties
                std::vector<GR::AttachPoint> empties = mine.points;
                mine.points = model.points;
                mine.points.insert(mine.points.end(), empties.begin(), empties.end());
                // the muzzles the attachments make (the engine's muzzlePos /
                // muzzleEnd): the suppressor's (its empty, or the front of it),
                // the M203's and the MasterKey's, each with a point 40 cm back
                // along the bore
                auto addMuzzle = [&](const std::string& name, const GR::Vec3& at)
                {
                    GR::AttachPoint p;
                    p.axisX = {1, 0, 0}, p.axisY = {0, 1, 0}, p.axisZ = {0, 0, 1};
                    p.name = "usti " + name, p.position = at;
                    mine.points.push_back(p);
                    p.name = "konec " + name, p.position = {at.x, at.y - 0.4f, at.z};
                    mine.points.push_back(p);
                };
                auto front = [&](const char* object) -> std::optional<GR::Vec3>
                {
                    for (const auto& obj : mine.objects)
                    {
                        if (Lower(obj.name) != object || obj.positions.empty())
                        {
                            continue;
                        }
                        float maxY = -1e9f;
                        for (const auto& p : obj.positions)
                        {
                            maxY = std::max(maxY, p.y);
                        }
                        GR::Vec3 sum;
                        int n = 0;
                        for (const auto& p : obj.positions)
                        {
                            if (p.y > maxY - 0.01f)
                            {
                                sum = {sum.x + p.x, sum.y + p.y, sum.z + p.z}, n++;
                            }
                        }
                        return GR::Vec3{sum.x / n, sum.y / n, sum.z / n};
                    }
                    return std::nullopt;
                };
                // (a suppressor modelled as its own part: "suppressor")
                std::optional<GR::Vec3> sd = front("att_muzzle_sd");
                if (!sd)
                {
                    sd = front("suppressor");
                }
                // (a GP-25 its own part too: "gp25")
                std::optional<GR::Vec3> gl = front("att_ub_m203");
                if (!gl)
                {
                    gl = front("gp25");
                }
                for (const auto& e : empties)
                {
                    const std::string name = Lower(e.name);
                    if (name == "suppressormuzzle" || name == "suppressor_muzzle" || name == "muzzlesuppressor")
                    {
                        sd = e.position;
                    }
                    else if (name == "gp-25_muzzle" || name == "gp25_muzzle" || name == "launchermuzzle")
                    {
                        gl = e.position;
                    }
                }
                if (sd)
                {
                    addMuzzle("hlavne sd", *sd);
                }
                if (gl)
                {
                    addMuzzle("granatometu", *gl);
                }
                if (auto mk = front("att_ub_masterkey"))
                {
                    addMuzzle("masterkey", *mk);
                }
                data = Poseidon::Asset::Formats::MLOD::WriteMlod(GR::ToWeaponLods(mine, own));
                std::vector<std::string>& parts = GBlendParts[plan.className];
                for (const auto& obj : mine.objects)
                {
                    parts.push_back(Lower(obj.name));
                }
                // its icon (and gear picture) from the user's model, as the weapon's
                // own version shows: not Ghost Recon's model it is built on (the
                // M60 on the M240's), its attachments off, its bipod folded, only
                // its own magazine
                if (!GIconFolder.empty())
                {
                    std::set<std::string> off;
                    if (const AttachmentFamily* family = FamilyOf(plan.className))
                    {
                        for (const std::string& p : HiddenParts(*family, BaseCombination(*family), parts))
                        {
                            off.insert(p);
                        }
                    }
                    if (const auto shown = MagazineParts.find(plan.className); shown != MagazineParts.end())
                    {
                        for (const auto& [part, magazine] : shown->second)
                        {
                            if (std::string(magazine) != plan.className)
                            {
                                off.insert(part);
                            }
                        }
                    }
                    // the parts no icon shows: those of other magazines, opened bipods
                    std::set<std::string> never;
                    for (const std::string& p : off)
                    {
                        never.insert(p);
                    }
                    if (const AttachmentFamily* family = FamilyOf(plan.className))
                    {
                        for (const std::string& p : HiddenParts(*family, BaseCombination(*family), parts))
                        {
                            never.erase(p);
                        }
                    }
                    auto without = [&](const std::set<std::string>& hidden)
                    {
                        GR::Model icon = mine;
                        icon.objects.erase(std::remove_if(icon.objects.begin(), icon.objects.end(),
                                                          [&](const GR::GeometryObject& o)
                                                          {
                                                              const std::string n = Lower(o.name);
                                                              return hidden.count(n) || never.count(n) ||
                                                                     (n.find("bipod") != std::string::npos &&
                                                                      n.find("open") != std::string::npos);
                                                          }),
                                           icon.objects.end());
                        return icon;
                    };
                    const fs::path iconFile = GIconFolder / (std::string(plan.className) + ".png");
                    if (const AttachmentFamily* family = FamilyOf(plan.className))
                    {
                        // every combination's icon (<class>_<codes>; the base
                        // combination the class's own), in one frame: the
                        // whole model's with any attachment
                        const IconFrame frame = ModelFrame(without({}));
                        const auto base = BaseCombination(*family);
                        std::vector<size_t> at(family->slots.size(), 0);
                        int written = 0;
                        for (;;)
                        {
                            std::vector<const AttachmentOption*> pick;
                            std::string codes;
                            for (size_t s = 0; s < family->slots.size(); s++)
                            {
                                pick.push_back(&family->slots[s].options[at[s]]);
                                codes += pick.back()->code;
                            }
                            std::set<std::string> hidden;
                            for (const std::string& p : HiddenParts(*family, pick, parts))
                            {
                                hidden.insert(Lower(p));
                            }
                            const std::string name =
                                pick == base ? std::string(plan.className) : std::string(plan.className) + "_" + codes;
                            const IconLayout layout =
                                WriteWeaponIcon(without(hidden), GIconFolder / (name + ".png"), 480, &iconTextures, &frame);
                            written++;
                            // where each slot's parts are
                            for (size_t s = 0; s < family->slots.size() && layout.width > 0; s++)
                            {
                                for (const char* p : pick[s]->parts)
                                {
                                    const auto box = layout.parts.find(Lower(p));
                                    if (box == layout.parts.end())
                                    {
                                        continue;
                                    }
                                    const std::array<float, 4> f = {float(box->second[0]) / layout.width,
                                                                    float(box->second[1]) / layout.height,
                                                                    float(box->second[2] + 1) / layout.width,
                                                                    float(box->second[3] + 1) / layout.height};
                                    auto [it, fresh] =
                                        GIconSlotBoxes[plan.className].try_emplace(family->slots[s].name, f);
                                    if (!fresh)
                                    {
                                        auto& b = it->second;
                                        b = {std::min(b[0], f[0]), std::min(b[1], f[1]), std::max(b[2], f[2]),
                                             std::max(b[3], f[3])};
                                    }
                                }
                            }
                            size_t s = 0;
                            for (; s < at.size(); s++)
                            {
                                if (++at[s] < family->slots[s].options.size())
                                {
                                    break;
                                }
                                at[s] = 0;
                            }
                            if (s == at.size())
                            {
                                break;
                            }
                        }
                        std::cout << "  " << plan.className << ": " << written << " icons" << std::endl;
                    }
                    else
                    {
                        std::set<std::string> hidden;
                        for (const auto& o : mine.objects)
                        {
                            const std::string n = Lower(o.name);
                            if (n.rfind("att_", 0) == 0)
                            {
                                hidden.insert(n);
                            }
                        }
                        WriteWeaponIcon(without(hidden), iconFile, 480, &iconTextures);
                    }
                    WriteGearPicture(iconFile, staging / "w" / (file + "_pic.paa"));
                }
                std::cout << "  model " << file << ": " << blend.filename().string() << " (" << mine.objects.size()
                          << " parts)" << std::endl;
            }
        }
        std::ofstream(staging / "w" / (file + ".p3d"), std::ios::binary)
            .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        ConvertTextures(model, qob, staging.string(), texPrefix, true, "weapons");

        // A texture the game never shipped (Desert Siege's PKM and others): the
        // look of the stock weapon nearest to it projected onto the model's own
        // UV layout (unless the user has painted one).
        const std::vector<GR::RsbImage> images = LoadTextures(model, qob);
        static const std::map<std::string, const char*> stockLooks = {
            {"GR_PKM", "pk_mg_proxy"},
            {"GR_AN94", "ak_74_proxy"},
            {"GR_AN94GL", "ak_74_granatomet_proxy"},
            {"GR_Groza", "ak_74_su_proxy"},
            {"GR_Bizon", "ak_74_su_proxy"},
            {"GR_FAL", "m16_proxy"},   // black furniture
            {"GR_PSG1", "m16_proxy"},
            {"GR_M98", "m16_proxy"},
        };
        const auto lookIt = stockLooks.find(plan.className);
        const char* stockLook = lookIt == stockLooks.end() ? nullptr : lookIt->second;
        for (size_t ti = 0; stockLook && ti < model.textures.size(); ti++)
        {
            const std::string raw = Lower(fs::path(model.textures[ti].name).stem().string());
            if (!images[ti].rgba.empty() || !TextureOverride(raw, texPrefix).empty())
            {
                continue;
            }
            const fs::path dir = staging.parent_path() / "stockweapons";
            const std::vector<MLODW::WriterLod> stock = ReadStockModel(cwaDir, dir, stockLook);
            StockTextures bank(cwaDir, dir / "tex");
            const TextureLookup lookup = [&](const std::string& path) { return bank.Get(path); };
            const Picture baked =
                ProjectTexture(lods, options.texturePath(model.textures[ti].name), 1024, 1024, stock, lookup);
            if (baked.valid())
            {
                WriteBakedTexture(baked, staging / (texPrefix + ShortStem(model.textures[ti].name) + ".paa"),
                                  texPrefix + raw);
            }
        }
        // kept for stock models given this weapon's look (StockWeaponPlans)
        for (const auto& stockPlan : StockWeaponPlans)
        {
            if (stockPlan.lookOf && std::string(stockPlan.lookOf) == plan.className)
            {
                WeaponLook& look = GWeaponLooks[plan.className];
                look.lods = lods;
                for (size_t ti = 0; ti < model.textures.size(); ti++)
                {
                    Picture& p = look.textures[Lower(options.texturePath(model.textures[ti].name))];
                    p.width = images[ti].width, p.height = images[ti].height, p.rgba = images[ti].rgba;
                }
            }
        }

        // Firing options: rate of fire, rounds per pull, full auto, sound.
        std::vector<FireOption> fire;
        if (const GR::TextNode* selective = root.Child("Selective"))
        {
            for (const auto& option : selective->children)
            {
                FireOption f;
                auto attr = [&](const char* name) -> std::string
                {
                    auto it = option.attributes.find(name);
                    return it == option.attributes.end() ? "" : it->second;
                };
                f.rateOfFire = std::strtof(attr("RateOfFire").c_str(), nullptr);
                f.rounds = std::max(1, std::atoi(attr("RoundsPerPull").c_str()));
                f.fullAuto = attr("IsFullAuto") == "1";
                std::string wav = Lower(attr("StartSound"));
                fs::path src = wav.empty() ? fs::path() : FindInInstall(grDir, "Sound", wav);
                if (!src.empty())
                {
                    // written fresh: a copy would keep the install file's read-only attribute
                    auto sound = ReadFile(src);
                    std::ofstream(staging / "s" / wav, std::ios::binary)
                        .write(reinterpret_cast<const char*>(sound.data()), static_cast<std::streamsize>(sound.size()));
                    f.sound = "{\"\\gr\\s\\" + wav + "\",1,1}";
                }
                fire.push_back(f);
            }
        }
        // the AKs and the PP-19 Bizon fire single shots or full auto, no burst
        // (Ghost Recon gave the AKS-74U and the Bizon one)
        const std::string firing = plan.className;
        if ((firing.rfind("GR_AK", 0) == 0 || firing.rfind("GR_Bizon", 0) == 0) && fire.size() > 1)
        {
            fire.erase(std::remove_if(fire.begin(), fire.end(),
                                      [](const FireOption& f) { return f.rounds > 1 && !f.fullAuto; }),
                       fire.end());
        }

        // Accuracy: a fixed cone, whatever the stance, from the real weapon's
        // group size (WeaponGroupMoa); stance and movement show in sway and
        // recoil instead.
        std::string dispersion;
        if (float moa = WeaponGroupMoa(plan.className); moa > 0)
        {
            std::ostringstream d;
            d << moa * DispersionPerMoa;
            dispersion = d.str();
        }

        // Sight picture for aiming down sights, drawn after the real sight.
        std::string zoom = InheritedValue(gameConfig, plan.base, "opticsZoomMin");
        if (std::string(plan.base) == PistolBase)
        {
            zoom = "0.5";
        }
        std::string optics;
        float sightZoom = 0;
        if (plan.sight)
        {
            sightZoom = Sight(*plan.sight).zoom;
            float z = sightZoom > 0 ? sightZoom : zoom.empty() ? UnmagnifiedSightZoom : std::strtof(zoom.c_str(), nullptr);
            optics = WriteSight(staging, *plan.sight, z, file + "_sight");
        }

        const std::string name = std::string("\"") + plan.displayName + "\"";
        cfg << "\tclass " << plan.className << ": " << plan.base << "\n\t{\n"
            << "\t\tscopeWeapon=2;\n"
            << "\t\tmodel=\"\\gr\\w\\" << file << "\";\n"
            << "\t\tdisplayName=" << name << ";\n";
        if (picture)
        {
            cfg << "\t\tpicture=\"\\gr\\w\\" << file << "_pic.paa\";\n";
        }
        if (plan.extra)
        {
            cfg << plan.extra;
        }
        if (!optics.empty())
        {
            cfg << "\t\tmodelOptics=\"" << optics << "\";\n";
        }
        // iron sights the player sets for range (sightRangeMax: as far as the
        // rear sight goes); a weapon with an attachment menu sets it by optic
        if (plan.sight && !(FamilyOf(plan.className) && GBlendParts.count(plan.className)))
        {
            int rangeMax = 0;
            switch (*plan.sight)
            {
                case GR::SightKind::AK:
                case GR::SightKind::M249:
                case GR::SightKind::MG3:
                case GR::SightKind::M60: rangeMax = 1000; break;
                case GR::SightKind::M16: rangeMax = 800; break;
                case GR::SightKind::MP5: rangeMax = 400; break;
                default: break;
            }
            if (rangeMax > 0)
            {
                cfg << "\t\tsightRangeMax=" << rangeMax << ";\n";
            }
        }
        if (plan.sight && (*plan.sight == GR::SightKind::Reflex || *plan.sight == GR::SightKind::Aimpoint))
        {
            cfg << "\t\topticsGoggles=1;\n"; // a red dot: aimed through night vision goggles
        }
        if (sightZoom > 0)
        {
            cfg << "\t\topticsZoomMin=" << sightZoom << ";\n\t\topticsZoomMax=" << sightZoom << ";\n";
        }
        if (const ScopeSpec* scope = WeaponScope(plan.className))
        {
            if (sightZoom <= 0) // (a drawn sight has written its zoom)
            {
                std::ostringstream z;
                z << UnmagnifiedZoom / scope->magnification;
                cfg << "\t\topticsZoomMin=" << z.str() << ";\n\t\topticsZoomMax=" << z.str() << ";\n";
            }
            if (scope->modelOptics)
            {
                cfg << "\t\tmodelOptics=\"" << scope->modelOptics << "\";\n";
            }
            if (scope->extra)
            {
                cfg << scope->extra;
            }
        }
        // A stock launcher is its own magazine (no magazines[]): one derived from
        // it would take only rockets of its own name, so it takes the stock
        // launcher's (the rockets the soldiers carry).
        if (!plan.ownMagazine && std::string(plan.base).find("Launcher") != std::string::npos &&
            std::string(plan.base).find("GrenadeLauncher") == std::string::npos)
        {
            cfg << "\t\tmagazines[]={\"" << plan.base << "\"};\n";
        }
        // the rifles on stock magazines take their calibre's (the M4 CCO, and
        // the grenade launcher combos' rifle muzzles)
        if (std::string(plan.className) == "GR_M4CCO")
        {
            cfg << "\t\tmagazines[]={" << MagazineList("M4") << "};\n";
        }
        if (std::string(plan.base) == "M16GrenadeLauncher")
        {
            cfg << "\t\tclass M16Muzzle: M16\n\t\t{\n\t\t\tmagazines[]={" << MagazineList("M16") << "};\n\t\t};\n";
        }
        if (std::string(plan.base) == "AK74GrenadeLauncher")
        {
            cfg << "\t\tclass AK74Muzzle: AK74\n\t\t{\n\t\t\tmagazines[]={" << MagazineList("AK74") << "};\n\t\t};\n";
        }
        const bool rpk = std::string(plan.className) == "GR_RPK74";
        if (plan.ownMagazine)
        {
            const std::string magazineName = rpk ? "\"RPK-74 45-round\"" : name;
            cfg << "\t\tscopeMagazine=2;\n"
                << "\t\tdisplayNameMagazine=" << magazineName << ";\n"
                << "\t\tshortNameMagazine=" << magazineName << ";\n"
                << "\t\tmagazines[]={" << MagazineList(plan.className) << "};\n";
            if (rpk)
            {
                cfg << "\t\tloadoutCount=" << RpkMagazines << ";\n";
            }
            std::string capacity = root.ChildText("MagazineCapacity");
            std::string velocity = root.ChildText("VelocityCoefficient0");
            if (plan.capacity > 0)
            {
                capacity = std::to_string(plan.capacity);
            }
            if (plan.velocity > 0)
            {
                std::ostringstream v;
                v << plan.velocity;
                velocity = v.str();
            }
            if (!capacity.empty())
            {
                cfg << "\t\tcount=" << capacity << ";\n";
            }
            if (!velocity.empty())
            {
                cfg << "\t\tinitSpeed=" << velocity << ";\n";
            }
            cfg << BulletDragLine(plan.className);
        }
        for (const char* zeroed : ZeroedAt100)
        {
            if (std::string(plan.className) == zeroed)
            {
                cfg << "\t\tzeroRange=100;\n";
            }
        }

        const std::string modesFrom = cfg.str(); // (the modes' text kept for attachment variants)
        // Firing modes from Ghost Recon's options, each on the base weapon's
        // matching mode (or its first one) for ammunition, recoil and AI.
        const bool baseHasModes = !InheritedBody(gameConfig, plan.base, "Single").empty();
        auto modeValues = [&](const FireOption& f, const std::string& label, bool ownSound)
        {
            std::vector<std::pair<std::string, std::string>> v;
            v.push_back({"displayName", "\"" + label + "\""});
            if (f.rateOfFire > 0)
            {
                std::ostringstream r;
                r << 60.0f / f.rateOfFire;
                v.push_back({"reloadTime", r.str()});
            }
            if (!dispersion.empty())
            {
                v.push_back({"dispersion", dispersion});
            }
            if (ownSound && !f.sound.empty())
            {
                v.push_back({"sound[]", f.sound});
                v.push_back({"soundContinuous", f.fullAuto ? "1" : "0"});
            }
            return v;
        };
        if (!plan.ownMagazine)
        {
            // launchers and grenade-launcher combos keep the base's firing
        }
        else if (baseHasModes && !fire.empty())
        {
            std::vector<std::string> names;
            for (const auto& f : fire)
            {
                std::string mode = f.fullAuto ? "FullAuto" : f.rounds > 1 ? "Burst" : "Single";
                std::string label = plan.displayName;
                label += f.fullAuto ? " (auto)" : f.rounds > 1 ? " (burst)" : "";
                std::vector<std::string> body = InheritedBody(gameConfig, plan.base, mode.c_str());
                for (const char* fallback : {"Single", "Burst", "FullAuto"})
                {
                    if (body.empty())
                    {
                        body = InheritedBody(gameConfig, plan.base, fallback);
                    }
                }
                std::string cls = mode;
                for (int n = 2; std::find(names.begin(), names.end(), cls) != names.end(); n++)
                {
                    cls = mode + std::to_string(n);
                }
                names.push_back(cls);
                auto values = modeValues(f, label, true);
                values.push_back({"burst", f.fullAuto ? "1" : std::to_string(f.rounds)});
                values.push_back({"autoFire", f.fullAuto ? "1" : "0"});
                cfg << "\t\tclass " << cls << "\n\t\t{\n";
                WriteBody(cfg, body, values, "\t\t\t");
                cfg << "\t\t};\n";
            }
            cfg << "\t\tmodes[]={";
            for (size_t i = 0; i < names.size(); i++)
            {
                cfg << (i ? "," : "") << "\"" << names[i] << "\"";
            }
            cfg << "};\n";
        }
        else if (std::string(plan.className) == "GR_M249")
        {
            // The M249's gas regulator for a mode switch: normal (about 750
            // rounds a minute) and adverse (about 1000, for a fouled or cold
            // gun); both full auto, on the M4's automatic fire (5.56 mm;
            // the M16 has none, and a mode without its ammo does not fire).
            // (its GasSelector... parts show the setting: WeaponType::ShowParts)
            FireOption f = fire.empty() ? FireOption{} : fire.front();
            f.fullAuto = true;
            std::vector<std::string> body = InheritedBody(gameConfig, "M4", "FullAuto");
            const struct
            {
                const char* mode;
                const char* label;
                float rate;
            } gas[] = {{"Normal", "M249 SAW (normal gas)", 750}, {"Adverse", "M249 SAW (adverse gas)", 1000}};
            for (const auto& g : gas)
            {
                FireOption setting = f;
                setting.rateOfFire = g.rate;
                auto values = modeValues(setting, g.label, true);
                // its burst is one recording looped (soundContinuous), at the
                // rate it was recorded: played faster (and so higher) as the
                // rate goes up, the adverse setting sounds the faster gun
                for (auto& [key, value] : values)
                {
                    const size_t end = value.rfind('}'), comma = value.rfind(',', end);
                    if (key == "sound[]" && end != std::string::npos && comma != std::string::npos)
                    {
                        std::ostringstream pitch;
                        pitch << g.rate / gas[0].rate;
                        value = value.substr(0, comma + 1) + pitch.str() + "}";
                    }
                }
                values.push_back({"burst", "1"});
                values.push_back({"autoFire", "1"});
                cfg << "\t\tclass " << g.mode << "\n\t\t{\n";
                WriteBody(cfg, body, values, "\t\t\t");
                cfg << "\t\t};\n";
            }
            cfg << "\t\tmodes[]={\"Normal\",\"Adverse\"};\n";
        }
        else
        {
            // single-mode weapons (machine guns, sniper rifles, pistols)
            FireOption f = fire.empty() ? FireOption{} : fire.front();
            const bool m60 = std::string(plan.className) == "GR_M60";
            if (m60)
            {
                f.rateOfFire = M60Rate;
            }
            for (auto [key, value] : modeValues(f, plan.displayName, true))
            {
                // the M60 on the M240's data: the stock M60's own report
                if (m60 && key == "sound[]")
                {
                    value = "{\"Weapons\\M60mgun\",3.16228,1}";
                }
                else if (m60 && key == "soundContinuous")
                {
                    value = "0";
                }
                // Ghost Recon gave the M240 the M249's burst: the M240 fires
                // the stock M60's report instead (made deeper and snappier,
                // WriteHeavyMgReport), a short single shot each round (so at
                // its own rate)
                const bool m240 = std::string(plan.className).rfind("GR_M240", 0) == 0;
                if (m240 && key == "sound[]")
                {
                    static const bool heavy = WriteHeavyMgReport(cwaDir, staging.parent_path() / "stocksounds",
                                                                 staging / "s" / "m240_report.wav");
                    value = heavy ? "{\"\\gr\\s\\m240_report.wav\",3.16228,1}" : "{\"Weapons\\M60mgun\",3.16228,0.85}";
                }
                else if (m240 && key == "soundContinuous")
                {
                    value = "0";
                }
                if (key != "displayName")
                {
                    cfg << "\t\t" << key << "=" << value << ";\n";
                }
            }
        }
        GModeText[plan.className] = cfg.str().substr(modesFrom.size());
        // a weapon with attachments: its parts, and those its own combination hides
        if (const auto parts = GBlendParts.find(plan.className); parts != GBlendParts.end())
        {
            cfg << "\t\tpartSelections[]={" << QuotedList(parts->second) << "};\n";
            if (const auto shown = MagazineParts.find(plan.className); shown != MagazineParts.end())
            {
                std::vector<std::string> pairs;
                for (const auto& [part, magazine] : shown->second)
                {
                    if (std::find(parts->second.begin(), parts->second.end(), part) != parts->second.end())
                    {
                        pairs.push_back(part);
                        pairs.push_back(magazine);
                    }
                }
                cfg << "\t\tpartMagazines[]={" << QuotedList(pairs) << "};\n";
            }
            if (const AttachmentFamily* family = FamilyOf(plan.className))
            {
                cfg << "\t\thiddenSelections[]={"
                    << QuotedList(HiddenParts(*family, BaseCombination(*family), parts->second)) << "};\n";
                for (const AttachmentOption* o : BaseCombination(*family))
                {
                    if (o->config)
                    {
                        cfg << o->config;
                    }
                }
            }
            else
            {
                // no attachment menu: the attachments modelled for it left off
                // (but the night sight of the night-sight version), and a
                // suppressor only on the suppressed version
                const std::string cls = plan.className;
                const bool suppressed = cls.size() > 2 && cls.compare(cls.size() - 2, 2, "SD") == 0;
                const bool nightSight = cls.size() > 2 && cls.compare(cls.size() - 2, 2, "NV") == 0;
                std::vector<std::string> hidden;
                for (const std::string& part : parts->second)
                {
                    const bool attachment = part.rfind("att_", 0) == 0;
                    if ((attachment && !(nightSight && part == "att_optic_anpvs4")) ||
                        (part.find("suppressor") != std::string::npos && !suppressed))
                    {
                        hidden.push_back(part);
                    }
                }
                cfg << "\t\thiddenSelections[]={" << QuotedList(hidden) << "};\n";
            }
        }
        cfg << "\t};\n";
        if (rpk)
        {
            cfg << "\tclass " << RpkDrum << ": " << plan.className << "\n\t{\n\t\tscopeWeapon=0;\n\t\tscopeMagazine=2;\n"
                << "\t\tdisplayNameMagazine=\"RPK-74 drum\";\n\t\tshortNameMagazine=\"RPK-74 drum\";\n"
                << "\t\tcount=" << RpkDrumRounds << ";\n\t\tloadoutCount=" << RpkDrums << ";\n\t};\n";
        }
        if (std::string(plan.className) == "GR_AK47")
        {
            cfg << "\tclass " << AkmSubsonic << ": " << plan.className << "\n\t{\n\t\tscopeWeapon=0;\n\t\tscopeMagazine=2;\n"
                << "\t\tdisplayNameMagazine=\"AKM subsonic\";\n\t\tshortNameMagazine=\"AKM subsonic\";\n"
                << AkmSubsonicLines << "\t};\n";
        }
        converted++;
        std::cout << "  " << plan.gun << " -> " << plan.className << " (" << qob.filename().string() << ")"
                  << std::endl;
    }
    std::string attachmentMenu;
    cfg << BuildAttachmentFamilies(staging, gameConfig, attachmentMenu);
    cfg << BuildStockWeapons(cwaDir, staging);
    GM2PartModels = BuildM2Parts(cwaDir, staging, staging.parent_path() / "m2parts");
    GCarlGustafConfig = BuildCarlGustaf(cwaDir, staging, staging.parent_path() / "carlgustaf");
    GLawConfig = BuildLaw(cwaDir, staging, staging.parent_path() / "law");
    cfg << BuildCrewServedParts();
    cfg << "};\n";
    // The stock models' muzzle flash ("zasleh") is hidden between shots by
    // its own sections, which a model only gets from CfgModels (by file name):
    // the scaled copies are weapons like their originals.
    cfg << "class CfgModels\n{\n\tclass Default\n\t{\n\t};\n\tclass Weapon: Default\n\t{\n\t\tsections[]={\"zasleh\"};\n\t};\n";
    for (const auto& plan : StockWeaponPlans)
    {
        cfg << "\tclass " << Lower(std::string(plan.className).substr(3)) << "s: Weapon\n\t{\n\t};\n";
    }
    // the goggles' two states, hidden by turns (BuildGoggles)
    cfg << "\tclass nvg_proxy: Default\n\t{\n\t\tsections[]={\"pvs-7raised\",\"pvs-7deployed\"};\n\t};\n";
    // the Carl Gustav's parts, shown by turns as it is reloaded (BuildCarlGustaf)
    if (!GCarlGustafParts.empty())
    {
        cfg << "\tclass carlgustaf84: Weapon\n\t{\n\t\tsections[]={\"zasleh\"";
        for (const auto& p : GCarlGustafParts)
        {
            cfg << ",\"" << p << "\"";
        }
        cfg << "};\n\t};\n";
    }
    // the medium-mount M2 (BuildM2Medium): a vehicle's sections, its muzzle flash among them
    // (the belt-fed guns' box and belt rounds too: hidden as the belt runs out
    // and while a box is changed, Tank::Animate)
    std::string beltSections = "\"cislo\",\"grupa\",\"side\",\"sektor\",\"clan\",\"podsvit pristroju\",\"poskozeni\","
                               "\"L svetlo\",\"P svetlo\",\"zasleh\",\"ammobox\"";
    for (int n = 1; n <= 20; n++)
    {
        beltSections += ",\"round" + std::to_string(n) + "\"";
    }
    cfg << "\tclass Vehicle: Default\n\t{\n\t};\n\tclass m2_medium: Vehicle\n\t{\n\t\tsections[]={" << beltSections
        << "};\n\t};\n\tclass nsv: Vehicle\n\t{\n\t\tsections[]={" << beltSections
        << "};\n\t};\n\tclass ags17: Vehicle\n\t{\n\t\tsections[]={" << beltSections << "};\n\t};\n";
    // the T-72: its commander's NSV and cupola, stowed or turned round with him
    // out (Tank::Animate shows the one for his hatch)
    // the Mi-8's door NSV: its box and belt
    cfg << "\tclass Helicopter\n\t{\n\t};\n\tclass gr_mi8: Helicopter\n\t{\n\t\tsectionsInherit=\"Helicopter\";\n"
           "\t\tsections[]={\"ammobox\"";
    for (int n = 1; n <= 20; n++)
    {
        cfg << ",\"round" << n << "\"";
    }
    cfg << "};\n\t};\n";
    cfg << "\tclass Tank: Vehicle\n\t{\n\t};\n\tclass t72: Tank\n\t{\n\t\tsectionsInherit=\"Tank\";\n"
           "\t\tsections[]={\"nsv_in\",\"nsv_out\",\"cupola_in\",\"cupola_out\"};\n\t};\n";
    // the parts of the weapons with attachments: hidden by sections of their own
    for (const auto& [weapon, parts] : GBlendParts)
    {
        std::vector<std::string> sections{"zasleh"};
        sections.insert(sections.end(), parts.begin(), parts.end());
        cfg << "\tclass " << Lower(weapon.substr(3)) << ": Weapon\n\t{\n\t\tsections[]={" << QuotedList(sections)
            << "};\n\t};\n";
    }
    cfg << "};\n";
    // The launchers' grenade (the M203's, shared by the GP-25) arms as the M406's
    // M550 fuze does, 14 to 27 m out, short of that a dud; the AGS-17's VOG-17M
    // 10 to 60 m (GR_VOG17); not what derives from it to be thrown or to light
    // (hand and smoke grenades, flares) nor the mortar's shell
    const std::string ammoHead = "class CfgAmmo\n{\n\tclass Default\n\t{\n\t};\n";
    const std::string arming = "\tclass Grenade: Default\n\t{\n\t\tarmDistance[]={14,27};\n\t};\n"
                               "\tclass GR_VOG17: Grenade\n\t{\n\t\tarmDistance[]={10,60};\n\t};\n"
                               "\tclass GrenadeHand: Grenade\n\t{\n\t\tarmDistance=0;\n\t};\n"
                               "\tclass MortarShell: Grenade\n\t{\n\t\tarmDistance=0;\n\t};\n"
                               "\tclass Flare: Grenade\n\t{\n\t\tarmDistance=0;\n\t};\n";
    if (const size_t at = attachmentMenu.find(ammoHead); at != std::string::npos)
    {
        attachmentMenu.insert(at + ammoHead.size(), arming);
    }
    else
    {
        attachmentMenu += ammoHead + arming + "};\n";
    }
    cfg << attachmentMenu;
    cfg << "class CfgGRBullets\n{\n\tcrack[]={" << QuotedList(WriteCrackSounds(staging / "s")) << "};\n"
        << WriteEchoSounds(cwaDir, staging.parent_path() / "stocksounds", staging / "s") << "};\n";
    GYakbBurst = WriteYakbBurst(cwaDir, staging.parent_path() / "stocksounds", staging / "s");
    std::cout << "Weapons: " << converted << std::endl;
    return cfg.str();
}

// A test mission on Everon: the player and, a few metres ahead and facing
// them, one Ghost Recon soldier standing, one crouched, one prone and one
// walking past. Each is its own group so nobody moves into formation.
void WriteTestMission(const fs::path& folder)
{
    fs::create_directories(folder);
    std::ofstream m(folder / "mission.sqm");
    const double x = 10880.7, z = 8705.3;
    struct Unit
    {
        double dx, dz;
        int azimut;
        const char* type;
        const char* extra;
        bool walk;
    };
    // The player is a stock soldier holding the Ghost Recon M16 (first-person
    // check); the others show the Ghost Recon kits.
    const std::string player = "\t\t\t\t\tplayer=\"PLAYER COMMANDER\";\n\t\t\t\t\tinit=\"removeAllWeapons this; "
                               "this addMagazine \"\"GR_M16\"\"; this addMagazine \"\"GR_M16\"\"; "
                               "this addWeapon \"\"GR_M16\"\"\";\n";
    // "stop" keeps a lone AI leader from wandering off, which would override the
    // stance it is told to hold ("Middle" = crouched, an engine addition)
    const char* standing = "\t\t\t\t\tinit=\"this stop true\";\n";
    const char* crouched = "\t\t\t\t\tinit=\"this stop true; this setUnitPos \"\"Middle\"\"\";\n";
    const char* prone = "\t\t\t\t\tinit=\"this stop true; this setUnitPos \"\"Down\"\"\";\n";
    const Unit units[] = {
        {0, 0, 0, "SoldierWB", player.c_str(), false},   {-2.5, 5, 180, "GR_US_Rifleman", standing, false},
        {-0.8, 5, 180, "GR_US_Sniper", crouched, false}, {0.8, 5, 180, "GR_US_Gunner", prone, false},
        {2.5, 8, 90, "GR_US_Demolitions", "", true},
    };
    const int count = static_cast<int>(sizeof(units) / sizeof(units[0]));
    // Addon classes are locked unless the mission lists their addon.
    m << "version=11;\nclass Mission\n{\n\taddOns[]={\"GhostRecon\"};\n\taddOnsAuto[]={\"GhostRecon\"};\n"
         "\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n\tclass Groups\n\t{\n\t\titems="
      << count << ";\n";
    for (int i = 0; i < count; i++)
    {
        const Unit& u = units[i];
        m << "\t\tclass Item" << i << "\n\t\t{\n\t\t\tside=\"WEST\";\n\t\t\tclass Vehicles\n\t\t\t{\n\t\t\t\titems=1;\n"
          << "\t\t\t\tclass Item0\n\t\t\t\t{\n"
          << "\t\t\t\t\tposition[]={" << x + u.dx << ",0," << z + u.dz << "};\n"
          << "\t\t\t\t\tazimut=" << u.azimut << ";\n\t\t\t\t\tid=" << i << ";\n\t\t\t\t\tside=\"WEST\";\n"
          << "\t\t\t\t\tvehicle=\"" << u.type << "\";\n\t\t\t\t\tleader=1;\n\t\t\t\t\tskill=0.6;\n"
          << u.extra << "\t\t\t\t};\n\t\t\t};\n";
        if (u.walk)
        {
            m << "\t\t\tclass Waypoints\n\t\t\t{\n\t\t\t\titems=1;\n\t\t\t\tclass Item0\n\t\t\t\t{\n"
              << "\t\t\t\t\tposition[]={" << x + 60 << ",0," << z + u.dz << "};\n\t\t\t\t\ttype=\"MOVE\";\n"
              << "\t\t\t\t\tspeed=\"LIMITED\";\n\t\t\t\t};\n\t\t\t};\n";
        }
        m << "\t\t};\n";
    }
    m << "\t};\n};\n";
    m << "class Intro\n{\n\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n};\n";
    m << "class OutroWin\n{\n\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n};\n";
    m << "class OutroLoose\n{\n\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n};\n";
}

bool RecamouflagedBody(const GR::Model& character, const fs::path& chr, GR::CamoPattern jacket,
                       GR::CamoPattern trousers, uint32_t seed, std::string& bodyName, GR::RsbImage& body,
                       std::vector<GR::UniformPart>* maskOut);

// A Ghost Recon face's blinking picture (<face>_blink.rsb; Island Thunder's
// <face>_blink_cuba.rsb), looked for as the model's textures are; empty if none.
fs::path BlinkPicture(const fs::path& model, const std::string& face)
{
    std::string stem = fs::path(face).stem().string();
    const std::string ext = fs::path(face).extension().string();
    std::string blink = stem + "_blink" + ext;
    const std::string cuba = "_cuba";
    if (stem.size() > cuba.size() && Lower(stem.substr(stem.size() - cuba.size())) == cuba)
    {
        blink = stem.substr(0, stem.size() - cuba.size()) + "_blink" + cuba + ext;
    }
    return FindTexture(model, FindInstallRoot(model), blink);
}

// Converts a Ghost Recon character (and its _a/_b detail levels) into the
// soldier model `name`.p3d in the staging folder, with its textures named
// gr\<prefix><texture>. Returns the most detailed level; every Ghost Recon
// character shares the same 21-bone skeleton, so its animations fit them all.
// The helmet's chin strap, which Ghost Recon's US soldiers lack (the
// specialists have one painted on their faces): a band of webbing from under
// the helmet's rim at the temples, down the cheeks and under the chin, laid
// over the face (the points of `faceTextures`' faces) with `segments` lengths.
// It moves with the head ("hlava") and its chin with the jaw ("spodni ret")
// when he talks.
const char* const ChinStrapTexture = "gr\\chinstrap.paa";

void WriteChinStrapTexture(const fs::path& staging)
{
    // olive drab webbing, darker at its edges, its weave across
    const int w = 16, h = 8;
    std::vector<uint8_t> rgba(w * h * 4);
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            const float edge = (y == 0 || y == h - 1) ? 0.6f : 1.0f;
            const float weave = (x % 2) ? 0.92f : 1.0f;
            const float k = edge * weave;
            uint8_t* p = &rgba[(y * w + x) * 4];
            p[0] = static_cast<uint8_t>(70 * k);
            p[1] = static_cast<uint8_t>(68 * k);
            p[2] = static_cast<uint8_t>(46 * k);
            p[3] = 255;
        }
    }
    const fs::path dst = staging / "chinstrap.paa";
    if (!Poseidon::PAAEncoder::WritePAA(dst.string(), Poseidon::Image::FromRGBA(w, h, rgba),
                                        Poseidon::PixelFormat::DXT1))
    {
        throw std::runtime_error("cannot write " + dst.string());
    }
}

bool AddChinStrap(Poseidon::Asset::Formats::MLOD::WriterLod& lod, const std::set<std::string>& faceTextures,
                  int segments)
{
    using Point = Poseidon::Asset::Formats::MLOD::WriterLod::Point;
    struct V
    {
        float x, y, z;
    };
    auto sub = [](V a, V b) { return V{a.x - b.x, a.y - b.y, a.z - b.z}; };
    auto add = [](V a, V b) { return V{a.x + b.x, a.y + b.y, a.z + b.z}; };
    auto mul = [](V a, float k) { return V{a.x * k, a.y * k, a.z * k}; };
    auto dot = [](V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    auto cross = [](V a, V b) { return V{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    auto norm = [&](V a)
    {
        const float l = std::sqrt(dot(a, a));
        return l > 1e-6f ? mul(a, 1 / l) : a;
    };

    // the head: the face's points that move with the head bone
    const Poseidon::Asset::Formats::MLOD::WriterSelection* head = nullptr;
    const Poseidon::Asset::Formats::MLOD::WriterSelection* jaw = nullptr;
    for (const auto& s : lod.selections)
    {
        if (s.name == "hlava")
        {
            head = &s;
        }
        if (s.name == "spodni ret")
        {
            jaw = &s;
        }
    }
    if (!head || !jaw)
    {
        return false;
    }
    std::vector<bool> isHead(lod.points.size(), false);
    for (const auto& f : lod.faces)
    {
        if (faceTextures.count(Lower(f.texture)))
        {
            for (const auto& v : f.vertices)
            {
                isHead[v.point] = head->pointWeights[v.point] >= 0.5f;
            }
        }
    }
    std::vector<V> pts;
    V lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (size_t i = 0; i < lod.points.size(); i++)
    {
        if (isHead[i])
        {
            const V p{lod.points[i].x, lod.points[i].y, lod.points[i].z};
            pts.push_back(p);
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
    }
    // forward: towards the mouth from the head's middle, along X or Z
    V mouth{0, 0, 0};
    int mouthCount = 0;
    for (size_t i = 0; i < lod.points.size(); i++)
    {
        if (jaw->pointWeights[i] > 0 && isHead[i])
        {
            mouth = add(mouth, V{lod.points[i].x, lod.points[i].y, lod.points[i].z});
            mouthCount++;
        }
    }
    if (pts.size() < 20 || mouthCount == 0)
    {
        return false;
    }
    mouth = mul(mouth, 1.0f / mouthCount);
    // (a head is about 0.2 m across: far wider, the face's texture covers more
    // than the head, as Island Thunder's does; measured around the mouth then)
    const V mid = mul(add(lo, hi), 0.5f);
    const V toMouth = sub(mouth, mid);
    const V up{0, 1, 0};
    const V forward = std::fabs(toMouth.x) > std::fabs(toMouth.z) ? V{toMouth.x > 0 ? 1.0f : -1.0f, 0, 0}
                                                                  : V{0, 0, toMouth.z > 0 ? 1.0f : -1.0f};
    const V side = cross(up, forward);
    const float mouthSide = dot(mouth, side);
    std::vector<V> near;
    for (const V& p : pts)
    {
        if (std::fabs(dot(p, side) - mouthSide) < 0.12f && std::fabs(dot(sub(p, mouth), forward)) < 0.16f &&
            p.y < mouth.y + 0.14f)
        {
            near.push_back(p);
        }
    }
    // the chin's bottom: the lowest point in front, on the middle line
    const float mouthForward = dot(mouth, forward);
    V chin = mouth;
    for (const V& p : near)
    {
        if (std::fabs(dot(p, side) - mouthSide) < 0.025f && dot(p, forward) > mouthForward - 0.04f && p.y < chin.y)
        {
            chin = p;
        }
    }
    // the strap's top: under the helmet's rim, a little behind the mouth, 10 cm
    // above the chin
    const float topY = chin.y + 0.10f;
    const V top = add(add(mul(side, mouthSide), mul(forward, mouthForward - 0.075f)), V{0, topY, 0});
    const V down = norm(sub(chin, top));
    const V normal = norm(cross(side, down)); // across the strap
    const float halfWidth = 0.008f;
    const float lift = 0.004f;                // off the skin
    // each length's point: as far out from the top's middle as the face is
    // (the farthest face point near that direction), else on an ellipse
    std::vector<V> centre(segments + 1);
    std::vector<V> outward(segments + 1);
    const float depth = std::sqrt(dot(sub(chin, top), sub(chin, top)));
    for (int i = 0; i <= segments; i++)
    {
        const float a = -1.5708f + 3.14159f * i / segments;
        const V dir = norm(add(mul(side, std::sin(a)), mul(down, std::cos(a))));
        float reach = 0;
        for (const V& p : near)
        {
            const V d = sub(p, top);
            if (std::fabs(dot(d, normal)) > 0.015f)
            {
                continue;
            }
            const float along = dot(d, dir);
            const float off = std::sqrt(std::max(dot(d, d) - along * along, 0.0f));
            if (along > 0 && off < along * 0.2f)
            {
                reach = std::max(reach, along);
            }
        }
        if (reach <= 0)
        {
            const float ex = 0.08f * std::sin(a), ey = depth * std::cos(a);
            reach = std::sqrt(ex * ex + ey * ey);
        }
        centre[i] = add(top, mul(dir, reach + lift));
        outward[i] = dir;
    }
    // smooth out single-point bumps
    std::vector<V> smooth = centre;
    for (int i = 1; i < segments; i++)
    {
        smooth[i] = add(mul(centre[i], 0.5f), mul(add(centre[i - 1], centre[i + 1]), 0.25f));
    }

    const int firstPoint = static_cast<int>(lod.points.size());
    const int firstNormal = static_cast<int>(lod.normals.size());
    const size_t firstFace = lod.faces.size();
    float length = 0;
    std::vector<float> u(segments + 1, 0);
    for (int i = 0; i <= segments; i++)
    {
        if (i > 0)
        {
            const V d = sub(smooth[i], smooth[i - 1]);
            length += std::sqrt(dot(d, d));
        }
        u[i] = length / 0.03f; // the weave repeats every 3 cm
        for (float s : {-1.0f, 1.0f})
        {
            const V p = add(smooth[i], mul(normal, s * halfWidth));
            lod.points.push_back(Point{p.x, p.y, p.z, 0});
        }
        lod.normals.push_back({outward[i].x, outward[i].y, outward[i].z});
        lod.normals.push_back({-outward[i].x, -outward[i].y, -outward[i].z});
    }
    for (int i = 0; i < segments; i++)
    {
        const int a = firstPoint + 2 * i, b = a + 1, c = a + 3, d = a + 2;
        const int out = firstNormal + 2 * i, in = out + 1;
        using WV = Poseidon::Asset::Formats::MLOD::WriterVertex;
        Poseidon::Asset::Formats::MLOD::WriterFace face;
        face.texture = ChinStrapTexture;
        // both sides (it is seen from outside, whichever way it winds)
        face.vertices = {WV{a, out, u[i], 0}, WV{b, out, u[i], 1}, WV{c, out + 2, u[i + 1], 1},
                         WV{d, out + 2, u[i + 1], 0}};
        lod.faces.push_back(face);
        face.vertices = {WV{d, in + 2, u[i + 1], 0}, WV{c, in + 2, u[i + 1], 1}, WV{b, in, u[i], 1},
                         WV{a, in, u[i], 0}};
        lod.faces.push_back(face);
    }
    for (auto& s : lod.selections)
    {
        s.pointWeights.resize(lod.points.size(), 0.0f);
        s.faces.resize(lod.faces.size(), false);
        if (s.name == "hlava" || s.name == "spodni ret")
        {
            for (size_t p = firstPoint; p < lod.points.size(); p++)
            {
                // the jaw: the strap under the chin, fading out up the cheeks
                const float jawWeight = std::clamp((chin.y + 0.035f - lod.points[p].y) / 0.025f, 0.0f, 1.0f);
                s.pointWeights[p] = s.name == "hlava" ? 1.0f : jawWeight;
            }
            if (s.name == "hlava")
            {
                std::fill(s.faces.begin() + firstFace, s.faces.end(), true);
            }
        }
    }
    return true;
}

// The stock US pilot's flight helmet and visor (data3d\mc pilotw2.p3d, its
// most detailed LOD: the head's faces with the helmet's and the visor's
// textures), for the Ghost Recon pilots (AddPilotHelmet), and the stock head's
// face (its xicht texture) it is fitted by.
struct PilotHelmet
{
    std::vector<Poseidon::Asset::Formats::MLOD::WriterFace> faces;
    std::vector<Poseidon::Asset::Formats::MLOD::WriterLod::Point> points;
    std::vector<Poseidon::Asset::Formats::MLOD::WriterLod::Normal> normals;
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}; // the stock face
    float forward = 1; // the stock head's forward along Z (where the visor is)
    std::vector<Poseidon::Asset::Formats::MLOD::WriterLod::Point> face; // the stock face's points
};
PilotHelmet GPilotHelmet;

void LoadPilotHelmet(const fs::path& cwaDir, const fs::path& work)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    GPilotHelmet = PilotHelmet();
    const fs::path out = work / "pilothelmet";
    fs::create_directories(out);
    PboCommand::Extract((cwaDir / "Dta" / "Data3D.pbo").string(), out.string(), "mc pilotw2");
    const fs::path model = out / "mc pilotw2.p3d";
    if (!fs::exists(model))
    {
        std::cerr << "  warning: no stock pilot model, the Ghost Recon pilots go bare-headed" << std::endl;
        return;
    }
    auto lods = MLOD::OdolToMlod(model.string());
    const MLOD::WriterLod* detailed = nullptr;
    for (const auto& lod : lods)
    {
        if (lod.resolution < 900 && (!detailed || lod.resolution < detailed->resolution))
        {
            detailed = &lod;
        }
    }
    if (!detailed)
    {
        return;
    }
    const MLOD::WriterSelection* head = nullptr;
    for (const auto& s : detailed->selections)
    {
        head = s.name == "hlava" ? &s : head;
    }
    if (!head)
    {
        return;
    }
    std::map<int, int> copied;
    float visorZ = 0, midZ = 0;
    int visorN = 0, faceN = 0;
    for (size_t f = 0; f < detailed->faces.size(); f++)
    {
        const auto& face = detailed->faces[f];
        bool inHead = f < head->faces.size() && head->faces[f];
        for (const auto& v : face.vertices)
        {
            inHead = inHead && head->pointWeights[v.point] >= 0.5f;
        }
        if (!inHead)
        {
            continue;
        }
        const std::string t = Lower(fs::path(face.texture).stem().string());
        if (t.find("xicht") != std::string::npos)
        {
            for (const auto& v : face.vertices)
            {
                const auto& p = detailed->points[v.point];
                const float c[3] = {p.x, p.y, p.z};
                for (int k = 0; k < 3; k++)
                {
                    GPilotHelmet.lo[k] = std::min(GPilotHelmet.lo[k], c[k]);
                    GPilotHelmet.hi[k] = std::max(GPilotHelmet.hi[k], c[k]);
                }
                midZ += p.z;
                GPilotHelmet.face.push_back(p);
                faceN++;
            }
            continue;
        }
        if (t != "00002mc_pilotw2" && t != "00000mc_pilotw2" && t != "civilista_bryle")
        {
            continue;
        }
        MLOD::WriterFace copy = face;
        for (auto& v : copy.vertices)
        {
            auto it = copied.find(v.point);
            if (it == copied.end())
            {
                it = copied.emplace(v.point, static_cast<int>(GPilotHelmet.points.size())).first;
                GPilotHelmet.points.push_back(detailed->points[v.point]);
            }
            if (t == "civilista_bryle")
            {
                visorZ += detailed->points[v.point].z;
                visorN++;
            }
            v.point = it->second;
            GPilotHelmet.normals.push_back(detailed->normals[v.normal]);
            v.normal = static_cast<int>(GPilotHelmet.normals.size()) - 1;
        }
        GPilotHelmet.faces.push_back(copy);
    }
    // which way the stock head faces: from its face's middle to its visor (the
    // stock pilot faces +X, not Z: the helmet turned so it faces +Z, as the
    // Ghost Recon heads it goes on are fitted along Z)
    if (faceN > 0 && visorN > 0)
    {
        float fx = 0, fz = 0, vx = 0, vz = 0;
        int vn = 0;
        for (const auto& p : GPilotHelmet.face)
        {
            fx += p.x / GPilotHelmet.face.size(), fz += p.z / GPilotHelmet.face.size();
        }
        for (const auto& face : GPilotHelmet.faces)
        {
            if (Lower(fs::path(face.texture).stem().string()) != "civilista_bryle")
            {
                continue;
            }
            for (const auto& v : face.vertices)
            {
                vx += GPilotHelmet.points[v.point].x, vz += GPilotHelmet.points[v.point].z, vn++;
            }
        }
        float dx = vn ? vx / vn - fx : 0, dz = vn ? vz / vn - fz : 1;
        // (snapped to the nearest axis)
        if (std::fabs(dx) > std::fabs(dz))
        {
            dx = dx > 0 ? 1.0f : -1.0f, dz = 0;
        }
        else
        {
            dz = dz > 0 ? 1.0f : -1.0f, dx = 0;
        }
        // turned about the vertical so (dx, dz) is +Z
        auto turn = [&](float& x, float& z)
        {
            const float nx = dz * x - dx * z, nz = dx * x + dz * z;
            x = nx, z = nz;
        };
        for (auto& p : GPilotHelmet.points)
        {
            turn(p.x, p.z);
        }
        for (auto& n : GPilotHelmet.normals)
        {
            turn(n.x, n.z);
        }
        for (int k = 0; k < 3; k++)
        {
            GPilotHelmet.lo[k] = 1e9f, GPilotHelmet.hi[k] = -1e9f;
        }
        for (auto& p : GPilotHelmet.face)
        {
            turn(p.x, p.z);
            const float c[3] = {p.x, p.y, p.z};
            for (int k = 0; k < 3; k++)
            {
                GPilotHelmet.lo[k] = std::min(GPilotHelmet.lo[k], c[k]);
                GPilotHelmet.hi[k] = std::max(GPilotHelmet.hi[k], c[k]);
            }
        }
        GPilotHelmet.forward = 1.0f;
        std::cout << "  the stock pilot faces " << (dx > 0 ? "+X" : dx < 0 ? "-X" : dz > 0 ? "+Z" : "-Z")
                  << ": his helmet turned to face +Z" << std::endl;
    }
    (void)visorZ;
    (void)midZ;
    std::cout << "  the stock pilot's helmet: " << GPilotHelmet.faces.size() << " faces" << std::endl;
}

// The stock pilot's helmet on a Ghost Recon head: its face (`faceTextures`,
// on the head bone) and the stock one lined up (middle, size across, which
// way it faces), the helmet a little larger than that so the hair stays in.
bool AddPilotHelmet(Poseidon::Asset::Formats::MLOD::WriterLod& lod, const std::set<std::string>& faceTextures)
{
    namespace MLOD = Poseidon::Asset::Formats::MLOD;
    const PilotHelmet& h = GPilotHelmet;
    if (h.faces.empty() || h.hi[0] <= h.lo[0])
    {
        return false;
    }
    int head = -1, lip = -1;
    for (size_t k = 0; k < lod.selections.size(); k++)
    {
        head = lod.selections[k].name == "hlava" ? static_cast<int>(k) : head;
        lip = lod.selections[k].name == "spodni ret" ? static_cast<int>(k) : lip;
    }
    if (head < 0)
    {
        return false;
    }
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    float lipZ = 0;
    int lipN = 0, n = 0;
    std::vector<MLOD::WriterLod::Point> headPts;
    for (size_t f = 0; f < lod.faces.size(); f++)
    {
        if (!faceTextures.count(Lower(lod.faces[f].texture)))
        {
            continue;
        }
        for (const auto& v : lod.faces[f].vertices)
        {
            if (lod.selections[head].pointWeights[v.point] < 0.5f)
            {
                continue;
            }
            const auto& p = lod.points[v.point];
            const float c[3] = {p.x, p.y, p.z};
            for (int k = 0; k < 3; k++)
            {
                lo[k] = std::min(lo[k], c[k]);
                hi[k] = std::max(hi[k], c[k]);
            }
            n++;
            headPts.push_back(p);
            if (lip >= 0 && lod.selections[lip].pointWeights[v.point] > 0)
            {
                lipZ += p.z;
                lipN++;
            }
        }
    }
    if (n < 20)
    {
        return false;
    }
    const float mid[3] = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
    const float smid[3] = {(h.lo[0] + h.hi[0]) / 2, (h.lo[1] + h.hi[1]) / 2, (h.lo[2] + h.hi[2]) / 2};
    const float forward = lipN > 0 ? (lipZ / lipN > mid[2] ? 1.0f : -1.0f) : h.forward;
    const float turn = forward == h.forward ? 1.0f : -1.0f; // half round about the vertical
    // fitted by the cranium (the top 12 cm of each head: the face texture
    // reaches down the neck on a Ghost Recon head): its middle and size across,
    // the scalp's top on the scalp's top, a little larger
    auto cranium = [](const std::vector<MLOD::WriterLod::Point>& pts, float top, float out[4])
    {
        out[0] = out[2] = 1e9f, out[1] = out[3] = -1e9f; // x lo, x hi, z lo, z hi
        for (const auto& p : pts)
        {
            if (p.y > top - 0.12f)
            {
                out[0] = std::min(out[0], p.x), out[1] = std::max(out[1], p.x);
                out[2] = std::min(out[2], p.z), out[3] = std::max(out[3], p.z);
            }
        }
    };
    float gr[4], st[4];
    cranium(headPts, hi[1], gr);
    cranium(h.face, h.hi[1], st);
    if (gr[1] <= gr[0] || st[1] <= st[0] || gr[3] <= gr[2] || st[3] <= st[2])
    {
        return false;
    }
    const float scale = ((gr[1] - gr[0]) / (st[1] - st[0]) + (gr[3] - gr[2]) / (st[3] - st[2])) * 0.5f * 1.07f;
    const float gx = (gr[0] + gr[1]) / 2, gz = (gr[2] + gr[3]) / 2, sx = (st[0] + st[1]) / 2, sz = (st[2] + st[3]) / 2;
    (void)mid;
    (void)smid;
    const int firstPoint = static_cast<int>(lod.points.size());
    const int firstNormal = static_cast<int>(lod.normals.size());
    for (const auto& p : h.points)
    {
        lod.points.push_back({gx + (p.x - sx) * scale * turn, hi[1] + 0.005f + (p.y - h.hi[1]) * scale,
                              gz + (p.z - sz) * scale * turn, 0});
    }
    for (const auto& nn : h.normals)
    {
        lod.normals.push_back({nn.x * turn, nn.y, nn.z * turn});
    }
    const size_t firstFace = lod.faces.size();
    for (MLOD::WriterFace face : h.faces)
    {
        for (auto& v : face.vertices)
        {
            v.point += firstPoint;
            v.normal += firstNormal;
        }
        // (OdolToMlod already winds the binarized stock model's faces the
        // editable way round: turned again, the helmet showed from inside)
        lod.faces.push_back(face);
    }
    for (auto& s : lod.selections)
    {
        s.pointWeights.resize(lod.points.size(), 0.0f);
        s.faces.resize(lod.faces.size(), false);
        if (s.name == "hlava")
        {
            std::fill(s.pointWeights.begin() + firstPoint, s.pointWeights.end(), 1.0f);
            std::fill(s.faces.begin() + firstFace, s.faces.end(), true);
        }
    }
    return true;
}

GR::Model BuildSoldier(const fs::path& chr, const std::string& name, const std::string& prefix, const fs::path& staging,
                       GR::CamoPattern jacket = GR::CamoPattern::None, GR::CamoPattern trousers = GR::CamoPattern::None,
                       uint32_t camoSeed = 0)
{
    std::vector<GR::Model> models;
    std::vector<fs::path> sources{chr};
    for (const char* suffix : {"_a", "_b"})
    {
        // the lower-detail versions: <name>_a.chr; Island Thunder's <name>_a_cuba.chr
        std::string stem = chr.stem().string();
        const std::string cuba = "_cuba";
        std::string lowerStem = stem + suffix;
        if (stem.size() > cuba.size() && Lower(stem.substr(stem.size() - cuba.size())) == cuba)
        {
            lowerStem = stem.substr(0, stem.size() - cuba.size()) + suffix + stem.substr(stem.size() - cuba.size());
        }
        fs::path lower = chr.parent_path() / (lowerStem + chr.extension().string());
        if (fs::exists(lower))
        {
            sources.push_back(lower);
        }
    }
    for (const auto& s : sources)
    {
        models.push_back(GR::ReadChr(ReadFile(s)));
    }
    // A specialist's head is his own, but his model names the soldiers' shared
    // face (head.rsb), which Ghost Recon swaps for his: his face instead, as
    // his lower-detail models name it (JackStone_head.rsb), or by his name
    // (Island Thunder's: Buzz_Gordon_head_cuba.rsb in Textures\faces)
    if (Lower(chr.parent_path().filename().string()) == "specialists")
    {
        std::string face;
        for (const auto& m : models)
        {
            for (const auto& t : m.textures)
            {
                const std::string n = Lower(t.name);
                if (face.empty() && n != "head.rsb" && n.size() > 9 && n.compare(n.size() - 9, 9, "_head.rsb") == 0)
                {
                    face = t.name;
                }
            }
        }
        if (face.empty())
        {
            std::string stem = Lower(chr.stem().string()), cuba;
            if (stem.size() > 5 && stem.compare(stem.size() - 5, 5, "_cuba") == 0)
            {
                stem.resize(stem.size() - 5);
                cuba = "_cuba";
            }
            std::string joined = stem;
            joined.erase(std::remove(joined.begin(), joined.end(), '_'), joined.end());
            const fs::path mods = chr.parent_path().parent_path().parent_path(); // Mods\<mod>
            for (const std::string& wanted : {stem + "_head" + cuba + ".rsb", joined + "_head" + cuba + ".rsb"})
            {
                std::error_code ec;
                for (auto it = fs::recursive_directory_iterator(mods, ec);
                     face.empty() && it != fs::recursive_directory_iterator(); ++it)
                {
                    if (it->is_regular_file() && Lower(it->path().filename().string()) == wanted)
                    {
                        face = it->path().filename().string();
                    }
                }
            }
        }
        if (!face.empty())
        {
            for (auto& m : models)
            {
                for (auto& t : m.textures)
                {
                    if (Lower(t.name) == "head.rsb")
                    {
                        t.name = face;
                    }
                }
            }
            std::cout << "  " << chr.filename().string() << ": face " << face << std::endl;
        }
    }
    std::vector<const GR::Model*> lodModels;
    for (const auto& m : models)
    {
        lodModels.push_back(&m);
    }
    GR::ConvertOptions options;
    options.scale = GR::CharacterScale;
    options.texturePath = [prefix](const std::string& texture)
    {
        std::string path = "gr\\" + prefix + ShortStem(texture) + ".paa";
        if (path.size() > 31)
        {
            throw std::runtime_error("texture path longer than 31 characters: " + path);
        }
        return path;
    };
    // Ghost Recon's pose looking through binoculars: where the left hand holds them
    // (the binoculars' proxy); <Ghost Recon>\Data\Motion, from Mods\<mod>\Character\<set>\<chr>
    GR::Animation binocularPose;
    {
        const fs::path bmf =
            chr.parent_path().parent_path().parent_path().parent_path().parent_path() / "Data" / "Motion" /
            "1006_tue_binoc_use_base.bmf";
        if (fs::exists(bmf))
        {
            binocularPose = GR::ReadBmf(ReadFile(bmf));
            options.binocularPose = &binocularPose;
        }
    }
    auto lods = GR::ToSoldierLods(lodModels, options);
    // The face (the HEAD material's texture: the soldiers' shared head.rsb, or a
    // specialist's own face): the engine dresses it in one of the class's
    // grFaces[], and swaps in its blinking picture while the eyes are shut
    std::set<std::string> faceTextures;
    std::vector<std::string> faceFiles;
    for (const auto& m : models)
    {
        for (const auto& obj : m.objects)
        {
            for (const auto& mesh : obj.meshes)
            {
                if (mesh.materialIndex < m.materials.size() && Lower(m.materials[mesh.materialIndex].name) == "head" &&
                    mesh.textureIndex >= 0 && mesh.textureIndex < static_cast<int>(m.textures.size()))
                {
                    const std::string& tex = m.textures[mesh.textureIndex].name;
                    if (faceTextures.insert(Lower(options.texturePath(tex))).second)
                    {
                        faceFiles.push_back(tex);
                    }
                }
            }
        }
    }
    // The mouth, for the engine's lip sync and expressions, found on the face
    // picture (every Ghost Recon face is laid out alike, the mouth across the
    // middle at 0.69 of the height): the lower lip and the chin ("spodni ret",
    // dropped as he speaks) and the mouth's corners ("lkoutek", "pkoutek").
    struct MouthPart
    {
        const char* name;
        float u0, u1, v0, v1;
    };
    static const MouthPart mouthParts[] = {
        {"spodni ret", 0.42f, 0.58f, 0.70f, 0.86f},
        {"lkoutek", 0.38f, 0.45f, 0.65f, 0.72f},
        {"pkoutek", 0.55f, 0.62f, 0.65f, 0.72f},
    };
    for (size_t l = 0; l < lods.size(); l++)
    {
        auto& lod = lods[l];
        Poseidon::Asset::Formats::MLOD::WriterSelection face;
        face.name = "gr_face";
        face.pointWeights.assign(lod.points.size(), 0.0f);
        face.faces.assign(lod.faces.size(), false);
        std::vector<Poseidon::Asset::Formats::MLOD::WriterSelection> mouth(std::size(mouthParts));
        for (size_t p = 0; p < mouth.size(); p++)
        {
            mouth[p].name = mouthParts[p].name;
            mouth[p].pointWeights.assign(lod.points.size(), 0.0f);
            mouth[p].faces.assign(lod.faces.size(), false);
        }
        bool any = false;
        for (size_t f = 0; f < lod.faces.size(); f++)
        {
            if (!faceTextures.count(Lower(lod.faces[f].texture)))
            {
                continue;
            }
            face.faces[f] = true;
            any = true;
            for (const auto& v : lod.faces[f].vertices)
            {
                face.pointWeights[v.point] = 1;
                for (size_t p = 0; p < mouth.size(); p++)
                {
                    const MouthPart& part = mouthParts[p];
                    if (v.u >= part.u0 && v.u <= part.u1 && v.v >= part.v0 && v.v <= part.v1)
                    {
                        mouth[p].pointWeights[v.point] = 1;
                    }
                }
            }
        }
        // Faces laid out otherwise (a specialist's own, Island Thunder's
        // officer's): the mouth found on the head instead, where it is on the
        // Ghosts' head (measured on the first soldier built, the rifleman), in
        // proportion to the head (from the chin to the nose tip).
        if (any)
        {
            struct HeadFrame
            {
                bool ok = false;
                float midX = 0, chinY = 0, noseF = 0, size = 1;
            };
            static float forwardSign = 0; // the model's forward along Z (+1 or -1)
            static std::array<std::array<float, 6>, std::size(mouthParts)> box{}; // s0 s1 u0 u1 f0 f1
            static bool calibrated = false;
            const Poseidon::Asset::Formats::MLOD::WriterSelection* headBone = nullptr;
            for (const auto& s : lod.selections)
            {
                if (s.name == "hlava")
                {
                    headBone = &s;
                }
            }
            std::vector<int> headPoints;
            for (size_t p = 0; p < lod.points.size(); p++)
            {
                if (face.pointWeights[p] > 0 && (!headBone || headBone->pointWeights[p] >= 0.5f))
                {
                    headPoints.push_back(static_cast<int>(p));
                }
            }
            auto frame = [&](float sign)
            {
                HeadFrame h;
                if (headPoints.size() < 20 || sign == 0)
                {
                    return h;
                }
                float sx = 0, sf = 0;
                for (int p : headPoints)
                {
                    sx += lod.points[p].x;
                    sf += lod.points[p].z * sign;
                }
                h.midX = sx / headPoints.size();
                const float midF = sf / headPoints.size();
                float noseY = 0;
                h.noseF = -1e9f;
                h.chinY = 1e9f;
                for (int p : headPoints)
                {
                    const auto& q = lod.points[p];
                    if (std::fabs(q.x - h.midX) < 0.02f && q.z * sign > h.noseF)
                    {
                        h.noseF = q.z * sign;
                        noseY = q.y;
                    }
                }
                for (int p : headPoints)
                {
                    const auto& q = lod.points[p];
                    if (std::fabs(q.x - h.midX) < 0.025f && q.z * sign > midF && q.y < h.chinY)
                    {
                        h.chinY = q.y;
                    }
                }
                h.size = noseY - h.chinY;
                h.ok = h.size > 0.02f && h.size < 0.2f;
                return h;
            };
            auto coords = [&](const HeadFrame& h, int p, float sign)
            {
                const auto& q = lod.points[p];
                return std::array<float, 3>{(q.x - h.midX) / h.size, (q.y - h.chinY) / h.size,
                                            (h.noseF - q.z * sign) / h.size};
            };
            if (!calibrated && name == "us_rifleman" && l == 0)
            {
                // which way the mouth faces, then each part's extent
                float mouthF = 0, allF = 0;
                int nm = 0;
                for (int p : headPoints)
                {
                    allF += lod.points[p].z;
                    if (mouth[0].pointWeights[p] > 0)
                    {
                        mouthF += lod.points[p].z;
                        nm++;
                    }
                }
                if (nm > 0)
                {
                    forwardSign = mouthF / nm > allF / headPoints.size() ? 1.0f : -1.0f;
                    const HeadFrame h = frame(forwardSign);
                    calibrated = h.ok;
                    for (size_t part = 0; part < mouth.size() && calibrated; part++)
                    {
                        auto& b = box[part];
                        b = {1e9f, -1e9f, 1e9f, -1e9f, 1e9f, -1e9f};
                        for (int p : headPoints)
                        {
                            if (mouth[part].pointWeights[p] > 0)
                            {
                                const auto c = coords(h, p, forwardSign);
                                for (int k = 0; k < 3; k++)
                                {
                                    b[k * 2] = std::min(b[k * 2], c[k]);
                                    b[k * 2 + 1] = std::max(b[k * 2 + 1], c[k]);
                                }
                            }
                        }
                    }
                }
            }
            const auto found = std::count_if(mouth[0].pointWeights.begin(), mouth[0].pointWeights.end(),
                                             [](float w) { return w > 0; });
            if (calibrated && found < 6)
            {
                const HeadFrame h = frame(forwardSign);
                if (h.ok)
                {
                    constexpr float Margin = 0.08f; // of the head's size, around each part
                    for (size_t part = 0; part < mouth.size(); part++)
                    {
                        std::fill(mouth[part].pointWeights.begin(), mouth[part].pointWeights.end(), 0.0f);
                        const auto& b = box[part];
                        for (int p : headPoints)
                        {
                            const auto c = coords(h, p, forwardSign);
                            bool inside = true;
                            for (int k = 0; k < 3; k++)
                            {
                                inside = inside && c[k] >= b[k * 2] - Margin && c[k] <= b[k * 2 + 1] + Margin;
                            }
                            if (inside)
                            {
                                mouth[part].pointWeights[p] = 1;
                            }
                        }
                    }
                    if (l == 0)
                    {
                        std::cout << "  " << name << ": mouth found on the head (face laid out otherwise)" << std::endl;
                    }
                }
            }
        }
        if (any)
        {
            lod.selections.push_back(std::move(face));
            for (auto& part : mouth)
            {
                const auto n = std::count_if(part.pointWeights.begin(), part.pointWeights.end(),
                                             [](float w) { return w > 0; });
                if (n > 0)
                {
                    if (l == 0)
                    {
                        std::cout << "  " << name << ": " << part.name << " " << n << " points" << std::endl;
                    }
                    lod.selections.push_back(std::move(part));
                }
            }
        }
    }
    // the helmeted US soldiers' chin straps, on the visual LODs (off for now:
    // their faces, USFaces, have the strap painted on)
    static const std::set<std::string> helmeted = {};
    if (helmeted.count(name))
    {
        WriteChinStrapTexture(staging);
        static const int strapSegments[] = {14, 8, 5};
        for (size_t l = 0; l < lods.size() && l < models.size() && l < std::size(strapSegments); l++)
        {
            if (!AddChinStrap(lods[l], faceTextures, strapSegments[l]))
            {
                std::cout << "  " << name << ": no chin strap on LOD " << l << std::endl;
            }
        }
    }
    // the Ghost Recon pilots: the stock pilot's flight helmet on (the visual LODs)
    if (name.rfind("us_pilot", 0) == 0)
    {
        int on = 0;
        for (auto& lod : lods)
        {
            on += lod.resolution < 900 && AddPilotHelmet(lod, faceTextures) ? 1 : 0;
        }
        std::cout << "  " << name << ": the stock pilot's helmet on " << on << " LODs" << std::endl;
    }
    auto bytes = Poseidon::Asset::Formats::MLOD::WriteMlod(lods);
    std::ofstream(staging / (name + ".p3d"), std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (jacket != GR::CamoPattern::None || trousers != GR::CamoPattern::None)
    {
        // the re-camouflaged body texture goes first; ConvertTextures keeps it
        std::string bodyName;
        GR::RsbImage body;
        if (RecamouflagedBody(models.front(), chr, jacket, trousers, camoSeed, bodyName, body, nullptr))
        {
            fs::path dst = staging / (prefix + ShortStem(bodyName) + ".paa");
            if (body.bitsAlpha)
            {
                MakeCutout(body.rgba, body.width, body.height);
            }
            auto img = Poseidon::Image::FromRGBA(body.width, body.height, body.rgba);
            if (!Poseidon::PAAEncoder::WritePAA(
                    dst.string(), img, body.bitsAlpha ? Poseidon::PixelFormat::ARGB4444 : Poseidon::PixelFormat::DXT1))
            {
                throw std::runtime_error("cannot write " + dst.string());
            }
        }
    }
    for (size_t i = 0; i < models.size(); i++)
    {
        ConvertTextures(models[i], sources[i], staging.string(), prefix, true, "soldiers");
    }
    // each face's blinking picture (<face>_blink, Island Thunder's
    // <face>_blink_cuba) beside it, its name with "b" added (the engine's rule)
    for (const auto& face : faceFiles)
    {
        if (const fs::path blink = BlinkPicture(chr, face); !blink.empty())
        {
            ConvertTextureFile(blink, staging / (prefix + ShortStem(face) + "b.paa"), prefix, false, "soldiers");
        }
    }
    std::cout << "Soldier: " << chr.filename().string() << " -> " << name << " (" << lods.size() << " LODs)"
              << std::endl;
    return models.front();
}

// A squad mission on Everon: the player leads a six-man Ghost Recon squad in
// one group (three riflemen, a gunner, a sniper, demolitions), split by the
// engine into Alpha (the first three) and Bravo. Squad keys: [ ] switch
// soldier, ; ' select Alpha / Bravo for the command menu.
void WriteSquadMission(const fs::path& folder)
{
    fs::create_directories(folder);
    std::ofstream m(folder / "mission.sqm");
    const double x = 10880.7, z = 8705.3;
    const char* types[] = {"GR_US_Rifleman", "GR_US_Rifleman", "GR_US_Rifleman",
                           "GR_US_Gunner",   "GR_US_Sniper",   "GR_US_Demolitions"};
    const int count = 6;
    m << "version=11;\nclass Mission\n{\n\taddOns[]={\"GhostRecon\"};\n\taddOnsAuto[]={\"GhostRecon\"};\n"
         "\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n\tclass Groups\n\t{\n\t\titems=1;\n"
         "\t\tclass Item0\n\t\t{\n\t\t\tside=\"WEST\";\n\t\t\tclass Vehicles\n\t\t\t{\n\t\t\t\titems="
      << count << ";\n";
    for (int i = 0; i < count; i++)
    {
        // a wedge behind the leader
        double dx = (i % 2 ? -1.0 : 1.0) * 2.5 * ((i + 1) / 2);
        double dz = -3.0 * ((i + 1) / 2);
        m << "\t\t\t\tclass Item" << i << "\n\t\t\t\t{\n"
          << "\t\t\t\t\tposition[]={" << x + dx << ",0," << z + dz << "};\n"
          << "\t\t\t\t\tazimut=0;\n\t\t\t\t\tid=" << i << ";\n\t\t\t\t\tside=\"WEST\";\n"
          << "\t\t\t\t\tvehicle=\"" << types[i] << "\";\n"
          << "\t\t\t\t\ttext=\"gr" << i + 1 << "\";\n"
          << (i == 0 ? "\t\t\t\t\tleader=1;\n\t\t\t\t\tplayer=\"PLAYER COMMANDER\";\n" : "")
          << "\t\t\t\t\tskill=0.6;\n\t\t\t\t};\n";
    }
    m << "\t\t\t};\n\t\t};\n\t};\n";
    m << "};\n";
    m << "class Intro\n{\n\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n};\n";
    m << "class OutroWin\n{\n\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n};\n";
    m << "class OutroLoose\n{\n\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n};\n";
}

// The dynamic campaign's template mission on Everon: only the player's
// 4-man team (two riflemen, a gunner, demolitions); init.sqs starts the
// campaign (gpCampaign), which moves the team to the chosen mission's
// insertion point and spawns the enemy from the campaign save.
void WriteCampaignMission(const fs::path& folder)
{
    fs::create_directories(folder);
    std::ofstream m(folder / "mission.sqm");
    const double x = 10880.7, z = 8705.3;
    const char* types[] = {"GR_US_Rifleman", "GR_US_Rifleman", "GR_US_Gunner", "GR_US_Demolitions"};
    const int count = 4;
    m << "version=11;\nclass Mission\n{\n\taddOns[]={\"GhostRecon\"};\n\taddOnsAuto[]={\"GhostRecon\"};\n"
         "\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n\tclass Groups\n\t{\n\t\titems=1;\n"
         "\t\tclass Item0\n\t\t{\n\t\t\tside=\"WEST\";\n\t\t\tclass Vehicles\n\t\t\t{\n\t\t\t\titems="
      << count << ";\n";
    for (int i = 0; i < count; i++)
    {
        double dx = (i % 2 ? -1.0 : 1.0) * 2.5 * ((i + 1) / 2);
        double dz = -3.0 * ((i + 1) / 2);
        m << "\t\t\t\tclass Item" << i << "\n\t\t\t\t{\n"
          << "\t\t\t\t\tposition[]={" << x + dx << ",0," << z + dz << "};\n"
          << "\t\t\t\t\tazimut=0;\n\t\t\t\t\tid=" << i << ";\n\t\t\t\t\tside=\"WEST\";\n"
          << "\t\t\t\t\tvehicle=\"" << types[i] << "\";\n"
          << "\t\t\t\t\ttext=\"gr" << i + 1 << "\";\n"
          << (i == 0 ? "\t\t\t\t\tleader=1;\n\t\t\t\t\tplayer=\"PLAYER COMMANDER\";\n" : "")
          << "\t\t\t\t\tskill=0.6;\n\t\t\t\t};\n";
    }
    m << "\t\t\t};\n\t\t};\n\t};\n";
    m << "};\n";
    m << "class Intro\n{\n\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n};\n";
    m << "class OutroWin\n{\n\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n};\n";
    m << "class OutroLoose\n{\n\trandomSeed=1;\n\tclass Intel\n\t{\n\t};\n};\n";
    std::ofstream(folder / "init.sqs") << "gpCampaign\n";
}

// Deletes what it can of a folder tree. Windows can refuse to delete a file
// for a while after it was written (a virus scanner reading it) or a folder
// that is open somewhere; whatever is left is tried again next time.
void RemoveTreeBestEffort(const fs::path& path)
{
    std::error_code ec;
    fs::remove_all(path, ec);
    if (!ec)
    {
        return;
    }
    std::vector<fs::path> entries;
    for (auto it = fs::recursive_directory_iterator(path, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
    {
        entries.push_back(it->path());
    }
    for (auto e = entries.rbegin(); e != entries.rend(); ++e)
    {
        fs::remove(*e, ec);
    }
    fs::remove(path, ec);
}

// The camouflage pattern a name stands for ("alpenflage", "flecktarn", "none").
GR::CamoPattern ParseCamo(const std::string& name)
{
    std::string n = Lower(name);
    if (n.rfind("alpen", 0) == 0)
    {
        return GR::CamoPattern::Alpenflage;
    }
    if (n.rfind("fleck", 0) == 0)
    {
        return GR::CamoPattern::Flecktarn;
    }
    return GR::CamoPattern::None;
}

// A character's body texture (the one its torso uses) re-camouflaged; empty
// when it has none or it cannot be read.
bool RecamouflagedBody(const GR::Model& character, const fs::path& chr, GR::CamoPattern jacket,
                       GR::CamoPattern trousers, uint32_t seed, std::string& bodyName, GR::RsbImage& body,
                       std::vector<GR::UniformPart>* maskOut = nullptr)
{
    int index = -1;
    for (const auto& obj : character.objects)
    {
        for (const auto& mesh : obj.meshes)
        {
            if (mesh.materialIndex < character.materials.size() &&
                Lower(character.materials[mesh.materialIndex].name).find("torso") != std::string::npos)
            {
                index = mesh.textureIndex;
            }
        }
    }
    if (index < 0 || index >= static_cast<int>(character.textures.size()))
    {
        return false;
    }
    bodyName = character.textures[index].name;
    fs::path src = FindTexture(chr, FindInstallRoot(chr), bodyName);
    if (src.empty())
    {
        return false;
    }
    body = GR::ReadRsb(ReadFile(src));
    if (body.rgba.empty())
    {
        return false;
    }
    auto mask = GR::UniformMask(character, index, body.rgba, body.width, body.height);
    GR::Recamouflage(body.rgba, body.width, body.height, mask, jacket, trousers, seed);
    if (maskOut)
    {
        *maskOut = std::move(mask);
    }
    return true;
}

void SetupCamo(CLI::App& gr)
{
    auto* cmd =
        gr.add_subcommand("camo", "Debug: re-camouflage a CHR's body texture and write it (and its mask) as PNG");
    static std::string input, output, jacket = "alpenflage", trousers = "flecktarn";
    static uint32_t seed = 1;
    cmd->add_option("input", input, "CHR file")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Output .png (the mask goes to <output>_mask.png)")->required();
    cmd->add_option("--jacket", jacket, "alpenflage, flecktarn or none");
    cmd->add_option("--trousers", trousers, "alpenflage, flecktarn or none");
    cmd->add_option("--seed", seed, "Pattern layout");
    cmd->callback(
        []()
        {
            auto model = GR::ReadChr(ReadFile(input));
            std::string name;
            GR::RsbImage body;
            std::vector<GR::UniformPart> mask;
            if (!RecamouflagedBody(model, input, ParseCamo(jacket), ParseCamo(trousers), seed, name, body, &mask))
            {
                std::cerr << "Error: no body texture" << std::endl;
                throw CLI::RuntimeError(1);
            }
            auto save = [](const std::string& path, int w, int h, const std::vector<uint8_t>& rgba)
            {
                auto img = Poseidon::Image::FromRGBA(w, h, rgba);
                if (!img.Save(path))
                {
                    throw std::runtime_error("cannot write " + path);
                }
            };
            save(output, body.width, body.height, body.rgba);
            std::vector<uint8_t> m(mask.size() * 4, 255);
            for (size_t i = 0; i < mask.size(); i++)
            {
                m[i * 4] = mask[i] == GR::UniformPart::Jacket ? 255 : 0;
                m[i * 4 + 1] = mask[i] == GR::UniformPart::Trousers ? 255 : 0;
                m[i * 4 + 2] = 0;
            }
            std::string maskPath = fs::path(output).replace_extension().string() + "_mask.png";
            save(maskPath, body.width, body.height, m);
            std::cout << name << " -> " << output << ", " << maskPath << std::endl;
        });
}

void SetupMod(CLI::App& gr)
{
    auto* cmd =
        gr.add_subcommand("mod", "Build the Ghost Recon mod: a soldier, its animations and moves, packed as gr.pbo");
    static std::string grDir, cwaDir, modDir, character = "Mods/Origmiss/Character/Allied/ica_us_rifleman.chr";
    cmd->add_option("ghost-recon", grDir, "Ghost Recon install folder")->required()->check(CLI::ExistingDirectory);
    cmd->add_option("cwa", cwaDir, "Cold War Assault data folder (with BIN/CONFIG.BIN)")
        ->required()
        ->check(CLI::ExistingDirectory);
    cmd->add_option("mod", modDir, "Mod folder to create (AddOns/gr.pbo, missions/)")->required();
    cmd->add_option("--character", character, "CHR for the soldier, relative to the Ghost Recon folder");
    cmd->callback(
        []()
        {
            try
            {
                fs::path mod = fs::absolute(modDir);
                GSightFolder = mod / "sights";
                GModelFolder = mod / "models";
                GTextureFolder = mod / "textures";
                GIconFolder = mod / "icons";
                // Built next to the mod, not in it (the game loads the mod folder and
                // would take an unpacked addon in it for one of its own), in a new
                // folder each time: files of the previous build cannot always be
                // deleted yet, so old builds are cleared as far as possible.
                fs::path stagingBase = mod.parent_path() / (mod.filename().string() + "_staging");
                {
                    std::error_code ec;
                    for (auto it = fs::directory_iterator(stagingBase, ec); !ec && it != fs::directory_iterator();
                         it.increment(ec))
                    {
                        RemoveTreeBestEffort(it->path());
                    }
                }
                fs::path stagingRoot =
                    stagingBase / std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
                fs::path staging = stagingRoot / "gr";
                fs::create_directories(staging / "a");
                fs::path chr = fs::path(grDir) / character;

                // Soldier models and textures: the Ghost Recon US kits, and the
                // Russians that replace Cold War Assault's Soviet infantry.
                LoadPilotHelmet(cwaDir, stagingRoot); // (for the pilots among the extra soldiers)
                GR::Model skeleton = BuildSoldier(chr, "us_rifleman", "", staging);
                for (const auto& c : ExtraSoldiers)
                {
                    BuildSoldier(fs::path(grDir) / c.chr, c.name, c.texturePrefix, staging, c.jacket, c.trousers,
                                 c.camoSeed);
                }
                // the faces dealt to the US soldiers and the Russians, and their blinks
                for (const FacePool* pool : {&USFaces, &USSniperFaces, &RussianFaces})
                {
                    const std::vector<fs::path> faces = PoolFaces(grDir, *pool);
                    if (faces.empty())
                    {
                        throw std::runtime_error(std::string("no faces in ") + pool->folder);
                    }
                    for (size_t i = 0; i < faces.size(); i++)
                    {
                        const std::string name = pool->prefix + std::to_string(i);
                        ConvertTextureFile(faces[i], staging / (name + ".paa"), "", false, "soldiers");
                        if (const fs::path blink = BlinkPicture(faces[i], faces[i].filename().string()); !blink.empty())
                        {
                            ConvertTextureFile(blink, staging / (name + "b.paa"), "", false, "soldiers");
                        }
                    }
                    GFaceCounts[pool->prefix] = static_cast<int>(faces.size());
                    std::cout << "Faces: " << faces.size() << " from " << pool->folder << std::endl;
                }

                // Moves: plan every state of the game's CfgMovesMC.
                fs::path configText = stagingRoot / "config_cwa.cpp";
                if (ConfigCommand::Debin((fs::path(cwaDir) / "BIN" / "CONFIG.BIN").string(), configText.string()) != 0)
                {
                    throw std::runtime_error("cannot read the game config");
                }
                std::vector<std::string> lines;
                {
                    std::ifstream in(configText);
                    for (std::string line; std::getline(in, line);)
                    {
                        if (!line.empty() && line.back() == '\r')
                        {
                            line.pop_back();
                        }
                        lines.push_back(line);
                    }
                }
                AddHandGunMoves(lines);
                AddIdleMoves(lines);
                AddLauncherMoves(lines);
                AddDeathMoves(lines);
                AppendAddonMoves(lines, cwaDir, stagingRoot);
                std::map<std::string, StatePlan> plans;
                std::map<std::string, std::string> stateBase, stateFile;
                {
                    bool inMoves = false, inStates = false;
                    int depth = 0;
                    std::string current;
                    for (const auto& line : lines)
                    {
                        std::string t = Trim(line);
                        if (t == "class CfgMovesMC")
                        {
                            inMoves = true;
                            continue;
                        }
                        if (!inMoves)
                        {
                            continue;
                        }
                        if (t == "{")
                        {
                            depth++;
                            continue;
                        }
                        if (t == "};")
                        {
                            depth--;
                            if (depth == 1)
                            {
                                inStates = false;
                            }
                            if (depth == 0)
                            {
                                break;
                            }
                            continue;
                        }
                        if (depth == 1 && t.rfind("class States", 0) == 0)
                        {
                            inStates = true;
                        }
                        if (inStates && depth == 2 && t.rfind("class ", 0) == 0 && t.back() != ';')
                        {
                            std::string rest = t.substr(6);
                            std::string state = Trim(rest.substr(0, rest.find_first_of(":")));
                            plans[state] = PlanState(state);
                            current = state;
                            if (rest.find(':') != std::string::npos)
                            {
                                stateBase[state] = Trim(rest.substr(rest.find(':') + 1));
                            }
                        }
                        if (inStates && depth == 3 && t.rfind("file=", 0) == 0 && !current.empty())
                        {
                            std::string v = t.substr(5);
                            v.erase(std::remove(v.begin(), v.end(), '"'), v.end());
                            v.erase(std::remove(v.begin(), v.end(), ';'), v.end());
                            stateFile[current] = Trim(v);
                        }
                    }
                }
                // Ghost Recon's deaths (AddDeathMoves): each played whole, its
                // dead state held at its last pose
                for (const DeathAnim& d : DeathAnims)
                {
                    StatePlan dying;
                    dying.legs = d.bmf;
                    dying.weapons.rifleInHands = true;
                    dying.rtm = "d_" + Lower(d.bmf) + ".rtm";
                    StatePlan dead = dying;
                    dead.holdEnd = true;
                    dead.rtm = "d_" + Lower(d.bmf) + "_dead.rtm";
                    plans[DeathDyingState(d)] = dying;
                    plans[DeathDeadState(d)] = dead;
                }

                // Vehicle poses (states under Driver, which Cargo is too, and the
                // deaths of crew and passengers): Ghost Recon has no animations for
                // sitting in vehicles, so the stock ones are retargeted onto the Ghost
                // Recon skeleton (GR::RetargetRtm), from the stock soldier they were
                // made for.
                {
                    // Moves Ghost Recon has nothing like: sitting down and the
                    // campaign's poses (FX: attention, at ease...; the rifle where
                    // the stock soldier has it), and with the rifle on the back saluting,
                    // gesturing while talking or at someone, the medic's work
                    // over a wounded man (CombatToMedic, Medic, MedicToCombat: the
                    // crew-served team's at its gun too), and the safe stance's
                    // idle variant (the stock one looks round, Ghost Recon's
                    // stand still)
                    auto isStockWithSlungRifle = [](const std::string& state)
                    {
                        if (state == "StandVar2" || state.rfind("FX", 0) == 0)
                        {
                            return true;
                        }
                        for (const char* part : {"SitDown", "Salute", "Talk", "StrokeFist", "Medic"})
                        {
                            if (Contains(state, part))
                            {
                                return true;
                            }
                        }
                        return false;
                    };
                    auto isVehicle = [&](const std::string& state)
                    {
                        std::string s = state;
                        for (int guard = 0; guard < 32 && !s.empty(); guard++)
                        {
                            if (s == "Driver")
                            {
                                return true;
                            }
                            auto it = stateBase.find(s);
                            s = it == stateBase.end() ? "" : it->second;
                        }
                        if (Contains(state, "Dying") || Contains(state, "Dead"))
                        {
                            for (const char* crew : {"Driver", "Gunner", "Commander", "Cargo", "Pilot"})
                            {
                                if (Contains(state, crew))
                                {
                                    return true;
                                }
                            }
                            // deaths with the rifle on the back or no weapon:
                            // Ghost Recon's all hold the rifle, the stock ones
                            // fall with free arms
                            if (state.rfind("Stand", 0) == 0 || state.rfind("Civil", 0) == 0)
                            {
                                return true;
                            }
                        }
                        return isStockWithSlungRifle(state);
                    };
                    auto fileOf = [&](const std::string& state)
                    {
                        std::string s = state;
                        for (int guard = 0; guard < 32 && !s.empty(); guard++)
                        {
                            auto f = stateFile.find(s);
                            if (f != stateFile.end() && !f->second.empty())
                            {
                                return f->second;
                            }
                            auto it = stateBase.find(s);
                            s = it == stateBase.end() ? "" : it->second;
                        }
                        return std::string();
                    };
                    fs::path stockDir = stagingRoot / "stockanim";
                    fs::create_directories(stockDir);
                    PboCommand::Extract((fs::path(cwaDir) / "DTA" / "Anim.pbo").string(), stockDir.string(), "");
                    PboCommand::Extract((fs::path(cwaDir) / "DTA" / "Data3D.pbo").string(), stockDir.string(),
                                        "mc vojake2.p3d");
                    const GR::StockRig rig = ReadStockRig(stockDir / "mc vojake2.p3d");
                    // for editing: these sets as .blend files (WriteAnimationsBlend),
                    // and the user's edited ones in their place
                    const fs::path animFolder = GModelFolder.empty() ? fs::path() : GModelFolder.parent_path() / "animations";
                    auto animSet = [](const std::string& state) -> std::string
                    {
                        if (Contains(state, "SitDown"))
                        {
                            return "sitting";
                        }
                        if (Contains(state, "Talk") || Contains(state, "Salute") || Contains(state, "StrokeFist"))
                        {
                            return "talking";
                        }
                        if (Contains(state, "Cargo"))
                        {
                            return "cargo";
                        }
                        if (state.rfind("FX", 0) == 0)
                        {
                            return "campaign_poses";
                        }
                        return "";
                    };
                    std::map<std::string, GR::RtmAnimation> editedAnims;
                    std::map<std::string, std::vector<std::vector<bool>>> uneditedBones;
                    if (!animFolder.empty() && fs::exists(animFolder))
                    {
                        editedAnims = ReadAnimationBlends(animFolder, stagingRoot / "animblend", uneditedBones);
                    }
                    std::map<std::string, std::vector<std::pair<std::string, GR::RtmAnimation>>> animSets;
                    std::map<std::string, std::vector<std::string>> animStates;
                    std::set<std::string> written;
                    // the user's edits to an animation (its action in an edited .blend), over the made one
                    auto applyEdits = [&](const std::string& animName, GR::RtmAnimation& rtm)
                    {
                        if (auto edited = editedAnims.find(animName); edited != editedAnims.end())
                        {
                            const auto& mine = edited->second;
                            const auto& same = uneditedBones[animName];
                            if (same.empty())
                            {
                                // new timing: all the user's
                                const float stepX = rtm.stepX, stepZ = rtm.stepZ;
                                rtm = mine;
                                rtm.stepX = stepX;
                                rtm.stepZ = stepZ;
                            }
                            else
                            {
                                // the bones changed, frame by frame
                                for (size_t f = 0; f < mine.phases.size() && f < rtm.phases.size(); f++)
                                {
                                    for (size_t b = 0; b < mine.bones.size(); b++)
                                    {
                                        if (f < same.size() && b < same[f].size() && same[f][b])
                                        {
                                            continue;
                                        }
                                        if (b >= mine.phases[f].matrices.size())
                                        {
                                            continue;
                                        }
                                        auto at = std::find(rtm.bones.begin(), rtm.bones.end(), mine.bones[b]);
                                        if (at == rtm.bones.end())
                                        {
                                            continue;
                                        }
                                        const size_t i = static_cast<size_t>(at - rtm.bones.begin());
                                        rtm.phases[f].matrices[i] = mine.phases[f].matrices[b];
                                    }
                                }
                            }
                            std::cout << "  animation " << animName << ": edited (" << rtm.phases.size() << " frames)"
                                      << std::endl;
                        }
                    };
                    std::map<std::string, GR::RtmAnimation> made; // by RTM file
                    int vehicleStates = 0;
                    for (auto& [state, plan] : plans)
                    {
                        if (!isVehicle(state))
                        {
                            continue;
                        }
                        const std::string file = Lower(fileOf(state));
                        if (file.empty() || !fs::exists(stockDir / file))
                        {
                            continue;
                        }
                        // the rifle on the back unless he sits in a vehicle, or
                        // sits down (the stock sitting holds it across the lap)
                        const bool slung = (state.rfind("Stand", 0) == 0 || state.rfind("Civil", 0) == 0 ||
                                            isStockWithSlungRifle(state)) &&
                                           !Contains(state, "SitDown") && state.rfind("FX", 0) != 0;
                        // sitting, and the campaign's poses (attention, at ease...):
                        // the rifle where the stock soldier has his
                        const bool sitting = Contains(state, "SitDown") || state.rfind("FX", 0) == 0;
                        plan.stockRtm = file;
                        // (an addon's, "vulcan\vulcangunner.rtm": its folder in the name)
                        std::string flat = file;
                        std::replace(flat.begin(), flat.end(), '\\', '_');
                        plan.rtm = (slung ? "s_" : sitting ? "t_" : "v_") + flat;
                        vehicleStates++;
                        const std::string set = animSet(state);
                        const std::string animName = fs::path(plan.rtm).stem().string();
                        if (!set.empty())
                        {
                            animStates[animName].push_back(state);
                        }
                        if (!written.insert(plan.rtm).second)
                        {
                            continue;
                        }
                        GR::WeaponPlacement weapons;
                        weapons.rifleInHands = !slung;
                        weapons.rifleAsStock = sitting;
                        // the user's edited animations stay as they were made: on
                        // the retarget they were edited over (no forearm twist)
                        weapons.forearmTwist = !editedAnims.count(animName);
                        auto rtm = GR::RetargetRtm(skeleton, GR::CharacterScale, ReadStockAnimation(stockDir / file), rig,
                                                   weapons);
                        if (!set.empty())
                        {
                            animSets[set].push_back({animName, rtm});
                        }
                        applyEdits(animName, rtm);
                        made[plan.rtm] = rtm;
                        auto data = GR::WriteRtm(rtm);
                        std::ofstream(staging / "a" / plan.rtm, std::ios::binary)
                            .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                    }
                    std::cout << "Vehicle poses: " << vehicleStates << " states, " << written.size()
                              << " stock animations retargeted" << std::endl;
                    // The medium-mount M2's gunner, sitting cross-legged behind
                    // the lowered gun (SeatedM2Gunner): the stock gunner's arms
                    // reach the gun's grips where they moved, less what his seat
                    // did; the seat moves with the upper body sideways and along
                    // the gun, so his arms reach up (or down), and a little on
                    GM2Medium = ReadM2Medium(cwaDir, stagingRoot / "m2medium");
                    {
                        const auto gunPlan = plans.find("M2Gunner"), sitPlan = plans.find("EffectStandSitDown");
                        const auto gun = gunPlan == plans.end() ? made.end() : made.find(gunPlan->second.rtm);
                        const auto sit = sitPlan == plans.end() ? made.end() : made.find(sitPlan->second.rtm);
                        if (GM2Medium && (gun == made.end() || sit == made.end()))
                        {
                            std::cerr << "  warning: no M2 gunner or sitting pose, the medium-mount M2 is left out"
                                      << std::endl;
                            GM2Medium.reset();
                        }
                        if (GM2Medium)
                        {
                            // (the seat: under the upper body as the standing gunner
                            // has his, sideways and along the gun; the arms then
                            // reach the grips' height, and M2GripReach on: seated, the
                            // Ghost Recon soldier's wrists stop short of the grips,
                            // his forearms upright, as seen in the game)
                            GR::Vec3 drop, reached;
                            const GR::Vec3 gunShift = GM2Medium->gunShift;
                            constexpr float M2GripReach = 0.12f; // m, forward (the soldier's -Z)
                            // with the GripRight and GripLeft empties: each wrist just
                            // behind and outside its grip (a hand round a spade grip)
                            const auto gripR = GM2Medium->mine.empties.find("gripright");
                            const auto gripL = GM2Medium->mine.empties.find("gripleft");
                            const bool grips =
                                gripR != GM2Medium->mine.empties.end() && gripL != GM2Medium->mine.empties.end();
                            GR::Vec3 seat0{0, 0, 0}; // the stock seat (the proxy's origin)
                            for (auto& lod : GM2Medium->stock)
                            {
                                if (std::fabs(lod.resolution - 1000) < 1)
                                {
                                    if (const auto* p = SelectedPoint(lod, "proxy:m2gunner.01", 0))
                                    {
                                        seat0 = {p->x, p->y, p->z};
                                    }
                                }
                            }
                            std::array<GR::Vec3, 2> wrists{};
                            GR::Vec3 seat{0, 0, 0}, right{0, 0, 0}, left{0, 0, 0};
                            if (grips)
                            {
                                // (the soldier's left is +X)
                                right = Add(gripR->second.first, GR::Vec3{-0.02f, 0.05f, 0.12f});
                                left = Add(gripL->second.first, GR::Vec3{0.02f, 0.05f, 0.12f});
                                SeatedM2Gunner(
                                    skeleton, gun->second, sit->second, [](bool, const GR::Vec3&) { return GR::Vec3{}; },
                                    drop, reached, &wrists);
                                seat = {seat0.x - drop.x, seat0.y, 0};
                                // (no hand more than M2GripReach further forward than he holds it)
                                seat.z = std::min(right.z - wrists[0].z, left.z - wrists[1].z) + M2GripReach;
                            }
                            auto pose = SeatedM2Gunner(
                                skeleton, gun->second, sit->second,
                                [&](bool r, const GR::Vec3&)
                                {
                                    return grips ? Sub(r ? right : left, Add(seat, wrists[r ? 0 : 1]))
                                                 : GR::Vec3{gunShift.x, gunShift.y - drop.y, -M2GripReach};
                                },
                                drop, reached);
                            GM2Medium->seatShift =
                                grips ? Sub(seat, seat0) : GR::Vec3{-drop.x, 0, gunShift.z - drop.z};
                            const std::string animName = fs::path(M2MediumGunnerRtm).stem().string();
                            animSets["sitting"].push_back({animName, pose});
                            animStates[animName].push_back(M2MediumGunnerState);
                            applyEdits(animName, pose);
                            auto data = GR::WriteRtm(pose);
                            std::ofstream(staging / "a" / M2MediumGunnerRtm, std::ios::binary)
                                .write(reinterpret_cast<const char*>(data.data()),
                                       static_cast<std::streamsize>(data.size()));
                            std::ostringstream state;
                            state << "\t\tclass " << M2MediumGunnerState << ": M2Gunner\n\t\t{\n\t\t\tfile=\"\\gr\\a\\"
                                  << M2MediumGunnerRtm << "\";\n\t\t\tvariantsAI[]={\"" << M2MediumGunnerState
                                  << "\",1};\n\t\t\tinterpolateWith[]={};\n\t\t\tequivalentTo=\"" << M2MediumGunnerState
                                  << "\";\n\t\t};\n";
                            GM2MediumMoves = state.str();
                            std::cout << "  M2 (medium mount) gunner: seated, his upper body " << drop.y
                                      << " m lower, his hands reaching " << reached.x << " " << reached.y << " "
                                      << reached.z << " m (wanted " << gunShift.x << " " << gunShift.y - drop.y
                                      << " " << -M2GripReach << ")" << std::endl;
                        }
                        // The East's static guns' gunners (ReadStaticGun), seated as
                        // the M2's: his upper body centred as the standing gunner's,
                        // the seat along the gun so neither hand reaches more than a
                        // little on. The NSV's: his right wrist just behind the grip,
                        // his left on the stock's left side; the AGS-17's: his wrists
                        // just behind its handles.
                        struct EastGun
                        {
                            std::optional<M2MediumPlan>* plan;
                            const char* file;
                            float lift;
                            const char* axis;
                            const char* label;
                            const char* state;
                            const char* rtm;
                        };
                        const EastGun eastGuns[] = {
                            {&GNsv, "nsv_mg.blend", NsvLift, "+Y", "NSV", NsvGunnerState, NsvGunnerRtm},
                            {&GAgs, "ags-17.blend", AgsLift, "+X", "AGS-17", AgsGunnerState, AgsGunnerRtm},
                            {&GTow, "tow.blend", 0.0f, "+Y", "TOW", TowGunnerState, TowGunnerRtm},
                            {&GM252, nullptr, 0.0f, "+Y", "M252", M252GunnerState, M252GunnerRtm},
                            {&GPodnos, nullptr, 0.0f, "+Y", "Podnos", PodnosGunnerState, PodnosGunnerRtm}};
                        // (the mortars' models made ready first: PrepareMortar; their
                        // tubes forward, +X, as the user made them)
                        GM252Blend = PrepareMortar("m252_mortar.blend", "m252", 1.27f, stagingRoot / "m252prep");
                        GPodnosBlend = PrepareMortar("podnos_mortar.blend", "podnos", 1.21f, stagingRoot / "podnosprep");
                        for (const EastGun& eg : eastGuns)
                        {
                            std::optional<M2MediumPlan>& plan = *eg.plan;
                            const char* file = eg.file ? eg.file
                                               : eg.plan == &GM252 ? GM252Blend.c_str()
                                                                    : GPodnosBlend.c_str();
                            if (!*file)
                            {
                                continue;
                            }
                            // (the mortars' forward +X as made)
                            plan = ReadStaticGun(cwaDir, stagingRoot / Lower(eg.label), file, eg.lift,
                                                 eg.file ? eg.axis : "+X", eg.label);
                            if (plan && !eg.file)
                            {
                                plan->noFlash = true;
                            }
                            if (plan && eg.plan == &GTow)
                            {
                                plan->noFlash = true;
                            }
                            if (!plan || gun == made.end() || sit == made.end())
                            {
                                continue;
                            }
                            GR::Vec3 seat0{0, 0, 0}; // the stock seat (the proxy's origin)
                            for (auto& lod : plan->stock)
                            {
                                if (std::fabs(lod.resolution - 1000) < 1)
                                {
                                    if (const auto* p = SelectedPoint(lod, "proxy:m2gunner.01", 0))
                                    {
                                        seat0 = {p->x, p->y, p->z};
                                    }
                                }
                            }
                            auto emptyAt = [&](const char* name)
                            {
                                const auto it = plan->mine.empties.find(name);
                                return it == plan->mine.empties.end() ? std::optional<GR::Vec3>()
                                                                      : std::optional<GR::Vec3>(it->second.first);
                            };
                            std::optional<GR::Vec3> right, left;
                            // the TOW's gunner kneels at the left of the launcher, his eye
                            // at its sight's ocular (TOW_SightOcular), his hands on its
                            // grips (TOW_GripLeft, TOW_GripRight): the kneeling idle's
                            // legs (the stock klek.rtm) under the gunner's upper body
                            const GR::RtmAnimation* legs = &sit->second;
                            GR::RtmAnimation kneel;
                            auto ocular = emptyAt("tow_sightocular");
                            ocular = ocular ? ocular : emptyAt("sightocular");
                            if (ocular && fs::exists(stockDir / "klek.rtm"))
                            {
                                GR::WeaponPlacement free;
                                free.rifleInHands = false;
                                kneel = GR::RetargetRtm(skeleton, GR::CharacterScale,
                                                        ReadStockAnimation(stockDir / "klek.rtm"), rig, free);
                                legs = &kneel;
                            }
                            if (const auto r = emptyAt("tow_gripright"), l = emptyAt("tow_gripleft"); r && l)
                            {
                                right = Add(*r, GR::Vec3{0, 0.02f, 0.08f});
                                left = Add(*l, GR::Vec3{0, 0.02f, 0.08f});
                            }
                            else if (const auto grip = emptyAt("grip"), stock = emptyAt("stock"); grip && stock)
                            {
                                right = Add(*grip, GR::Vec3{0, 0.03f, 0.10f}); // (the wrist: the hand reaches on from it)
                                left = Add(*stock, GR::Vec3{0.07f, 0, 0});
                            }
                            else if (const auto r = emptyAt("gripright"), l = emptyAt("gripleft"); r && l)
                            {
                                right = Add(*r, GR::Vec3{0, 0.02f, 0.08f});
                                left = Add(*l, GR::Vec3{0, 0.02f, 0.08f});
                            }
                            if (!right || !left)
                            {
                                std::cerr << "  warning: the " << eg.label << " has no grips, its gunner stands"
                                          << std::endl;
                                continue;
                            }
                            GR::Vec3 drop, reached;
                            std::array<GR::Vec3, 2> wrists{};
                            SeatedM2Gunner(
                                skeleton, gun->second, *legs, [](bool, const GR::Vec3&) { return GR::Vec3{}; },
                                drop, reached, &wrists);
                            GR::Vec3 seat{seat0.x - drop.x, seat0.y, 0};
                            // (the TOW's: his upper body, and his eye, beside the launcher at
                            // the ocular)
                            if (legs == &kneel)
                            {
                                seat.x = ocular->x - drop.x;
                            }
                            // (neither hand more than 0.12 m further forward than he holds it)
                            seat.z = std::min(right->z - wrists[0].z, left->z - wrists[1].z) + 0.12f;
                            auto pose = SeatedM2Gunner(
                                skeleton, gun->second, *legs,
                                [&](bool r, const GR::Vec3&)
                                { return Sub(r ? *right : *left, Add(seat, wrists[r ? 0 : 1])); },
                                drop, reached);
                            plan->seatShift = Sub(seat, seat0);
                            if (eg.plan == &GNsv && plan->hasPivot)
                            {
                                GNsvSeatFromPivot = Sub(seat, plan->pivot);
                            }
                            const std::string animName = fs::path(eg.rtm).stem().string();
                            animSets["sitting"].push_back({animName, pose});
                            animStates[animName].push_back(eg.state);
                            applyEdits(animName, pose);
                            auto data = GR::WriteRtm(pose);
                            std::ofstream(staging / "a" / eg.rtm, std::ios::binary)
                                .write(reinterpret_cast<const char*>(data.data()),
                                       static_cast<std::streamsize>(data.size()));
                            std::ostringstream state;
                            state << "\t\tclass " << eg.state << ": M2Gunner\n\t\t{\n\t\t\tfile=\"\\gr\\a\\" << eg.rtm
                                  << "\";\n\t\t\tvariantsAI[]={\"" << eg.state
                                  << "\",1};\n\t\t\tinterpolateWith[]={};\n\t\t\tequivalentTo=\"" << eg.state
                                  << "\";\n\t\t};\n";
                            GM2MediumMoves += state.str();
                            std::cout << "  " << eg.label << " gunner: seated " << plan->seatShift.x << " "
                                      << plan->seatShift.y << " " << plan->seatShift.z
                                      << " m from the stock seat, his hands reaching " << reached.x << " " << reached.y
                                      << " " << reached.z << " m" << std::endl;
                        }
                    }
                    if (!animFolder.empty() && !FindBlender().empty())
                    {
                        for (const auto& [set, anims] : animSets)
                        {
                            const fs::path out = animFolder / "default" / (set + ".blend");
                            WriteAnimationsBlend(
                                skeleton, anims, animStates, out, stagingRoot / "animblend",
                                [&](const std::string& texture)
                                {
                                    const fs::path png = GTextureFolder / "default" / "soldiers" /
                                                         (Lower(fs::path(texture).stem().string()) + ".png");
                                    return fs::exists(png) ? png : fs::path();
                                });
                            std::cout << "  " << out.string() << ": " << anims.size() << " animations" << std::endl;
                        }
                    }
                }

                // Convert each distinct animation once.
                std::map<std::string, float> durations;
                fs::path motion = fs::path(grDir) / "Data" / "Motion";
                std::map<std::string, GR::Animation> cache;
                auto load = [&](const std::string& name) -> const GR::Animation&
                {
                    auto it = cache.find(name);
                    if (it == cache.end())
                    {
                        // "<legs>+<animation>": the animation with the legs' pose (LegsOf)
                        const size_t plus = name.find('+');
                        it = cache
                                 .emplace(name, plus == std::string::npos
                                                    ? GR::ReadBmf(ReadFile(motion / (name + ".bmf")))
                                                    : LegsOf(GR::ReadBmf(ReadFile(motion / (name.substr(0, plus) + ".bmf"))),
                                                             GR::ReadBmf(ReadFile(
                                                                 motion / (name.substr(plus + 1) + ".bmf")))))
                                 .first;
                    }
                    return it->second;
                };
                for (const auto& [state, plan] : plans)
                {
                    if (durations.count(plan.rtm) || !plan.stockRtm.empty())
                    {
                        continue;
                    }
                    const GR::Animation& legs = load(plan.legs);
                    const GR::Animation* hands = plan.hands.empty() ? nullptr : &load(plan.hands);
                    auto rtm = GR::ToRtm(skeleton, legs, GR::CharacterScale, plan.travel, hands, plan.weapons,
                                         plan.hands2.empty() ? nullptr : &load(plan.hands2), plan.handsMix);
                    if (plan.holdEnd && rtm.phases.size() > 1)
                    {
                        GR::RtmPhase last = rtm.phases.back();
                        last.time = 0;
                        rtm.phases = {last};
                    }
                    if (plan.from > 0 || plan.to < 1)
                    {
                        // a part of it (phase times run 0..1): its frames, retimed
                        std::vector<GR::RtmPhase> part;
                        for (const auto& phase : rtm.phases)
                        {
                            if (phase.time >= plan.from - 1e-4f && phase.time <= plan.to + 1e-4f)
                            {
                                part.push_back(phase);
                                part.back().time = (phase.time - plan.from) / (plan.to - plan.from);
                            }
                        }
                        if (part.size() >= 2)
                        {
                            rtm.phases = std::move(part);
                        }
                    }
                    auto data = GR::WriteRtm(rtm);
                    std::ofstream(staging / "a" / plan.rtm, std::ios::binary)
                        .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                    durations[plan.rtm] = legs.Seconds() * (plan.to - plan.from) / plan.rate;
                }
                std::cout << "Moves: " << plans.size() << " states, " << durations.size() << " animations" << std::endl;

                // The West's moves (CfgMovesGRW): the same, but with the pistol out the
                // rifle hangs across the chest, as Ghost Recon's US soldiers carry it,
                // instead of on the back.
                std::map<std::string, StatePlan> westPlans = plans;
                for (auto& [state, plan] : westPlans)
                {
                    if (Contains(state, "HandGun") && !plan.weapons.rifleInHands)
                    {
                        plan.weapons.rifleOnChest = true;
                        plan.rtm = plan.rtm.substr(0, plan.rtm.size() - 4) + "_ch.rtm";
                        if (durations.count(plan.rtm))
                        {
                            continue;
                        }
                        const GR::Animation& legs = load(plan.legs);
                        const GR::Animation* hands = plan.hands.empty() ? nullptr : &load(plan.hands);
                        auto rtm = GR::ToRtm(skeleton, legs, GR::CharacterScale, plan.travel, hands, plan.weapons,
                                             plan.hands2.empty() ? nullptr : &load(plan.hands2), plan.handsMix);
                        auto data = GR::WriteRtm(rtm);
                        std::ofstream(staging / "a" / plan.rtm, std::ios::binary)
                            .write(reinterpret_cast<const char*>(data.data()),
                                   static_cast<std::streamsize>(data.size()));
                        durations[plan.rtm] = legs.Seconds() / plan.rate;
                    }
                }
                for (const char* away : WestQuickSwitch)
                {
                    auto draw = westPlans.find(std::string(away) + "Draw");
                    if (draw == westPlans.end() || !westPlans.count(away))
                    {
                        continue;
                    }
                    StatePlan plan = draw->second;
                    plan.rtm = plan.rtm.substr(0, plan.rtm.size() - 4) + "_f0.rtm";
                    if (!durations.count(plan.rtm))
                    {
                        const GR::Animation& legs = load(plan.legs);
                        const GR::Animation* hands = plan.hands.empty() ? nullptr : &load(plan.hands);
                        auto rtm = GR::ToRtm(skeleton, legs, GR::CharacterScale, plan.travel, hands, plan.weapons,
                                             plan.hands2.empty() ? nullptr : &load(plan.hands2), plan.handsMix);
                        rtm.phases.resize(1);
                        rtm.phases[0].time = 0;
                        rtm.stepX = rtm.stepZ = 0;
                        auto data = GR::WriteRtm(rtm);
                        std::ofstream(staging / "a" / plan.rtm, std::ios::binary)
                            .write(reinterpret_cast<const char*>(data.data()),
                                   static_cast<std::streamsize>(data.size()));
                        durations[plan.rtm] = QuickSwitchSeconds;
                    }
                    westPlans[away] = plan;
                }

                // Upper-body gestures: played over whatever the legs are doing, so a
                // soldier can reload or throw while walking or running.
                struct Gesture
                {
                    const char* action;
                    const char* bmf[3]; // upright, crouched, prone
                };
                static const Gesture gestureList[] = {
                    {"ReloadMagazine", {"166_tue_rfl_mag", "405_tce_rfl_mag", "535_tpe_rfl_mag"}},
                    {"ThrowGrenade", {"150_tue_gre_thr_ovr", "436_tce_gre_thro", "566_tpe_gre_thr"}},
                    // the launcher's reload (a fresh one off the back), standing or
                    // kneeling, on the move too
                    {"ReloadAT", {"2906_tce_at4_draw", "2906_tce_at4_draw", "2906_tce_at4_draw"}},
                };
                std::ostringstream gestures;
                gestures << "\tclass Gestures\n\t{\n";
                for (const auto& g : gestureList)
                {
                    static const char* keys[] = {"file", "fileCrouch", "fileProne"};
                    gestures << "\t\tclass " << g.action << "\n\t\t{\n";
                    for (int s = 0; s < 3; s++)
                    {
                        std::string rtmName = std::string("g_") + Lower(g.action) + "_" + "ucp"[s] + ".rtm";
                        auto rtm = GR::ToRtm(skeleton, load(g.bmf[s]), GR::CharacterScale, false);
                        auto data = GR::WriteRtm(rtm);
                        std::ofstream(staging / "a" / rtmName, std::ios::binary)
                            .write(reinterpret_cast<const char*>(data.data()),
                                   static_cast<std::streamsize>(data.size()));
                        gestures << "\t\t\t" << keys[s] << "=\"\\gr\\a\\" << rtmName << "\";\n";
                    }
                    float duration = load(g.bmf[0]).Seconds();
                    gestures << "\t\t\tspeed=" << -(duration > 0 ? duration : 1) << ";\n"
                             << "\t\t\tmask=\"upperBody\";\n\t\t\tattach=\"SpineLow\";\n"
                             << "\t\t\tblendIn=0.15;\n\t\t\tblendOut=0.25;\n\t\t};\n";
                }
                gestures << "\t};\n";
                const std::string upperBody =
                    "\t\tupperBody[]=\n\t\t{\n\t\t\t\"SpineMid\",1,\"SpineTop\",1,\"Neck2\",1,\"krk\",1,\"hlava\",1,\n"
                    "\t\t\t\"RBicep\",1,\"RForearm\",1,\"pruka\",1,\"LBicep\",1,\"LForearm\",1,\"lruka\",1,\n"
                    "\t\t\t\"zbran\",1,\"roura\",1\n\t\t};\n";
                std::cout << "Gestures: " << (sizeof(gestureList) / sizeof(gestureList[0])) << std::endl;

                // Names of the engine's Ghost Recon key actions (Controls screen),
                // merged into the game's string table when the addon loads.
                {
                    std::ofstream strings(staging / "stringtable.csv");
                    strings << "LANGUAGE,English\n"
                               "STR_USRACT_SQUAD_NEXT,Next squad member\n"
                               "STR_USRACT_SQUAD_PREV,Previous squad member\n"
                               "STR_USRACT_TEAM_ALPHA,Select Alpha team\n"
                               "STR_USRACT_TEAM_BRAVO,Select Bravo team\n"
                               "STR_USRACT_TEAM_HOLD,Team: hold position\n"
                               "STR_USRACT_TEAM_ADVANCE,Team: advance to where I look\n"
                               "STR_USRACT_TEAM_REGROUP,Team: regroup on me\n"
                               "STR_USRACT_TEAM_RULES,Team: next rules of engagement\n"
                               "STR_USRACT_TEAM_BOUND,Teams: bound to where I look\n"
                               "STR_USRACT_TEAM_CHARLIE,Select Charlie team\n"
                               "STR_USRACT_SIGHT_RANGE_UP,Sight range up (100 m)\n"
                               "STR_USRACT_SIGHT_RANGE_DOWN,Sight range down (100 m)\n";
                }

                // Weapons.
                const std::string weapons = BuildWeapons(grDir, cwaDir, staging, lines);
                const std::string wounds = BuildWounds(staging);
                const std::string voices = BuildVoices(grDir, staging);
                const std::string music = BuildMusic(grDir, staging);
                BuildFoliage(grDir, cwaDir, stagingRoot, staging, mod);

                // Config.
                {
                    std::ofstream cfg(staging / "config.cpp");
                    cfg << "// Generated by PoseidonTools gr mod. Ghost Recon assets: local use only.\n";
                    cfg << "class CfgPatches\n{\n\tclass GhostRecon\n\t{\n\t\tunits[]={";
                    for (size_t i = 0; i < sizeof(SoldierKits) / sizeof(SoldierKits[0]); i++)
                    {
                        cfg << (i ? "," : "") << "\"" << SoldierKits[i].className << "\"";
                    }
                    cfg << "};\n\t\tweapons[]={";
                    for (size_t i = 0; i < sizeof(WeaponPlans) / sizeof(WeaponPlans[0]); i++)
                    {
                        cfg << (i ? "," : "") << "\"" << WeaponPlans[i].className << "\"";
                    }
                    for (const auto& stockPlan : StockWeaponPlans)
                    {
                        cfg << ",\"" << stockPlan.className << "\"";
                    }
                    cfg << "};\n\t\trequiredVersion=1.0;\n\t};\n};\n";
                    cfg << weapons;
                    cfg << wounds;
                    cfg << DeathConfig();
                    cfg << voices;
                    cfg << music;
                    cfg << BuildRadio();
                    // The soldier's hand gun proxy ("beretta"): Cold War Assault has no
                    // proxy class for hand guns; the engine draws the pistol through it.
                    cfg << "class CfgNonAIVehicles\n{\n\tclass ProxyHandGun\n\t{\n\t\tautocenter=0;\n\t\tscope=2;\n"
                           "\t\treversed=0;\n\t\tmodel=\"\\gr\\w\\m9\";\n\t\tsimulation=\"ProxyHandGun\";\n\t};\n"
                           "\tclass ProxyBeretta: ProxyHandGun\n\t{\n\t};\n};\n";
                    // Classes from the game config are redeclared with empty bodies and
                    // their bases, as stock addons do.
                    cfg << "class CfgManActions\n{\n};\nclass CfgMovesMC\n{\n};\n";
                    // the medium-mount M2's and the NSV's gunner actions
                    // (ManActGRM2MediumGunner, ManActGRNSVGunner), moves only the
                    // Ghost Recon moves have
                    if (!GM2MediumMoves.empty())
                    {
                        cfg << "class CfgVehicleActions\n{\n";
                        if (GM2MediumMoves.find(M2MediumGunnerState) != std::string::npos)
                        {
                            cfg << "\tGRM2MediumGunner=\"" << M2MediumGunnerState << "\";\n";
                        }
                        if (GM2MediumMoves.find(NsvGunnerState) != std::string::npos)
                        {
                            cfg << "\tGRNSVGunner=\"" << NsvGunnerState << "\";\n";
                        }
                        if (GM2MediumMoves.find(AgsGunnerState) != std::string::npos)
                        {
                            cfg << "\tGRAGSGunner=\"" << AgsGunnerState << "\";\n";
                        }
                        if (GM2MediumMoves.find(TowGunnerState) != std::string::npos)
                        {
                            cfg << "\tGRTOWGunner=\"" << TowGunnerState << "\";\n";
                        }
                        if (GM2MediumMoves.find(M252GunnerState) != std::string::npos)
                        {
                            cfg << "\tGRM252Gunner=\"" << M252GunnerState << "\";\n";
                        }
                        if (GM2MediumMoves.find(PodnosGunnerState) != std::string::npos)
                        {
                            cfg << "\tGRPodnosGunner=\"" << PodnosGunnerState << "\";\n";
                        }
                        cfg << "};\n";
                    }
                    cfg << MakeMovesConfig(lines, plans, durations, "\\gr\\a\\", upperBody, gestures.str());
                    cfg << MakeMovesConfig(lines, westPlans, durations, "\\gr\\a\\", upperBody, gestures.str(),
                                           "CfgMovesGRW");
                    cfg << "class CfgVehicles\n{\n\tclass All\n\t{\n\t};\n\tclass AllVehicles: All\n\t{\n\t};\n"
                           "\tclass Land: AllVehicles\n\t{\n\t};\n\tclass Man: Land\n\t{\n\t};\n"
                           "\tclass Soldier: Man\n\t{\n\t};\n\tclass SoldierWB: Soldier\n\t{\n\t};\n";
                    // the crew-served M2's gun and the East's static NSV (their
                    // gunners' moves above, in the moves)
                    cfg << BuildM2Medium(staging);
                    cfg << BuildEastGuns(staging);
                    cfg << GCarlGustafCasing; // (the Carl Gustav's spent case: BuildCarlGustaf)
                    // (the TOW's spent case: BuildTowCase; the thing classes it takes, if the Carl
                    // Gustav's did not give them)
                    if (!GTowCasing.empty())
                    {
                        cfg << (GCarlGustafCasing.empty() ? "\tclass Thing: All\n\t{\n\t};\n\tclass ThingEffect: Thing\n\t{\n\t};\n"
                                                            "\tclass FxCartridge: ThingEffect\n\t{\n\t};\n"
                                                          : "")
                            << GTowCasing;
                    }
                    for (const auto& kit : SoldierKits)
                    {
                        cfg << "\tclass " << kit.className << ": SoldierWB\n\t{\n"
                            << "\t\tdisplayName=\"" << kit.displayName << "\";\n"
                            << "\t\tmodel=\"\\gr\\" << kit.model << "\";\n"
                            << "\t\tmoves=\"CfgMovesGRW\";\n"
                            << "\t\tgrKitClass=\"" << KitClass(kit.className) << "\";\n"
                            << USFacesLine(kit.model) << GRCameraOffset << USVoices << "\t\tweapons[]={\"" << kit.weapon
                            << "\"";
                        if (kit.launcher)
                        {
                            cfg << ",\"" << kit.launcher << "\"";
                        }
                        // every kit carries an M9 sidearm
                        cfg << ",\"GR_M9\",\"Throw\",\"Put\"};\n\t\tmagazines[]={\"GR_M9\",\"GR_M9\",";
                        for (int m = 0; m < kit.magazines; m++)
                        {
                            cfg << "\"" << kit.weapon << "\",";
                        }
                        if (kit.launcher)
                        {
                            cfg << "\"" << kit.launcherMagazine << "\",";
                        }
                        cfg << "\"HandGrenade\",\"HandGrenade\"};\n\t};\n";
                    }
                    cfg << "};\n";

                    // Stock soldier classes cannot be changed from an addon: CfgVehicles
                    // is read-only to addons (All has access=3, as in the original game),
                    // so their changes would be silently refused. They go into the
                    // mod's own bin\config.bin instead: the game's config with these
                    // classes merged in, which the game reads in place of its own.
                    std::ostringstream stock;
                    // (bases first, or the classes deriving from them are dropped)
                    stock << "class CfgVehicles\n{\n\tclass All\n\t{\n\t};\n\tclass AllVehicles: All\n\t{\n\t};\n"
                             "\tclass Land: AllVehicles\n\t{\n\t};\n\tclass Man: Land\n\t{\n\t};\n"
                             "\tclass Soldier: Man\n\t{\n\t};\n";
                    // Soviet infantry -> Ghost Recon Russians (stock classes, so every
                    // mission and the campaign get them).
                    auto replace = [&stock](const EastSoldier& soldier, const char* voices, const char* moves)
                    {
                        stock << "\tclass " << soldier.className << ": " << soldier.base << "\n\t{\n";
                        if (const char* kit = KitClass(soldier.className))
                        {
                            stock << "\t\tgrKitClass=\"" << kit << "\";\n";
                        }
                        if (soldier.model)
                        {
                            stock << "\t\tmodel=\"\\gr\\" << soldier.model << "\";\n\t\tmoves=\"" << moves << "\";\n"
                                  << GRCameraOffset << voices;
                        }
                        else
                        {
                            stock << "\t\tmoves=\"CfgMovesMC\";\n";
                        }
                        // Ghost Recon's faces for the Russians and the US soldiers (the
                        // specialists, the officer and the Black Ops, their own: USFacesLine)
                        const std::string model = soldier.model ? soldier.model : "";
                        if (voices == RussianVoices && soldier.model)
                        {
                            stock << GrFacesLine(RussianFaces);
                        }
                        else if (voices == USVoices && soldier.model)
                        {
                            stock << USFacesLine(model);
                        }
                        if (soldier.weapons)
                        {
                            stock << "\t\tweapons[]={" << soldier.weapons << "};\n";
                        }
                        if (soldier.magazines)
                        {
                            stock << "\t\tmagazines[]={" << soldier.magazines << "};\n";
                        }
                        // a model pool: the class lists its variants, subclasses differing
                        // only in the model, and one is created at random in its place
                        // (typeOf still names the class: variantOf)
                        const SoldierModels* pool = nullptr;
                        for (const auto& p : SoldierModelPools)
                        {
                            if (std::string(p.className) == soldier.className)
                            {
                                pool = &p;
                            }
                        }
                        if (pool && pool->models.size() > 1)
                        {
                            stock << "\t\tvariants[]={";
                            for (size_t i = 0; i < pool->models.size(); i++)
                            {
                                stock << (i ? "," : "") << "\"" << soldier.className << "_m" << i << "\"";
                            }
                            stock << "};\n";
                        }
                        stock << "\t};\n";
                        if (pool && pool->models.size() > 1)
                        {
                            for (size_t i = 0; i < pool->models.size(); i++)
                            {
                                stock << "\tclass " << soldier.className << "_m" << i << ": " << soldier.className
                                      << "\n\t{\n\t\tscope=1;\n\t\tvariantOf=\"" << soldier.className
                                      << "\";\n\t\tmodel=\"\\gr\\" << pool->models[i] << "\";\n";
                                // the faces for this model's headdress (helmet or not)
                                const std::string variantModel = pool->models[i];
                                if (voices == USVoices)
                                {
                                    stock << USFacesLine(variantModel);
                                }
                                stock << "\t};\n";
                            }
                        }
                    };
                    for (const auto& east : EastSoldiers)
                    {
                        // Spetsnaz (the saboteurs) switch weapons the West's way: the
                        // rifle dropped across the chest, not put on the back
                        const bool spetsnaz = std::string(east.className) == "SoldierESaboteur";
                        replace(east, RussianVoices, spetsnaz ? "CfgMovesGRW" : "CfgMovesGR");
                    }
                    // US infantry -> Ghost Recon US soldiers.
                    for (const auto& west : WestSoldiers)
                    {
                        replace(west, USVoices, "CfgMovesGRW");
                    }
                    // Resistance -> Ghost Recon's Georgian rebels (crew and pilots
                    // keep their stock models).
                    for (const auto& guer : GuerrillaSoldiers)
                    {
                        stock << "\tclass " << guer.className << ": " << guer.base << "\n\t{\n";
                        if (const char* kit = KitClass(guer.className))
                        {
                            stock << "\t\tgrKitClass=\"" << kit << "\";\n";
                        }
                        if (guer.model)
                        {
                            stock << "\t\tmodel=\"\\gr\\" << guer.model << "\";\n\t\tmoves=\"CfgMovesGR\";\n"
                                  << GRCameraOffset;
                        }
                        else
                        {
                            stock << "\t\tmoves=\"CfgMovesMC\";\n";
                        }
                        if (guer.weapons)
                        {
                            stock << "\t\tweapons[]={" << guer.weapons << "};\n\t\tmagazines[]={" << guer.magazines
                                  << "};\n";
                        }
                        stock << "\t};\n";
                    }
                    // The West spy in Soviet uniform wears the Soviet model, now a
                    // Ghost Recon one, so he needs its moves too.
                    stock << "\tclass SoldierWFakeE: SoldierEB\n\t{\n\t\tmoves=\"CfgMovesGR\";\n\t};\n";
                    // The T-72's commander's NSVT (Tank::CommanderGunSlot): his own, on
                    // the cupola, six 50-round boxes; the cupola raised to 60 degrees
                    // for helicopters (its other settings as the stock Tank's)
                    stock << "\tclass LandVehicle: Land\n\t{\n\t};\n\tclass Tank: LandVehicle\n\t{\n\t};\n"
                             "\tclass RussianTank: Tank\n\t{\n\t};\n"
                             "\tclass T72: RussianTank\n\t{\n\t\tweapons[]={\"Gun120\",\"MachineGun7_6\",\"GR_NSVT\"};\n"
                             "\t\tmagazines[]={\"Heat120\",\"Shell120\",\"GR_Svir120\",\"MachineGun7_6\",\"GR_NSVT\","
                             "\"GR_NSVT\",\"GR_NSVT\",\"GR_NSVT\",\"GR_NSVT\",\"GR_NSVT\"};\n"
                             "\t\tcommanderWeapon=\"GR_NSVT\";\n"
                             // (turned out at it, aimed along it: its K10-T collimator, drawn)
                             "\t\tcommanderGunOpticsModel=\"optika_empty\";\n"
                             "\t\tclass ComTurret\n\t\t{\n\t\t\tturretAxis=\"OsaVelitele\";\n"
                             "\t\t\tgunAxis=\"OsaHlavneVelitele\";\n"
                             "\t\t\tsoundServo[]={\"Vehicles\\gun_elevate\",0.000316228,1.2};\n"
                             "\t\t\tgunBeg=\"usti hlavne\";\n\t\t\tgunEnd=\"konec hlavne\";\n"
                             "\t\t\tminElev=-6;\n\t\t\tmaxElev=60;\n\t\t\tminTurn=-360;\n\t\t\tmaxTurn=360;\n"
                             "\t\t\tbody=\"OtocVelitele\";\n\t\t\tgun=\"OtocHlavenVelitele\";\n\t\t};\n\t};\n";
                    // Helicopter passengers sat 10 cm above their seats
                    // (Transport: cargoProxyOffset; every helicopter inherits it)
                    stock << "\tclass Air: AllVehicles\n\t{\n\t};\n"
                             "\tclass Helicopter: Air\n\t{\n\t\tcargoProxyOffset[]={0,-0.1,0};\n\t};\n";
                    // the Mi-8 (BuildMi8): the Mi-17 with the user's door NSV, its
                    // gunner at it, 50-round boxes; the gun elevates from -60 to +15
                    // and turns 70 degrees toward the nose (minTurn), 45 toward the
                    // tail: further, it hits the door's frame (measured against
                    // mi8_hip.blend's mi17_hip_LOD0). The gunner stays put (the UH-60
                    // MG's way); aimed down the gun, the view rides on it (gunnerview)
                    if (GMi8Built)
                    {
                        stock << "\tclass Mi17: Helicopter\n\t{\n\t};\n"
                                 "\tclass GR_Mi8: Mi17\n\t{\n\t\tdisplayName=\"Mi-8\";\n\t\tmodel=\"gr_mi8\";\n"
                                 "\t\tweapons[]={\"GR_NSVT\"};\n"
                                 "\t\tmagazines[]={\"GR_NSVT\",\"GR_NSVT\",\"GR_NSVT\",\"GR_NSVT\",\"GR_NSVT\",\"GR_NSVT\"};\n"
                                 "\t\tgunnerAction=\"ManActGRNSVGunner\";\n\t\tgunnerUsesPilotView=0;\n"
                                 "\t\tgunnerOpticsModel=\"optika_empty\";\n"
                                 "\t\tclass Turret\n\t\t{\n\t\t\tgunAxis=\"osa_hlaven_nsv\";\n\t\t\tturretAxis=\"osa_nsv\";\n"
                                 "\t\t\tgunBeg=\"usti nsv\";\n\t\t\tgunEnd=\"konec nsv\";\n\t\t\tsoundServo[]={};\n"
                                 "\t\t\tminElev=-60;\n\t\t\tmaxElev=15;\n\t\t\tminTurn=-70;\n\t\t\tmaxTurn=45;\n"
                                 "\t\t\tneutralFromGun=1;\n\t\t\tbody=\"otocnsv\";\n\t\t\tgun=\"otochlavennsv\";\n\t\t};\n\t};\n";
                    }
                    // the A-10's pilot: a pistol only (GR_SoldierWJetPilot)
                    stock << "\tclass Plane: Air\n\t{\n\t};\n\tclass A10: Plane\n\t{\n\t\tcrew=\"GR_SoldierWJetPilot\";\n\t};\n";
                    stock << "};\n";
                    // The stock weapons' sights drawn the same way (CfgWeapons is
                    // read-only to addons too): the rifles the replaced soldiers
                    // carry, and the launchers, whose stock optics are one generic
                    // scope. Iron-sighted launchers are seen unmagnified, telescopes
                    // at their real magnification.
                    stock << "class CfgWeapons\n{\n\tclass Default\n\t{\n\t};\n\tclass MGun: Default\n\t{\n\t};\n"
                             "\tclass Riffle: MGun\n\t{\n\t};\n\tclass MachineGun7_6: MGun\n\t{\n\t};\n"
                             "\tclass MachineGun7_6Manual: MachineGun7_6\n\t{\n\t};\n"
                             // (the YakB-12.7's rate)
                             "\tclass MachineGun30: MachineGun7_6\n\t{\n\t};\n"
                             "\tclass MachineGun30E: MachineGun30\n\t{\n\t\treloadTime=0.05;\n\t};\n";
                    const struct
                    {
                        const char *className, *base;
                        GR::SightKind sight;
                        float zoom; // the stock zoom, when the sight keeps it
                    } stockSights[] = {
                        {"M16", "Riffle", GR::SightKind::M16, 0.35f},
                        {"M4", "Riffle", GR::SightKind::M16, 0.35f},
                        {"AK47", "Riffle", GR::SightKind::AK, 0.35f},
                        {"AK74", "Riffle", GR::SightKind::AK, 0.35f},
                        {"AK74SU", "AK74", GR::SightKind::AK, 0.35f},
                        {"AK47CZ", "AK47", GR::SightKind::AK, 0.35f},
                        {"HK", "Riffle", GR::SightKind::MP5, 0.3f},
                        {"M60", "MachineGun7_6Manual", GR::SightKind::M60, 0.35f},
                        {"PK", "MachineGun7_6Manual", GR::SightKind::AK, 0.35f},
                        {"LAWLauncher", "Default", GR::SightKind::LAW, 0},
                        {"CarlGustavLauncher", "LAWLauncher", GR::SightKind::CarlGustav, 0},
                        {"RPGLauncher", "LAWLauncher", GR::SightKind::RPG75, 0},
                        {"AT4Launcher", "CarlGustavLauncher", GR::SightKind::Fagot, 0},
                    };
                    for (const auto& s : stockSights)
                    {
                        const float zoom = Sight(s.sight).zoom;
                        // (one picture per sight and zoom; texture paths must fit 31 characters)
                        std::string file = std::string("sight_") + Sight(s.sight).name + (zoom > 0 || s.zoom == 0.35f ? "" : "_z" + std::to_string(int(s.zoom * 100)));
                        std::string optics = WriteSight(staging, s.sight, zoom > 0 ? zoom : s.zoom, file);
                        stock << "\tclass " << s.className << ": " << s.base << "\n\t{\n\t\tmodelOptics=\"" << optics
                              << "\";\n";
                        stock << BulletDragLine(s.className);
                        if (zoom > 0)
                        {
                            stock << "\t\topticsZoomMin=" << zoom << ";\n\t\topticsZoomMax=" << zoom << ";\n";
                        }
                        // the unguided launchers fire at their real speeds; the Carl
                        // Gustav no longer locks on (the Spigot, deriving from it, still does)
                        for (const UnguidedRound* round : {&LawRound, &Rpg75Round, &CarlGustavRound})
                        {
                            if (std::string(s.className) == round->launcher)
                            {
                                stock << "\t\tinitSpeed=" << round->speed << ";\n\t\tcanLock=0;\n";
                            }
                        }
                        // the LAW and the RPG-75 are single-shot: loaded with their one
                        // rocket, thrown away fired (Man::KeepDisposableLaunchers)
                        if (std::string(s.className) == "LAWLauncher" || std::string(s.className) == "RPGLauncher")
                        {
                            stock << "\t\tdisposable=1;\n";
                        }
                        if (std::string(s.className) == "LAWLauncher")
                        {
                            stock << GLawConfig; // (the user's, extended and collapsed: BuildLaw)
                        }
                        // (the Carl Gustav, deriving from the LAW, is reloaded, not
                        // thrown away; the Spigot derives from it)
                        if (std::string(s.className) == "CarlGustavLauncher")
                        {
                            // (and the user's model with its reload's parts: BuildCarlGustaf)
                            stock << "\t\tdisposable=0;\n" << GCarlGustafConfig;
                        }
                        if (std::string(s.className) == "AT4Launcher")
                        {
                            stock << "\t\tinitSpeed=30;\n\t\tcanLock=1;\n";
                            // (none of the Carl Gustav's reload's parts: its own model)
                            stock << "\t\tloadSequence=0;\n\t\tpartSelections[]={};\n";
                        }
                        stock << "\t};\n";
                    }
                    stock << "};\n";
                    // The mod's addon, and the Resistance expansion's (its pistols arm
                    // the replaced soldiers), are active in every mission: stock
                    // missions list neither, and units with weapons from an addon a
                    // mission has not activated stop it from starting.
                    stock << "class CfgAddons\n{\n\tclass PreloadAddons\n\t{\n\t\tclass GhostRecon\n\t\t{\n"
                             "\t\t\tlist[]={\"GhostRecon\",\"BIS_Resistance\"};\n\t\t};\n\t};\n};\n";
                    // Real ballistics for the unguided anti-tank rounds (UnguidedRound):
                    // no motor in flight, no guidance; the AT-4 Spigot (AT4, deriving
                    // from the Carl Gustav's) keeps the stock wire guidance.
                    stock << "class CfgAmmo\n{\n\tclass Default\n\t{\n\t};\n\tclass AT3: Default\n\t{\n\t};\n";
                    for (const UnguidedRound* round : {&LawRound, &Rpg75Round, &CarlGustavRound, &M136Round})
                    {
                        // (the AT4's M136: the Carl Gustav's warhead, its own flight)
                        const char* base = round == &Rpg75Round   ? "LAW"
                                           : round == &M136Round ? "CarlGustav"
                                                                 : "AT3";
                        stock << "\tclass " << round->ammo << ": " << base << "\n\t{\n"
                              << "\t\tthrustTime=0;\n\t\tthrust=0;\n\t\tinitTime=0;\n\t\tmaxSpeed=" << round->speed
                              << ";\n\t\tsideAirFriction=" << round->airFriction
                              << ";\n\t\tirLock=0;\n\t\tmanualControl=0;\n\t\tmaxControlRange=0;\n\t\tmaneuvrability=0;\n\t};\n";
                    }
                    // the command-guided anti-tank missiles (GuidedAmmoConfig); the
                    // TOW's and the Shturm's with two side nozzles (BuildTowJets),
                    // the Shturm spinning and spiralling round its line
                    {
                        std::string guided = GuidedAmmoConfig;
                        // the missiles' flight as the real ones' (their thrust, burn and
                        // drag fitted to their times of flight: TOW 3,750 m in about
                        // 21 s, the Shturm 5 km in 14.5 s, the Malyutka 3 km in 26 s, the
                        // Spigot 2 km in 11 s, the Svir 5 km in 17.6 s)
                        static const struct
                        {
                            const char* head;
                            const char* flight;
                        } flights[] = {
                            {"\tclass GR_TOWAmmo: Hellfire\n\t{\n",
                             "\t\tthrust=172;\n\t\tthrustTime=1.6;\n\t\tsideAirFriction=0.1325;\n\t\ttimeToLive=25;\n"},
                            {"\tclass AT6: Hellfire\n\t{\n",
                             "\t\tthrust=296;\n\t\tthrustTime=2;\n\t\tsideAirFriction=0.0842;\n\t\ttimeToLive=20;\n"},
                            {"\tclass GR_MalyutkaAmmo: AT3\n\t{\n",
                             "\t\tthrust=80;\n\t\tthrustTime=26;\n\t\tsideAirFriction=1.795;\n\t\ttimeToLive=30;\n"},
                            {"\tclass GR_SpigotAmmo: AT3\n\t{\n",
                             "\t\tthrust=148;\n\t\tthrustTime=11;\n\t\tsideAirFriction=1.603;\n\t\ttimeToLive=15;\n"},
                            {"\tclass GR_SvirAmmo: Hellfire\n\t{\n",
                             "\t\tthrust=127;\n\t\tthrustTime=6;\n\t\tsideAirFriction=0.2084;\n\t\ttimeToLive=20;\n"}};
                        for (const auto& f : flights)
                        {
                            if (const size_t at = guided.find(f.head); at != std::string::npos)
                            {
                                guided.insert(at + std::strlen(f.head), f.flight);
                            }
                        }
                        // (the stock ones: the AH-64's Hellfire 8 km in about 27 s, the
                        // Maverick 6 km in 15 s from an A-10, the Stinger 4.8 km in 8.5 s,
                        // the Strela 3.4 km in 9 s; the Hellfire's own class untouched,
                        // the rockets derived from it)
                        guided += "\tclass HellfireApach: Hellfire\n\t{\n\t\tthrust=217;\n\t\tthrustTime=2.5;\n"
                                  "\t\tsideAirFriction=0.0599;\n\t\ttimeToLive=35;\n\t};\n"
                                  "\tclass Maverick: Hellfire\n\t{\n\t\tthrust=127;\n\t\tthrustTime=3.5;\n"
                                  "\t\tsideAirFriction=0.0381;\n\t\ttimeToLive=30;\n\t};\n";
                        if (!GTowJets.empty())
                        {
                            const std::string jets = "\t\tmodel=\"tow2\";\n" + GTowJets;
                            for (const char* head : {"\tclass GR_TOWAmmo: Hellfire\n\t{\n", "\tclass AT6: Hellfire\n\t{\n"})
                            {
                                if (const size_t at = guided.find(head); at != std::string::npos)
                                {
                                    const bool shturm = std::string(head).find("AT6") != std::string::npos;
                                    guided.insert(at + std::strlen(head),
                                                  jets + (shturm ? "\t\tflightSpin=5;\n\t\tcorkscrew=0.5;\n"
                                                                   "\t\tcorkscrewSpin=1.5;\n"
                                                                 : ""));
                                }
                            }
                        }
                        stock << guided;
                    }
                    // the mortars' rounds: high explosive (the M821's and the O-832's
                    // burst), smoke (a cloud where it lands, two minutes), illumination
                    // (lit as it tops its arc, a minute under its parachute; the M816's
                    // seen by night vision alone, dim to the eye); flights up to
                    // 50 s, outliving the stock 20
                    stock << "\tclass Grenade: Default\n\t{\n\t};\n\tclass MortarShell: Grenade\n\t{\n\t};\n"
                             "\tclass GrenadeHand: Grenade\n\t{\n\t};\n\tclass SmokeShell: GrenadeHand\n\t{\n\t};\n"
                             "\tclass Flare: Grenade\n\t{\n\t};\n";
                    for (const char* he : {"GR_M821HE", "GR_O832HE"})
                    {
                        stock << "\tclass " << he << ": MortarShell\n\t{\n\t\thit=80;\n\t\tindirectHit=50;\n"
                              << "\t\tindirectHitRange=" << (he[3] == 'M' ? 14 : 13) << ";\n\t\tminRange=80;\n"
                              << "\t\tminRangeProbab=0.5;\n\t\tmidRange=1500;\n\t\tmidRangeProbab=0.6;\n"
                              << "\t\tmaxRange=5000;\n\t\tmaxRangeProbab=0.3;\n\t\ttimeToLive=90;\n"
                              << "\t\tarmDistance=0;\n\t\tcost=300;\n\t\tvisibleFire=20;\n\t\taudibleFire=30;\n"
                              << "\t\tvisibleFireTime=5;\n\t\tsoundHit[]={\"Explosions\\expl4\",100,1};\n\t};\n";
                    }
                    for (const char* smoke : {"GR_M819Smoke", "GR_D832Smoke"})
                    {
                        stock << "\tclass " << smoke << ": SmokeShell\n\t{\n\t\tmodel=\"mortarShell\";\n"
                              << "\t\tsmokeOnImpact=1;\n\t\tsmokeTime=120;\n\t\tsimulationStep=0.05;\n\t};\n";
                    }
                    for (const char* illum : {"GR_M853Illum", "GR_S832Illum", "GR_M816IR"})
                    {
                        const bool ir = std::string(illum) == "GR_M816IR";
                        stock << "\tclass " << illum << ": Flare\n\t{\n\t\tmodel=\"mortarShell\";\n"
                              << "\t\tillumAtApex=1;\n\t\tillumTime=60;\n\t\tlightColor[]="
                              << (ir ? "{0.12,0.12,0.12,0}" : "{1,0.97,0.9,0}") << ";\n\t};\n";
                    }
                    // the Stinger and Strela: guided (and locking) out to 3 km
                    // (their flight as the real ones': the Stinger 4.8 km in 8.5 s, the
                    // Strela 3.4 km in 9 s; self-destructing at 17 and 15 s)
                    stock << "\tclass AA: CarlGustav\n\t{\n\t\tmaxControlRange=3000;\n\t\tthrust=469;\n\t\tthrustTime=2.5;\n"
                             "\t\tsideAirFriction=0.1056;\n\t\ttimeToLive=17;\n\t};\n"
                             "\tclass 9K32: AA\n\t{\n\t\tthrust=319;\n\t\tthrustTime=7;\n\t\tsideAirFriction=0.647;\n"
                             "\t\ttimeToLive=15;\n\t};\n";
                    stock << "\tclass AT4: CarlGustav\n\t{\n\t\tthrustTime=1.5;\n\t\tthrust=300;\n\t\tmaxSpeed=200;\n"
                             "\t\tsideAirFriction=1;\n\t\tirLock=1;\n\t\tmanualControl=1;\n\t\tmaxControlRange=200;\n"
                             "\t\tmaneuvrability=1;\n\t};\n";
                    // The heavy rounds (ShotShell::BulletStrikes, PassThrough): the
                    // machine guns' 7.62 mm through a man or a car; the 12.7 mm (the
                    // M2, DShK) into an APC and sparking off vehicles, as the cannons'
                    // 20-30 mm do (the Shilka's, the Vulcan's, the chain guns',
                    // the helicopters'); and the M82's .50 BMG: a man killed with one
                    // shot and torn as by a blast, knocked, a big puff of dust
                    // (penetration in mm of steel at the muzzle: the stock rifles'
                    // 5.56/5.45 mm, the machine guns' 7.62 mm, the 12.7 mm's AP;
                    // every 12.7 mm, the M2's and NSV's too, wounds as the M82's)
                    stock << "\tclass BulletSingle: Default\n\t{\n\t\tpenetration=4.5;\n\t};\n"
                             "\tclass Bullet7_6: BulletSingle\n\t{\n\t\tpenetration=9;\n\t};\n"
                             "\tclass Bullet12_7: Bullet7_6\n\t{\n\t\tpenetration=22;\n\t\thitSparks=1;\n\t\tblastWound=1;\n\t};\n"
                             "\tclass ExplosiveBullet: BulletSingle\n\t{\n\t\thitSparks=1;\n\t};\n"
                             "\tclass GR_Bullet50: Bullet12_7\n\t{\n\t\thit=45;\n\t\tindirectHit=6;\n"
                             "\t\tindirectHitRange=0.3;\n\t\tknockback=60;\n\t\tblastWound=1;\n\t\timpactDust=1.25;\n\t};\n"
                             // the Mi-24's nose gun: the YakB-12.7, a 12.7 mm (not the stock
                             // 30 mm with its blast)
                             "\tclass Bullet30: ExplosiveBullet\n\t{\n\t};\n"
                             "\tclass Bullet30E: Bullet30\n\t{\n\t\thit=15;\n\t\tindirectHit=1;\n\t\tindirectHitRange=0.2;\n"
                             "\t\texplosive=0;\n\t\tpenetration=22;\n\t\tblastWound=1;\n\t};\n";
                    stock << "};\n";
                    // Vehicles' armour against rounds going through (ShotShell::
                    // PassThrough): mm of steel at the front, sides, rear and top, by
                    // class (or the nearest base listed). A 12.7 mm (22) goes through
                    // a BRDM or M113 anywhere, a BMP's sides, rear and top, no tank;
                    // a 7.62 mm (9) through cars, trucks, aircraft, a BRDM's sides.
                    struct Armour
                    {
                        const char* vehicle;
                        int front, side, rear, top;
                    };
                    const Armour armours[] = {
                        {"Car", 2, 2, 2, 2},       {"Motorcycle", 1, 1, 1, 1}, {"Air", 4, 4, 4, 4},
                        {"Ship", 3, 3, 3, 3},      {"Tank", 250, 80, 40, 30},  {"APC", 15, 13, 13, 10},
                        {"M113", 15, 13, 13, 13},  {"Vulcan", 15, 13, 13, 13}, {"M2StaticMG", 3, 3, 3, 3},
                        {"BMP", 33, 16, 16, 6},    {"BMP2", 33, 16, 16, 6},    {"BRDM", 10, 7, 7, 7},
                        {"BRDM2", 10, 7, 7, 7},    {"M2A2", 30, 25, 25, 15},   {"Bradley", 30, 25, 25, 15},
                        {"ZSU", 12, 10, 10, 8},
                    };
                    stock << "class CfgGRArmor\n{\n";
                    for (const Armour& a : armours)
                    {
                        stock << "\tclass " << a.vehicle << "\n\t{\n\t\tarmor[]={" << a.front << "," << a.side << ","
                              << a.rear << "," << a.top << "};\n\t};\n";
                    }
                    stock << "};\n";
                    // what a soldier may carry (InventoryRules): magazines for his
                    // rifle (fewer with an under-barrel grenade launcher or shotgun,
                    // whose rounds count apart), grenades, a reloadable launcher's rockets
                    stock << "class CfgGRInventory\n{\n\tprimary=10;\n\tprimaryWithGrenadeLauncher=6;\n"
                             "\tgrenadeLauncher=6;\n\tprimaryWithShotgun=8;\n\tshotgun=4;\n\tfrag=2;\n\tsmoke=2;\n"
                             "\trockets=2;\n};\n";
                    // the weapon select screen's pools (see WeaponPools)
                    stock << "class CfgGRWeaponPools\n{\n";
                    for (const char* side : {"West", "East", "Resistance"})
                    {
                        stock << "\tclass " << side << "\n\t{\n";
                        for (const auto& pool : WeaponPools)
                        {
                            if (std::string(pool.side) == side)
                            {
                                stock << "\t\tclass " << pool.kitClass << "\n\t\t{\n\t\t\tweapons[]={" << pool.weapons
                                      << "};\n\t\t\tpistols[]={" << pool.pistols << "};\n\t\t\tlaunchers[]={"
                                      << pool.launchers << "};\n\t\t};\n";
                            }
                        }
                        stock << "\t};\n";
                    }
                    stock << "};\n";
                    const fs::path bin = mod / "bin";
                    fs::create_directories(bin);

                    // Classes the stock addons define (the XMS, Steyr and G36
                    // soldiers and weapons): changed in bin\config-final, which the
                    // engine applies after every addon (an addon redefines its
                    // classes over bin\config.bin).
                    {
                        std::ostringstream final;
                        final << "// Ghost Recon mod: changes to classes the stock addons define, applied after them.\n"
                                 // (the guns' smoke the BRDM-2's MGunClouds is: the stock's own)
                                 "class WeaponCloudsGun\n{\n};\nclass WeaponCloudsMGun: WeaponCloudsGun\n{\n};\n"
                                 "class CfgVehicles\n{\n\tclass All\n\t{\n\t\tclass ViewOpticsBase\n\t\t{\n\t\t};\n\t};\n"
                                 "\tclass AllVehicles: All\n\t{\n\t};\n"
                                 "\tclass Land: AllVehicles\n\t{\n\t};\n\tclass Man: Land\n\t{\n\t};\n"
                                 "\tclass Soldier: Man\n\t{\n\t};\n\tclass SoldierWB: Soldier\n\t{\n\t};\n"
                                 "\tclass SoldierWSaboteur: SoldierWB\n\t{\n\t};\n"
                                 "\tclass SoldierWSaboteurPipe: SoldierWSaboteur\n\t{\n\t};\n"
                                 "\tclass SoldierWSaboteurDay: SoldierWSaboteurPipe\n\t{\n\t};\n";
                        // the stock static M2's gunner view across the whole screen (iron
                        // sights, not a periscope: no bars at the sides)
                        final << "\tclass LandVehicle: Land\n\t{\n\t};\n\tclass Tank: LandVehicle\n\t{\n\t};\n"
                                 "\tclass RussianTank: Tank\n\t{\n\t};\n"
                                 "\tclass T80: RussianTank\n\t{\n\t\tcommanderOverride=1;\n"
                                 // (its commander's NSVT fired from inside as well: F)
                                 "\t\tcommanderGunTurnedIn=1;\n\t\tcommanderGunOpticsModel=\"optika_empty\";\n"
                                 // (the T-80 as the T-80B: its 1A33, the 1G42 sight drawn by the
                                 // engine, fireControl=9: laser, lead laid off by the computer;
                                 // 3.9x and 8x, the zoom keys between them; its night channel)
                                 "\t\tdisplayName=\"T-80B\";\n\t\tfireControl=9;\n\t\tlaserRangeMax=4000;\n"
                                 "\t\tnightOptics=1;\n\t\tgunnerOpticsModel=\"optika_empty\";\n"
                                 "\t\tclass ViewOptics\n\t\t{\n\t\t\tinitAngleX=0;\n\t\t\tminAngleX=-30;\n\t\t\tmaxAngleX=30;\n"
                                 "\t\t\tinitAngleY=0;\n\t\t\tminAngleY=-100;\n\t\t\tmaxAngleY=100;\n"
                                 "\t\t\tinitFov=0.158;\n\t\t\tminFov=0.0787;\n\t\t\tmaxFov=0.158;\n\t\t\tnightFov=0.127;\n"
                                 "\t\t\tdiscreteZoom=1;\n\t\t};\n"
                                 "\t\tmagazines[]={\"Heat120\",\"Shell120\",\"GR_Svir120\","
                                 "\"MachineGun12_7\"};\n\t};\n"
                                 "\tclass APC: Tank\n\t{\n\t};\n\tclass M113: APC\n\t{\n\t\tstabilization=0;\n\t};\n"
                                 "\tclass M2StaticMG: M113\n\t{\n\t\tgunnerOpticsWide=1;\n\t\tgunnerOpticsColor[]={1,1,1,1};\n\t};\n";
                        // the BRDM-2 with its BPU turret (brdm2.blend: BuildBrdm2): the KPVT
                        // and the coaxial PKT, the 1PZ-2 sight (fireControl 5: its range set
                        // by hand, Page Up and Down), the guns' belts going as they run out
                        if (GBrdm2Built)
                        {
                            final << "\tclass BRDM: LandVehicle\n\t{\n\t};\n"
                                     "\tclass GR_BRDM2: BRDM\n\t{\n\t\tdisplayName=\"BRDM-2\";\n\t\tmodel=\"gr_brdm2\";\n"
                                     "\t\thasGunner=1;\n\t\tgunnerAction=\"ManActZSUGunner\";\n"
                                     "\t\tgunnerInAction=\"ManActZSUGunner\";\n\t\tforceHideGunner=1;\n"
                                     // (an armoured car's crew's panel: its weapons, rounds
                                     // and range, as a tank's; a car's shows none)
                                     "\t\tunitInfoType=\"UnitInfoTank\";\n"
                                     "\t\ttransportSoldier=2;\n\t\tthreat[]={0.8,0.7,0.5};\n\t\tcost=250000;\n"
                                     "\t\tweapons[]={\"GP_KPVT\",\"GP_PKT\",\"CarHorn\"};\n"
                                     "\t\tmagazines[]={\"GP_KPVT\",\"GP_KPVT\",\"GP_PKT\",\"GP_PKT\"};\n"
                                     "\t\tbeltWeapons[]={\"GP_PKT\",\"GP_KPVT\"};\n"
                                     "\t\tfireControl=5;\n\t\tstabilization=0;\n\t\tlaserRangeMax=2000;\n"
                                     "\t\tclass MGunClouds: WeaponCloudsMGun\n\t\t{\n\t\t};\n"
                                     "\t\tgunnerOpticsModel=\""
                                  << (GTankSightBuilt ? "optika_tank_fc" : "optika_empty")
                                  << "\";\n"
                                     "\t\tclass ViewOptics\n\t\t{\n\t\t\tinitAngleX=0;\n\t\t\tminAngleX=-30;\n\t\t\tmaxAngleX=30;\n"
                                     "\t\t\tinitAngleY=0;\n\t\t\tminAngleY=-100;\n\t\t\tmaxAngleY=100;\n"
                                     "\t\t\tinitFov=0.583;\n\t\t\tminFov=0.175;\n\t\t\tmaxFov=0.583;\n\t\t};\n"
                                     "\t\tclass Turret\n\t\t{\n\t\t\tgunAxis=\"OsaHlavne\";\n\t\t\tturretAxis=\"OsaVeze\";\n"
                                     "\t\t\tgunBeg=\"usti hlavne\";\n\t\t\tgunEnd=\"konec hlavne\";\n"
                                     "\t\t\tsoundServo[]={\"Vehicles\\gun_elevate\",0.01,1};\n"
                                     "\t\t\tminElev=-5;\n\t\t\tmaxElev=30;\n\t\t\tminTurn=-360;\n\t\t\tmaxTurn=360;\n"
                                     "\t\t\tbody=\"OtocVez\";\n\t\t\tgun=\"OtocHlaven\";\n\t\t};\n\t};\n";
                        }
                        // the AH-64's gunner sight: FLIR (thermalOptics; the night vision key
                        // going off, white hot, black hot), on a white screen (thermalColor[])
                        final << "\tclass Air: AllVehicles\n\t{\n\t};\n\tclass Helicopter: Air\n\t{\n\t};\n"
                                 "\tclass AH64: Helicopter\n\t{\n\t\tthermalOptics=1;\n\t\tthermalColor[]={1,1,1};\n"
                                 // (its crew in the Cobra's seats' poses: the addon's own are not
                                 // made for the Ghost Recon soldiers, and its pilot's view sank with
                                 // them; its pilot's video screen, the Cobra sight display's
                                 // texture's lower left, showing the gunner's sight, its thermal
                                 // picture green as the AH-64A's; the screen the square above
                                 // the HSI, its face textured data\blck_sum, not the HSI's)
                                 "\t\tdriverAction=\"ManActAH1Pilot\";\n\t\tgunnerAction=\"ManActAH1Gunner\";\n"
                                 "\t\tpipScreen=\"data\\blck_sum.pac\";\n"
                                 "\t\tpipScreenUV[]={0.22,0.174,0.829,0.873};\n\t\tpipFov=0.1;\n"
                                 // (by day its TV in black and white; through the FLIR, green)
                                 "\t\tpipThermalColor[]={0.35,1,0.3};\n\t\tpipMono=1;\n"
                                 // (its screen small: fewer scanlines, so they show)
                                 "\t\tpipScanlines[]={36,0.4};\n"
                                 // (its pilot, posed as the Cobra's, sat low: raised)
                                 "\t\tdriverProxyOffset[]={0,0.2,0};\n\t};\n";
                        // the AH-64D (BuildAh64d): the pilot's left MFD the gunner's sight
                        // (FLIR white hot, as the D's), the right one the moving map
                        if (GAh64dBuilt)
                        {
                            final << "\tclass GR_AH64D: AH64\n\t{\n\t\tdisplayName=\"AH-64D Apache\";\n"
                                     "\t\tmodel=\"gr_ah64d\";\n"
                                     "\t\tpipScreen=\"gr\\ah64d\\mfd_l.paa\";\n"
                                     "\t\tpipScreenUV[]={0.555,0.426,0.879,0.793};\n\t\tpipFov=0.1;\n"
                                     "\t\tpipThermalColor[]={1,1,1};\n\t\tpipScanlines[]={60,0.25};\n"
                                     "\t\tmapScreen=\"apac\\apach_kokpit2.paa\";\n"
                                     "\t\tmapScreenUV[]={0.074,0.426,0.398,0.793};\n\t\tmapScreenAspect=1.04;\n"
                                     // (its TSD: heading up, the aircraft fixed low on it; its TV
                                     // by day black and white, its FLIR grey)
                                     "\t\tmapScreenHeadingUp=1;\n\t\tpipMono=1;\n\t};\n";
                        }
                        // the Mi-24's pilot's gunsight: its fixed reticle, the rockets' moving
                        // one, the gunner's missile's, a tone once laid on it (pilotSight:
                        // Transport::DrawPilotSight; 2 for a Mi-24P, its cannon the pilot's)
                        // and its moving map: the island's map in the pilot's map box (the
                        // panel texture's glass, 16 by 13 cm), two strips crossing where it is
                        // (mapScreen: World::UpdateMapScreen)
                        // (its reticles seen through the sight's glass only: pilotSightGlass)
                        final << "\tclass Mi24: Helicopter\n\t{\n\t\tpilotSight=1;\n"
                                 // (4 Shturms, all its rocket pods firing S-5M HE: mi24_V.blend)
                                 "\t\tweapons[]={\"GP_YakB12_7\",\"GP_ShturmV\",\"GP_S5M\"};\n"
                                 "\t\tmagazines[]={\"GP_YakB12_7\",\"GP_ShturmV\",\"GP_S5M\"};\n"
                                 "\t\tpilotSightGlass=\"data\\a10_hudn.paa\";\n"
                                 "\t\tmapScreen=\"data\\hind_pilot_palubkab.paa\";\n"
                                 "\t\tmapScreenUV[]={0.404,0.33,0.921,0.662};\n\t\tmapScreenAspect=1.22;\n";
                        // (its own model, the HUD's glass as the Mi-24P's: BuildMi24)
                        if (GMi24Built)
                        {
                            final << "\t\tmodel=\"gr_mi24v\";\n";
                        }
                        final << "\t};\n";
                        // the V-80 (the Resistance addon's Kamov, a Mi-24's kin): its Shkval
                        // screen showing its sight, by day only, in black and white
                        final << "\tclass Kamov: Mi24\n\t{\n\t\tpipScreen=\"o\\vehl\\v-80_pb_obr.pac\";\n"
                                 "\t\tpipScreenUV[]={0.03,0.05,0.97,0.93};\n\t\tpipFov=0.12;\n\t\tpipMono=1;\n"
                                 // (its gunner's own view through the Shkval as black and
                                 // white as the screen: opticsMono)
                                 "\t\tpipScanlines[]={48,0.35};\n\t\topticsMono=1;\n\t};\n";
                        // the Mi-24P (mi24_P.blend: BuildMi24): no chin turret, the GSh-30K
                        // fixed on its right side, the pilot's (fixedGun; pilotSight 2, his
                        // moving reticle the cannon's too); the gunner's turret his sight
                        if (GMi24PBuilt)
                        {
                            final << "\tclass GR_Mi24P: Mi24\n\t{\n\t\tdisplayName=\"Mi-24P\";\n\t\tmodel=\"gr_mi24p\";\n"
                                     "\t\tfixedGun=1;\n\t\tpilotSight=2;\n"
                                     "\t\tweapons[]={\"GP_GSh30\",\"HellfireLauncherHind\",\"GP_S5P\"};\n"
                                     "\t\tmagazines[]={\"GP_GSh30\",\"HellfireLauncherHind\",\"GP_S5P\"};\n\t};\n";
                        }
                        // the AH-1's pilot's head-up display, an AH-1F's (pilotSight 3:
                        // Transport::DrawAH1Hud), on the HUD's glass in its cockpit
                        final << "\tclass Cobra: Helicopter\n\t{\n\t\tpilotSight=3;\n"
                                 "\t\tpilotSightGlass=\"data\\cobra_kokpit_huds.paa\";\n\t};\n";
                        // the OH-58's: a thermal sight too, and the gunner's screen in the
                        // cockpit (its kiowa_mfd1 faces, the quarter of the texture the left
                        // screen shows) showing what his sight sees (pipScreen: World::DrawPipScreen)
                        final << "\tclass OH58: Helicopter\n\t{\n\t\tthermalOptics=1;\n\t\tthermalColor[]={1,1,1};\n"
                                 "\t\tpipScreen=\"oh58\\kiowa_mfd1.paa\";\n\t\tpipFov=0.12;\n\t\tpipMono=1;\n"
                                 "\t\tpipScreenUV[]={0.002,0.002,0.501,0.502};\n\t};\n";
                        // the M1's and the M60's fire control (TransportFireControl.cpp): the
                        // laser rangefinder on the gunner's lights key, the M32 reticle drawn by
                        // the engine (red; green through the thermal sight), the lead (the M1's
                        // as the turret moves, the M60's set at lasing); thermal sights, green
                        {
                            // (the sights' fields: the M1's and M60's 3x and 10x, the Bradley's
                            // 4x and 12x; the Bradley's: ranging only, its TOW's crosshair 2.9
                            // mils left and 2.84 down of the gun's, a red thermal screen)
                            const char* sight = GTankSightBuilt ? "optika_tank_fc" : "optika_tank_gunner";
                            const char* tankView = "\t\tclass ViewOptics: ViewOpticsBase\n\t\t{\n\t\t\tinitFov=0.233;\n"
                                                   "\t\t\tminFov=0.07;\n\t\t\tmaxFov=0.233;\n\t\t\tdiscreteZoom=1;\n\t\t};\n";
                            final << "\tclass M1Abrams: Tank\n\t{\n\t\tfireControl=1;\n\t\tlaserRangeMax=7990;\n"
                                     "\t\tthermalOptics=1;\n\t\tthermalColor[]={0.35,1,0.3};\n\t\tgunnerOpticsModel=\""
                                  << sight << "\";\n" << tankView << "\t};\n"
                                  << "\tclass M60: Tank\n\t{\n\t\tfireControl=2;\n\t\tlaserRangeMax=5000;\n"
                                     "\t\tthermalOptics=1;\n\t\tthermalColor[]={0.35,1,0.3};\n\t\tgunnerOpticsModel=\""
                                  << sight << "\";\n" << tankView << "\t};\n"
                                  << "\tclass Bradley: M113\n\t{\n\t\tstabilization=2;\n\t\tfireControl=3;\n\t\tlaserRangeMax=3990;\n"
                                     "\t\tmissileSightOffset[]={-2.9,2.84};\n\t\tthermalOptics=1;\n"
                                     "\t\tthermalColor[]={1,0.3,0.25};\n\t\tgunnerOpticsModel=\""
                                  << sight
                                  << "\";\n\t\tclass ViewOptics: ViewOpticsBase\n\t\t{\n\t\t\tinitFov=0.175;\n"
                                     "\t\t\tminFov=0.058;\n\t\t\tmaxFov=0.175;\n\t\t\tdiscreteZoom=1;\n\t\t};\n\t};\n";
                            // the Vulcan's lead-computing sight with its ranging radar (fireControl=4);
                            // stabilization (Tank: 2 both planes, the default): none on the BMP-1,
                            // the M113 (above) and the Vulcan, the gun's elevation only on the T-55;
                            // the T-72's and T-80's commander lays the gun (commanderOverride)
                            final << "\tclass Vulcan: M113\n\t{\n\t\tfireControl=4;\n\t\tgunnerOpticsModel=\"" << sight
                                  << "\";\n\t};\n"
                                     // (the BMPs' gunner sights, fireControl=8: the BMP-1's 1PN22M1
                                     // and the BMP-2's BPK-2-42, ranges set on the dial, their night
                                     // channels)
                                     "\tclass BMP: APC\n\t{\n\t\tstabilization=0;\n\t\tfireControl=8;\n"
                                     "\t\tlaserRangeMax=4000;\n\t\tnightOptics=1;\n\t\tgunnerOpticsModel=\"optika_empty\";\n"
                                     "\t\tclass ViewOptics: ViewOpticsBase\n\t\t{\n\t\t\tinitFov=0.117;\n\t\t\tminFov=0.117;\n"
                                     "\t\t\tmaxFov=0.127;\n\t\t\tnightFov=0.127;\n\t\t\tdiscreteZoom=1;\n\t\t};\n\t};\n"
                                     "\tclass BMP2: BMP\n\t{\n\t\tstabilization=2;\n"
                                     "\t\tclass ViewOptics: ViewOpticsBase\n\t\t{\n\t\t\tinitFov=0.0875;\n\t\t\tminFov=0.0875;\n"
                                     "\t\t\tmaxFov=0.127;\n\t\t\tnightFov=0.127;\n\t\t\tdiscreteZoom=1;\n\t\t};\n\t};\n"
                                     "\tclass T55G: Tank\n\t{\n\t\tstabilization=1;\n\t};\n"
                                     // (the T-72 as the T-72B: its 1A40-1, the TPD-K1 by day and the
                                     // 1K13-49's night channel, drawn by the engine: fireControl=7,
                                     // TransportFireControl.cpp; 8x by day, 5.5x at night)
                                     "\tclass T72: RussianTank\n\t{\n\t\tcommanderOverride=1;\n\t\tcommanderGunOpticsModel=\"optika_empty\";\n"
                                     "\t\tdisplayName=\"T-72B\";\n\t\tfireControl=7;\n\t\tlaserRangeMax=4000;\n"
                                     "\t\tnightOptics=1;\n\t\tgunnerOpticsModel=\"optika_empty\";\n"
                                     "\t\tclass ViewOptics: ViewOpticsBase\n\t\t{\n\t\t\tinitFov=0.0875;\n"
                                     "\t\t\tminFov=0.0875;\n\t\t\tmaxFov=0.127;\n\t\t\tnightFov=0.127;\n\t\t\tdiscreteZoom=1;\n\t\t};\n\t};\n";
                        }
                        // XMS -> the M4 with an Aimpoint (the soldiers keep their M4 magazines)
                        final << "\tclass SoldierWXMS: SoldierWB\n\t{\n\t\tweapons[]={\"GR_M4CCO\",\"NVGoggles\",\"Throw\","
                                 "\"Put\"};\n\t};\n"
                              << "\tclass SoldierWSaboteurXMS: SoldierWSaboteurDay\n\t{\n\t\tweapons[]={\"GR_M4CCO\","
                                 "\"Binocular\",\"Throw\",\"Put\"};\n\t};\n";
                        // Steyr soldier -> Nigel Tunney, the British specialist, with the L85
                        final << "\tclass SoldierWSteyr: SoldierWB\n\t{\n\t\tmodel=\"\\gr\\uk_tunney\";\n"
                                 "\t\tweapons[]={\"GR_SA80\",\"GR_M9\",\"Throw\",\"Put\"};\n"
                                 "\t\tmagazines[]={\"GR_SA80\",\"GR_SA80\",\"GR_SA80\",\"GR_SA80\",\"GR_SA80\",\"GR_M9\","
                                 "\"GR_M9\",\"HandGrenade\",\"HandGrenade\",\"HandGrenade\",\"HandGrenade\"};\n\t};\n";
                        // G36 soldier -> Klaus Henkel, the German specialist, keeping the G36
                        final << "\tclass SoldierWG36a: SoldierWB\n\t{\n\t\tmodel=\"\\gr\\de_henkel\";\n"
                                 "\t\tweapons[]={\"G36a\",\"GR_M9\",\"Throw\",\"Put\"};\n"
                                 "\t\tmagazines[]={\"G36aMag\",\"G36aMag\",\"G36aMag\",\"G36aMag\",\"G36aMag\",\"GR_M9\","
                                 "\"GR_M9\",\"HandGrenade\",\"HandGrenade\",\"HandGrenade\",\"HandGrenade\"};\n\t};\n";
                        final << "};\n";
                        // the Steyr and the G36 keep their models, with their scopes drawn
                        // and at their real magnifications (picture-in-picture)
                        final << "class CfgWeapons\n{\n\tclass Default\n\t{\n\t};\n\tclass MGun: Default\n\t{\n\t};\n"
                                 "\tclass Riffle: MGun\n\t{\n\t};\n";
                        for (const auto& [cls, kind] : {std::pair<const char*, GR::SightKind>{"SteyrBase", GR::SightKind::AUG},
                                                        {"G36aBase", GR::SightKind::G36}})
                        {
                            const SightSpec& spec = Sight(kind);
                            const std::string optics =
                                WriteSight(staging, kind, spec.zoom, std::string("sight_") + spec.name);
                            final << "\tclass " << cls << ": Riffle\n\t{\n\t\tmodelOptics=\"" << optics
                                  << "\";\n\t\topticsZoomMin=" << spec.zoom << ";\n\t\topticsZoomMax=" << spec.zoom
                                  << ";\n\t};\n";
                        }
                        // the BMP-2's missiles: the Spigot (9M111 Fagot, SACLOS), not the stock Malyutka
                        final << "\tclass LAWLauncher: Default\n\t{\n\t};\n\tclass CarlGustavLauncher: LAWLauncher\n\t{\n\t};\n"
                                 "\tclass AT3Launcher: CarlGustavLauncher\n\t{\n\t};\n"
                                 "\tclass HellfireLauncherBMP2: AT3Launcher\n\t{\n\t\tammo=\"GR_SpigotAmmo\";\n"
                                 "\t\tdisplayName=\"9M111 Fagot\";\n\t\tdisplayNameMagazine=\"9M111\";\n"
                                 "\t\tshortNameMagazine=\"9M111\";\n\t};\n";
                        // the Mi-24V's nose gun: the YakB-12.7 rotary machine gun (4,000 to
                        // 4,500 rounds a minute, 1,470 rounds), not the stock 30 mm cannon
                        final << "\tclass MachineGun7_6: MGun\n\t{\n\t};\n\tclass MachineGun12_7: MachineGun7_6\n\t{\n\t};\n"
                                 "\tclass GP_YakB12_7: MachineGun12_7\n\t{\n\t\tdisplayName=\"12.7mm YakB\";\n"
                                 "\t\tdisplayNameMagazine=\"12.7mm YakB\";\n\t\tshortNameMagazine=\"12.7mm\";\n"
                                 "\t\tcount=1470;\n\t\treloadTime=0.014;\n\t\tinitSpeed=810;\n"
                              // (its burst one looped recording at its rate: WriteYakbBurst)
                              << (GYakbBurst ? "\t\tsound[]={\"\\gr\\s\\yakb_burst.wav\",3.1622777,1};\n"
                                               "\t\tsoundContinuous=1;\n"
                                             : "")
                              << "\t};\n";
                        // the Mi-24P's: the GSh-30K, twin-barrelled 30 mm (about 2,400 rounds
                        // a minute, 250 rounds)
                        final << "\tclass MachineGun30: MachineGun7_6\n\t{\n\t};\n\tclass MachineGun30E: MachineGun30\n\t{\n\t};\n"
                                 "\tclass GP_GSh30: MachineGun30E\n\t{\n\t\tdisplayName=\"30mm GSh-30K\";\n"
                                 "\t\tdisplayNameMagazine=\"30mm GSh-30K\";\n\t\tshortNameMagazine=\"30mm\";\n"
                                 "\t\tcount=250;\n\t\treloadTime=0.025;\n\t\tinitSpeed=940;\n\t};\n";
                        // the BRDM-2's: the KPVT (14.5 mm, 600 rounds a minute, 1,000 m/s,
                        // belts of 50) and the coaxial PKT (7.62 mm, 700 a minute, belts of 250)
                        final << "\tclass GP_KPVT: MachineGun12_7\n\t{\n\t\tdisplayName=\"14.5mm KPVT\";\n"
                                 "\t\tdisplayNameMagazine=\"14.5mm KPVT\";\n\t\tshortNameMagazine=\"14.5mm\";\n"
                                 "\t\tammo=\"GP_Bullet14_5\";\n\t\tcount=50;\n\t\treloadTime=0.1;\n\t\tinitSpeed=1000;\n\t};\n"
                                 "\tclass GP_PKT: MachineGun7_6\n\t{\n\t\tdisplayName=\"7.62mm PKT\";\n"
                                 "\t\tdisplayNameMagazine=\"7.62mm PKT\";\n\t\tshortNameMagazine=\"7.62mm\";\n"
                                 "\t\tcount=250;\n\t\treloadTime=0.086;\n\t\tinitSpeed=855;\n\t};\n";
                        // the Mi-24V's: 4 Shturms (the inner pylons carry rocket pods), and
                        // the inner pods' S-5M HE rockets (64)
                        final << "\tclass ZuniLauncher38: AT3Launcher\n\t{\n\t\tinitSpeed=45;\n\t};\n\tclass Rocket57x64: ZuniLauncher38\n\t{\n\t};\n"
                                 "\tclass HellfireLauncher: AT3Launcher\n\t{\n\t};\n"
                                 // (the TOW, with its two side jets, from the M2A2 and the
                                 // AH-1 too: the M2A2's launcher fired the AT-3's ammunition)
                                 "\tclass HellfireLauncherM2A2: AT3Launcher\n\t{\n\t\tammo=\"GR_TOWAmmo\";\n\t};\n"
                                 "\tclass HellfireLauncherCobra: HellfireLauncher\n\t{\n\t\tammo=\"GR_TOWAmmo\";\n\t};\n"
                                 "\tclass HellfireLauncherHind: HellfireLauncher\n\t{\n\t};\n"
                                 "\tclass GP_ShturmV: HellfireLauncherHind\n\t{\n\t\tcount=4;\n\t};\n"
                                 "\tclass GP_S5M: Rocket57x64\n\t{\n\t\tammo=\"GP_S5M\";\n\t\tdisplayName=\"57mm S-5M HE\";\n"
                                 "\t\tdisplayNameMagazine=\"57mm S-5M HE\";\n\t\tshortNameMagazine=\"S-5M\";\n"
                                 // (128 in its four pods; each shot one from every pod: 4)
                                 "\t\tcount=128;\n\t\tmultiplier=4;\n\t};\n"
                                 // (the Mi-24P's stock rockets in its two pods, a pair a shot)
                                 "\tclass GP_S5P: Rocket57x64\n\t{\n\t\tmultiplier=2;\n\t};\n"
                                 // (the V-80's: its Vikhrs, not the Hind's Shturms)
                                 "\tclass HellfireLauncherKamov: HellfireLauncherHind\n\t{\n\t\tammo=\"GR_VikhrAmmo\";\n"
                                 "\t\tdisplayName=\"9K121 Vikhr\";\n\t\tdisplayNameMagazine=\"9K121 Vikhr\";\n"
                                 "\t\tshortNameMagazine=\"Vikhr\";\n\t};\n";
                        final << "};\n";
                        // (the KPVT's round: a 14.5 mm, three times a 12.7's blow; the S-5M:
                        // high explosive, its blast wider, little against armour)
                        final << "class CfgAmmo\n{\n\tclass Default\n\t{\n\t};\n\tclass BulletSingle: Default\n\t{\n\t};\n"
                                 "\tclass Bullet7_6: BulletSingle\n\t{\n\t};\n\tclass Bullet12_7: Bullet7_6\n\t{\n\t};\n"
                                 "\tclass GP_Bullet14_5: Bullet12_7\n\t{\n\t\thit=30;\n\t\tindirectHit=6;\n"
                                 "\t\tindirectHitRange=0.3;\n\t\tmaxRange=1500;\n\t\tcost=10;\n\t};\n"
                                 "\tclass AT3: Default\n\t{\n\t};\n\tclass Hellfire: AT3\n\t{\n\t};\n"
                                 // the AH-1's and AH-64's rockets as the Hydra 70 (Mk 66 motor):
                                 // 45 m/s off the tube, 1.07 s burn, 739 m/s at burnout ~420 m
                                 // out, 10.5 km at best elevation (Missile::Simulate's drag
                                 // fitted: 1 km in 1.9 s, 3 km in 5.3, 5 km in 10.0); the CCIP
                                 // (PredictRocketPath) flies the same numbers
                                 "\tclass Zuni: Hellfire\n\t{\n\t\tthrust=790;\n\t\tthrustTime=1.07;\n\t\tinitTime=0.05;\n"
                                 "\t\tsideAirFriction=0.082;\n\t\tmaxSpeed=750;\n\t\ttimeToLive=40;\n\t};\n"
                                 // (the Hind's S-5: ~600 m/s at burnout after 1.1 s, about 7 km
                                 // at best: 1 km in 2.2 s, 3 km in 7.1)
                                 "\tclass Rocket57: Zuni\n\t{\n\t\tthrust=620;\n\t\tthrustTime=1.1;\n"
                                 "\t\tsideAirFriction=0.12;\n\t\tmaxSpeed=620;\n\t\ttimeToLive=30;\n\t};\n"
                                 "\tclass GP_S5M: Rocket57\n\t{\n\t\thit=120;\n\t\tindirectHit=220;\n\t\tindirectHitRange=5;\n\t};\n"
                                 // the V-80's Vikhr: laser beam riding (flown on the sight
                                 // line as the Shturm is), fast (6 km in about 14 s, 10 km
                                 // in 28), two side nozzles, spinning and corkscrewing
                                 "\tclass AT6: Hellfire\n\t{\n\t};\n"
                                 "\tclass GR_VikhrAmmo: AT6\n\t{\n\t\thit=900;\n\t\tthrust=296;\n\t\tthrustTime=2;\n"
                                 "\t\tsideAirFriction=0.0426;\n\t\ttimeToLive=35;\n\t\tmaxControlRange=10000;\n"
                                 "\t\tflightSpin=5;\n\t\tcorkscrew=0.5;\n\t\tcorkscrewSpin=1.5;\n"
                              << (GTowJets.empty() ? std::string() : "\t\tmodel=\"tow2\";\n" + GTowJets) << "\t};\n};\n";
                        // the selections the engine shows and hides on their own in the
                        // models the mod writes (MLODs: their sections split along them
                        // as they load, ShapeAdapter): the helicopters' still and blurred
                        // rotors (the Mi-24P's cannon barrels share the blades'
                        // texture), the TOW's clamp and rounds
                        final << "class CfgModels\n{\n\tclass Default\n\t{\n\t};\n";
                        for (const char* heli : {"gr_mi8", "gr_mi24v", "gr_mi24p", "gr_ah64d"})
                        {
                            final << "\tclass " << heli << ": Default\n\t{\n\t\tsections[]={\"velka vrtule staticka\","
                                     "\"velka vrtule blur\",\"mala vrtule staticka\",\"mala vrtule blur\",\"zasleh\"};\n\t};\n";
                        }
                        final << "\tclass tow: Default\n\t{\n\t\tsections[]={\"lock_open\",\"lock_closed\",\"load_round\","
                                 "\"fired_round\"};\n\t};\n"
                                 // (the mortars' rounds, each shown only as it drops)
                                 "\tclass m252: Default\n\t{\n\t\tsections[]={\"drop_he\",\"drop_smk\",\"drop_ill\","
                                 "\"drop_ir\"};\n\t};\n"
                                 "\tclass podnos: Default\n\t{\n\t\tsections[]={\"drop_he\",\"drop_smk\",\"drop_ill\"};\n"
                                 "\t};\n};\n";
                        std::ofstream(bin / "config-final.cpp") << final.str();
                    }
                    const fs::path overlay = stagingRoot / "stock_classes.cpp";
                    std::ofstream(overlay) << stock.str();
                    if (ConfigCommand::Merge((fs::path(cwaDir) / "BIN" / "CONFIG.BIN").string(), overlay.string(),
                                             (bin / "config.bin").string(), true) != 0)
                    {
                        throw std::runtime_error("cannot write the mod's bin\\config.bin");
                    }
                }

                fs::create_directories(mod / "AddOns");
                if (PboCommand::Pack(staging.string(), (mod / "AddOns" / "gr.pbo").string(), false) != 0)
                {
                    throw std::runtime_error("cannot pack gr.pbo");
                }
                WriteTestMission(mod / "missions" / "gr_test.Eden");
                WriteSquadMission(mod / "missions" / "gr_squad.Eden");
                WriteCampaignMission(mod / "missions" / "gp_campaign.Eden");
                std::cout << "Mod ready: " << mod.string() << std::endl;
            }
            catch (const CLI::RuntimeError&)
            {
                throw;
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}

void SetupAnim(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("anim", "Convert a BMF animation to RTM for a converted CHR character");
    static std::string input, output, skeleton, upper;
    static bool inPlace = false;
    cmd->add_option("input", input, "BMF file")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Output .rtm")->required();
    cmd->add_option("--skeleton", skeleton, "CHR character the animation plays on (bind pose and bone list)")
        ->required()
        ->check(CLI::ExistingFile);
    cmd->add_flag("--in-place", inPlace, "Remove the root's travel over the cycle and store it as the RTM step");
    cmd->add_option("--upper", upper, "Equipment BMF whose upper-body bones replace the movement animation's")
        ->check(CLI::ExistingFile);
    cmd->callback(
        []()
        {
            try
            {
                auto model = GR::ReadChr(ReadFile(skeleton));
                auto anim = GR::ReadBmf(ReadFile(input));
                GR::Animation top;
                if (!upper.empty())
                {
                    top = GR::ReadBmf(ReadFile(upper));
                }
                auto rtm = GR::ToRtm(model, anim, GR::CharacterScale, inPlace, upper.empty() ? nullptr : &top);
                auto bytes = GR::WriteRtm(rtm);
                std::ofstream out(output, std::ios::binary);
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                if (!out)
                {
                    throw std::runtime_error("cannot write " + output);
                }
                std::cout << input << " -> " << output << " (" << rtm.phases.size() << " phases, " << rtm.bones.size()
                          << " bones, step x " << rtm.stepX << " z " << rtm.stepZ << " m)" << std::endl;
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}
void SetupPose(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("pose", "Debug: write a CHR posed at one frame of a BMF animation as a P3D");
    static std::string input, anim, output, upperAnim;
    static float time = 0.5f;
    cmd->add_option("input", input, "CHR file")->required()->check(CLI::ExistingFile);
    cmd->add_option("anim", anim, "BMF file")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Output .p3d")->required();
    cmd->add_option("--time", time, "Normalised time 0..1");
    cmd->add_option("--upper", upperAnim, "Equipment BMF for the upper body");
    cmd->callback(
        []()
        {
            try
            {
                auto model = GR::ReadChr(ReadFile(input));
                GR::Animation upperBmf;
                if (!upperAnim.empty())
                {
                    upperBmf = GR::ReadBmf(ReadFile(upperAnim));
                }
                auto rtm = GR::ToRtm(model, GR::ReadBmf(ReadFile(anim)), GR::CharacterScale, true,
                                     upperAnim.empty() ? nullptr : &upperBmf);
                const GR::RtmPhase* phase = &rtm.phases.front();
                for (const auto& p : rtm.phases)
                {
                    if (p.time <= time)
                    {
                        phase = &p;
                    }
                }
                GR::ConvertOptions options;
                options.scale = GR::CharacterScale;
                auto lod = GR::ToVisualLod(model, options);
                const float lift = GR::SoldierLift(model, GR::CharacterScale); // as the soldier P3D is
                float bindLow = 1e9f, posedLow = 1e9f;
                for (size_t v = 0; v < lod.points.size(); v++)
                {
                    float in[3] = {lod.points[v].x, lod.points[v].y + lift, lod.points[v].z};
                    bindLow = std::min(bindLow, in[1]);
                    float out[3] = {0, 0, 0};
                    float total = 0;
                    for (size_t b = 0; b < lod.selections.size(); b++)
                    {
                        float w = lod.selections[b].pointWeights[v];
                        if (w <= 0)
                        {
                            continue;
                        }
                        const float* m = phase->matrices[b].m;
                        for (int r = 0; r < 3; r++)
                        {
                            out[r] += w * (m[r] * in[0] + m[3 + r] * in[1] + m[6 + r] * in[2] + m[9 + r]);
                        }
                        total += w;
                    }
                    if (total > 0)
                    {
                        lod.points[v] = {out[0] / total, out[1] / total, out[2] / total, 0};
                    }
                    posedLow = std::min(posedLow, lod.points[v].y);
                }
                std::cout << "lowest point: bind " << bindLow << " m, posed " << posedLow << " m" << std::endl;
                lod.selections.clear();
                auto bytes = Poseidon::Asset::Formats::MLOD::WriteMlod({lod});
                std::ofstream f(output, std::ios::binary);
                f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                std::cout << "posed at t=" << phase->time << " -> " << output << std::endl;
                // in the converted (engine) frame, where the soldier faces +Z:
                // the right hand -> left hand line, about where the rifle points
                {
                    auto bind = GR::BindPose(model);
                    auto engineAt = [&](const char* boneName) -> GR::Vec3
                    {
                        for (size_t b = 0; b < model.bones.size(); b++)
                        {
                            if (model.bones[b].name == boneName)
                            {
                                GR::Vec3 p =
                                    GR::ToEngine({bind[b].m[9], bind[b].m[10], bind[b].m[11]}, GR::CharacterScale);
                                const float* m = phase->matrices[b].m;
                                return {m[0] * p.x + m[3] * p.y + m[6] * p.z + m[9],
                                        m[1] * p.x + m[4] * p.y + m[7] * p.z + m[10],
                                        m[2] * p.x + m[5] * p.y + m[8] * p.z + m[11]};
                            }
                        }
                        return {};
                    };
                    GR::Vec3 r = engineAt("RHand"), l = engineAt("LHand"), h = engineAt("Head"), t = engineAt("RToe");
                    std::cout << "engine frame (soldier faces +Z): hands (" << l.x - r.x << ", " << l.y - r.y << ", "
                              << l.z - r.z << "), right hand at (" << r.x << ", " << r.y << ", " << r.z
                              << "), head at (" << h.x << ", " << h.y << ", " << h.z << "), right toe at (" << t.x
                              << ", " << t.y << ", " << t.z << ")" << std::endl;
                }
                // where the weapon points in the right hand's frame: towards the left hand
                auto world = GR::AnimatedPose(model, GR::ReadBmf(ReadFile(anim)), 0);
                int rh = -1, lh = -1;
                for (size_t b = 0; b < model.bones.size(); b++)
                {
                    rh = model.bones[b].name == "RHand" ? int(b) : rh;
                    lh = model.bones[b].name == "LHand" ? int(b) : lh;
                }
                if (rh >= 0 && lh >= 0)
                {
                    GR::Vec3 d{world[lh].m[9] - world[rh].m[9], world[lh].m[10] - world[rh].m[10],
                               world[lh].m[11] - world[rh].m[11]};
                    GR::Vec3 fwd = GR::ToBoneLocal(world[rh], d);
                    GR::Vec3 up = GR::ToBoneLocal(world[rh], {0, 0, 1});
                    std::cout << "right hand -> left hand, in right hand axes: (" << fwd.x << ", " << fwd.y << ", "
                              << fwd.z << "); world up in right hand axes: (" << up.x << ", " << up.y << ", " << up.z
                              << ")" << std::endl;
                    int rt = -1;
                    for (size_t b = 0; b < model.bones.size(); b++)
                    {
                        rt = model.bones[b].name == "RToe" ? int(b) : rt;
                    }
                    std::cout << "world: hands (" << d.x << ", " << d.y << ") toes from root ("
                              << world[rt].m[9] - world[0].m[9] << ", " << world[rt].m[10] - world[0].m[10] << ")"
                              << std::endl;
                }
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}
} // namespace

void GhostReconCommand::Setup(CLI::App& app)
{
    auto* gr = app.add_subcommand("gr", "Ghost Recon (2001) asset import");
    gr->require_subcommand(1);
    SetupScan(*gr);
    SetupInfo(*gr);
    SetupTexture(*gr);
    SetupModel(*gr);
    SetupSoldier(*gr);
    SetupAnim(*gr);
    SetupMod(*gr);
    SetupPose(*gr);
    SetupSight(*gr);
    SetupSightDraw(*gr);
    SetupDropChart(*gr);
    SetupSizeChart(*gr);
    SetupSightImport(*gr);
    SetupObj(*gr);
    SetupCamo(*gr);
}

} // namespace PoseidonTools
