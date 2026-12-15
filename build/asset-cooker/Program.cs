using System.Diagnostics;
using System.Text.RegularExpressions;

namespace AssetCooker;

static class Program
{
    const string DefaultDirectXTex = @"D:\work\DirectXTex";

    static int Main(string[] args)
    {
        try
        {
            if (!Options.TryParse(args, out var options, out var error))
            {
                if (error is null)
                {
                    Options.PrintHelp();
                    return 0;
                }

                Console.Error.WriteLine(error);
                Console.Error.WriteLine("Use --help for usage.");
                return 1;
            }

            return Run(options);
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"Fatal: {ex.Message}");
            return 1;
        }
    }

    static int Run(Options options)
    {
        if (!Directory.Exists(options.AssetsRoot))
        {
            Console.Error.WriteLine($"Assets directory not found: {options.AssetsRoot}");
            return 1;
        }

        string texconv;
        try
        {
            texconv = TexconvLocator.Resolve(options.TexconvPath, DefaultDirectXTex);
        }
        catch (FileNotFoundException ex)
        {
            Console.Error.WriteLine(ex.Message);
            return 1;
        }

        Console.WriteLine($"Assets:  {options.AssetsRoot}");
        Console.WriteLine($"Output:  {options.OutputRoot}");
        Console.WriteLine($"texconv: {texconv}");
        if (options.DryRun) Console.WriteLine("Mode:    dry-run (no files will be written)");
        Console.WriteLine();

        var inventory = Inventory.Scan(options.AssetsRoot);

        if (options.Verbose)
        {
            if (inventory.Unmatched.Count == 0)
            {
                Console.WriteLine("Unmatched TIFFs: none");
            }
            else
            {
                Console.WriteLine($"Unmatched TIFFs ({inventory.Unmatched.Count}):");
                foreach (var path in inventory.Unmatched)
                    Console.WriteLine($"  {path}");
            }
            Console.WriteLine();
        }

        if (inventory.ColourWithoutNormal.Count > 0)
        {
            Console.WriteLine($"Colour maps with no normal ({inventory.ColourWithoutNormal.Count}):");
            foreach (var map in inventory.ColourWithoutNormal)
                Console.WriteLine($"  {map.Path}  (expected {map.DirectoryName}{map.Index}_n.tif(f) in the same folder)");
            Console.WriteLine();
        }

        if (inventory.OrphanNormals.Count > 0)
        {
            Console.WriteLine($"Orphan normal maps ({inventory.OrphanNormals.Count}):");
            foreach (var path in inventory.OrphanNormals)
                Console.WriteLine($"  {path}");
            Console.WriteLine();
        }

        if (inventory.CookAllFolders.Count > 0)
        {
            Console.WriteLine($"Cook-all folders ({inventory.CookAllFolders.Count}):");
            foreach (var path in inventory.CookAllFolders)
                Console.WriteLine($"  {path}");
            Console.WriteLine();
        }

        if (inventory.OrphanData.Count > 0)
        {
            Console.WriteLine($"Orphan data maps ({inventory.OrphanData.Count}):");
            foreach (var path in inventory.OrphanData)
                Console.WriteLine($"  {path}");
            Console.WriteLine();
        }

        var jobs = inventory.BuildJobs(options);
        var stats = Cooker.Run(texconv, options, jobs);

        // After the cook, as a coverage map may be made from a source image that was just cooked into the output root
        var coverageStats = options.NoHair ? new CookStats() : CoverageMaps.Run(texconv, options);
        stats.Cooked += coverageStats.Cooked;
        stats.Skipped += coverageStats.Skipped;
        stats.Failed += coverageStats.Failed;

        // After the coverage maps, as the scalp cap takes its colour from the hair tint. It reads the head colour map from the assets, else from the output root
        var scalpStats = options.NoScalp ? new CookStats() : ScalpCaps.Run(texconv, options);
        stats.Cooked += scalpStats.Cooked;
        stats.Skipped += scalpStats.Skipped;
        stats.Failed += scalpStats.Failed;

        Console.WriteLine("Summary");
        Console.WriteLine($"  Colour maps found:     {inventory.ColourMaps.Count}");
        Console.WriteLine($"  With normals:          {inventory.ColourMaps.Count - inventory.ColourWithoutNormal.Count}");
        Console.WriteLine($"  Colour, no normal:     {inventory.ColourWithoutNormal.Count}");
        Console.WriteLine($"  Orphan normals:        {inventory.OrphanNormals.Count}");
        Console.WriteLine($"  Data maps by name:     {inventory.ColourMaps.Sum(m => m.DataPaths.Count)}");
        Console.WriteLine($"  Orphan data maps:      {inventory.OrphanData.Count}");
        Console.WriteLine($"  Unmatched TIFFs:       {inventory.Unmatched.Count}");
        Console.WriteLine($"  Cook-all folders:      {inventory.CookAllFolders.Count}");
        Console.WriteLine($"  Cook-all colour:       {inventory.CookAllFiles.Count(f => f.Kind == MapKind.Colour)}");
        Console.WriteLine($"  Cook-all normal:       {inventory.CookAllFiles.Count(f => f.Kind == MapKind.Normal)}");
        Console.WriteLine($"  Cook-all data:         {inventory.CookAllFiles.Count(f => f.Kind == MapKind.Data)}");
        Console.WriteLine($"  Cook-all also by name: {inventory.CookAllAlsoByConvention}");
        Console.WriteLine($"  Cook-all collisions:   {inventory.CookAllCollisions}");
        Console.WriteLine($"  Coverage maps:         {(options.NoHair ? 0 : CoverageMaps.Specs.Length)}");
        Console.WriteLine($"  Scalp caps:            {(options.NoScalp ? 0 : ScalpCaps.Specs.Length)}");
        Console.WriteLine($"  Cooked:                {stats.Cooked}");
        Console.WriteLine($"  Skipped (up to date):  {stats.Skipped}");
        Console.WriteLine($"  Failed:                {stats.Failed}");
        if (options.DryRun) Console.WriteLine("  (dry-run: nothing written)");

        return stats.Failed > 0 ? 1 : 0;
    }
}

