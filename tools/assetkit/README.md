# Asset kit

Builds this project's edited weapon and vehicle models on your own PC, from your own installs of
Ghost Recon and Arma: Cold War Assault plus the parts made for this project.

No game mesh or game texture is in the kit. A recipe only says which faces of which stock model to
use and where to put them, so it does nothing without the games.

**The recipes and original parts aren't published yet.** This folder holds the tool only.

## What you need

- Both games installed, and the project built once (`PoseidonTools.exe` and `packages/CWA`)
- Blender 4.5 or newer (it runs the tool; nothing else to install)

## Building the models

Run both in the project folder. The work folder needs about 5 GB and can be deleted afterwards.

```powershell
blender -b --python tools/assetkit/assetkit.py -- extract --tools dist/x64-win-rwdi/PoseidonTools.exe --ghost-recon "<Ghost Recon folder>" --cwa packages/CWA --kit <kit folder> --work <work folder>
```

```powershell
blender -b --python tools/assetkit/assetkit.py -- build --kit <kit folder> --work <work folder> --out <models folder>
```

`build` says for each model how many faces it made, how many it couldn't, and which textures it
had to replace by a plain colour. `--only pkm` builds just the models with `pkm` in their name.

## Recipe format (version 1)

A kit is a folder:

| File | Holds |
|---|---|
| `recipes/<model>.json` | how the model is put together |
| `parts/<model>.json` | the parts made for this project, whole |
| `textures/` | the project's own textures that can be shared |
| `sheets.json` | for `record`: which textures are the project's own, which are held back |

A recipe has `materials`, `collections`, `empties` (muzzle, ejection port, sights) and `objects`.
An object is one of:

- `"part"`: the name of an original part in `parts/`
- `"pieces"`: a list of pieces, each cut from one stock mesh:
  - `source`: `<gr|cwa>/<file>#<detail level>`
  - `place`: three rows of a 3 x 4 matrix that puts the stock mesh in the object's own space
  - `flip`: 1 if the texture coordinates run upside down
  - `faces`: by `"<material> <shading>"`, a list of faces. `12` is stock face 12; `[12, 0, 2, 3]`
    is some of its corners; `[[12, 0], [13, 1], ...]` is a face made of corners of several.
    Shading is `stock`, `back` (the same, turned round), `flat` or `smooth`.
  - `uvs`: for faces marked `own`, the texture coordinates the project gave them instead
- `missing`: how many faces the recipe couldn't describe (a stock part reshaped by hand)
- `withheld`: the part is left out, because it's made from somebody else's (`derived`) or nobody has
  confirmed it yet (`own?`)

A material names a `game` texture (taken from your install), an `own` one, or one that is
`withheld` or `undecided`. Those two get a plain picture of the average `colour`.

## Making recipes

For whoever edits the models. Extract once with `--all` instead of `--kit`, then:

```powershell
blender -b --python tools/assetkit/assetkit.py -- record --models <models folder> --work <work folder> --kit <kit folder>
```

```powershell
blender -b --python tools/assetkit/assetkit.py -- check --models <models folder> --built <built folder>
```

`reports/<model>.txt` lists every part as `own`, `own?` (confirm it; left out until then),
`derived`, `rebuilt`, `partly` or `unclear`. **Read it before sharing anything.** `unclear` parts look like game meshes but couldn't
be traced; they are left out. To confirm a part as original, add `"<model>/<part>"` in lower case
(a regular expression) to `own_parts` in `sheets.json`. Parts made by changing somebody else's go in
`derived_parts` the same way: they are never put in the kit.

Objects hidden from the render are skipped, as `gr mod` skips them too.
