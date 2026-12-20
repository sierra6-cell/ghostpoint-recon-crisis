#include <PoseidonGL33/EngineGL33.hpp>
#include <Poseidon/Graphics/Rendering/Shape/Shape.hpp>
#include <Poseidon/Graphics/Rendering/Primitives/Poly.hpp>
#include <algorithm>
#include <cmath>

inline int FracAlpha(float a)
{
    int ia = toInt(a);
    saturate(ia, 0, 255);
    return ia;
}

void EngineGL33::DrawDecal(Vector3Par screen, float rhw, float sizeX, float sizeY, PackedColor color,
                           const MipInfo& mip, int specFlags)
{
    float vx = screen.X();
    float vy = screen.Y();
    float z = screen.Z();

    float oow = rhw;

    // perform simple clipping
    float xBeg = vx - sizeX;
    float xEnd = vx + sizeX;
    float yBeg = vy - sizeY;
    float yEnd = vy + sizeY;
    float uBeg = 0;
    float vBeg = 0;
    float uEnd = 1;
    float vEnd = 1;

    if (xBeg < 0)
    {
        // -xBeg is out, side length is 2*sizeX
        uBeg = -xBeg / (2 * sizeX);
        xBeg = 0;
    }
    if (xEnd > _w)
    {
        // xEnd-_w is out, side length is 2*sizeX
        uEnd = 1 - (xEnd - _w) / (2 * sizeX);
        xEnd = _w;
    }
    if (yBeg < 0)
    {
        // -yBeg is out, side length is 2*sizeY
        vBeg = -yBeg / (2 * sizeY);
        yBeg = 0;
    }
    if (yEnd > _h)
    {
        // yEnd-_h is out, side length is 2*sizeY
        vEnd = 1 - (yEnd - _h) / (2 * sizeY);
        yEnd = _h;
    }

    if (xBeg >= xEnd || yBeg >= yEnd)
    {
        return;
    }

    TLVertex v[4];

    // set vertex 0
    v[0].pos[0] = xBeg;
    v[0].pos[1] = yBeg;
    v[0].pos[2] = z;
    v[0].t0.u = uBeg;
    v[0].t0.v = vBeg;
    // set vertex 1
    v[1].pos[0] = xEnd;
    v[1].pos[1] = yBeg;
    v[1].pos[2] = z;
    v[1].t0.u = uEnd;
    v[1].t0.v = vBeg;
    // set vertex 2
    v[2].pos[0] = xEnd;
    v[2].pos[1] = yEnd;
    v[2].pos[2] = z;
    v[2].t0.u = uEnd;
    v[2].t0.v = vEnd;
    // set vertex 3
    v[3].pos[0] = xBeg;
    v[3].pos[1] = yEnd;
    v[3].pos[2] = z;
    v[3].t0.u = uBeg;
    v[3].t0.v = vEnd;

    // add vertices to vertex buffer

    if (specFlags & IsAlphaFog)
    {
        v[0].color = color;
        v[0].specular = PackedColor(0xff000000);
    }
    else
    {
        // use fog with z
        v[0].specular = PackedColor(0xff000000 - (color & 0xff000000));
        v[0].color = PackedColor(color | 0xff000000);
    }

    int i;
    for (i = 0; i < 4; i++)
    {
        v[i].rhw = oow;
        v[i].pos[2] = z;
        v[i].color = v[0].color;
        v[i].specular = v[0].specular;
    }

    SwitchRenderMode(RMTris);
    BeginScreenPass();

    AddVertices(v, 4);

    QueuePrepareTriangle(mip, specFlags);
    static const VertexIndex indices[4] = {0, 1, 2, 3};
    QueueFan(indices, 4);
}

// A puff of smoke: its square turned about its middle (each its own way, so the
// puffs of a plume are not one texture stamped over and over), shaded from its
// top to its bottom as the sky lights it. Not clipped by hand: the corners go
// off the screen as they may and the GPU clips them.
// (a flipbook's frame blending into its next in the one draw: vsScreen knows it by this
// specular colour, its blue how far; two draws over each other were thicker between the
// frames than on them, a flicker)
static PackedColor NextFrameMark(float next)
{
    return PackedColor(1, 254, std::clamp(static_cast<int>(next * 255 + 0.5f), 0, 255), 255);
}