sealed class Options
{
    public string AssetsRoot { get; init; } = DefaultAssets;
    public string OutputRoot { get; init; } = DefaultOut;
    public string? TexconvPath { get; init; }
    public bool Force { get; init; }
    public bool DryRun { get; init; }
    public bool Verbose { get; init; }
    public string ColourFormat { get; init; } = DefaultColourFormat;
    public string NormalFormat { get; init; } = DefaultNormalFormat;
    public string DataFormat { get; init; } = DefaultDataFormat;
    public int Parallel { get; init; } = Math.Max(1, Environment.ProcessorCount);
    public bool SepAlpha { get; init; }
    public bool InvertY { get; init; }
    public bool NoGpu { get; init; }
    public int? GpuIndex { get; init; }
    public string? BcFlags { get; init; }
    public bool NoHair { get; init; }
    public int HairTintRed { get; init; } = CoverageMaps.DefaultTintRed;
    public int HairTintGreen { get; init; } = CoverageMaps.DefaultTintGreen;
    public int HairTintBlue { get; init; } = CoverageMaps.DefaultTintBlue;
    public int HairClipAtRaw { get; init; } = CoverageMaps.DefaultClipAtRaw;
    public string? HairSource { get; init; }
    public string? HairDoll { get; init; }
    public float HairRootDarken { get; init; } = CoverageMaps.DefaultRootDarken;
    public float HairTipLighten { get; init; } = CoverageMaps.DefaultTipLighten;
    public float HairVariation { get; init; } = CoverageMaps.DefaultVariation;
    public bool NoScalp { get; init; }
    public string? ScalpDoll { get; init; }
    public float ScalpStrength { get; init; } = ScalpCaps.DefaultStrength;
    public float ScalpDarken { get; init; } = ScalpCaps.DefaultDarken;
    public float ScalpRadiusMm { get; init; } = ScalpCaps.DefaultRadiusMm;
    public float ScalpDistanceMm { get; init; } = ScalpCaps.DefaultDistanceMm;
    public float ScalpRootFraction { get; init; } = ScalpCaps.DefaultRootFraction;
    public int ScalpBlurTexels { get; init; } = ScalpCaps.DefaultBlurTexels;

    const string DefaultAssets = @"D:\work\assets";
    const string DefaultOut = @"D:\work\assets-cooked";
    const string DefaultColourFormat = "BC7_UNORM_SRGB";
    const string DefaultNormalFormat = "BC5_UNORM";
    const string DefaultDataFormat = "BC7_UNORM";

