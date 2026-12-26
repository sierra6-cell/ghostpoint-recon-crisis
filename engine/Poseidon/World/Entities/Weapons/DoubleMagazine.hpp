#pragma once

// How a double magazine goes from the first of its pair in the well to the
// second, found from the two models of it: the M4's and M16's move across, the
// AK's, taped the other way up, turn right over (the owner 12-12).

#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace Poseidon::DoubleMagazine
{
using Foundation::Matrix4;
using Foundation::Vector3;

struct Move
{
    bool found = false;
    bool turns = false; // turned about `axis` (else only moved)
    Vector3 from = Vector3(0, 0, 0), to = Vector3(0, 0, 0); // the pair's middle, first and second
    Vector3 axis = Vector3(0, 1, 0);
    float angle = 0;

    // `share` of the way there (0: the first position, 1: the second), turned
    // the other way about for `sign` -1 (a half turn ends the same either way)
    Matrix4 At(float share, float sign = 1) const
    {
        Matrix4 out(MIdentity);
        if (turns)
        {
            const float a = angle * share * sign, c = std::cos(a), s = std::sin(a);
            auto turn = [&](const Vector3& v)
            { return v * c + axis.CrossProduct(v) * s + axis * (axis.DotProduct(v) * (1 - c)); };
            out.SetDirectionAside(turn(Vector3(1, 0, 0)));
            out.SetDirectionUp(turn(Vector3(0, 1, 0)));
            out.SetDirection(turn(Vector3(0, 0, 1)));
        }
        out.SetPosition(from + (to - from) * share - out.Rotate(from));
        return out;
    }
};

inline float Length(const Vector3& v)
{
    return std::sqrt(v.SquareSize());
}

// The move taking the points `first` onto `second` (the same model in two
// places, its points in any order, some of them double).
inline Move Find(std::vector<Vector3> first, std::vector<Vector3> second)
{
    constexpr float Same = 1e-4f, Near = 1e-3f; // metres
    auto tidy = [&](std::vector<Vector3>& points)
    {
        std::vector<Vector3> once;
        for (const Vector3& p : points)
        {
            if (std::none_of(once.begin(), once.end(), [&](const Vector3& q) { return p.Distance2(q) < Same * Same; }))
            {
                once.push_back(p);
            }
        }
        points = once;
        Vector3 middle(0, 0, 0);
        for (const Vector3& p : points)
        {
            middle += p * (1.0f / points.size());
        }
        return middle;
    };
    Move move;
    if (first.empty() || second.empty())
    {
        return move;
    }
    move.from = tidy(first);
    move.to = tidy(second);
    move.found = true;

    // two of the first one's points far from its middle and from each other's
    // line, every like pair of the second's tried, the closest fit taken
    Vector3 p(0, 0, 0), q(0, 0, 0);
    for (const Vector3& v : first)
    {
        p = (v - move.from).SquareSize() > p.SquareSize() ? v - move.from : p;
    }
    for (const Vector3& v : first)
    {
        q = p.CrossProduct(v - move.from).SquareSize() > p.CrossProduct(q).SquareSize() ? v - move.from : q;
    }
    if (p.CrossProduct(q).SquareSize() < 1e-12f)
    {
        return move;
    }
    auto frame = [](const Vector3& a, const Vector3& b)
    {
        const Vector3 x = a * (1 / Length(a));
        Vector3 z = x.CrossProduct(b);
        z = z * (1 / Length(z));
        Matrix4 m(MIdentity);
        m.SetDirectionAside(x);
        m.SetDirectionUp(z.CrossProduct(x));
        m.SetDirection(z);
        return m;
    };
    const Matrix4 back = frame(p, q).InverseGeneral();
    float best = 2e-3f; // (worse than 2 mm off: not the same model turned)
    Matrix4 turn(MIdentity);
    for (const Vector3& a : second)
    {
        const Vector3 pa = a - move.to;
        if (std::fabs(Length(pa) - Length(p)) > Near)
        {
            continue;
        }
        for (const Vector3& b : second)
        {
            const Vector3 qb = b - move.to;
            if (std::fabs(Length(qb) - Length(q)) > Near ||
                std::fabs(Length(pa - qb) - Length(p - q)) > Near || pa.CrossProduct(qb).SquareSize() < 1e-12f)
            {
                continue;
            }
            const Matrix4 tried = frame(pa, qb) * back;
            float worst = 0;
            for (size_t i = 0; i < first.size() && worst < best; i++)
            {
                const Vector3 at = tried.Rotate(first[i] - move.from) + move.to;
                float near2 = 1;
                for (const Vector3& v : second)
                {
                    near2 = std::min(near2, at.Distance2(v));
                }
                worst = std::max(worst, std::sqrt(near2));
            }
            if (worst < best)
            {
                best = worst;
                turn = tried;
            }
        }
    }
    const Vector3 x = turn.DirectionAside(), y = turn.DirectionUp(), z = turn.Direction();
    const float c = std::clamp((x[0] + y[1] + z[2] - 1) / 2, -1.0f, 1.0f);
    const float angle = std::acos(c);
    if (angle < 0.1f)
    {
        return move; // (moved across only)
    }
    // the axis: of R + R' = 2 cos I + 2 (1 - cos) aa', the column of its largest
    const Vector3 columns[3] = {x, y, z};
    int largest = 0;
    for (int i = 1; i < 3; i++)
    {
        largest = columns[i][i] > columns[largest][largest] ? i : largest;
    }
    Vector3 axis(0, 0, 0);
    for (int i = 0; i < 3; i++)
    {
        axis[i] = (columns[largest][i] + columns[i][largest]) / 2 - (i == largest ? c : 0);
    }
    move.axis = axis * (1 / Length(axis));
    // (its way round, short of a half turn)
    const Vector3 round(y[2] - z[1], z[0] - x[2], x[1] - y[0]);
    if (round.DotProduct(move.axis) < 0)
    {
        move.axis = move.axis * -1.0f;
    }
    move.angle = angle;
    move.turns = true;
    return move;
}
} // namespace Poseidon::DoubleMagazine