void EngineGL33::DrawSheetPiece(const SheetCorner* corners, int n, const MipInfo& mip, int specFlags, float next)
{
    constexpr int Most = 8;
    if (n < 3 || n > Most)
    {
        return;
    }
    TLVertex v[Most];
    VertexIndex indices[Most];
    const bool alphaFog = (specFlags & IsAlphaFog) != 0;
    for (int i = 0; i < n; i++)
    {
        const SheetCorner& c = corners[i];
        v[i].pos = c.pos;
        v[i].rhw = c.rhw;
        v[i].t0.u = c.uv[0], v[i].t0.v = c.uv[1];
        v[i].t1.u = c.uvNext[0], v[i].t1.v = c.uvNext[1];
        v[i].color = alphaFog ? c.color : PackedColor(c.color | 0xff000000);
        v[i].specular = !alphaFog ? PackedColor(0xff000000 - (c.color & 0xff000000))
                        : next > 0 ? NextFrameMark(next)
                                   : PackedColor(0xff000000);
        indices[i] = static_cast<VertexIndex>(i);
    }
    SwitchRenderMode(RMTris);
    BeginScreenPass();
    AddVertices(v, n);
    QueuePrepareTriangle(mip, specFlags);
    QueueFan(indices, n);
}

void EngineGL33::DrawSprite(Vector3Par screen, float rhw, float sizeX, float sizeY, float angle, PackedColor top,
                            PackedColor bottom, const MipInfo& mip, int specFlags, const float* uv,
                            const float* uvNext, float next)
{
    const float cx = screen.X(), cy = screen.Y(), z = screen.Z();
    const float c = std::cos(angle), s = std::sin(angle);
    const float reach = std::max(std::max(std::fabs(sizeX), std::fabs(sizeY)) * 1.4142f, 1e-3f);
    static const float whole[4] = {0, 0, 1, 1};
    const float* r = uv ? uv : whole; // (u0, v0, u1, v1: a flipbook's frame)
    if (cx + reach < 0 || cx - reach > _w || cy + reach < 0 || cy - reach > _h)
    {
        return;
    }
    auto mix = [](PackedColor a, PackedColor b, float t)
    {
        auto ch = [t](int x, int y) { return std::clamp(static_cast<int>(x + (y - x) * t + 0.5f), 0, 255); };
        return PackedColor(ch(a.R8(), b.R8()), ch(a.G8(), b.G8()), ch(a.B8(), b.B8()), ch(a.A8(), b.A8()));
    };
    static const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    TLVertex v[4];
    for (int i = 0; i < 4; i++)
    {
        const float ux = corners[i][0], uy = corners[i][1];
        const float dx = (c * ux - s * uy) * sizeX, dy = (s * ux + c * uy) * std::fabs(sizeY);
        v[i].pos[0] = cx + dx;
        v[i].pos[1] = cy + dy;
        v[i].pos[2] = z;
        v[i].rhw = rhw;
        v[i].t0.u = ux > 0 ? r[2] : r[0];
        v[i].t0.v = uy > 0 ? r[3] : r[1];
        const float* r1 = uvNext ? uvNext : r;
        v[i].t1.u = ux > 0 ? r1[2] : r1[0];
        v[i].t1.v = uy > 0 ? r1[3] : r1[1];
        const PackedColor color = mix(top, bottom, std::clamp(0.5f + 0.5f * dy / reach, 0.0f, 1.0f));
        if (specFlags & IsAlphaFog)
        {
            v[i].color = color;
            v[i].specular = uvNext && next > 0 ? NextFrameMark(next) : PackedColor(0xff000000);
        }
        else
        {
            v[i].specular = PackedColor(0xff000000 - (color & 0xff000000));
            v[i].color = PackedColor(color | 0xff000000);
        }
    }

    SwitchRenderMode(RMTris);
    BeginScreenPass();

    AddVertices(v, 4);

    QueuePrepareTriangle(mip, specFlags);
    static const VertexIndex indices[4] = {0, 1, 2, 3};
    QueueFan(indices, 4);
}

void EngineGL33::DrawPolygon(const VertexIndex* ii, int n)
{
    QueueFan(ii, n);
}

void EngineGL33::DrawSection(const FaceArray& face, Offset beg, Offset end)
{
    if (_resetNeeded)
    {
        return;
    }
    for (Offset i = beg; i < end; face.Next(i))
    {
        const Poly& f = face[i];
        QueueFan(f.GetVertexList(), f.N());
    }
}