    public static bool TryParse(string[] args, out Options options, out string? error)
    {
        options = null!;
        error = null;

        var assets = DefaultAssets;
        var output = DefaultOut;
        string? texconv = null;
        var force = false;
        var dryRun = false;
        var verbose = false;
        var colourFormat = DefaultColourFormat;
        var normalFormat = DefaultNormalFormat;
        var dataFormat = DefaultDataFormat;
        var parallel = Math.Max(1, Environment.ProcessorCount);
        var sepAlpha = false;
        var invertY = false;
        var noGpu = false;
        int? gpuIndex = null;
        string? bcFlags = null;
        var noHair = false;
        var hairTint = (Red: CoverageMaps.DefaultTintRed, Green: CoverageMaps.DefaultTintGreen, Blue: CoverageMaps.DefaultTintBlue);
        var hairClipAtRaw = CoverageMaps.DefaultClipAtRaw;
        string? hairSource = null;
        string? hairDoll = null;
        var hairRootDarken = CoverageMaps.DefaultRootDarken;
        var hairTipLighten = CoverageMaps.DefaultTipLighten;
        var hairVariation = CoverageMaps.DefaultVariation;
        var noScalp = false;
        string? scalpDoll = null;
        var scalpStrength = ScalpCaps.DefaultStrength;
        var scalpDarken = ScalpCaps.DefaultDarken;
        var scalpRadiusMm = ScalpCaps.DefaultRadiusMm;
        var scalpDistanceMm = ScalpCaps.DefaultDistanceMm;
        var scalpRootFraction = ScalpCaps.DefaultRootFraction;
        var scalpBlurTexels = ScalpCaps.DefaultBlurTexels;

        for (int i = 0; i < args.Length; i++)
        {
            var arg = args[i];
            switch (arg)
            {
                case "-h":
                case "--help":
                case "/?":
                    return false;

                case "--assets":
                    if (!RequireValue(args, ref i, arg, out assets, out error)) return false;
                    break;
                case "--out":
                    if (!RequireValue(args, ref i, arg, out output, out error)) return false;
                    break;
                case "--texconv":
                    if (!RequireValue(args, ref i, arg, out var tex, out error)) return false;
                    texconv = tex;
                    break;
                case "--force":
                    force = true;
                    break;
                case "--dry-run":
                    dryRun = true;
                    break;
                case "--verbose":
                    verbose = true;
                    break;
                case "--colour-format":
                case "--color-format":
                    if (!RequireValue(args, ref i, arg, out colourFormat, out error)) return false;
                    break;
                case "--normal-format":
                    if (!RequireValue(args, ref i, arg, out normalFormat, out error)) return false;
                    break;
                case "--data-format":
                    if (!RequireValue(args, ref i, arg, out dataFormat, out error)) return false;
                    break;
                case "--parallel":
                    if (!RequireValue(args, ref i, arg, out var parallelText, out error)) return false;
                    if (!int.TryParse(parallelText, out parallel) || parallel < 1)
                    {
                        error = "--parallel must be an integer >= 1.";
                        return false;
                    }
                    break;
                case "--sep-alpha":
                    sepAlpha = true;
                    break;
                case "--invert-y":
                    invertY = true;
                    break;
                case "--nogpu":
                    noGpu = true;
                    break;
                case "--gpu":
                    if (!RequireValue(args, ref i, arg, out var gpuText, out error)) return false;
                    if (!int.TryParse(gpuText, out var gpu) || gpu < 0)
                    {
                        error = "--gpu must be an integer >= 0.";
                        return false;
                    }
                    gpuIndex = gpu;
                    break;
                case "--bc":
                    if (!RequireValue(args, ref i, arg, out bcFlags, out error)) return false;
                    break;
                case "--no-hair":
                    noHair = true;
                    break;
                case "--hair-tint":
                    if (!RequireValue(args, ref i, arg, out var tintText, out error)) return false;
                    var tintParts = tintText.Split(',');
                    if (tintParts.Length != 3 ||
                        !int.TryParse(tintParts[0], out var tintRed) || tintRed < 0 || tintRed > 255 ||
                        !int.TryParse(tintParts[1], out var tintGreen) || tintGreen < 0 || tintGreen > 255 ||
                        !int.TryParse(tintParts[2], out var tintBlue) || tintBlue < 0 || tintBlue > 255)
                    {
                        error = "--hair-tint must be three integers 0 to 255 separated by commas, such as 92,60,38.";
                        return false;
                    }
                    hairTint = (tintRed, tintGreen, tintBlue);
                    break;
                case "--hair-clip-at":
                    if (!RequireValue(args, ref i, arg, out var clipText, out error)) return false;
                    if (!int.TryParse(clipText, out hairClipAtRaw) || hairClipAtRaw < 1 || hairClipAtRaw > 255)
                    {
                        error = "--hair-clip-at must be an integer 1 to 255.";
                        return false;
                    }
                    break;
                case "--hair-source":
                    if (!RequireValue(args, ref i, arg, out hairSource, out error)) return false;
                    break;
                case "--hair-doll":
                    if (!RequireValue(args, ref i, arg, out hairDoll, out error)) return false;
                    break;
                case "--hair-root-darken":
                    if (!RequireFloat(args, ref i, arg, 0.0f, 4.0f, out hairRootDarken, out error)) return false;
                    break;
                case "--hair-tip-lighten":
                    if (!RequireFloat(args, ref i, arg, 0.0f, 4.0f, out hairTipLighten, out error)) return false;
                    break;
                case "--hair-variation":
                    if (!RequireFloat(args, ref i, arg, 0.0f, 1.0f, out hairVariation, out error)) return false;
                    break;
                case "--no-scalp":
                    noScalp = true;
                    break;
                case "--scalp-doll":
                    if (!RequireValue(args, ref i, arg, out scalpDoll, out error)) return false;
                    break;
                case "--scalp-strength":
                    if (!RequireFloat(args, ref i, arg, 0.0f, 1.0f, out scalpStrength, out error)) return false;
                    break;
                case "--scalp-darken":
                    if (!RequireFloat(args, ref i, arg, 0.0f, 2.0f, out scalpDarken, out error)) return false;
                    break;
                case "--scalp-radius":
                    if (!RequireFloat(args, ref i, arg, 1.0f, 100.0f, out scalpRadiusMm, out error)) return false;
                    break;
                case "--scalp-distance":
                    if (!RequireFloat(args, ref i, arg, 1.0f, 100.0f, out scalpDistanceMm, out error)) return false;
                    break;
                case "--scalp-root":
                    if (!RequireFloat(args, ref i, arg, 0.0f, 1.0f, out scalpRootFraction, out error)) return false;
                    break;
                case "--scalp-blur":
                    if (!RequireValue(args, ref i, arg, out var blurText, out error)) return false;
                    if (!int.TryParse(blurText, out scalpBlurTexels) || scalpBlurTexels < 0 || scalpBlurTexels > 64)
                    {
                        error = "--scalp-blur must be an integer 0 to 64.";
                        return false;
                    }
                    break;
                default:
                    error = $"Unknown argument: {arg}";
                    return false;
            }
        }

        if (noGpu && gpuIndex is not null)
        {
            error = "Use only one of --nogpu and --gpu.";
            return false;
        }

        options = new Options
        {
            AssetsRoot = Path.GetFullPath(assets),
            OutputRoot = Path.GetFullPath(output),
            TexconvPath = texconv is null ? null : Path.GetFullPath(texconv),
            Force = force,
            DryRun = dryRun,
            Verbose = verbose,
            ColourFormat = colourFormat,
            NormalFormat = normalFormat,
            DataFormat = dataFormat,
            Parallel = parallel,
            SepAlpha = sepAlpha,
            InvertY = invertY,
            NoGpu = noGpu,
            GpuIndex = gpuIndex,
            BcFlags = bcFlags,
            NoHair = noHair,
            HairTintRed = hairTint.Red,
            HairTintGreen = hairTint.Green,
            HairTintBlue = hairTint.Blue,
            HairClipAtRaw = hairClipAtRaw,
            HairSource = hairSource,
            HairDoll = hairDoll,
            HairRootDarken = hairRootDarken,
            HairTipLighten = hairTipLighten,
            HairVariation = hairVariation,
            NoScalp = noScalp,
            ScalpDoll = scalpDoll,
            ScalpStrength = scalpStrength,
            ScalpDarken = scalpDarken,
            ScalpRadiusMm = scalpRadiusMm,
            ScalpDistanceMm = scalpDistanceMm,
            ScalpRootFraction = scalpRootFraction,
            ScalpBlurTexels = scalpBlurTexels
        };
        return true;
    }

