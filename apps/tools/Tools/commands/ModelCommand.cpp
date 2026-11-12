#include "ModelCommand.hpp"
#include "../SDLPreview.hpp"
#include <Poseidon/Graphics/Rendering/Shape/Shape.hpp>
#include <Poseidon/Asset/Probes/AssetInfo.hpp>
#include <Poseidon/Asset/Probes/AssetPreview.hpp>
#include <Poseidon/Asset/Formats/Common/FormatDetector.hpp>
#include <Poseidon/Asset/Formats/P3D/MLODLoader.hpp>
#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>
#include <Poseidon/Asset/Formats/P3D/OdolToMlod.hpp>
#include <Poseidon/Asset/Formats/P3D/ODOLLoader.hpp>
#include <Poseidon/Graphics/Textures/PAADecoder.hpp>
#include <iostream>
#include <iomanip>
#include <fstream>
#include <filesystem>
#include <vector>
#include <algorithm>
#include <cmath>
#include <set>
#include <map>
#include <array>
#include <stdint.h>
#include <CLI/App.hpp>
#include <CLI/Error.hpp>
#include <CLI/Option.hpp>
#include <CLI/TypeTools.hpp>
#include <CLI/Validators.hpp>
#include <cstdio>
#include <functional>
#include <string>
#include <system_error>
#include <utility>

namespace PoseidonTools
{

// Resolve a model's texture reference (e.g. "data\foo.pac") to a file on disk:
// try the reference relative to each root, then a recursive match on its basename.
// `<default>` / `#default#` placeholders resolve to nothing.
static std::filesystem::path resolveTexture(const std::string& texName, const std::filesystem::path& texRoot,
                                            const std::filesystem::path& modelDir)
{
    namespace fs = std::filesystem;
    if (texName.empty() || texName.front() == '<' || texName.front() == '#')
        return {};

    std::string norm = texName;
    std::replace(norm.begin(), norm.end(), '\\', '/');
    fs::path rel(norm);
    fs::path base = rel.filename();

    std::vector<fs::path> roots;
    if (!texRoot.empty())
        roots.push_back(texRoot);
    if (!modelDir.empty())
        roots.push_back(modelDir);

    for (const auto& root : roots)
    {
        std::error_code ec;
        fs::path direct = root / rel;
        if (fs::exists(direct, ec))
            return direct;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec))
        {
            if (ec)
                break;
            if (it->is_regular_file(ec) && it->path().filename() == base)
                return it->path();
        }
    }
    if (fs::exists(norm))
        return fs::path(norm);
    return {};
}

