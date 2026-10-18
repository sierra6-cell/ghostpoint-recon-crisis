# Poseidon P3D Importer for Blender

Blender addon for importing Arma: Cold War Assault - Remastered P3D models and
exporting them back. Imports MLOD (source) and ODOL v7 (binarized) formats with
textures, selections, and proxies; exports MLOD, the format the game loads directly.

## Quick Install

### Option A: Install from ZIP

1. Build the DLL (if not already):
   ```
   cmake --build build\win-x64-clang-rwdi --target PoseidonFormatsDLL
   ```

2. Package the addon:
   ```
   powershell -File apps\tools\BlenderAddon\package.ps1
   ```

3. In Blender: **Edit > Preferences > Add-ons > Install from Disk** > select `dist\io_import_p3d.zip`

4. Enable the addon: search for **"Poseidon P3D"** and tick the checkbox

### Option B: Manual / Development Install

1. Copy (or symlink) the `apps\tools\BlenderAddon\io_import_p3d` folder into your Blender addons directory:
   ```
   %APPDATA%\Blender Foundation\Blender\5.0\scripts\addons\io_import_p3d
   ```

2. Copy `dist\x64-win-rwdi\PoseidonFormats.dll` into that same `io_import_p3d` folder

3. Enable in Blender: **Edit > Preferences > Add-ons** > search **"Poseidon P3D"**

### Symlink for Development

To avoid copying files after each change, create a symlink (run as Administrator):
```
mklink /D "%APPDATA%\Blender Foundation\Blender\5.0\scripts\addons\io_import_p3d" "F:\ofpisnotdead.com\sources\CWA\OFPR\apps\tools\BlenderAddon\io_import_p3d"
```
Then just copy the DLL once into the addon folder:
```
copy dist\x64-win-rwdi\PoseidonFormats.dll apps\tools\BlenderAddon\io_import_p3d\
```

## Usage

1. **File > Import > Poseidon P3D (.p3d)**
2. Browse to a `.p3d` file (from game data or unpacked PBOs)
3. Set import options in the sidebar panel:

| Option | Default | Description |
|--------|---------|-------------|
| LODs | First Only | All / First Only / Visual Only (skip shadow/geo LODs) |
| Max LOD Resolution | 100000 | Skip LODs above this distance threshold |
| Materials | On | Create materials with PAA textures |
| Normals | On | Import custom split normals |
| Named Selections | On | Import as vertex groups |
| Proxies | On | Import as empty objects |
| Properties | On | Import as custom object properties |
| Texture Directory | (empty) | Extra folder to search for PAA/PAC textures |

## What Gets Imported

- **Mesh**: Vertices, faces, UVs (V-flipped), normals, coordinate-converted (Y-up to Z-up)
- **Materials**: One per unique texture, with Principled BSDF node and PAA texture if found
- **Vertex Groups**: From named selections (e.g., "velka vrtule", "pravy volant") with weights
- **Empties**: From proxy attachment points with correct transforms
- **Custom Properties**: `ofp_lod_index`, `ofp_lod_resolution`, `ofp_format`, model properties
- **Collections**: Each LOD in its own sub-collection (when importing multiple LODs)

## Exporting

**File > Export > Poseidon P3D (.p3d)**, or **Export P3D...** in the sidebar's
*P3D Export* panel. The file is written in the same MLOD layout as the Ghost
Recon converter (`MLODWriter.cpp`), so the game and `PoseidonTools model convert`
load it as is.

- **One mesh object = one LOD.** The object's `cwr_lod_resolution` property says
  which (imported objects already have it; objects without it export as visual
  LOD 1). Objects with the same resolution are merged into one LOD. Use
  **Set P3D LOD** in the sidebar to make selected objects a visual LOD,
  Geometry, Memory, Fire Geometry and so on.
- **Geometry LODs need a mass** (`cwr_mass`, in kg, spread evenly over the
  points). Set P3D LOD asks for it; imported MLOD models keep theirs.
- **Vertex groups become named selections** with their weights (bones, hit
  zones, `pilot`, `zamerny`...). Faces belong to a selection when all their
  points do.
- **Proxies** are the triangle children the importer creates (`cwr_proxy_path`
  or `cwr_proxy_selection`); they are written back as `proxy:` triangles with
  the bones they follow.
- **Textures.** Imported materials keep their game path (`cwr_texture`). For
  materials made in Blender the path is *Texture Folder*`\<image name>.paa`
  (set the folder in the export options, e.g. `gr`). Game paths are limited to
  31 characters. Convert the images themselves with
  `PoseidonTools image convert texture.png gr\texture.paa -f DXT1`
  (`-f ARGB4444` for transparency; the game does not read DXT5).
- Other `cwr_<name>` properties are written as named properties
  (`class`, `autocenter`...). Faces keep their imported flags; flat shading in
  Blender sets the flat-light flag.
- **Not kept on a round trip:** point flags (on land, decal, lighting) and
  quads (the importer splits them into triangles). N-gons are triangulated;
  modifiers are applied unless *Apply Modifiers* is off.
- **Facing.** Import a game model of the same kind first and match its
  orientation; vehicles and soldiers are turned round by the engine itself.

Round-trip test (Blender, needs the library):
`make test-blender DLL=<path to PoseidonFormats library>`; format writer tests:
`make test`.

## Texture Resolution

The addon searches for PAA/PAC textures in this order:
1. Same directory as the P3D file
2. Game root directory (auto-detected by looking for `dta/` or `Addons/` folders)
3. Custom texture directory (if specified in import options)

For best results, point the Texture Directory to your game installation root.

## Troubleshooting

**"PoseidonFormats.dll not found"**: The DLL must be in the addon folder or set `POSEIDON_FORMATS_DLL` env var.

**No textures loaded**: Set the Texture Directory to your game root. Textures use relative paths like `data\uh60_infra_side.pac`.

**Blender crashes on import**: Check Blender's System Console (Window > Toggle System Console) for error messages.

## Architecture

```
PoseidonFormats.dll    C++ engine (P3D/PAA/PBO readers)
       |
   ctypes (C API)
       |
   p3d_lib.py          Python wrapper (P3DModel, PAAImage classes)
       |
   import_p3d.py       Blender import operator
   export_p3d.py       Blender export operator and LOD tools
   mlod.py             MLOD writer (pure Python, matches MLODWriter.cpp)
       |
   __init__.py          Addon registration
```
