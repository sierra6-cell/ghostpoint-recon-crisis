"""Finds which stock meshes an object is made of, and where they were put.

The result names faces and corners of the stock files and one placement per piece. It never
holds a vertex position or a texture coordinate of a game mesh.
"""
import collections
import itertools
import os
import pickle

import numpy as np


def clean(uv):
    return np.nan_to_num(np.asarray(uv, "f8"), nan=0, posinf=0, neginf=0)


def uv_keys(uvs, flip):
    """One number per face from its texture coordinates (-1: too few different ones)."""
    out = np.empty(len(uvs), np.int64)
    for i, u in enumerate(uvs):
        a = clean(u)
        if flip:
            a = np.stack([a[:, 0], 1 - a[:, 1]], 1)
        q = np.round(a * 500).astype(np.int64)
        k = np.sort(q[:, 0] * 1000003 + q[:, 1]).tolist()
        h = len(k)
        if len(set(k)) < 3:
            out[i] = -1
            continue
        for x in k:
            h = (h * 1099511628211 + x) & 0x7FFFFFFFFFFFFFFF
        out[i] = h
    return out


def edge_keys(uvs):
    """One number per edge from its two texture coordinates; trivial ones (along the sheet's border) left out."""
    if not len(uvs):
        return np.zeros(0, np.int64)
    a = clean([c for u in uvs for c in u])
    ends = np.cumsum([len(u) for u in uvs])
    after = np.arange(1, len(a) + 1)
    after[ends - 1] = np.r_[0, ends[:-1]]
    b = a[after]
    a = np.round(np.clip(a, -900, 900) * 1000).astype(np.int64)
    b = np.round(np.clip(b, -900, 900) * 1000).astype(np.int64)
    on_border = np.isin(a % 1000, (0, 1, 2, 998, 999)).all(1) & np.isin(b % 1000, (0, 1, 2, 998, 999)).all(1)
    ok = (np.abs(a - b).sum(1) > 6) & ~on_border
    ka, kb = [(q[:, 0] + 1000000) * 4000037 + q[:, 1] + 1000000 for q in (a[ok], b[ok])]
    with np.errstate(over="ignore"):
        return np.minimum(ka, kb) * 998244353 ^ np.maximum(ka, kb)


def flipped(uvs, across=False):
    """The same texture coordinates upside down; `across`: u and v exchanged (they match nothing but by chance)."""
    if across:
        return [[(c[1], c[0]) for c in u] for u in uvs]
    return [[(c[0], 1 - c[1]) for c in u] for u in uvs]


def shape_keys(points, faces, stretch=None):
    """One number per triangle from its side lengths, and which are big enough to tell."""
    tri = [(f[0], f[k], f[k + 1]) for f in faces for k in range(1, len(f) - 1)]
    if not tri:
        return np.zeros(0, np.int64), np.zeros(0, bool)
    p = points[np.array(tri)]
    l = np.stack([np.linalg.norm(p[:, i] - p[:, (i + 1) % 3], axis=1) for i in range(3)], 1)
    if stretch is not None:
        l = l * stretch.uniform(0.94, 1.06, l.shape)
    l.sort(1)
    q = np.round(l * 5000).astype(np.int64)
    return (q[:, 0] * (4000037 ** 2 % (2 ** 61)) + q[:, 1] * 4000037 + q[:, 2]), l[:, 0] > 0.004


def triangles_of(points, faces):
    """Triangles as corners of their face and as points, the point opposite the longest side first;
    with a shape key. Only those whose three sides tell the points apart."""
    own, pts = [], []
    for i, f in enumerate(faces):
        for k in range(1, len(f) - 1):
            own.append(i)
            pts.append((f[0], f[k], f[k + 1]))
    if not pts:
        return np.zeros(0, int), np.zeros((0, 3), int), np.zeros(0, np.int64)
    own, pts = np.array(own), np.array(pts)
    p = points[pts]
    across = np.stack([np.linalg.norm(p[:, (i + 1) % 3] - p[:, (i + 2) % 3], axis=1) for i in range(3)], 1)
    order = np.argsort(-across, axis=1)
    side = np.take_along_axis(across, order, 1)
    ok = (side[:, 2] > 0.004) & (side[:, 0] > 1.05 * side[:, 1]) & (side[:, 1] > 1.05 * side[:, 2])
    q = np.round(side * 2500).astype(np.int64)
    keys = (q[:, 0] * 2000003 + q[:, 1]) * 2000003 + q[:, 2]
    return own[ok], np.take_along_axis(pts, order, 1)[ok], keys[ok]