    static bool RequireValue(string[] args, ref int i, string name, out string value, out string? error)
    {
        if (i + 1 >= args.Length || args[i + 1].StartsWith("--", StringComparison.Ordinal))
        {
            value = "";
            error = $"{name} requires a value.";
            return false;
        }

        value = args[++i];
        error = null;
        return true;
    }

    static bool RequireFloat(string[] args, ref int i, string name, float min, float max, out float value, out string? error)
    {
        value = 0;
        if (!RequireValue(args, ref i, name, out var text, out error)) return false;
        if (!float.TryParse(text, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out value) || value < min || value > max)
        {
            error = $"{name} must be a number {min.ToString(System.Globalization.CultureInfo.InvariantCulture)} to {max.ToString(System.Globalization.CultureInfo.InvariantCulture)}.";
            return false;
        }
        return true;
    }

    public static void PrintHelp()
    {
        Console.WriteLine(
$@"AssetCooker — convert matching albedo/normal TIFFs to compressed DDS via DirectXTex texconv.

Usage:
  dotnet run --project AssetCooker.csproj -- [options]
  AssetCooker.exe [options]

A colour (albedo) file matches when its stem equals its immediate parent
directory name, followed by an integer index:

    <dir>/<dir><index>.tif(f)     e.g.  brick/brick01.tif
    <dir>/<dir><index>_n.tif(f)   optional normal in the same folder
    <dir>/<dir><index>_SRMF.tif(f) optional data map(s) in the same folder
    <dir>/<dir><index>_orm.tif(f)  optional ORM map in the same folder

Data maps are packed data (specular, roughness, metal ...), so they are linear:
BC7_UNORM, no -srgb. The suffixes treated as data are: {string.Join("  ", Inventory.DataSuffixes)}
(edit Inventory.DataSuffixes in Program.cs to add more).

An ORM map packs ambient occlusion in R, roughness in G and metallic in B, linear,
at the same resolution as its colour map. The renderer picks up <stem>_orm.dds
beside <stem>.dds without any change to the material file.

Cooked files are written to the same relative path under the output root:

    <out>/<relative-dir>/<dir><index>.dds
    <out>/<relative-dir>/<dir><index>_n.dds
    <out>/<relative-dir>/<dir><index>_SRMF.dds
    <out>/<relative-dir>/<dir><index>_orm.dds

Cook-all: if a folder contains a file named cook-all.txt, every .tif/.tiff/.png
in that folder and in all of its subfolders is cooked as well, whatever it is
called. No naming convention and no colour partner is needed:

    <anything>_n.tif/.tiff/.png     cooked as a normal map
    <anything>_SRMF.tif/.tiff/.png  cooked as a data map (linear)
    <anything>_orm.tif/.tiff/.png   cooked as a data map (linear)
    <anything>.tif/.tiff/.png       cooked as a colour map

(In that order of precedence: _n, then a data suffix, then colour.)

    <out>/<relative-dir>/<stem>.dds

A file matched by both rules is cooked once. If two cook-all files would write
the same .dds (Body.png and Body.tif), a warning is printed and the first one in
case-insensitive path order is cooked; a naming-convention job always wins.

Source TIFFs are never deleted or moved.

Options:
  --assets <dir>            Source asset root (default: D:\work\assets)
  --out <dir>               Cooked output root (default: D:\work\assets-cooked)
  --texconv <path>          Path to texconv.exe (otherwise searched under D:\work\DirectXTex)
  --force                   Recook even if the .dds is newer than the source TIFF
  --dry-run                 Print planned work; do not write files or create directories
  --verbose                 List images that match neither the naming convention nor cook-all
  --colour-format <fmt>     DXGI format for colour maps (default: BC7_UNORM_SRGB)
  --normal-format <fmt>     DXGI format for normal maps (default: BC5_UNORM)
  --data-format <fmt>       DXGI format for data maps (default: BC7_UNORM)
  --parallel <n>            Max concurrent texconv processes (default: processor count)
  --sep-alpha               Pass -sepalpha on colour maps (alpha is not transparency)
  --invert-y                Pass -inverty on normal maps (OpenGL-style green channel)
  --nogpu                   Pass -nogpu (force CPU BC6H/BC7 compression)
  --gpu <index>             Pass -gpu <index> (DirectCompute adapter)
  --bc <flags>              Pass -bc <flags> (u, d, q, x — see texconv docs)
  --no-hair                 Do not make the coverage maps, such as textures/dolls/MarySue/V1/Hair.dds
  --hair-tint <r,g,b>       8 bit sRGB tint of the coverage maps (default: 92,60,38)
  --hair-clip-at <n>        Raw coverage 1 to 255 that becomes alpha 0.5, the alpha clip threshold (default: 32)
  --hair-source <file>      Image whose alpha is the coverage, instead of the one named in CoverageMaps.Specs
  --hair-doll <file>        Doll file whose hair cards give the root to tip colour (default: content/models/MarySue.doll.s, found above the working directory)
  --hair-root-darken <f>    Linear tint x this at the hair roots, 0 to 4 (default: {CoverageMaps.DefaultRootDarken.ToString(System.Globalization.CultureInfo.InvariantCulture)})
  --hair-tip-lighten <f>    Linear tint x this at the hair tips, 0 to 4 (default: {CoverageMaps.DefaultTipLighten.ToString(System.Globalization.CultureInfo.InvariantCulture)})
  --hair-variation <f>      Per-strand brightness and warmth variation, 0 to 1 (default: {CoverageMaps.DefaultVariation.ToString(System.Globalization.CultureInfo.InvariantCulture)})
  --no-scalp                Do not make the scalp caps, such as textures/dolls/MarySue/V1/HeadHairCap.dds
  --scalp-doll <file>       Doll file of the scalp cap (default: content/models/MarySue.doll.s, found above the working directory)
  --scalp-strength <f>      Share of the cap colour where the hair grows, 0 to 1 (default: {ScalpCaps.DefaultStrength.ToString(System.Globalization.CultureInfo.InvariantCulture)})
  --scalp-darken <f>        Cap colour = hair tint x this, in linear space (default: {ScalpCaps.DefaultDarken.ToString(System.Globalization.CultureInfo.InvariantCulture)})
  --scalp-radius <mm>       Distance from a hair root at which the cap fades out (default: {ScalpCaps.DefaultRadiusMm.ToString(System.Globalization.CultureInfo.InvariantCulture)})
  --scalp-distance <mm>     Hair root samples further than this from the head are ignored (default: {ScalpCaps.DefaultDistanceMm.ToString(System.Globalization.CultureInfo.InvariantCulture)})
  --scalp-root <f>          How far along each card, from its root, counts as root, 0 to 1 (default: {ScalpCaps.DefaultRootFraction.ToString(System.Globalization.CultureInfo.InvariantCulture)})
  --scalp-blur <texels>     Blur radius of the cap's edge, in texels of a 2048 map (default: {ScalpCaps.DefaultBlurTexels})
  --help                    Show this help

Colour texconv line (defaults):
  texconv -nologo -y -f BC7_UNORM_SRGB -m 0 -srgb -o <outDir> <file>.tif

Normal texconv line (defaults):
  texconv -nologo -y -f BC5_UNORM -m 0 -o <outDir> <file>_n.tif

Data texconv line (defaults, linear):
  texconv -nologo -y -f BC7_UNORM -m 0 -o <outDir> <file>_SRMF.tif

Coverage maps (after the cook): the tinted colour maps of CoverageMaps.Specs are made from the alpha of
a source image, with texconv -keepcoverage 0.5 so that alpha tested cards keep their coverage in the mips.
See CoverageMaps.cs and the README.

An existing .dds is skipped when it is newer than or equal to its source TIFF,
unless --force is set. The process exits with code 1 if any conversion fails.");
    }
}

static class TexconvLocator
{
    public static string Resolve(string? explicitPath, string directXTexRoot)
    {
        if (!string.IsNullOrWhiteSpace(explicitPath))
        {
            if (!File.Exists(explicitPath))
                throw new FileNotFoundException($"texconv not found at --texconv path: {explicitPath}");
            return explicitPath;
        }

        foreach (var candidate in Candidates(directXTexRoot))
        {
            if (File.Exists(candidate))
                return candidate;
        }

        var fromPath = FindOnPath();
        if (fromPath is not null)
            return fromPath;

        throw new FileNotFoundException(
            "texconv.exe not found. Pass --texconv <path>, add it to PATH, or build DirectXTex so it lands in one of:\n" +
            string.Join('\n', Candidates(directXTexRoot).Select(p => "  " + p)));
    }