static void setupModelInspect(CLI::App& model)
{
    auto* cmd = model.add_subcommand("inspect", "Inspect P3D model details");
    static std::string inputPath;
    static bool showTextures = false;
    static bool showSelections = false;
    static bool showSections = false;
    static bool showAll = false;
    static bool classify = false;
    static std::string texRoot;

    cmd->add_option("input", inputPath, "Input P3D file path")->required()->check(CLI::ExistingFile);
    cmd->add_flag("-t,--textures", showTextures, "Show texture details");
    cmd->add_flag("-s,--selections", showSelections, "Show named selections");
    cmd->add_flag("--sections", showSections, "Show section details with render hints");
    cmd->add_flag("-a,--all", showAll, "Show all details");
    cmd->add_flag("--classify", classify, "Classify each texture's alpha (opaque/cutout/blend) + render route");
    cmd->add_option("--texroot", texRoot,
                    "Directory to resolve texture paths from (recursive basename match; defaults to model dir)");

    cmd->callback(
        [&]()
        {
            auto info = Poseidon::InspectModel(inputPath);

            std::cout << "File: " << inputPath << std::endl;
            std::cout << "Format: " << info.format << std::endl;
            std::cout << "Version: " << info.version << std::endl;

            if (!info.isSupported)
            {
                std::cerr << "Warning: Format is not fully supported" << std::endl;
                if (!info.errorMessage.empty())
                    std::cerr << "  " << info.errorMessage << std::endl;
            }

            if (!info.valid)
            {
                std::cerr << "Error: Failed to load " << inputPath << std::endl;
                throw CLI::RuntimeError(1);
            }
            std::cout << std::endl;

            std::cout << "LOD Levels: " << info.lodCount << std::endl;
            std::cout << std::endl;

            for (const auto& lod : info.lods)
            {
                std::cout << "LOD " << lod.index << " (Resolution: " << lod.resolution << ")" << std::endl;
                std::cout << "  Points:     " << std::setw(6) << lod.points << std::endl;
                std::cout << "  Faces:      " << std::setw(6) << lod.faces << std::endl;
                std::cout << "  Textures:   " << std::setw(6) << lod.textures << std::endl;
                std::cout << "  Selections: " << std::setw(6) << lod.selections << std::endl;

                if (showAll || showTextures)
                {
                    std::cout << "  Texture List:" << std::endl;
                    for (size_t t = 0; t < lod.textureNames.size(); ++t)
                        std::cout << "    [" << t << "] " << lod.textureNames[t] << std::endl;
                }

                if (showAll || showSelections)
                {
                    std::cout << "  Named Selections:" << std::endl;
                    for (size_t s = 0; s < lod.selectionNames.size(); ++s)
                        std::cout << "    [" << s << "] " << lod.selectionNames[s].first << " ("
                                  << lod.selectionNames[s].second << " points)" << std::endl;
                }

                if (showAll || showSections)
                {
                    std::cout << "  Sections: " << lod.sectionInfos.size() << std::endl;
                    for (const auto& sec : lod.sectionInfos)
                    {
                        std::cout << "    [" << sec.index << "] tex=" << sec.textureName
                                  << " tris=" << sec.triangleCount << " flags=0x" << std::hex << sec.hints << std::dec
                                  << " (" << sec.hintsStr << ")" << std::endl;
                    }
                }
                std::cout << std::endl;
            }

            if (classify)
            {
                std::filesystem::path root = texRoot;
                std::filesystem::path modelDir = std::filesystem::path(inputPath).parent_path();
                std::cout << "Alpha classification";
                if (!root.empty())
                    std::cout << " (texroot: " << root.string() << ")";
                std::cout << ":" << std::endl;

                std::set<std::string> seen;
                int nOpaque = 0, nCutout = 0, nBlend = 0, nMissing = 0;
                for (const auto& lod : info.lods)
                {
                    for (const auto& name : lod.textureNames)
                    {
                        if (name.empty() || name.front() == '<' || name.front() == '#')
                            continue;
                        if (!seen.insert(name).second)
                            continue;

                        std::filesystem::path p = resolveTexture(name, root, modelDir);
                        if (p.empty())
                        {
                            ++nMissing; // not under texroot; counted, not listed (use --texroot to resolve)
                            continue;
                        }
                        Poseidon::DecodedImage img = Poseidon::DecodePAAFile(p.string());
                        if (!img.valid())
                        {
                            std::cout << "  " << name << " -> (decode failed)" << std::endl;
                            ++nMissing;
                            continue;
                        }
                        const size_t n = static_cast<size_t>(img.width) * static_cast<size_t>(img.height);
                        const Poseidon::AlphaStats a = Poseidon::ClassifyAlpha(img.rgba.data(), n);
                        const char* route =
                            a.kind == Poseidon::AlphaStats::Blend    ? "back-to-front alpha pass, NO depth-write"
                            : a.kind == Poseidon::AlphaStats::Cutout ? "opaque pass, depth-write, discard holes"
                                                                     : "opaque pass, depth-write";
                        std::cout << "  " << name << " -> " << Poseidon::AlphaKindName(a.kind) << "  [" << route << "]"
                                  << std::endl;
                        if (a.kind == Poseidon::AlphaStats::Blend)
                            ++nBlend;
                        else if (a.kind == Poseidon::AlphaStats::Cutout)
                            ++nCutout;
                        else
                            ++nOpaque;
                    }
                }
                std::cout << "  Summary: " << nBlend << " blend (deferred), " << nCutout << " cutout, " << nOpaque
                          << " opaque";
                if (nMissing > 0)
                    std::cout << ", " << nMissing << " unresolved (not under texroot)";
                std::cout << std::endl << std::endl;
            }
        });
}