void EngineGL33::DrawPoints(const TLVertex* vs, int nVertex)
{
    if (_resetNeeded)
    {
        return;
    }
    // now we are drawing quads directly
    for (int i = 0; i < nVertex; i++)
    {
        const TLVertex& v = vs[i];
        PackedColor color = v.color;
        if (color.A8() < 8)
        {
            continue; // do not draw stars that are not visible
        }

        // calculate alpha in TL, TR, BL, BR corners
        // v is used as TL corner
        // we have to simulate TR, BL, BR corners
        int xI = toIntFloor(v.pos[0]);
        int yI = toIntFloor(v.pos[1]);
        float xFrac = v.pos[0] - xI;
        float yFrac = v.pos[1] - yI;
        float ixFrac = 1 - xFrac;
        float iyFrac = 1 - yFrac;

        // quad clipping may be required
        if (xI < 0 || xI + 2 > _w || yI < 0 || yI + 2 > _h)
        {
            // we need all four corners to be on screen
            // otherwise we need to apply clipping
            // we discard whole point instead
            continue;
        }

        float a = color.A8();

        float aTL = FracAlpha(ixFrac * iyFrac * a);
        float aTR = FracAlpha(xFrac * iyFrac * a);
        float aBR = FracAlpha(xFrac * yFrac * a);
        float aBL = FracAlpha(ixFrac * yFrac * a);
        TLVertex vs[4];
        vs[0] = v; // TL
        vs[0].pos[0] = xI + 0.5f;
        vs[0].pos[1] = yI + 0.5f;
        vs[0].color = PackedColorRGB(color, aTL);
        // Screen-space points (stars / laser dots) must NOT be fogged: the
        // screen vertex shader reads vFogTC from specular.a, so alpha 0 mixes
        // the point fully to the (night-dark) fog colour and hides it.
        // 0xff000000 = full vFogTC (no fog) + zero specular tint, matching the
        // 2D/HUD path (EngineGL33_2D Draw2D).
        vs[0].specular = PackedColor(0xff000000);

        vs[1] = vs[0]; // TR
        vs[1].pos[0] = xI + 2.5f;
        vs[1].color = PackedColorRGB(color, aTR);
        //
        vs[2] = vs[1]; // BR
        vs[2].pos[1] = yI + 2.5f;
        vs[2].color = PackedColorRGB(color, aBR);

        vs[3] = vs[2]; // BL
        vs[3].pos[0] = vs[0].pos[0];
        vs[3].color = PackedColorRGB(color, aBL);

        static const VertexIndex indices[6] = {0, 1, 2, 3};

        AddVertices(vs, 4);
        QueueFan(indices, 4);
    }
}

void EngineGL33::DrawPoints(int beg, int end)
{
    // now we are drawing quads directly

    if (_resetNeeded)
    {
        return;
    }

    for (int i = beg; i < end; i++)
    {
        if (_mesh->Clip(i) & ClipAll)
        {
            continue;
        }

        const TLVertex& v = _mesh->GetVertex(i);
        PackedColor color = v.color;
        if (color.A8() < 8)
        {
            continue; // do not draw stars that are not visible
        }

        // calculate alpha in TL, TR, BL, BR corners
        // v is used as TL corner
        // we have to simulate TR, BL, BR corners
        int xI = toIntFloor(v.pos[0]);
        int yI = toIntFloor(v.pos[1]);
        float xFrac = v.pos[0] - xI;
        float yFrac = v.pos[1] - yI;
        float ixFrac = 1 - xFrac;
        float iyFrac = 1 - yFrac;

        float a = color.A8();

        TLVertex vs[4];
        vs[0] = v; // TL
        vs[0].pos[0] = xI + 0.5f;
        vs[0].pos[1] = yI + 0.5f;
        vs[0].color = PackedColorRGB(color, FracAlpha(ixFrac * iyFrac * a));
        vs[0].specular = PackedColor(0xff000000); // no fog (vFogTC = specular.a); see DrawPoints overload above

        vs[1] = vs[0]; // TR
        vs[1].pos[0] = xI + 2.5f;
        vs[1].color = PackedColorRGB(color, FracAlpha(xFrac * iyFrac * a));
        //
        vs[2] = vs[1]; // BR
        vs[2].pos[1] = yI + 2.5f;
        vs[2].color = PackedColorRGB(color, FracAlpha(xFrac * yFrac * a));

        vs[3] = vs[2]; // BL
        vs[3].pos[0] = vs[0].pos[0];
        vs[3].color = PackedColorRGB(color, FracAlpha(ixFrac * yFrac * a));

        static const VertexIndex indices[6] = {0, 1, 2, 3};

        AddVertices(vs, 4);
        QueueFan(indices, 4);
    }
}

bool EngineGL33::CanGrass() const
{
    return false;
}