    public static IEnumerable<string> Candidates(string root)
    {
        string[] ide = ["Desktop_2022", "Desktop_2022_Win10", "Desktop_2022_Win11", "Desktop_2019"];
        string[] platform = ["x64", "Win32", "x86", "ARM64"];
        string[] config = ["Release", "Debug"];

        foreach (var c in config)
        {
            foreach (var vs in ide)
            {
                foreach (var p in platform)
                    yield return Path.Combine(root, "Texconv", "Bin", vs, p, c, "texconv.exe");
            }

            yield return Path.Combine(root, "Texconv", "x64", c, "texconv.exe");
            yield return Path.Combine(root, "Texconv", c, "texconv.exe");
            yield return Path.Combine(root, "bin", "x64", c, "texconv.exe");
        }
    }

    static string? FindOnPath()
    {
        var path = Environment.GetEnvironmentVariable("PATH") ?? "";
        var names = OperatingSystem.IsWindows()
            ? new[] { "texconv.exe", "texconv" }
            : new[] { "texconv", "texconv.exe" };

        foreach (var dir in path.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
        {
            foreach (var name in names)
            {
                var candidate = Path.Combine(dir, name);
                if (File.Exists(candidate))
                    return candidate;
            }
        }

        return null;
    }
}

enum MapKind { Colour, Normal, Data }

sealed class ColourMap
{
    public required string Path { get; init; }
    public required string DirectoryName { get; init; }
    public required string Index { get; init; }
    public string? NormalPath { get; init; }
    public List<string> DataPaths { get; init; } = [];
}

sealed class Inventory
{
    public List<ColourMap> ColourMaps { get; } = [];
    public List<ColourMap> ColourWithoutNormal { get; } = [];
    public List<string> OrphanNormals { get; } = [];
    public List<string> OrphanData { get; } = [];
    public List<string> Unmatched { get; } = [];
    public List<string> CookAllFolders { get; } = [];
    public List<CookAllFile> CookAllFiles { get; } = [];
    public int CookAllAlsoByConvention { get; private set; }
    public int CookAllCollisions { get; private set; }

    // Set to false if cook-all.txt should only cover the files in its SUBfolders,
    // and not the images sitting directly beside it.
    static readonly bool CookAllIncludesOwnFolder = true;

    const string CookAllMarker = "cook-all.txt";

    // Stem suffixes (before the extension) of packed data maps, which are linear, not sRGB.
    // Add more here. Compared case-insensitively. "_n" always means normal map.
    // _orm: occlusion, roughness, metallic in R, G, B (glTF packing). The renderer finds <stem>_orm.dds beside the colour map <stem>.dds by itself,
    // and it must have the colour map's span (see dx11.materials.cpp)
    public static readonly string[] DataSuffixes = ["_SRMF", "_orm"];