class Index:
    """Every stock face by its texture coordinates, and every triangle's shape."""

    @staticmethod
    def of(sources):
        """The index of everything `sources` has, kept in its work folder."""
        cache = os.path.join(sources.work, "index.pkl")
        if os.path.exists(cache):
            return pickle.load(open(cache, "rb"))
        index = Index(sources.all_meshes())
        pickle.dump(index, open(cache, "wb"), protocol=4)
        return index

    def __init__(self, meshes):
        self.meshes = meshes
        keys, refs, faces, shapes, edges = [], [], [], [], []
        for r, m in enumerate(meshes):
            for flip in (0, 1):
                k = uv_keys(m.uvs, flip)
                ok = k >= 0
                keys.append(k[ok])
                refs.append(np.full(ok.sum(), r))
                faces.append(np.nonzero(ok)[0])
            s, ok = shape_keys(m.points, m.faces)
            shapes.append(s[ok])
            edges += [edge_keys(m.uvs), edge_keys(flipped(m.uvs))]
        k = np.concatenate(keys)
        order = np.argsort(k, kind="stable")
        self.keys = k[order]
        self.refs = np.concatenate(refs)[order]
        self.faces = np.concatenate(faces)[order]
        self.shapes = np.unique(np.concatenate(shapes))
        self.edges = np.unique(np.concatenate(edges))
        keys, refs, points = [], [], []
        for r, m in enumerate(meshes):
            _, p, k = triangles_of(m.points, m.faces)
            keys.append(k)
            points.append(p.astype(np.int32))
            refs.append(np.full(len(k), r, np.int32))
        k = np.concatenate(keys)
        order = np.argsort(k, kind="stable")
        self.tri_keys, self.tri_refs = k[order], np.concatenate(refs)[order]
        self.tri_points = np.concatenate(points)[order]

    def likeness(self, points, faces, uvs):
        """How much of a mesh looks like a stock one, 0 to 1: the larger of its triangles' shapes and its
        texture edges found in stock meshes, beyond what chance gives (small parts match by chance a lot)."""
        def beyond(hit, chance):
            return max(0.0, (hit - chance) / max(1 - chance, 0.05))

        def share(keys, known):
            return float(np.isin(keys, known).mean()) if len(keys) else 0.0
        k, ok = shape_keys(points, faces)
        rng = np.random.default_rng(0)
        chance = [shape_keys(points, faces, rng) for _ in range(6)]
        shape = beyond(share(k[ok], self.shapes), np.mean([share(c[o], self.shapes) for c, o in chance]))
        edge = beyond(share(edge_keys(uvs), self.edges), share(edge_keys(flipped(uvs, True)), self.edges))
        return shape, edge


def frame(p, mirror):
    a = p[1] - p[0]
    length = np.linalg.norm(a)
    if length < 1e-4:
        return None
    a = a / length
    c = np.cross(a, p[2] - p[0])
    n = np.linalg.norm(c)
    if n < 1e-6:
        return None
    c = c / n * mirror
    return np.stack([a, np.cross(c * mirror, a), c], 1), length


def placements(x, y):
    """x -> y by turning, moving and one size, mirrored or not, from three points."""
    out = []
    for mirror in (1, -1):
        f, g = frame(x, 1), frame(y, mirror)
        if f is None or g is None:
            return []
        m = g[0] @ f[0].T * (g[1] / f[1])
        out.append((m, y[0] - m @ x[0]))
    return out


def nearest(p, q, limit):
    out = np.full(len(p), -1)
    for i in range(0, len(p), 2000):
        d = ((p[i:i + 2000, None] - q[None]) ** 2).sum(2)
        j = d.argmin(1)
        ok = d[np.arange(len(j)), j] < limit * limit
        out[i:i + 2000][ok] = j[ok]
    return out


def refine(x, y):
    """Best turn, move and size over many pairs (Umeyama); mirrored if the pairs are."""
    cx, cy = x.mean(0), y.mean(0)
    u, s, vt = np.linalg.svd((y - cy).T @ (x - cx))
    var = ((x - cx) ** 2).sum()
    if var < 1e-12 or s[2] < 1e-9 * s[0]:
        return None
    r = u @ vt
    m = r * (s.sum() / var)
    return m, cy - m @ cx


