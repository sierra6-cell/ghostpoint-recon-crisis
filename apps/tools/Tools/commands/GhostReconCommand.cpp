#include "GhostReconCommand.hpp"
#include "ConfigCommand.hpp"
#include "PboCommand.hpp"

#include <Poseidon/Asset/Formats/GhostRecon/GhostReconConvert.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>
#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>
#include <Poseidon/Graphics/Textures/Image.hpp>
#include <Poseidon/Graphics/Textures/ImageContainer.hpp>
#include <Poseidon/Graphics/Textures/PAAEncoder.hpp>

#include <CLI/App.hpp>
#include <CLI/Option.hpp>
#include <CLI/Validators.hpp>
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <cmath>
#include <string>
#include <thread>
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
            std::cout << "  mesh: " << mesh.faces.size() << " triangles, material " << mesh.materialIndex << " ("
                      << (mesh.materialIndex < m.materials.size() ? m.materials[mesh.materialIndex].name : "?")
                      << "), texture " << mesh.textureIndex << std::endl;
        }
        for (const auto& p : o.positions)
        {
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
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
                    PrintModel(GR::ReadQob(data));
                }
                else if (ext == ".chr")
                {
                    PrintModel(GR::ReadChr(data));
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
void ConvertTextures(const GR::Model& model, const fs::path& source, const std::string& folder)
{
    fs::path root = FindInstallRoot(source);
    fs::create_directories(folder);
    for (const auto& t : model.textures)
    {
        std::string stem = Lower(fs::path(t.name).stem().string());
        fs::path dst = fs::path(folder) / (stem + ".paa");
        if (fs::exists(dst))
        {
            continue;
        }
        fs::path src = FindTexture(source, root, t.name);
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
        auto fmt = rsb.bitsAlpha ? Poseidon::PixelFormat::ARGB4444 : Poseidon::PixelFormat::DXT1;
        if (!Poseidon::PAAEncoder::WritePAA(dst.string(), img, fmt))
        {
            throw std::runtime_error("cannot write " + dst.string());
        }
        std::cout << "  " << src.filename().string() << " -> " << dst.string() << std::endl;
    }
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
                                    "083_tum_wb1",      "009_tum_ssl_1",   "012_tum_ssr_1", "1075_tum_pivot_l",
                                    "1076_tum_pivot_r", "744_tud_torso_f1"};
    static const char* crouch[] = {"300_tcm_base",     "321_tcm_wk1",     "325_tcm_wk2",   "325_tcm_wk2",
                                   "322_tcm_wbk_1",    "309_tcm_ssl_1",   "310_tcm_ssr_1", "1089_tcm_pivot_l",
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

struct StatePlan
{
    std::string rtm;             // file name inside the mod, e.g. "u_rifle_walkf.rtm"
    std::string legs;            // BMF
    std::string hands;           // BMF for the upper body, or empty
    bool travel = false;         // locomotion: root travel becomes the RTM step
    bool holdEnd = false;        // keep only the final pose (dead states)
    float rate = 1;              // playback speed-up (sprint is the run cycle played faster)
    GR::WeaponPlacement weapons; // which weapon is in the hands, which slung
};

// Picks the Ghost Recon animation for a Cold War Assault move state from its name.
StatePlan PlanState(const std::string& state)
{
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
    }
    else
    {
        plan.legs = LegsAnimation(stance, motion);
        const char* upper = HandsAnimation(stance, hands);
        plan.hands = upper ? upper : "";
        plan.travel = motion != Motion::Idle && motion != Motion::TurnLeft && motion != Motion::TurnRight;
        plan.rate = motion == Motion::Sprint ? 1.6f : 1.0f;
        plan.rtm = std::string(stanceName[static_cast<int>(stance)]) + "_" + handsName[static_cast<int>(hands)] + "_" +
                   motionName[static_cast<int>(motion)];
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

// Copies CfgMovesMC to CfgMovesGR, pointing the infantry states at Ghost Recon
// animations and the blend lists at Ghost Recon bones.
// `blendExtra` goes at the end of BlendAnims, `classExtra` at the end of the class.
std::string MakeMovesConfig(const std::vector<std::string>& lines, const std::map<std::string, StatePlan>& plans,
                            const std::map<std::string, float>& durations, const std::string& animPrefix,
                            const std::string& blendExtra, const std::string& classExtra)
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
            out << "class CfgMovesGR: CfgMovesMC\n";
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
                            out << indent << "speed=" << -d->second << ";\n";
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
                        out << "\t\t\tspeed=" << -d->second << ";\n";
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
// closest to it: the class keeps that weapon's ammunition, modes, optics and
// AI behaviour, and takes Ghost Recon's model, magazine size, muzzle velocity
// and firing sounds.
struct WeaponPlan
{
    const char* gun;       // .gun file in Mods/*/Equip
    const char* className; // CfgWeapons class
    const char* base;      // Cold War Assault class it derives from
    const char* displayName;
    bool ownMagazine; // the class is its own magazine (rifles, MGs)
};

const WeaponPlan WeaponPlans[] = {
    {"m16.GUN", "GR_M16", "M16", "M16A2", true},
    {"m4.GUN", "GR_M4", "M4", "M4A1", true},
    {"sa80.GUN", "GR_SA80", "M16", "SA80", true},
    {"m16gl.gun", "GR_M16GL", "M16GrenadeLauncher", "M16A2 / M203", false},
    {"ak47.gun", "GR_AK47", "AK47", "AK-47", true},
    {"ak74.gun", "GR_AK74", "AK74", "AK-74", true},
    {"AKS74U.GUN", "GR_AKS74U", "AK74SU", "AKS-74U", true},
    {"ak74gl.gun", "GR_AK74GL", "AK74GrenadeLauncher", "AK-74 / GP-25", false},
    {"mp5.GUN", "GR_MP5", "HK", "MP5A3", true},
    {"mp5SD.GUN", "GR_MP5SD", "HK", "MP5SD", true},
    {"m24.GUN", "GR_M24", "M21", "M24", true},
    {"Dragunov.GUN", "GR_SVD", "SVDDragunov", "SVD", true},
    {"m249.GUN", "GR_M249", "M60", "M249 SAW", true},
    {"RPK74.GUN", "GR_RPK74", "PK", "RPK-74", true},
    {"MG3.gun", "GR_MG3", "M60", "MG3", true},
    {"at4.gun", "GR_AT4", "AT4Launcher", "AT4", false},
    {"russianat4.gun", "GR_RPG29", "RPGLauncher", "RPG-29", false},
};

// Ghost Recon soldiers by kit, all on the rifleman's model for now.
struct SoldierKit
{
    const char* className;
    const char* displayName;
    const char* weapon; // primary; also its magazine
    int magazines;
    const char* launcher = nullptr;
    const char* launcherMagazine = nullptr;
};

const SoldierKit SoldierKits[] = {
    {"GR_US_Rifleman", "Ghost Recon rifleman", "GR_M16", 6},
    {"GR_US_Gunner", "Ghost Recon gunner", "GR_M249", 3},
    {"GR_US_Sniper", "Ghost Recon sniper", "GR_M24", 6},
    {"GR_US_Demolitions", "Ghost Recon demolitions", "GR_MP5", 4, "GR_AT4", "AT4Launcher"},
};

// Cold War Assault weapon classes the plans derive from, with their bases, as
// the addon config has to redeclare them.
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
    {"MachineGun7_6Manual", "MachineGun7_6"},
    {"M60", "MachineGun7_6Manual"},
    {"PK", "MachineGun7_6Manual"},
    {"M16GrenadeLauncher", nullptr},
    {"AK74GrenadeLauncher", nullptr},
    {"LAWLauncher", "Default"},
    {"RPGLauncher", "LAWLauncher"},
    {"CarlGustavLauncher", "LAWLauncher"},
    {"AT4Launcher", "CarlGustavLauncher"},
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

// Converts every planned weapon into staging/w (models), staging (textures)
// and staging/s (sounds), and returns its CfgWeapons classes.
std::string BuildWeapons(const fs::path& grDir, const fs::path& staging, const std::vector<std::string>& gameConfig)
{
    fs::create_directories(staging / "w");
    fs::create_directories(staging / "s");
    std::ostringstream cfg;
    cfg << "class CfgWeapons\n{\n";
    for (const auto& b : WeaponBases)
    {
        cfg << "\tclass " << b[0] << (b[1] ? std::string(": ") + b[1] : std::string()) << "\n\t{\n\t};\n";
    }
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
        fs::path qob = FindInInstall(grDir, "Model", modelName);
        if (qob.empty() || Ext(qob) != ".qob")
        {
            std::cerr << "  warning: model " << modelName << " for " << plan.gun << " not found, skipped" << std::endl;
            continue;
        }
        GR::Model model = GR::ReadQob(ReadFile(qob));
        GR::ConvertOptions options;
        options.texturePath = [](const std::string& name)
        {
            std::string path = "gr\\" + Lower(fs::path(name).stem().string()) + ".paa";
            if (path.size() > 31)
            {
                throw std::runtime_error("texture path longer than 31 characters: " + path);
            }
            return path;
        };
        std::string file = Lower(std::string(plan.className).substr(3));
        auto lods = GR::ToWeaponLods(model, options);
        auto data = Poseidon::Asset::Formats::MLOD::WriteMlod(lods);
        std::ofstream(staging / "w" / (file + ".p3d"), std::ios::binary)
            .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        ConvertTextures(model, qob, staging.string());

        // Firing sounds: single shot, three-round burst.
        std::map<std::string, std::string> sounds;
        if (const GR::TextNode* selective = root.Child("Selective"))
        {
            for (const auto& option : selective->children)
            {
                auto it = option.attributes.find("StartSound");
                if (it == option.attributes.end())
                {
                    continue;
                }
                std::string wav = Lower(it->second);
                fs::path src = FindInInstall(grDir, "Sound", wav);
                if (src.empty())
                {
                    continue;
                }
                // a fresh file rather than a copy, which would keep the read-only install file's attributes
                auto sound = ReadFile(src);
                std::ofstream(staging / "s" / wav, std::ios::binary)
                    .write(reinterpret_cast<const char*>(sound.data()), static_cast<std::streamsize>(sound.size()));
                std::string kind = wav.size() > 7 ? wav.substr(wav.size() - 6, 2) : "";
                sounds.emplace(kind, wav);
            }
        }

        const std::string capacity = root.ChildText("MagazineCapacity");
        const std::string velocity = root.ChildText("VelocityCoefficient0");
        cfg << "\tclass " << plan.className << ": " << plan.base << "\n\t{\n"
            << "\t\tscopeWeapon=2;\n"
            << "\t\tmodel=\"\\gr\\w\\" << file << "\";\n"
            << "\t\tdisplayName=\"" << plan.displayName << "\";\n";
        if (plan.ownMagazine)
        {
            cfg << "\t\tscopeMagazine=2;\n"
                << "\t\tdisplayNameMagazine=\"" << plan.displayName << "\";\n"
                << "\t\tshortNameMagazine=\"" << plan.displayName << "\";\n"
                << "\t\tmagazines[]={\"" << plan.className << "\"};\n";
            if (!capacity.empty())
            {
                cfg << "\t\tcount=" << capacity << ";\n";
            }
            if (!velocity.empty())
            {
                cfg << "\t\tinitSpeed=" << velocity << ";\n";
            }
        }
        // A firing mode with Ghost Recon's sound: the base weapon's mode copied
        // whole (the config format has no way to extend an inherited class).
        auto mode = [&](const char* name, const char* kind)
        {
            auto it = sounds.find(kind);
            std::vector<std::string> body = ConfigClassBody(gameConfig, {"CfgWeapons", plan.base, name});
            if (it == sounds.end() || body.empty())
            {
                return;
            }
            cfg << "\t\tclass " << name << "\n\t\t{\n";
            for (size_t i = 0; i < body.size(); i++)
            {
                if (body[i] == "sound[]=")
                {
                    // skip the base's sound array
                    while (i < body.size() && body[i] != "};")
                    {
                        i++;
                    }
                    cfg << "\t\t\tsound[]={\"\\gr\\s\\" << it->second << "\",1,1};\n";
                    continue;
                }
                cfg << "\t\t\t" << body[i] << "\n";
            }
            cfg << "\t\t};\n";
        };
        mode("Single", "ss");
        mode("Burst", "ts");
        if (sounds.count("ss"))
        {
            cfg << "\t\tsound[]={\"\\gr\\s\\" << sounds["ss"] << "\",1,1};\n";
        }
        cfg << "\t};\n";
        converted++;
        std::cout << "  " << plan.gun << " -> " << plan.className << " (" << qob.filename().string() << ")"
                  << std::endl;
    }
    cfg << "};\n";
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
    const char* crouched = "\t\t\t\t\tinit=\"this setUnitPos \"\"Middle\"\"; this switchMove \"\"Crouch\"\"\";\n";
    const char* prone = "\t\t\t\t\tinit=\"this setUnitPos \"\"Down\"\"; this switchMove \"\"Lying\"\"\";\n";
    const Unit units[] = {
        {0, 0, 0, "SoldierWB", player.c_str(), false},   {-2.5, 5, 180, "GR_US_Rifleman", "", false},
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

// Empties a folder tree. Windows sometimes refuses to remove files or folders
// for a while after a game run (another process still holding them): files
// are retried for a few seconds, folders that cannot go yet are left empty.
void RemoveTree(const fs::path& path)
{
    std::error_code ec;
    if (!fs::exists(path, ec))
    {
        return;
    }
    std::vector<fs::path> dirs, files;
    for (auto it = fs::recursive_directory_iterator(path, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
    {
        (it->is_directory(ec) ? dirs : files).push_back(it->path());
    }
    for (const auto& f : files)
    {
        fs::permissions(f, fs::perms::owner_write, fs::perm_options::add, ec);
        // a scanner can hold a just-written file for a few seconds
        for (int attempt = 0; !fs::remove(f, ec) && ec; attempt++)
        {
            if (attempt == 50)
            {
                throw fs::filesystem_error("remove", f, ec);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }
    dirs.insert(dirs.begin(), path);
    for (auto d = dirs.rbegin(); d != dirs.rend(); ++d)
    {
        fs::remove(*d, ec); // may fail for now; it is empty either way
    }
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
                fs::path staging = mod / "staging" / "gr";
                RemoveTree(mod / "staging");
                fs::create_directories(staging / "a");
                fs::path chr = fs::path(grDir) / character;

                // Soldier model and textures.
                std::vector<GR::Model> models;
                std::vector<fs::path> sources{chr};
                for (const char* suffix : {"_a", "_b"})
                {
                    fs::path lower = chr.parent_path() / (chr.stem().string() + suffix + chr.extension().string());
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
                    std::string path = "gr\\" + Lower(fs::path(name).stem().string()) + ".paa";
                    if (path.size() > 31)
                    {
                        throw std::runtime_error("texture path longer than 31 characters: " + path);
                    }
                    return path;
                };
                auto lods = GR::ToSoldierLods(lodModels, options);
                auto bytes = Poseidon::Asset::Formats::MLOD::WriteMlod(lods);
                std::ofstream(staging / "us_rifleman.p3d", std::ios::binary)
                    .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                for (size_t i = 0; i < models.size(); i++)
                {
                    ConvertTextures(models[i], sources[i], staging.string());
                }
                std::cout << "Soldier: " << chr.filename().string() << " (" << lods.size() << " LODs)" << std::endl;

                // Moves: plan every state of the game's CfgMovesMC.
                fs::path configText = mod / "staging" / "config_cwa.cpp";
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
                std::map<std::string, StatePlan> plans;
                {
                    bool inMoves = false, inStates = false;
                    int depth = 0;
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
                        }
                    }
                }

                // Convert each distinct animation once.
                GR::Model skeleton = models.front();
                std::map<std::string, float> durations;
                fs::path motion = fs::path(grDir) / "Data" / "Motion";
                std::map<std::string, GR::Animation> cache;
                auto load = [&](const std::string& name) -> const GR::Animation&
                {
                    auto it = cache.find(name);
                    if (it == cache.end())
                    {
                        it = cache.emplace(name, GR::ReadBmf(ReadFile(motion / (name + ".bmf")))).first;
                    }
                    return it->second;
                };
                for (const auto& [state, plan] : plans)
                {
                    if (durations.count(plan.rtm))
                    {
                        continue;
                    }
                    const GR::Animation& legs = load(plan.legs);
                    const GR::Animation* hands = plan.hands.empty() ? nullptr : &load(plan.hands);
                    auto rtm = GR::ToRtm(skeleton, legs, GR::CharacterScale, plan.travel, hands, plan.weapons);
                    if (plan.holdEnd && rtm.phases.size() > 1)
                    {
                        GR::RtmPhase last = rtm.phases.back();
                        last.time = 0;
                        rtm.phases = {last};
                    }
                    auto data = GR::WriteRtm(rtm);
                    std::ofstream(staging / "a" / plan.rtm, std::ios::binary)
                        .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                    durations[plan.rtm] = legs.Seconds() / plan.rate;
                }
                std::cout << "Moves: " << plans.size() << " states, " << durations.size() << " animations" << std::endl;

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

                // Weapons.
                const std::string weapons = BuildWeapons(grDir, staging, lines);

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
                    cfg << "};\n\t\trequiredVersion=1.0;\n\t};\n};\n";
                    cfg << weapons;
                    // Classes from the game config are redeclared with empty bodies and
                    // their bases, as stock addons do.
                    cfg << "class CfgManActions\n{\n};\nclass CfgMovesMC\n{\n};\n";
                    cfg << MakeMovesConfig(lines, plans, durations, "\\gr\\a\\", upperBody, gestures.str());
                    cfg << "class CfgVehicles\n{\n\tclass All\n\t{\n\t};\n\tclass AllVehicles: All\n\t{\n\t};\n"
                           "\tclass Land: AllVehicles\n\t{\n\t};\n\tclass Man: Land\n\t{\n\t};\n"
                           "\tclass Soldier: Man\n\t{\n\t};\n\tclass SoldierWB: Soldier\n\t{\n\t};\n";
                    for (const auto& kit : SoldierKits)
                    {
                        cfg << "\tclass " << kit.className << ": SoldierWB\n\t{\n"
                            << "\t\tdisplayName=\"" << kit.displayName << "\";\n\t\tmodel=\"\\gr\\us_rifleman\";\n"
                            << "\t\tmoves=\"CfgMovesGR\";\n"
                            << "\t\tweapons[]={\"" << kit.weapon << "\"";
                        if (kit.launcher)
                        {
                            cfg << ",\"" << kit.launcher << "\"";
                        }
                        cfg << ",\"Throw\",\"Put\"};\n\t\tmagazines[]={";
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
                }

                fs::create_directories(mod / "AddOns");
                if (PboCommand::Pack(staging.string(), (mod / "AddOns" / "gr.pbo").string(), false) != 0)
                {
                    throw std::runtime_error("cannot pack gr.pbo");
                }
                WriteTestMission(mod / "missions" / "gr_test.Eden");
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
    static std::string input, anim, output;
    static float time = 0.5f;
    cmd->add_option("input", input, "CHR file")->required()->check(CLI::ExistingFile);
    cmd->add_option("anim", anim, "BMF file")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Output .p3d")->required();
    cmd->add_option("--time", time, "Normalised time 0..1");
    cmd->callback(
        []()
        {
            try
            {
                auto model = GR::ReadChr(ReadFile(input));
                auto rtm = GR::ToRtm(model, GR::ReadBmf(ReadFile(anim)), GR::CharacterScale, true);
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
                for (size_t v = 0; v < lod.points.size(); v++)
                {
                    float in[3] = {lod.points[v].x, lod.points[v].y, lod.points[v].z};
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
                }
                lod.selections.clear();
                auto bytes = Poseidon::Asset::Formats::MLOD::WriteMlod({lod});
                std::ofstream f(output, std::ios::binary);
                f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                std::cout << "posed at t=" << phase->time << " -> " << output << std::endl;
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
}

} // namespace PoseidonTools