    static MapKind Classify(string stem)
    {
        if (stem.EndsWith("_n", StringComparison.OrdinalIgnoreCase))
            return MapKind.Normal;
        if (DataSuffixes.Any(suffix => stem.EndsWith(suffix, StringComparison.OrdinalIgnoreCase)))
            return MapKind.Data;
        return MapKind.Colour;
    }

    public static Inventory Scan(string assetsRoot)
    {
        var result = new Inventory();
        var imageFiles = EnumerateSources(assetsRoot).OrderBy(p => p, StringComparer.OrdinalIgnoreCase).ToList();

        // Key: (parent-dir full path, index string as written in the filename)
        var colourByKey = new Dictionary<(string Dir, string Index), ColourMap>(new DirIndexComparer());
        var normalsByKey = new Dictionary<(string Dir, string Index), string>(new DirIndexComparer());
        var dataByKey = new Dictionary<(string Dir, string Index), List<string>>(new DirIndexComparer());

        foreach (var file in imageFiles)
        {
            var dir = Path.GetDirectoryName(file) ?? "";
            var dirName = Path.GetFileName(dir);
            var stem = Path.GetFileNameWithoutExtension(file);
            if (string.IsNullOrEmpty(dirName))
            {
                result.Unmatched.Add(file);
                continue;
            }

            var colourPattern = new Regex("^" + Regex.Escape(dirName) + @"(\d+)$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
            var normalPattern = new Regex("^" + Regex.Escape(dirName) + @"(\d+)_n$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

            var dataPattern = new Regex("^" + Regex.Escape(dirName) + @"(\d+)(?:" + string.Join("|", DataSuffixes.Select(Regex.Escape)) + ")$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

            var colourMatch = colourPattern.Match(stem);
            if (colourMatch.Success)
            {
                var map = new ColourMap
                {
                    Path = file,
                    DirectoryName = dirName,
                    Index = colourMatch.Groups[1].Value
                };
                var key = (dir, map.Index);
                if (colourByKey.TryGetValue(key, out var existing))
                {
                    Console.Error.WriteLine($"Warning: duplicate colour map for {dirName}{map.Index}: {existing.Path} and {file}");
                }
                else
                {
                    colourByKey[key] = map;
                }
                continue;
            }

            var normalMatch = normalPattern.Match(stem);
            if (normalMatch.Success)
            {
                var index = normalMatch.Groups[1].Value;
                var key = (dir, index);
                if (normalsByKey.TryGetValue(key, out var existing))
                    Console.Error.WriteLine($"Warning: duplicate normal map for {dirName}{index}_n: {existing} and {file}");
                else
                    normalsByKey[key] = file;
                continue;
            }

            var dataMatch = dataPattern.Match(stem);
            if (dataMatch.Success)
            {
                var index = dataMatch.Groups[1].Value;
                var key = (dir, index);
                if (!dataByKey.TryGetValue(key, out var list))
                    dataByKey[key] = list = [];

                var existing = list.FirstOrDefault(p => string.Equals(Path.GetFileNameWithoutExtension(p), stem, StringComparison.OrdinalIgnoreCase));
                if (existing is not null)
                    Console.Error.WriteLine($"Warning: duplicate data map for {stem}: {existing} and {file}");
                else
                    list.Add(file);
                continue;
            }

            result.Unmatched.Add(file);
        }

        foreach (var (key, colour) in colourByKey)
        {
            normalsByKey.TryGetValue(key, out var normalPath);
            dataByKey.TryGetValue(key, out var dataPaths);

            var map = new ColourMap
            {
                Path = colour.Path,
                DirectoryName = colour.DirectoryName,
                Index = colour.Index,
                NormalPath = normalPath,
                DataPaths = dataPaths ?? []
            };
            result.ColourMaps.Add(map);
            if (normalPath is null)
                result.ColourWithoutNormal.Add(map);
        }

        result.ColourMaps.Sort((a, b) => string.Compare(a.Path, b.Path, StringComparison.OrdinalIgnoreCase));
        result.ColourWithoutNormal.Sort((a, b) => string.Compare(a.Path, b.Path, StringComparison.OrdinalIgnoreCase));

        foreach (var (key, path) in normalsByKey)
        {
            if (!colourByKey.ContainsKey(key))
                result.OrphanNormals.Add(path);
        }

        result.OrphanNormals.Sort(StringComparer.OrdinalIgnoreCase);

        foreach (var (key, paths) in dataByKey)
        {
            if (!colourByKey.ContainsKey(key))
                result.OrphanData.AddRange(paths);
        }

        result.OrphanData.Sort(StringComparer.OrdinalIgnoreCase);

        result.ScanCookAll(assetsRoot, imageFiles);
        return result;
    }

    // Every image under a folder holding cook-all.txt is a cook-all file. Files that the
    // naming convention already cooks keep their convention job; the rest are added in BuildJobs.
    void ScanCookAll(string assetsRoot, List<string> imageFiles)
    {
        var folders = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var file in Directory.EnumerateFiles(assetsRoot, "*.*", SearchOption.AllDirectories))
        {
            if (Path.GetFileName(file).Equals(CookAllMarker, StringComparison.OrdinalIgnoreCase))
                folders.Add(Path.GetDirectoryName(file) ?? assetsRoot);
        }

        CookAllFolders.AddRange(folders.OrderBy(p => p, StringComparer.OrdinalIgnoreCase));
        if (folders.Count == 0)
            return;

        var conventionInputs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var map in ColourMaps)
        {
            conventionInputs.Add(map.Path);
            if (map.NormalPath is not null)
                conventionInputs.Add(map.NormalPath);
            foreach (var dataPath in map.DataPaths)
                conventionInputs.Add(dataPath);
        }

        foreach (var file in imageFiles)
        {
            if (!IsInCookAllFolder(file, folders))
                continue;

            var kind = Classify(Path.GetFileNameWithoutExtension(file));
            CookAllFiles.Add(new CookAllFile(file, kind));
            if (conventionInputs.Contains(file))
                CookAllAlsoByConvention++;
        }

        // These are cooked now, so they are neither orphans nor unmatched any more.
        var cookAllPaths = new HashSet<string>(CookAllFiles.Select(f => f.Path), StringComparer.OrdinalIgnoreCase);
        OrphanNormals.RemoveAll(cookAllPaths.Contains);
        OrphanData.RemoveAll(cookAllPaths.Contains);
        Unmatched.RemoveAll(cookAllPaths.Contains);
    }

    static bool IsInCookAllFolder(string file, HashSet<string> folders)
    {
        var dir = Path.GetDirectoryName(file);
        if (!CookAllIncludesOwnFolder)
            dir = Path.GetDirectoryName(dir);

        // Walk up from the file's folder; a cook-all.txt in any ancestor covers it.
        while (!string.IsNullOrEmpty(dir))
        {
            if (folders.Contains(dir))
                return true;
            dir = Path.GetDirectoryName(dir);
        }

        return false;
    }

    public List<CookJob> BuildJobs(Options options)
    {
        var jobs = new List<CookJob>();
        foreach (var map in ColourMaps)
        {
            var relativeDir = RelativeOutputDir(options.AssetsRoot, map.Path);
            var outDir = string.IsNullOrEmpty(relativeDir)
                ? options.OutputRoot
                : Path.Combine(options.OutputRoot, relativeDir);

            jobs.Add(new CookJob
            {
                Kind = MapKind.Colour,
                InputPath = map.Path,
                OutputDir = outDir,
                OutputPath = Path.Combine(outDir, Path.GetFileNameWithoutExtension(map.Path) + ".dds")
            });

            if (map.NormalPath is not null)
            {
                jobs.Add(new CookJob
                {
                    Kind = MapKind.Normal,
                    InputPath = map.NormalPath,
                    OutputDir = outDir,
                    OutputPath = Path.Combine(outDir, Path.GetFileNameWithoutExtension(map.NormalPath) + ".dds")
                });
            }

            foreach (var dataPath in map.DataPaths)
            {
                jobs.Add(new CookJob
                {
                    Kind = MapKind.Data,
                    InputPath = dataPath,
                    OutputDir = outDir,
                    OutputPath = Path.Combine(outDir, Path.GetFileNameWithoutExtension(dataPath) + ".dds")
                });
            }
        }

        AddCookAllJobs(options, jobs);
        return jobs;
    }

    void AddCookAllJobs(Options options, List<CookJob> jobs)
    {
        if (CookAllFiles.Count == 0)
            return;

        var conventionInputs = new HashSet<string>(jobs.Select(j => j.InputPath), StringComparer.OrdinalIgnoreCase);
        var inputByOutput = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var job in jobs)
            inputByOutput[job.OutputPath] = job.InputPath;

        CookAllCollisions = 0;
        foreach (var file in CookAllFiles)
        {
            // Already cooked by the naming convention: one job only.
            if (conventionInputs.Contains(file.Path))
                continue;

            var relativeDir = RelativeOutputDir(options.AssetsRoot, file.Path);
            var outDir = string.IsNullOrEmpty(relativeDir)
                ? options.OutputRoot
                : Path.Combine(options.OutputRoot, relativeDir);
            var outPath = Path.Combine(outDir, Path.GetFileNameWithoutExtension(file.Path) + ".dds");

            // Two sources for one .dds (Body.png and Body.tif): never run two texconv on one output.
            // CookAllFiles is in path order, so the first one seen wins; convention jobs were added first.
            if (inputByOutput.TryGetValue(outPath, out var winner))
            {
                CookAllCollisions++;
                var why = conventionInputs.Contains(winner)
                    ? "naming-convention job takes precedence"
                    : "first in path order";
                Console.Error.WriteLine($"Warning: cook-all output collision for {outPath}: cooking {winner} ({why}), ignoring {file.Path}");
                continue;
            }

            inputByOutput[outPath] = file.Path;
            jobs.Add(new CookJob
            {
                Kind = file.Kind,
                InputPath = file.Path,
                OutputDir = outDir,
                OutputPath = outPath
            });
        }
    }