static void setupModelConvert(CLI::App& model)
{
    auto* cmd = model.add_subcommand("convert", "Convert P3D model formats (MLOD/ODOL)");
    static std::string inputPath;
    static std::string outputPath;
    static bool verbose = false;

    cmd->add_option("input", inputPath, "Input P3D file path")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", outputPath, "Output P3D file path")->required();
    cmd->add_flag("-v,--verbose", verbose, "Verbose output");

    cmd->callback(
        [&]()
        {
            if (verbose)
                std::cout << "Converting: " << inputPath << " -> " << outputPath << std::endl;

            auto* shape = new LODShapeWithShadow();
            if (!shape->LoadOptimized(inputPath.c_str()))
            {
                std::cerr << "Error: Failed to load " << inputPath << std::endl;
                delete shape;
                throw CLI::RuntimeError(1);
            }

            if (verbose)
            {
                std::cout << "Loaded successfully" << std::endl;
                std::cout << "LOD levels: " << static_cast<int>(shape->NLevels()) << std::endl;
                for (int i = 0; i < shape->NLevels(); ++i)
                {
                    Shape* lod = shape->Level(i);
                    if (lod)
                    {
                        std::cout << "  LOD " << i << " (res=" << shape->Resolution(i) << "): " << lod->NPoints()
                                  << " points, " << lod->NFaces() << " faces, " << lod->NTextures() << " textures, "
                                  << lod->NNamedSel() << " selections" << std::endl;
                    }
                }
            }

            shape->SaveOptimized(outputPath.c_str());

            if (verbose)
                std::cout << "Saved successfully as ODOL v7" << std::endl;
            else
                std::cout << "Converted: " << inputPath << " -> " << outputPath << std::endl;

            delete shape;
        });
}

