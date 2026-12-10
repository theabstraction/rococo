# AssetCooker

Cooks albedo and normal TIFFs under `D:\work\assets` into compressed DDS files under `D:\work\assets-cooked`, preserving the source relative directories. Source TIFFs are never moved or deleted.

It shells out to DirectXTex's `texconv.exe`. DirectXTK is not used.

## Naming convention

A colour (albedo) file matches when its stem equals its immediate parent directory name (case-insensitive) followed by an integer index:

    assets\brick\brick01.tif          ->  assets-cooked\brick\brick01.dds
    assets\brick\brick01_n.tif        ->  assets-cooked\brick\brick01_n.dds
    assets\materials\wood\wood2.tiff  ->  assets-cooked\materials\wood\wood2.dds

Both `.tif` and `.tiff` are accepted. The optional normal map must sit in the same folder and be named `<dir><index>_n.tif(f)`.

TIFFs that do not match this pattern are left alone. They are listed when you pass `--verbose`. Colour maps with no normal, and `_n` files with no matching colour map, are always reported.

## Data maps (`_SRMF`, `_orm`)

Packed data maps (specular, roughness, metal and so on) must not be treated as colour. A stem ending in `_SRMF` or `_orm` (case-insensitive) is cooked as a linear data map: `BC7_UNORM`, `-m 0`, and no `-srgb`, `-srgbi`, `-srgbo` or `-sepalpha`. The suffix list is the single array `Inventory.DataSuffixes` in `Program.cs`; add more there.

An `_orm` map is the glTF packing: R = ambient occlusion (white = unoccluded), G = roughness (white = fully rough), B = metallic (white = bare metal), all linear, at the same resolution as its colour map. `brick/brick01_orm.tif` cooks to `brick/brick01_orm.dds`, and the DX11 renderer loads it for any material whose colour map is `brick/brick01.dds`, with no change to the `.sexml` material file (a material may also name one with `(OrmMap <pingpath>)`, or turn it off with `(OrmMap "")`). A material without one renders exactly as before. The format comes from `--data-format` (default `BC7_UNORM`).

    texconv -nologo -y -f BC7_UNORM -m 0 -o <outDir> <file>_SRMF.tif

In the naming convention a data map is paired like a normal: `<dir><index>_SRMF.tif(f)/.png` beside `<dir><index>.tif(f)`, written as `<dir><index>_SRMF.dds`. A data map with no matching colour map is reported as an orphan. In cook-all folders it needs no partner. Precedence is: `_n` is a normal map, then a data suffix is a data map, otherwise colour.

An existing `.dds` newer than its source is skipped, so after changing how a file is classified, rerun with `--force` (or delete the old `.dds`).

## Cook-all folders

If a folder contains a file named `cook-all.txt` (any case), every `.tif`, `.tiff` and `.png` in that folder and in all of its subfolders is cooked as well, whatever it is called. No naming convention and no colour partner is needed:

    assets\chars\cook-all.txt
    assets\chars\hero\Body.png      ->  assets-cooked\chars\hero\Body.dds     (colour, BC7_UNORM_SRGB)
    assets\chars\hero\Body_n.png    ->  assets-cooked\chars\hero\Body_n.dds   (normal, BC5_UNORM)

A stem ending in `_n` is a normal map, a stem ending in a data suffix (`_SRMF`, `_orm`) is a linear data map, and anything else is a colour map. A file matched by both this and the naming convention is cooked once. If two files would write the same `.dds` (`Body.png` and `Body.tif`), a warning is printed and the first in case-insensitive path order is cooked; a naming-convention job always wins. A `cook-all.txt` inside another cook-all folder changes nothing. `--force`, `--dry-run`, `--verbose` and the up-to-date check work as for any other job.

## Coverage maps (the doll hair)

A tinted coverage map is a colour map made from the alpha channel of another image, for alpha tested cards such as the hair cards of a doll. Unreal exports the card coverage in the alpha of an atlas whose RGB is a tangent, and the doll pixel shader wants a colour map with the coverage in alpha, as it discards the pixels whose alpha is under 0.5 (`DOLL_ALPHA_CLIP_THRESHOLD` in `doll.g.api.hlsl`). The maps are listed in `CoverageMaps.Specs` in `CoverageMaps.cs`, one line each (source stem, output path). Today there is one:

    textures\dolls\MarySue\V1\Hair\hair.messy.card.atlas.tangent.(png|tif|tiff|tga|dds)  ->  textures\dolls\MarySue\V1\Hair.dds

The source is the first of those under the assets root, otherwise `hair.messy.card.atlas.tangent.dds` under the output root, which is what the cook-all step makes from the PNG. The step runs after the normal cook, so one run cooks the atlas and then makes `Hair.dds`. The colour is a flat tint, as the MetaHuman hair colour comes from material parameters and not from a texture, and the alpha is the raw coverage rescaled so that a raw value of `--hair-clip-at` (default 32, of 255) becomes 0.5 and twice that or more is opaque.