    static string RelativeOutputDir(string assetsRoot, string filePath)
    {
        var parent = Path.GetDirectoryName(filePath) ?? assetsRoot;
        var relative = Path.GetRelativePath(assetsRoot, parent);
        if (string.IsNullOrEmpty(relative) || relative == ".")
            return "";
        return relative;
    }
	
	static IEnumerable<string> EnumerateSources(string root)
    {
        foreach (var file in Directory.EnumerateFiles(root, "*.*", SearchOption.AllDirectories))
        {
            var ext = Path.GetExtension(file);
            if (SourceExtensions.Any(e => ext.Equals(e, StringComparison.OrdinalIgnoreCase)))
                yield return file;
        }
    }

    static readonly string[] SourceExtensions = [".tif", ".tiff", ".png"];

    static IEnumerable<string> EnumerateTiffs(string root)
    {
        foreach (var file in Directory.EnumerateFiles(root, "*.*", SearchOption.AllDirectories))
        {
            var ext = Path.GetExtension(file);
            if (TiffExtensions.Any(e => ext.Equals(e, StringComparison.OrdinalIgnoreCase)))
                yield return file;
        }
    }

    static readonly string[] TiffExtensions = [".tif", ".tiff"];

    sealed class DirIndexComparer : IEqualityComparer<(string Dir, string Index)>
    {
        public bool Equals((string Dir, string Index) x, (string Dir, string Index) y) =>
            string.Equals(x.Dir, y.Dir, StringComparison.OrdinalIgnoreCase) &&
            string.Equals(x.Index, y.Index, StringComparison.Ordinal);