static void setupModelMlod(CLI::App& model)
{
    auto* cmd = model.add_subcommand("mlod", "Write a binarized (ODOL) model as an editable MLOD");
    static std::string inputPath, outputPath;
    cmd->add_option("input", inputPath, "ODOL P3D")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", outputPath, "MLOD P3D")->required();
    cmd->callback(
        []()
        {
            try
            {
                auto lods = Poseidon::Asset::Formats::MLOD::OdolToMlod(inputPath);
                for (const auto& lod : lods)
                {
                    size_t untextured = 0, flagged = 0, flaggedPoints = 0;
                    for (const auto& f : lod.faces)
                    {
                        untextured += f.texture.empty();
                        flagged += f.flags != 0;
                    }
                    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                    for (const auto& p : lod.points)
                    {
                        flaggedPoints += p.flags != 0;
                    }
                    for (const auto& f : lod.faces) // textured faces: not proxies
                    {
                        for (const auto& v : f.vertices)
                        {
                            const auto& p = lod.points[v.point];
                            const float c[3] = {p.x, p.y, p.z};
                            for (int k = 0; k < 3 && !f.texture.empty(); k++)
                            {
                                lo[k] = std::min(lo[k], c[k]);
                                hi[k] = std::max(hi[k], c[k]);
                            }
                        }
                    }
                    std::cout << "  LOD " << lod.resolution << ": " << lod.points.size() << " points ("
                              << flaggedPoints << " flagged), "
                              << lod.faces.size() << " faces (" << untextured << " untextured, " << flagged << " flagged), "
                              << lod.selections.size() << " selections" << ", bounds (" << lo[0] << " " << lo[1] << " " << lo[2] << ")-(" << hi[0] << " "
                              << hi[1] << " " << hi[2] << ")" << std::endl;
                }
                auto data = Poseidon::Asset::Formats::MLOD::WriteMlod(lods);
                std::ofstream(outputPath, std::ios::binary)
                    .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                std::cout << inputPath << " -> " << outputPath << " (" << lods.size() << " LODs)" << std::endl;
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}

// A model's first LOD as Wavefront OBJ (for modelling on it in Blender):
// faces grouped by the named selection they belong to (the moving parts'
// first: turret, gun, wheels...), one material per texture (its PNG beside
// the OBJ when converted), and a .txt listing every selection of every LOD
// with its centre (the memory LOD's: the axes the parts turn on).
static void setupModelObj(CLI::App& model)
{
    auto* cmd = model.add_subcommand("obj", "Export a P3D's first LOD as OBJ (+ .mtl, + .txt of selections)");
    static std::string inputPath, outputPath;
    cmd->add_option("input", inputPath, "P3D (ODOL or MLOD)")->required()->check(CLI::ExistingFile);
    cmd->add_option("output", outputPath, "OBJ")->required();
    cmd->callback(
        []()
        {
            namespace fs = std::filesystem;
            try
            {
                const auto lods = Poseidon::Asset::Formats::MLOD::OdolToMlod(inputPath);
                if (lods.empty())
                {
                    throw std::runtime_error("no LODs");
                }
                const auto& lod = lods.front();
                const fs::path out(outputPath);
                const std::string stem = out.stem().string();
                // a face's group: the first selection it is in, the moving
                // parts' before the rest
                static const char* const first[] = {"otochlaven", "otocvez", "zbran", "hlaven", "kolo", "kola",
                                                    "dvere", "poklop", "vez", "gun", "turret"};
                std::vector<int> order;
                for (const char* f : first)
                {
                    for (size_t s = 0; s < lod.selections.size(); s++)
                    {
                        std::string n = lod.selections[s].name;
                        std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                        if (n.rfind(f, 0) == 0 && std::find(order.begin(), order.end(), int(s)) == order.end())
                        {
                            order.push_back(int(s));
                        }
                    }
                }
                for (size_t s = 0; s < lod.selections.size(); s++)
                {
                    if (std::find(order.begin(), order.end(), int(s)) == order.end())
                    {
                        order.push_back(int(s));
                    }
                }
                auto materialOf = [](std::string t)
                {
                    std::replace(t.begin(), t.end(), '\\', '/');
                    const std::string base = fs::path(t).stem().string();
                    return base.empty() ? std::string("untextured") : base;
                };
                std::ofstream obj(out);
                obj << "# " << fs::path(inputPath).filename().string() << ", LOD " << lod.resolution
                    << ", exported by PoseidonTools model obj (x right, y up, z forward: the game's axes)\n";
                obj << "mtllib " << stem << ".mtl\n";
                for (const auto& p : lod.points)
                {
                    obj << "v " << p.x << " " << p.y << " " << p.z << "\n";
                }
                for (const auto& f : lod.faces)
                {
                    for (const auto& v : f.vertices)
                    {
                        obj << "vt " << v.u << " " << 1 - v.v << "\n";
                    }
                }
                std::vector<std::string> materials;
                int vt = 1;
                std::string group, material;
                for (size_t i = 0; i < lod.faces.size(); i++)
                {
                    const auto& f = lod.faces[i];
                    std::string g = "body";
                    for (int s : order)
                    {
                        const auto& sel = lod.selections[size_t(s)];
                        if (i < sel.faces.size() && sel.faces[i])
                        {
                            g = sel.name;
                            break;
                        }
                    }
                    if (g != group)
                    {
                        obj << "g " << g << "\n";
                        group = g;
                    }
                    const std::string m = materialOf(f.texture);
                    if (m != material)
                    {
                        obj << "usemtl " << m << "\n";
                        material = m;
                        if (std::find(materials.begin(), materials.end(), m) == materials.end())
                        {
                            materials.push_back(m);
                        }
                    }
                    obj << "f";
                    for (size_t k = f.vertices.size(); k-- > 0;) // (the other winding)
                    {
                        obj << " " << f.vertices[k].point + 1 << "/" << vt + int(k);
                    }
                    obj << "\n";
                    vt += int(f.vertices.size());
                }
                std::ofstream mtl(out.parent_path() / (stem + ".mtl"));
                for (const auto& m : materials)
                {
                    mtl << "newmtl " << m << "\nKd 1 1 1\nmap_Kd " << m << ".png\n\n";
                }
                std::ofstream txt(out.parent_path() / (stem + ".txt"));
                for (const auto& l : lods)
                {
                    txt << "LOD " << l.resolution << ": " << l.points.size() << " points, " << l.faces.size() << " faces\n";
                    for (const auto& sel : l.selections)
                    {
                        const size_t faces = size_t(std::count(sel.faces.begin(), sel.faces.end(), true));
                        size_t points = 0;
                        double c[3] = {0, 0, 0};
                        for (size_t p = 0; p < sel.pointWeights.size() && p < l.points.size(); p++)
                        {
                            if (sel.pointWeights[p] > 0)
                            {
                                points++;
                                c[0] += l.points[p].x;
                                c[1] += l.points[p].y;
                                c[2] += l.points[p].z;
                            }
                        }
                        txt << "  " << sel.name << ": " << faces << " faces, " << points << " points";
                        if (points)
                        {
                            txt << ", centre (" << c[0] / points << " " << c[1] / points << " " << c[2] / points << ")";
                        }
                        txt << "\n";
                    }
                }
                std::cout << inputPath << " -> " << outputPath << " (" << lod.points.size() << " points, "
                          << lod.faces.size() << " faces, " << materials.size() << " textures, " << lods.size()
                          << " LODs listed)" << std::endl;
                for (const auto& m : materials)
                {
                    std::cout << "  texture " << m << std::endl;
                }
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
                throw CLI::RuntimeError(1);
            }
        });
}

static void setupModelRender(CLI::App& model)
{
    auto* cmd = model.add_subcommand("render", "Render P3D model wireframe to image file");
    static std::string inputPath;
    static std::string outputPath;
    static int width = 512;
    static int height = 512;
    static int lodIndex = 0;
    static std::string view = "front";

    cmd->add_option("input", inputPath, "Input P3D file path")->required()->check(CLI::ExistingFile);
    cmd->add_option("-o,--output", outputPath, "Output image path (.png, .bmp, .tga)")->required();
    cmd->add_option("-W,--width", width, "Image width in pixels")->default_val(512);
    cmd->add_option("-H,--height", height, "Image height in pixels")->default_val(512);
    cmd->add_option("-l,--lod", lodIndex, "LOD level to render")->default_val(0);
    cmd->add_option("--view", view, "View: front, back, top, bottom, right, left, 3d, quad")->default_val("front");

    cmd->callback(
        [&]()
        {
            Poseidon::ModelPreviewOptions opts;
            opts.width = width;
            opts.height = height;
            opts.lodIndex = lodIndex;
            opts.view = view;

            auto preview = Poseidon::PreviewModel(inputPath, opts);
            if (!preview.valid())
            {
                std::cerr << "Error: Failed to render model: " << inputPath << std::endl;
                throw CLI::RuntimeError(1);
            }

            if (!preview.saveToFile(outputPath))
            {
                std::cerr << "Error: Failed to save: " << outputPath << std::endl;
                throw CLI::RuntimeError(1);
            }

            std::cout << "Rendered: " << inputPath << " (LOD " << lodIndex << ", " << view << " view, " << width << "x"
                      << height << ") -> " << outputPath << std::endl;
        });
}

static void setupModelShow(CLI::App& model)
{
    auto* cmd = model.add_subcommand("show", "Display P3D model wireframe in a window");
    static std::string inputPath;
    static std::string screenshotPath;
    static int lodIndex = 0;
    static std::string view = "front";

    cmd->add_option("input", inputPath, "Input P3D file path")->required()->check(CLI::ExistingFile);
    cmd->add_option("--screenshot", screenshotPath, "Save screenshot to file and exit");
    cmd->add_option("-l,--lod", lodIndex, "LOD level to render")->default_val(0);
    cmd->add_option("--view", view, "View: front, back, top, bottom, right, left, 3d, quad")->default_val("front");

    cmd->callback(
        [&]()
        {
            int imgW = (view == "quad") ? 900 : 800;
            int imgH = imgW;

            Poseidon::ModelPreviewOptions opts;
            opts.width = imgW;
            opts.height = imgH;
            opts.lodIndex = lodIndex;
            opts.view = view;

            if (!screenshotPath.empty())
            {
                auto preview = Poseidon::PreviewModel(inputPath, opts);
                if (!preview.valid())
                {
                    std::cerr << "Error: Failed to render model" << std::endl;
                    throw CLI::RuntimeError(1);
                }
                if (!preview.saveToFile(screenshotPath))
                    throw CLI::RuntimeError(1);
                std::cout << "Screenshot: " << screenshotPath << " (" << imgW << "x" << imgH << ")" << std::endl;
                return;
            }

            auto preview = Poseidon::PreviewModel(inputPath, opts);
            if (!preview.valid())
            {
                std::cerr << "Error: Failed to render model" << std::endl;
                throw CLI::RuntimeError(1);
            }

            char title[256];
            std::snprintf(title, sizeof(title), "PoseidonTools - %s (LOD %d, %s)", inputPath.c_str(), lodIndex,
                          view.c_str());
            std::string viewCopy = view;
            std::string pathCopy = inputPath;
            int lodCopy = lodIndex;
            DisplayWindowRGB(title, imgW, imgH, preview.data.data(),
                             [pathCopy, lodCopy, viewCopy](int w, int h) -> std::vector<uint8_t>
                             {
                                 Poseidon::ModelPreviewOptions resizeOpts;
                                 resizeOpts.width = w;
                                 resizeOpts.height = h;
                                 resizeOpts.lodIndex = lodCopy;
                                 resizeOpts.view = viewCopy;
                                 auto resized = Poseidon::PreviewModel(pathCopy, resizeOpts);
                                 return resized.valid() ? std::move(resized.data) : std::vector<uint8_t>{};
                             });
        });
}

static void setupModelProbe(CLI::App& model)
{
    auto* cmd = model.add_subcommand(
        "probe", "Print where things are in a P3D: proxies, and named selections' centres and bounds, per LOD");
    static std::string inputPath;
    static std::vector<std::string> selections;
    cmd->add_option("input", inputPath, "Input P3D file path")->required()->check(CLI::ExistingFile);
    cmd->add_option("--sel", selections, "Named selections to locate (all proxies are always printed)");
    static int profileAxis = -1;
    cmd->add_option("--profile", profileAxis,
                    "First LOD's extent across the other two axes, in 5 cm slices along this axis (0 x, 1 y, 2 z)");
    cmd->callback(
        []()
        {
            Poseidon::Model::Model m;
            try
            {
                m = Poseidon::Asset::Formats::ODOLLoader::load(inputPath);
            }
            catch (const std::exception&)
            {
                m = Poseidon::Asset::Formats::MLODLoader::load(inputPath);
            }
            std::cout << std::fixed << std::setprecision(3);
            if (profileAxis >= 0 && profileAxis < 3 && !m.lodLevels.empty())
            {
                // per slice: the low and high of the two other axes
                std::map<int, std::array<float, 4>> slices;
                const int a = (profileAxis + 1) % 3, b = (profileAxis + 2) % 3;
                for (const auto& v : m.lodLevels[0].mesh.vertices)
                {
                    const float p[3] = {v.position.x, v.position.y, v.position.z};
                    const int k = static_cast<int>(std::floor(p[profileAxis] / 0.05f));
                    auto it = slices.find(k);
                    if (it == slices.end())
                        it = slices.emplace(k, std::array<float, 4>{1e9f, -1e9f, 1e9f, -1e9f}).first;
                    auto& s = it->second;
                    s[0] = std::min(s[0], p[a]);
                    s[1] = std::max(s[1], p[a]);
                    s[2] = std::min(s[2], p[b]);
                    s[3] = std::max(s[3], p[b]);
                }
                const char* names = "xyz";
                for (const auto& [k, s] : slices)
                {
                    std::cout << "  " << names[profileAxis] << " " << k * 0.05f << ".." << (k + 1) * 0.05f << ": "
                              << names[a] << " " << s[0] << ".." << s[1] << "  " << names[b] << " " << s[2] << ".."
                              << s[3] << std::endl;
                }
            }
            for (size_t l = 0; l < m.lodLevels.size(); l++)
            {
                const auto& mesh = m.lodLevels[l].mesh;
                bool header = false;
                auto title = [&]()
                {
                    if (!header)
                    {
                        std::cout << "LOD " << l << " (resolution " << m.lodLevels[l].resolution << ")" << std::endl;
                        header = true;
                    }
                };
                for (const auto& p : mesh.proxies)
                {
                    title();
                    const auto& t = p.transform.m;
                    std::cout << "  " << p.name << " at (" << t[0][3] << ", " << t[1][3] << ", " << t[2][3] << ")  x ("
                              << t[0][0] << ", " << t[1][0] << ", " << t[2][0] << ")  y (" << t[0][1] << ", " << t[1][1]
                              << ", " << t[2][1] << ")  z (" << t[0][2] << ", " << t[1][2] << ", " << t[2][2] << ")"
                              << std::endl;
                }
                std::vector<Poseidon::Model::NamedSelection> located = mesh.selections;
                if (std::find(selections.begin(), selections.end(), "*") != selections.end())
                {
                    Poseidon::Model::NamedSelection all("*");
                    for (uint32_t i = 0; i < mesh.vertices.size(); i++)
                        all.vertexIndices.push_back(i);
                    located.push_back(all);
                }
                for (const auto& sel : located)
                {
                    if (std::find(selections.begin(), selections.end(), sel.name) == selections.end() ||
                        sel.vertexIndices.empty())
                    {
                        continue;
                    }
                    title();
                    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}, sum[3] = {0, 0, 0};
                    for (uint32_t i : sel.vertexIndices)
                    {
                        if (i >= mesh.vertices.size())
                            continue;
                        const auto& p = mesh.vertices[i].position;
                        const float v[3] = {p.x, p.y, p.z};
                        for (int a = 0; a < 3; a++)
                        {
                            lo[a] = std::min(lo[a], v[a]);
                            hi[a] = std::max(hi[a], v[a]);
                            sum[a] += v[a];
                        }
                    }
                    const float n = static_cast<float>(sel.vertexIndices.size());
                    std::cout << "  " << sel.name << ": " << sel.vertexIndices.size() << " points, centre ("
                              << sum[0] / n << ", " << sum[1] / n << ", " << sum[2] / n << "), bounds (" << lo[0]
                              << ", " << lo[1] << ", " << lo[2] << ") - (" << hi[0] << ", " << hi[1] << ", " << hi[2]
                              << ")" << std::endl;
                }
            }
        });
}

void ModelCommand::Setup(CLI::App& app)
{
    auto* model = app.add_subcommand("model", "P3D model operations");
    model->require_subcommand(1);

    setupModelInspect(*model);
    setupModelProbe(*model);
    setupModelConvert(*model);
    setupModelMlod(*model);
    setupModelObj(*model);
    setupModelRender(*model);
    setupModelShow(*model);
}

} // namespace PoseidonTools
