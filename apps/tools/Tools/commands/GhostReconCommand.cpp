#include "GhostReconCommand.hpp"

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
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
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
                    std::cout << "Duration " << anim.duration << " s, " << anim.frameCount << " frames, "
                              << anim.tracks.size() << " bones" << std::endl;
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
    cmd->add_option("-f,--format", format, "PAA pixel format (default DXT5 with alpha, DXT1 without)");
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
                    auto fmt = rsb.bitsAlpha ? Poseidon::PixelFormat::DXT5 : Poseidon::PixelFormat::DXT1;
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
                        auto fmt = rsb.bitsAlpha ? Poseidon::PixelFormat::DXT5 : Poseidon::PixelFormat::DXT1;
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
void SetupAnim(CLI::App& gr)
{
    auto* cmd = gr.add_subcommand("anim", "Convert a BMF animation to RTM for a converted CHR character");
    static std::string input, output, skeleton;
    static bool inPlace = false;
    cmd->add_option("input", input, "BMF file")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", output, "Output .rtm")->required();
    cmd->add_option("--skeleton", skeleton, "CHR character the animation plays on (bind pose and bone list)")
        ->required()
        ->check(CLI::ExistingFile);
    cmd->add_flag("--in-place", inPlace, "Remove the root's travel over the cycle and store it as the RTM step");
    cmd->callback(
        []()
        {
            try
            {
                auto model = GR::ReadChr(ReadFile(skeleton));
                auto anim = GR::ReadBmf(ReadFile(input));
                auto rtm = GR::ToRtm(model, anim, GR::CharacterScale, inPlace);
                auto bytes = GR::WriteRtm(rtm);
                std::ofstream out(output, std::ios::binary);
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                if (!out)
                {
                    throw std::runtime_error("cannot write " + output);
                }
                std::cout << input << " -> " << output << " (" << rtm.phases.size() << " phases, " << rtm.bones.size()
                          << " bones, step " << rtm.stepZ << " m)" << std::endl;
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
    SetupAnim(*gr);
    SetupPose(*gr);
}

} // namespace PoseidonTools