        public int GetHashCode((string Dir, string Index) obj) =>
            HashCode.Combine(StringComparer.OrdinalIgnoreCase.GetHashCode(obj.Dir), obj.Index);
    }
}

sealed record CookAllFile(string Path, MapKind Kind);

sealed class CookJob
{
    public required MapKind Kind { get; init; }
    public required string InputPath { get; init; }
    public required string OutputDir { get; init; }
    public required string OutputPath { get; init; }
}

sealed class CookStats
{
    public int Cooked;
    public int Skipped;
    public int Failed;
}

static class Cooker
{
    public static CookStats Run(string texconv, Options options, List<CookJob> jobs)
    {
        var stats = new CookStats();
        var gate = new object();

        var parallelOptions = new ParallelOptions { MaxDegreeOfParallelism = options.Parallel };
        Parallel.ForEach(jobs, parallelOptions, job =>
        {
            var args = BuildArgs(job, options);
            var commandLine = FormatCommandLine(texconv, args);

            if (!options.Force && File.Exists(job.OutputPath) &&
                File.GetLastWriteTimeUtc(job.OutputPath) >= File.GetLastWriteTimeUtc(job.InputPath))
            {
                lock (gate)
                {
                    stats.Skipped++;
                    Console.WriteLine($"skip  {job.Kind,-6}  {job.OutputPath}  (up to date)");
                }
                return;
            }

            if (options.DryRun)
            {
                lock (gate)
                {
                    stats.Cooked++;
                    Console.WriteLine($"cook  {job.Kind,-6}  {commandLine}");
                }
                return;
            }

            Directory.CreateDirectory(job.OutputDir);

            var result = Invoke(texconv, args, job.OutputDir);
            lock (gate)
            {
                if (result.ExitCode == 0 && File.Exists(job.OutputPath))
                {
                    stats.Cooked++;
                    Console.WriteLine($"cook  {job.Kind,-6}  {job.OutputPath}");
                }
                else
                {
                    stats.Failed++;
                    Console.Error.WriteLine($"FAIL  {job.Kind,-6}  {job.InputPath}");
                    Console.Error.WriteLine($"      command: {commandLine}");
                    Console.Error.WriteLine($"      exit: {result.ExitCode}");
                    if (!string.IsNullOrWhiteSpace(result.StdOut))
                        Console.Error.WriteLine(Indent("stdout", result.StdOut));
                    if (!string.IsNullOrWhiteSpace(result.StdErr))
                        Console.Error.WriteLine(Indent("stderr", result.StdErr));
                    if (result.ExitCode == 0 && !File.Exists(job.OutputPath))
                        Console.Error.WriteLine($"      texconv exited 0 but did not write {job.OutputPath}");
                }
            }
        });

        return stats;
    }

    public static List<string> BuildArgs(CookJob job, Options options)
    {
        var args = new List<string>
        {
            "-nologo",
            "-y",
            "-f", job.Kind switch
            {
                MapKind.Colour => options.ColourFormat,
                MapKind.Normal => options.NormalFormat,
                _ => options.DataFormat
            },
            "-m", "0",
        };

        // Data maps (e.g. _SRMF) are linear: no -srgb of any kind, and no -sepalpha.
        if (job.Kind == MapKind.Colour)
        {
            args.Add("-srgb");
            if (options.SepAlpha)
                args.Add("-sepalpha");
        }
        else if (job.Kind == MapKind.Normal && options.InvertY)
        {
            args.Add("-inverty");
        }

        AddEncoderArgs(args, options);

        args.Add("-o");
        args.Add(job.OutputDir);
        args.Add(job.InputPath);
        return args;
    }

    // The -nogpu, -gpu and -bc texconv arguments
    public static void AddEncoderArgs(List<string> args, Options options)
    {
        if (options.NoGpu)
            args.Add("-nogpu");
        else if (options.GpuIndex is int gpu)
        {
            args.Add("-gpu");
            args.Add(gpu.ToString());
        }

        if (!string.IsNullOrWhiteSpace(options.BcFlags))
        {
            args.Add("-bc");
            args.Add(options.BcFlags);
        }
    }

    public static (int ExitCode, string StdOut, string StdErr) Invoke(string texconv, List<string> args, string workingDir)
    {
        var start = new ProcessStartInfo
        {
            FileName = texconv,
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            CreateNoWindow = true,
            WorkingDirectory = workingDir
        };
        foreach (var arg in args)
            start.ArgumentList.Add(arg);

        using var process = Process.Start(start);
        if (process is null)
            return (1, "", $"Failed to start {texconv}");

        var stdout = process.StandardOutput.ReadToEnd();
        var stderr = process.StandardError.ReadToEnd();
        process.WaitForExit();
        return (process.ExitCode, stdout, stderr);
    }

    public static string FormatCommandLine(string texconv, List<string> args)
    {
        static string Q(string s) =>
            s.IndexOfAny([' ', '\t', '"']) >= 0 ? "\"" + s.Replace("\"", "\\\"") + "\"" : s;

        return Q(texconv) + " " + string.Join(' ', args.Select(Q));
    }

    public static string Indent(string label, string text)
    {
        var lines = text.Replace("\r\n", "\n").TrimEnd().Split('\n');
        return string.Join('\n', lines.Select((l, i) => i == 0 ? $"      {label}: {l}" : $"      {l}"));
    }
}