def stretched(src, points, faces, uvs, pairs):
    """A placement that may also stretch (a part made longer or thinner), from all the corners with one
    texture spot in common; the moved ones drop out. None if there's no clear one."""
    x, y = [], []
    for flip in (0, 1):
        a, b = [], []
        for i, j in pairs:
            ours, theirs = clean(uvs[i]), clean(src.uvs[j])
            if flip:
                theirs = np.stack([theirs[:, 0], 1 - theirs[:, 1]], 1)
            d = ((ours[:, None] - theirs[None]) ** 2).sum(2)
            if len(ours) != len(theirs) or d.min(1).max() > 2e-5 or len(set(d.argmin(1).tolist())) < len(ours):
                continue
            a += [src.points[src.faces[j][q]] for q in d.argmin(1)]
            b += [points[v] for v in faces[i]]
        if len(a) > len(x):
            x, y, best = a, b, flip
    if len(x) < 12:
        return None
    x, y = np.array(x), np.array(y)
    h = np.c_[x, np.ones(len(x))]
    rng = np.random.default_rng(0)
    top = None
    for _ in range(300):
        s = rng.choice(len(x), 4, False)
        if abs(np.linalg.det(h[s])) < 1e-9:
            continue
        m = np.linalg.solve(h[s], y[s])
        ok = np.linalg.norm(h @ m - y, axis=1) < 0.001
        if top is None or ok.sum() > top.sum():
            top = ok
    if top is None or top.sum() < 12 or np.linalg.matrix_rank(x[top] - x[top].mean(0), 1e-3) < 3:
        return None
    m = np.linalg.lstsq(h[top], y[top], rcond=None)[0]
    return m[:3].T, m[3], best


def by_shape(index, points, faces, left, limit, rng):
    """The best placement of a stock mesh by the shapes of its triangles alone: for parts that were given
    other texture coordinates. (share, mesh, matrix, move) or None."""
    _, mine, keys = triangles_of(points, [faces[i] for i in left])
    if len(keys) < 6:
        return None
    lo, hi = np.searchsorted(index.tri_keys, keys, "left"), np.searchsorted(index.tri_keys, keys, "right")
    vote = collections.Counter()
    for l, h in zip(lo, hi):
        if h - l <= 400:
            vote.update(set(index.tri_refs[l:h].tolist()))
    sample = np.unique(np.concatenate([faces[i] for i in left]))
    sample = points[sample if len(sample) < 400 else rng.choice(sample, 400, False)]
    # (of two meshes with as many, the smaller: large ones match more by chance)
    best = sorted(vote, key=lambda r: -vote[r] / (len(index.meshes[r].faces) + 200) ** 0.25)[:8]
    top = None
    for r in best:
        src = index.meshes[r]
        if len(src.points) > 9000:
            continue
        have = [i for i in range(len(keys)) if hi[i] - lo[i] <= 400 and r in index.tri_refs[lo[i]:hi[i]]]
        for i in rng.permutation(have)[:12]:
            at = np.nonzero(index.tri_refs[lo[i]:hi[i]] == r)[0][:4] + lo[i]
            for j in at:
                for m, t in placements(src.points[index.tri_points[j]], points[mine[i]]):
                    if not 0.97 < abs(np.linalg.det(m)) ** (1 / 3) < 1.03:
                        continue
                    share = (nearest(sample, src.points @ m.T + t, limit) >= 0).mean()
                    if top is None or share > top[0]:
                        top = (share, r, m, t)
        if top and top[0] > 0.97:
            break
    return top if top and top[0] > 0.3 else None