texconv runs twice for each map, with the encoder options of the other maps: first to decode the source to an uncompressed DDS that the tool reads, and then to compress the tinted result:

    texconv -nologo -y -f BC7_UNORM_SRGB -m 0 -srgb -keepcoverage 0.5 -o <outDir> Hair.dds

`-keepcoverage 0.5` keeps the share of pixels above the alpha test threshold in every mip, so that thin strands do not vanish at distance. The output is skipped when it is newer than its source, so after changing `--hair-tint` or `--hair-clip-at` rerun with `--force`. A missing source is a warning and not a failure. `--no-hair` skips the step.

    --hair-tint <r,g,b>       8 bit sRGB tint (default: 92,60,38)
    --hair-clip-at <n>        raw coverage 1 to 255 that becomes alpha 0.5 (default: 32)
    --hair-source <file>      use this image's alpha instead of the one in CoverageMaps.Specs
    --no-hair                 do not make the coverage maps

## Build and run

Requires the .NET 8 SDK.

    cd asset-cooker
    dotnet run --project AssetCooker.csproj -- [options]

On Windows you can also publish a single exe:

    dotnet publish -c Release -r win-x64 --self-contained false -p:PublishSingleFile=true -o .\publish
    .\publish\AssetCooker.exe [options]

## Usage

    AssetCooker [options]

    --assets <dir>            Source asset root (default: D:\work\assets)
    --out <dir>               Cooked output root (default: D:\work\assets-cooked)
    --texconv <path>          Path to texconv.exe
    --force                   Recook even if the .dds is newer than the source TIFF
    --dry-run                 Print planned work; write nothing
    --verbose                 List images that match neither the naming convention nor cook-all
    --colour-format <fmt>     DXGI format for colour maps (default: BC7_UNORM_SRGB)
    --normal-format <fmt>     DXGI format for normal maps (default: BC5_UNORM)
    --data-format <fmt>       DXGI format for data maps (default: BC7_UNORM)
    --parallel <n>            Max concurrent texconv processes (default: processor count)
    --sep-alpha               Pass -sepalpha on colour maps (alpha is not transparency)
    --invert-y                Pass -inverty on normal maps (OpenGL-style Y)
    --nogpu                   Force CPU BC6H/BC7 compression
    --gpu <index>             DirectCompute adapter index
    --bc <flags>              texconv -bc flags (u, d, q, x)
    --help                    Show help

An existing `.dds` is skipped when it is newer than or equal to its source TIFF, unless `--force` is set. The process exits with code 1 if any conversion fails, or if `texconv` cannot be found.

## texconv command lines

Colour maps, defaults (sRGB in and out, all mip levels, overwrite):

    texconv -nologo -y -f BC7_UNORM_SRGB -m 0 -srgb -o <outDir> <file>.tif

Normal maps, defaults (linear, BC5 XY, all mip levels, overwrite):

    texconv -nologo -y -f BC5_UNORM -m 0 -o <outDir> <file>_n.tif

`-m 0` is texconv's "generate a full mip chain" setting. texconv names the output after the input stem, so `-o <outDir>` already produces `<dir><index>.dds` / `<dir><index>_n.dds`.

`--sep-alpha` appends `-sepalpha` to the colour line when the alpha channel is a material mask rather than transparency. `--invert-y` appends `-inverty` to the normal line. `--nogpu` / `--gpu <n>` and `--bc <flags>` are forwarded as `-nogpu`, `-gpu <n>`, and `-bc <flags>`.

## Finding texconv

If `--texconv` is not given, the tool looks under `D:\work\DirectXTex` in this order (Release before Debug, x64 first):

    DirectXTex\Texconv\Bin\Desktop_2022\x64\Release\texconv.exe
    DirectXTex\Texconv\Bin\Desktop_2022_Win10\x64\Release\texconv.exe
    DirectXTex\Texconv\Bin\Desktop_2022_Win11\x64\Release\texconv.exe
    DirectXTex\Texconv\Bin\Desktop_2019\x64\Release\texconv.exe
    DirectXTex\Texconv\x64\Release\texconv.exe
    DirectXTex\Texconv\Release\texconv.exe

and the Debug / Win32 / ARM64 equivalents, then `PATH`. It fails with the candidate list if nothing is found.

Build texconv from `D:\work\DirectXTex` if you have not already (the Texconv sample in that repo).

## Assumptions

- DirectXTK is not required. Only DirectXTex's `texconv` is invoked.
- Source TIFFs stay put. "Move" in the original request is treated as "write cooked output into the mirrored tree."
- Colour TIFFs are authored in sRGB and are compressed as `BC7_UNORM_SRGB` with `-srgb`, so mip filtering is done in linear space.
- Normal TIFFs are linear tangent-space XY maps and are compressed as `BC5_UNORM` with no sRGB flags. Y is not inverted unless you pass `--invert-y`.
- The integer index is taken as written (`brick01` and `brick1` are different maps).
