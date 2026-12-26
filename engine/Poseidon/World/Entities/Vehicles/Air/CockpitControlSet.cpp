#include <Poseidon/World/Entities/Vehicles/Air/CockpitControlSet.hpp>

#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Graphics/Rendering/Shape/Shape.hpp>
#include <Poseidon/Graphics/Textures/TextureBank.hpp>

#include <cctype>
#include <string>
#include <cstdlib>
#include <cstdio>

namespace Poseidon
{
namespace
{
std::string Lowered(const char* text)
{
    std::string out = text ? text : "";
    for (char& c : out)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}
} // namespace

CockpitControls::Inputs TestedInputs(const CockpitControls::Inputs& in)
{
    static const char* const set = std::getenv("GP_TEST_CONTROLS");
    CockpitControls::Inputs test = in;
    if (set)
    {
        std::sscanf(set, "%f %f %f %f", &test.forward, &test.right, &test.yaw, &test.power);
    }
    return test;
}

void CockpitControlSet::Init(LODShape* shape)
{
    _parts.clear();
    std::string model = Lowered(shape->GetName());
    model.erase(0, model.find_last_of("\\/") + 1); // (none: npos + 1 is 0)
    if (const size_t dot = model.rfind('.'); dot != std::string::npos)
    {
        model.resize(dot);
    }
    _known = CockpitControls::Find(model);
    int number = 0, points = 0;
    for (const CockpitControls::Control& control : CockpitControls::Of(model))
    {
        const std::string name = "gp control " + std::to_string(++number);
        const Vector3 a = CockpitControls::ToModel(control.lo, shape->BoundingCenter()),
                      b = CockpitControls::ToModel(control.hi, shape->BoundingCenter());
        for (int level = 0; level < shape->NLevels(); level++)
        {
            Shape* view = shape->Level(level);
            // (the inside views alone: the gunner's, the pilot's and the cargo's)
            const float resolution = shape->Resolution(level);
            if (!view || resolution < 950 || resolution > 1250 || view->FindNamedSel(name.c_str()) >= 0)
            {
                continue;
            }
            std::vector<char> moved(view->NPos(), 0);
            std::vector<VertexIndex> faces;
            int at = 0;
            for (Offset f = view->BeginFaces(); f < view->EndFaces(); view->NextFace(f), at++)
            {
                const Poly& face = view->Face(f);
                bool in = face.N() > 0;
                for (int v = 0; v < face.N() && in; v++)
                {
                    const Vector3& p = view->Pos(face.GetVertex(v));
                    in = p.X() <= a.X() && p.X() >= b.X() && p.Y() >= a.Y() && p.Y() <= b.Y() && p.Z() <= a.Z() &&
                         p.Z() >= b.Z();
                }
                if (!in || (face.GetTexture() && !CockpitControls::MayMove(Lowered(face.GetTexture()->Name()))))
                {
                    continue;
                }
                faces.push_back(static_cast<VertexIndex>(at));
                for (int v = 0; v < face.N(); v++)
                {
                    moved[face.GetVertex(v)] = 1;
                }
            }
            std::vector<SelInfo> selected;
            for (size_t v = 0; v < moved.size(); v++)
            {
                if (moved[v])
                {
                    selected.push_back(SelInfo(static_cast<VertexIndex>(v), 255));
                }
            }
            if (!selected.empty())
            {
                view->AddNamedSel(NamedSelection(name.c_str(), selected.data(), static_cast<int>(selected.size()),
                                                 faces.data(), static_cast<int>(faces.size())));
                points += static_cast<int>(selected.size());
            }
        }
        Part part{control, {}};
        part.animation.Init(shape, name.c_str(), nullptr);
        if (!part.animation.IsEmpty())
        {
            _parts.push_back(part);
        }
    }
    if (number > 0)
    {
        LOG_INFO(World, "cockpit controls of {}: {} of {} found, {} points", model, _parts.size(), number, points);
    }
}

void CockpitControlSet::Animate(LODShape* shape, int level, const CockpitControls::Inputs& in) const
{
    for (const Part& part : _parts)
    {
        if (part.animation.GetSelection(level) >= 0)
        {
            part.animation.Transform(shape, CockpitControls::Placed(part.control, in, shape->BoundingCenter()), level);
        }
    }
}

bool CockpitControlSet::Hands(const LODShape* shape, const CockpitControls::Inputs& in, HandsOnControls& hands) const
{
    if (!_known)
    {
        return false;
    }
    const auto put = [&](const CockpitControls::Held& held, HandsOnControls::Grip& grip)
    {
        if (held.control < 0)
        {
            return;
        }
        const Matrix4 moved = CockpitControls::Placed(_known->controls.first[held.control], in, shape->BoundingCenter());
        grip.held = true;
        grip.at = moved.FastTransform(CockpitControls::ToModel(held.at, shape->BoundingCenter()));
        grip.along = moved.Rotate(CockpitControls::ToModel(held.along, VZero)).Normalized();
        // (across it, ahead: down and ahead over a lever)
        grip.front = (VForward - grip.along * grip.along.Z()).Normalized();
    };
    put(_known->hands->right, hands.right);
    put(_known->hands->left, hands.left);
    for (const bool right : {false, true})
    {
        HandsOnControls::Foot& foot = right ? hands.rightFoot : hands.leftFoot;
        float at[3];
        foot.moved = true;
        foot.placed = CockpitControls::OnPedal(_known->controls, right, at);
        foot.at = foot.placed ? CockpitControls::ToModel(at, shape->BoundingCenter()) : VZero;
        foot.by = VForward * (in.yaw * CockpitControls::PedalTravel * (right ? 1.0f : -1.0f));
    }
    return true;
}

void CockpitControlSet::Restore(LODShape* shape, int level) const
{
    for (const Part& part : _parts)
    {
        part.animation.Restore(shape, level);
    }
}
} // namespace Poseidon