def find(index, points, faces, uvs, rounds=8, seed=0):
    """Pieces [{source, matrix, move, flip, faces: {our face: [(source face, corner), ...]}}]."""
    rng = np.random.default_rng(seed)
    count = len(faces)
    meshes = index.meshes
    k = uv_keys(uvs, 0)
    lo, hi = np.searchsorted(index.keys, k, "left"), np.searchsorted(index.keys, k, "right")
    cand = [list(zip(index.refs[l:min(h, l + 300)].tolist(), index.faces[l:min(h, l + 300)].tolist())) if x >= 0 else []
            for l, h, x in zip(lo, hi, k)]
    done = np.zeros(count, bool)
    size = np.ptp(points, 0).max()
    limit = max(0.0007, min(0.004, size * 0.0007))
    welded = nearest(points, points, limit * 0.5)
    pieces = []
    for _ in range(rounds):
        left = [i for i in range(count) if not done[i]]
        vote = collections.Counter(r for i in left for r in {c[0] for c in cand[i]})
        sample = np.unique(np.concatenate([faces[i] for i in left])) if left else np.zeros(0, int)
        sample = points[sample if len(sample) < 500 else rng.choice(sample, 500, False)]
        top = None
        for r, _n in vote.most_common(6):
            src = meshes[r]
            if len(src.points) > 9000:
                continue
            fs = [i for i in left if any(c[0] == r for c in cand[i])]
            for i in rng.permutation(fs)[:24]:
                ours = clean(uvs[i])
                for j in [c[1] for c in cand[i] if c[0] == r][:6]:
                    g = src.faces[j]
                    if len(g) != len(faces[i]):
                        continue
                    theirs = clean(src.uvs[j])
                    for flip in (0, 1):
                        w = np.stack([theirs[:, 0], 1 - theirs[:, 1] if flip else theirs[:, 1]], 1)
                        d = ((ours[:, None] - w[None]) ** 2).sum(2)
                        z = d.argmin(1)
                        if d.min(1).max() > 2e-5 or len(set(z.tolist())) < 3:
                            continue
                        for m, t in placements(src.points[[g[q] for q in z[:3]]], points[faces[i][:3]]):
                            moved = src.points @ m.T + t
                            share = (nearest(sample, moved, limit) >= 0).mean()
                            if top is None or share > top[0]:
                                top = (share, r, m, t, flip)
                        break
                if top and top[0] > 0.97:
                    break
        shaped = False
        if top is None or top[0] < 0.5:
            other = by_shape(index, points, faces, left, limit, rng) if left else None
            if other and (top is None or other[0] > top[0] + 0.1):
                top, shaped = (*other, 0), True
        if top is None:
            break
        share, r, m, t, flip = top
        plain = True
        if share < 0.9 and not shaped:
            for r2, _n in vote.most_common(4):
                pairs = [(i, c[1]) for i in left for c in [c for c in cand[i] if c[0] == r2][:4]]
                s = stretched(meshes[r2], points, faces, uvs, pairs) if len(meshes[r2].points) <= 9000 else None
                if s:
                    got = (nearest(sample, meshes[r2].points @ s[0].T + s[1], limit) >= 0).mean()
                    if got > share + 0.05:
                        share, r, m, t, flip, plain = got, r2, *s, False
        src = meshes[r]
        for _again in range(2 if plain else 0):  # (the three points gave it roughly: now from all that agree)
            at = nearest(src.points @ m.T + t, points, limit)
            ok = at >= 0
            better = refine(src.points[ok], points[at[ok]]) if ok.sum() >= 4 else None
            if better is None:
                break
            m, t = better
        at = nearest(src.points @ m.T + t, points, limit)
        at = np.where(at >= 0, welded[np.maximum(at, 0)], -1)
        # (a stock face may be cut in triangles here, or two of them joined)
        triangles = collections.defaultdict(list)
        for j, g in enumerate(src.faces):
            for c in itertools.combinations(range(len(g)), 3):
                z = [int(at[g[q]]) for q in c]
                if -1 not in z and len(set(z)) == 3:
                    triangles[frozenset(z)].append((j, c))

        def corner(i, a, b, c):
            """Source corners for our corners a, b, c of face i."""
            z = [int(welded[faces[i][q]]) for q in (a, b, c)]
            best = None
            for j, cs in triangles.get(frozenset(z), ()):
                by = {int(at[src.faces[j][q]]): q for q in cs}
                refs = [(j, by[q]) for q in z]
                err = 0.0
                for q, (_, cq) in zip((a, b, c), refs):
                    u, v = clean([src.uvs[j][cq]])[0]
                    o = clean([uvs[i][q]])[0]
                    err = max(err, abs(u - o[0]), abs((1 - v if flip else v) - o[1]))
                if best is None or err < best[0]:
                    best = (err, refs)
            return best

        got, other_uv = {}, {}
        for i in left:
            n = len(faces[i])
            choice = None
            for a0 in range(n):
                refs, worst = [None] * n, 0.0
                for q in range(1, n - 1):
                    ids = (a0, (a0 + q) % n, (a0 + q + 1) % n)
                    if len({int(welded[faces[i][x]]) for x in ids}) < 3:
                        refs = None
                        break
                    c = corner(i, *ids)
                    if c is None:
                        refs = None
                        break
                    worst = max(worst, c[0])
                    for x, ref in zip(ids, c[1]):
                        refs[x] = refs[x] or ref
                if refs and (choice is None or worst < choice[0]):
                    choice = (worst, refs)
            if choice:
                got[i] = choice[1]
                if choice[0] > 0.004:
                    other_uv[i] = True
        if len(got) < (max(12, len(left) * 0.1) if shaped else max(4, count * 0.01)):
            break
        for i in got:
            done[i] = True
        pieces.append(dict(source=src.name, matrix=m, move=t, flip=flip, faces=got, other_uv=other_uv))
        if done.all():
            break
    return pieces, done
