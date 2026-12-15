using System.Buffers.Binary;

namespace AssetCooker;

// A tinted coverage map is a colour map made from the alpha channel of an image, for alpha tested cards such as the hair cards of a doll.
// Unreal exports the coverage of the cards in the alpha of an atlas whose RGB is something else (a tangent, for hair), and the doll pixel shader wants a colour map
// with the coverage in alpha, as it discards the pixels whose alpha is under 0.5. So the colour is a flat tint, and the alpha is the coverage remapped so that a raw
// coverage of ClipAtRaw / 255 lands on 0.5, with everything over twice that opaque. The MetaHuman hair colour comes from material parameters, not from a texture, hence the flat tint.
// The result goes through texconv as for any colour map (BC7_UNORM_SRGB, full mip chain) with -keepcoverage 0.5, so the mips keep the share of pixels that survive the clip.
//
// The tint is not flat along the strands: if the doll file is found, the colour runs from darker roots to lighter tips, as MetaHuman hair does, with a little per-strand variation.
//   1. Each card of the doll's hair sub model has a strand position t, 0 at its root (low V) and 1 at its tip (high V), see HairCards.StrandT.
//   2. The cards are drawn into the atlas with t at their vertices, so each atlas texel gets the t of the cards that use it, see HairCards.RasteriseStrandT. Texels outside the cards take
//      the t of their neighbours, so filtering and the mips at the card edges see the card's own colour.
//   3. The linear tint is scaled by RootDarken at t = 0, rising to TipLighten at t = 1 (eased, so the root darkening is short and the length of the hair is near the tint), then each atlas column,
//      which is a strand, as the strands run along V, gets a hashed brightness and warmth of +-Variation. The coverage in alpha is unchanged.
// Without the doll file the tint is flat, as before, and a warning says so.
//
// If the spec has a TangentOutputPath, the RGB of the source, the strand direction of the cards in their tangent space, is also cooked on its own as a linear map (BC7_UNORM, full mip chain)
// for the hair shading of the doll (IDollHouse.SetSectionHairShading). The source is an sRGB colour map as cooked, but its bytes are a direction, (d + 1) / 2, so they are kept as they are,
// with no sRGB to linear conversion, which would bend the directions. The alpha is made opaque, as the coverage is in the colour map.
sealed record CoverageMapSpec(string SourceStem, string OutputPath, string DollPath, string HairSubModel, string? TangentOutputPath = null);

static class CoverageMaps
{
    // To add another tinted coverage map, add a line here. Paths are relative to the assets root (SourceStem has no extension) and to the output root (OutputPath).
    // The source is the first of SourceStem + .png .tif .tiff .tga .dds under the assets root, else SourceStem + .dds under the output root,
    // which is where the cook-all folder step puts the cooked source image, so one run can cook the image and then make the coverage map from it.
    public static readonly CoverageMapSpec[] Specs =
    [
        new("textures/dolls/MarySue/V1/Hair/hair.messy.card.atlas.tangent", "textures/dolls/MarySue/V1/Hair.dds", "content/models/MarySue.doll.s", "Hair", "textures/dolls/MarySue/V1/HairTangent.dds")
    ];

    public static readonly string[] SourceExtensions = [".png", ".tif", ".tiff", ".tga", ".dds"];

    // The defaults of --hair-tint (8 bit sRGB) and --hair-clip-at (raw coverage, 0 to 255, that is mapped to 0.5)
    public const int DefaultTintRed = 92;
    public const int DefaultTintGreen = 60;
    public const int DefaultTintBlue = 38;
    public const int DefaultClipAtRaw = 32;

    // The defaults of --hair-root-darken, --hair-tip-lighten and --hair-variation: the linear tint is multiplied by RootDarken at the roots and TipLighten at the tips,
    // and each strand's brightness and warmth vary by up to +-Variation
    public const float DefaultRootDarken = 0.5f;
    public const float DefaultTipLighten = 1.25f;
    public const float DefaultVariation = 0.2f;

    // The alpha clip threshold of the doll pixel shader, DOLL_ALPHA_CLIP_THRESHOLD in doll.g.api.hlsl, and the value for texconv -keepcoverage
    const float ClipThreshold = 0.5f;

    public static CookStats Run(string texconv, Options options)
    {
        var stats = new CookStats();

        foreach (var spec in Specs)
        {
            var outputPath = Path.Combine(options.OutputRoot, ToSysPath(spec.OutputPath));
            var tangentPath = spec.TangentOutputPath is null ? null : Path.Combine(options.OutputRoot, ToSysPath(spec.TangentOutputPath));
            var source = FindSource(options, spec);

            if (source is null)
            {
                Console.Error.WriteLine($"Warning: no source image for {outputPath}. Looked for {spec.SourceStem} with the extensions {string.Join(" ", SourceExtensions)} under {options.AssetsRoot} and {options.OutputRoot}");
                stats.Skipped++;
                continue;
            }

            var doll = ScalpCaps.FindDoll(options.HairDoll, spec.DollPath);
            if (doll is null)
            {
                var looked = string.IsNullOrWhiteSpace(options.HairDoll) ? $"{spec.DollPath} above {Environment.CurrentDirectory} and {AppContext.BaseDirectory}. Use --hair-doll <file>" : Path.GetFullPath(options.HairDoll);
                Console.Error.WriteLine($"Warning: no doll file for the root to tip colour of {outputPath}, so its tint is flat. Looked for {looked}");
            }

            if (!options.Force && File.Exists(outputPath) && (tangentPath is null || File.Exists(tangentPath)))
            {
                var made = File.GetLastWriteTimeUtc(outputPath);
                if (tangentPath is not null && File.GetLastWriteTimeUtc(tangentPath) < made)
                    made = File.GetLastWriteTimeUtc(tangentPath);

                if (made >= File.GetLastWriteTimeUtc(source) && (doll is null || made >= File.GetLastWriteTimeUtc(doll)))
                {
                    stats.Skipped++;
                    Console.WriteLine($"skip  Cover   {outputPath}  (up to date)");
                    continue;
                }
            }

            if (options.DryRun)
            {
                stats.Cooked++;
                Console.WriteLine($"cook  Cover   {outputPath}  from the alpha of {source}, tint {options.HairTintRed},{options.HairTintGreen},{options.HairTintBlue}, clip at {options.HairClipAtRaw}{(doll is null ? ", flat" : $", root to tip from the {spec.HairSubModel} of {doll}")}");
                if (tangentPath is not null)
                {
                    stats.Cooked++;
                    Console.WriteLine($"cook  Tangent {tangentPath}  from the RGB of {source}, linear");
                }
                continue;
            }

            try
            {
                Cook(texconv, options, spec, doll, source, outputPath, stats);
                if (tangentPath is not null)
                    CookTangent(texconv, options, source, tangentPath, stats);
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or FormatException)
            {
                stats.Failed++;
                Console.Error.WriteLine($"FAIL  Cover   {source}");
                Console.Error.WriteLine($"      {ex.Message}");
            }
        }

        return stats;
    }

    static string ToSysPath(string path) => path.Replace('/', Path.DirectorySeparatorChar);

    static string? FindSource(Options options, CoverageMapSpec spec)
    {
        var stem = ToSysPath(spec.SourceStem);

        if (!string.IsNullOrWhiteSpace(options.HairSource))
        {
            var given = Path.GetFullPath(options.HairSource);
            return File.Exists(given) ? given : null;
        }

        foreach (var ext in SourceExtensions)
        {
            var candidate = Path.Combine(options.AssetsRoot, stem + ext);
            if (File.Exists(candidate))
                return candidate;
        }

        var cooked = Path.Combine(options.OutputRoot, stem + ".dds");
        return File.Exists(cooked) ? cooked : null;
    }

    static void Cook(string texconv, Options options, CoverageMapSpec spec, string? doll, string source, string outputPath, CookStats stats)
    {
        // The doll is read first, as it needs no texconv, and a doll without the hair sub model fails before any work is done
        DollMesh? hair = null;
        if (doll is not null)
        {
            var meshes = DollFile.ReadLod0(doll, [spec.HairSubModel]);
            if (!meshes.TryGetValue(spec.HairSubModel, out hair) || hair.Sections.Count == 0)
                throw new InvalidDataException($"{doll} has no LOD 0 triangles in a sub model named {spec.HairSubModel}");
        }

        var work = Path.Combine(Path.GetTempPath(), "AssetCooker-" + Guid.NewGuid().ToString("N"));
        var decoded = Path.Combine(work, "decoded");
        var tinted = Path.Combine(work, "tinted");
        Directory.CreateDirectory(decoded);
        Directory.CreateDirectory(tinted);

        try
        {
            // Step 1: texconv turns the source, of any format that it reads (BC7 DDS, PNG, TIFF, TGA), into an uncompressed 8 bit RGBA DDS that is easy to read here
            var decodeArgs = new List<string> { "-nologo", "-y", "-f", "R8G8B8A8_UNORM", "-ft", "dds", "-o", decoded, source };
            var decodeResult = Cooker.Invoke(texconv, decodeArgs, decoded);
            var decodedPath = Path.Combine(decoded, Path.GetFileNameWithoutExtension(source) + ".dds");

            if (decodeResult.ExitCode != 0 || !File.Exists(decodedPath))
            {
                ReportFailure(source, Cooker.FormatCommandLine(texconv, decodeArgs), decodeResult);
                stats.Failed++;
                return;
            }

            // Step 2: the tint in RGB, flat or from root to tip, and the remapped coverage in alpha, written as an uncompressed DDS named after the output so that texconv names its result the same
            var (width, height, rgba) = ReadRgba8Dds(decodedPath);
            var scale = 0.5f * 255.0f / options.HairClipAtRaw;
            for (int i = 0; i < width * height; i++)
            {
                var raw = rgba[i * 4 + 3];
                rgba[i * 4 + 0] = (byte)options.HairTintRed;
                rgba[i * 4 + 1] = (byte)options.HairTintGreen;
                rgba[i * 4 + 2] = (byte)options.HairTintBlue;
                rgba[i * 4 + 3] = (byte)Math.Clamp(MathF.Round(raw * scale), 0.0f, 255.0f);
            }

            if (hair is not null)
            {
                var strandT = HairCards.StrandT(hair, out int cards);
                var atlasT = HairCards.RasteriseStrandT(hair, strandT, width, height, out var covered);
                int coveredTexels = covered.Count(c => c);
                HairCards.FillUncovered(atlasT, covered, width, height, Math.Max(width, height), 0.5f);
                PaintRootToTip(rgba, atlasT, width, height, options);
                Console.WriteLine($"      Cover   {cards} hair cards cover {100.0 * coveredTexels / (width * height):0.0}% of the atlas. Root x{options.HairRootDarken:0.###}, tip x{options.HairTipLighten:0.###}, variation {options.HairVariation:0.###}");
            }

            var tintedPath = Path.Combine(tinted, Path.GetFileNameWithoutExtension(outputPath) + ".dds");
            WriteRgba8Dds(tintedPath, width, height, rgba);

            // Step 3: compress as for a colour map, keeping the coverage of the alpha test in the mips
            var outputDir = Path.GetDirectoryName(outputPath) ?? options.OutputRoot;
            Directory.CreateDirectory(outputDir);

            var args = new List<string> { "-nologo", "-y", "-f", options.ColourFormat, "-m", "0", "-srgb", "-keepcoverage", ClipThreshold.ToString("0.0", System.Globalization.CultureInfo.InvariantCulture) };
            Cooker.AddEncoderArgs(args, options);
            args.Add("-o");
            args.Add(outputDir);
            args.Add(tintedPath);

            var result = Cooker.Invoke(texconv, args, outputDir);
            if (result.ExitCode == 0 && File.Exists(outputPath))
            {
                stats.Cooked++;
                Console.WriteLine($"cook  Cover   {outputPath}");
            }
            else
            {
                ReportFailure(source, Cooker.FormatCommandLine(texconv, args), result);
                stats.Failed++;
            }
        }
        finally
        {
            try
            {
                Directory.Delete(work, true);
            }
            catch (IOException)
            {
                // A temporary folder that cannot be deleted is not worth failing the cook for
            }
        }
    }

    // Cooks the RGB of the source as a linear strand direction map, keeping its bytes, see CoverageMapSpec
    static void CookTangent(string texconv, Options options, string source, string outputPath, CookStats stats)
    {
        var work = Path.Combine(Path.GetTempPath(), "AssetCooker-" + Guid.NewGuid().ToString("N"));
        var decoded = Path.Combine(work, "decoded");
        var raw = Path.Combine(work, "raw");
        Directory.CreateDirectory(decoded);
        Directory.CreateDirectory(raw);

        try
        {
            // Step 1: decode to 8 bit RGBA. With -srgb and an sRGB output format, texconv reads the source as sRGB and writes sRGB, so it converts nothing and the bytes are the source's
            var decodeArgs = new List<string> { "-nologo", "-y", "-f", "R8G8B8A8_UNORM_SRGB", "-srgb", "-ft", "dds", "-o", decoded, source };
            var decodeResult = Cooker.Invoke(texconv, decodeArgs, decoded);
            var decodedPath = Path.Combine(decoded, Path.GetFileNameWithoutExtension(source) + ".dds");

            if (decodeResult.ExitCode != 0 || !File.Exists(decodedPath))
            {
                ReportFailure(source, Cooker.FormatCommandLine(texconv, decodeArgs), decodeResult);
                stats.Failed++;
                return;
            }

            // Step 2: the same bytes, opaque, written as R8G8B8A8_UNORM, so texconv takes them as linear
            var (width, height, rgba) = ReadRgba8DdsInRgbaOrder(decodedPath);
            for (int i = 3; i < rgba.Length; i += 4)
                rgba[i] = 255;

            var rawPath = Path.Combine(raw, Path.GetFileNameWithoutExtension(outputPath) + ".dds");
            WriteRgba8Dds(rawPath, width, height, rgba);

            // Step 3: compress as linear data, with no -srgb
            var outputDir = Path.GetDirectoryName(outputPath) ?? options.OutputRoot;
            Directory.CreateDirectory(outputDir);

            var args = new List<string> { "-nologo", "-y", "-f", "BC7_UNORM", "-m", "0" };
            Cooker.AddEncoderArgs(args, options);
            args.Add("-o");
            args.Add(outputDir);
            args.Add(rawPath);

            var result = Cooker.Invoke(texconv, args, outputDir);
            if (result.ExitCode == 0 && File.Exists(outputPath))
            {
                stats.Cooked++;
                Console.WriteLine($"cook  Tangent {outputPath}");
            }
            else
            {
                ReportFailure(source, Cooker.FormatCommandLine(texconv, args), result);
                stats.Failed++;
            }
        }
        finally
        {
            try
            {
                Directory.Delete(work, true);
            }
            catch (IOException)
            {
                // A temporary folder that cannot be deleted is not worth failing the cook for
            }
        }
    }

    // Scales the linear tint along each strand, from RootDarken at t = 0 to TipLighten at t = 1, and varies the brightness and the warmth of each atlas column (a strand) by up to +-Variation.
    // The texels' RGB are the 8 bit sRGB tint on entry and the result on exit. The alpha is not touched
    static void PaintRootToTip(byte[] rgba, float[] atlasT, int width, int height, Options options)
    {
        float tintR = ToLinear(options.HairTintRed), tintG = ToLinear(options.HairTintGreen), tintB = ToLinear(options.HairTintBlue);
        float variation = options.HairVariation;

        // Strands are a texel or two wide in a 512 atlas and clumps a few tens of texels, so the noise is the sum of a fine and a coarse octave across U, at 512 texel scale
        float texelScale = 512.0f / width;
        var brightness = new float[width];
        var warmth = new float[width];
        for (int x = 0; x < width; x++)
        {
            float u = x * texelScale;
            brightness[x] = 0.65f * ValueNoise(u / 2.0f, 1u) + 0.35f * ValueNoise(u / 16.0f, 2u);
            warmth[x] = 0.5f * ValueNoise(u / 3.0f, 3u) + 0.5f * ValueNoise(u / 24.0f, 4u);
        }

        Parallel.For(0, height, y =>
        {
            for (int x = 0; x < width; x++)
            {
                int i = y * width + x;
                float t = Math.Clamp(atlasT[i], 0.0f, 1.0f);
                float along = 1.0f - (1.0f - t) * (1.0f - t); // eased: darkest at the root, near the plain tint by mid length
                float k = (options.HairRootDarken + (options.HairTipLighten - options.HairRootDarken) * along) * (1.0f + variation * brightness[x]);
                float w = 0.5f * variation * warmth[x];
                int o = 4 * i;
                rgba[o + 0] = ToSrgb(tintR * k * (1.0f + w));
                rgba[o + 1] = ToSrgb(tintG * k);
                rgba[o + 2] = ToSrgb(tintB * k * (1.0f - w));
            }
        });
    }

    internal static float ToLinear(int srgb8)
    {
        float s = srgb8 / 255.0f;
        return s <= 0.04045f ? s / 12.92f : MathF.Pow((s + 0.055f) / 1.055f, 2.4f);
    }

    internal static byte ToSrgb(float linear)
    {
        linear = Math.Clamp(linear, 0.0f, 1.0f);
        float s = linear <= 0.0031308f ? linear * 12.92f : 1.055f * MathF.Pow(linear, 1.0f / 2.4f) - 0.055f;
        return (byte)Math.Clamp(MathF.Round(s * 255.0f), 0.0f, 255.0f);
    }

    // Smooth 1D value noise, -1 to 1, from an integer hash of the lattice points, so a given seed gives the same map on every machine
    static float ValueNoise(float x, uint seed)
    {
        float cell = MathF.Floor(x);
        float f = x - cell;
        float s = f * f * (3.0f - 2.0f * f);
        float a = Hash((int)cell, seed), b = Hash((int)cell + 1, seed);
        return a + (b - a) * s;
    }

    // An integer hash (lowbias32) of the lattice point and seed, mapped to -1 to 1
    static float Hash(int x, uint seed)
    {
        uint h = unchecked((uint)x * 0x9E3779B9u) ^ (seed * 0x85EBCA6Bu);
        h ^= h >> 16;
        h = unchecked(h * 0x7FEB352Du);
        h ^= h >> 15;
        h = unchecked(h * 0x846CA68Bu);
        h ^= h >> 16;
        return (h & 0xFFFFFF) / (float)0x7FFFFF - 1.0f;
    }

    static void ReportFailure(string source, string commandLine, (int ExitCode, string StdOut, string StdErr) result)
    {
        Console.Error.WriteLine($"FAIL  Cover   {source}");
        Console.Error.WriteLine($"      command: {commandLine}");
        Console.Error.WriteLine($"      exit: {result.ExitCode}");
        if (!string.IsNullOrWhiteSpace(result.StdOut))
            Console.Error.WriteLine(Cooker.Indent("stdout", result.StdOut));
        if (!string.IsNullOrWhiteSpace(result.StdErr))
            Console.Error.WriteLine(Cooker.Indent("stderr", result.StdErr));
    }

    const int DdsMagic = 0x20534444; // "DDS "
    const int DdsHeaderSize = 124;
    const int DdsFourCcDx10 = 0x30315844; // "DX10"
    const uint DdsPixelFormatAlphaMask = 0xFF000000;
    const int DxgiR8G8B8A8Unorm = 28;
    const int DxgiR8G8B8A8UnormSrgb = 29;
    const int DxgiB8G8R8A8Unorm = 87;
    const int DxgiB8G8R8A8UnormSrgb = 91;

    // Reads the first mip of an uncompressed 8 bit per channel DDS, as the bytes of the file. The alpha is the fourth byte of a texel whether the colour is RGBA or BGRA, and the RGB is not used here
    internal static (int Width, int Height, byte[] Texels) ReadRgba8Dds(string path) => ReadRgba8Dds(path, out _);

    // Reads the first mip of an uncompressed 8 bit per channel DDS with the texels in R G B A order, swapping red and blue if the file is BGRA. Used where the colour matters, as for the scalp caps
    internal static (int Width, int Height, byte[] Texels) ReadRgba8DdsInRgbaOrder(string path)
    {
        var (width, height, texels) = ReadRgba8Dds(path, out var isBgra);
        if (isBgra)
        {
            for (int i = 0; i < texels.Length; i += 4)
                (texels[i], texels[i + 2]) = (texels[i + 2], texels[i]);
        }

        return (width, height, texels);
    }

    static (int Width, int Height, byte[] Texels) ReadRgba8Dds(string path, out bool isBgra)
    {
        var file = File.ReadAllBytes(path);
        if (file.Length < 4 + DdsHeaderSize || BinaryPrimitives.ReadInt32LittleEndian(file) != DdsMagic || BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(4)) != DdsHeaderSize)
            throw new InvalidDataException($"{path} is not a DDS file");

        int height = BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(12));
        int width = BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(16));
        uint pixelFlags = BinaryPrimitives.ReadUInt32LittleEndian(file.AsSpan(80));
        int fourCc = BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(84));
        uint bitCount = BinaryPrimitives.ReadUInt32LittleEndian(file.AsSpan(88));
        uint redMask = BinaryPrimitives.ReadUInt32LittleEndian(file.AsSpan(92));
        uint alphaMask = BinaryPrimitives.ReadUInt32LittleEndian(file.AsSpan(104));
        int dataOffset = 4 + DdsHeaderSize;

        if (fourCc == DdsFourCcDx10)
        {
            int dxgi = BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(dataOffset));
            if (dxgi != DxgiR8G8B8A8Unorm && dxgi != DxgiR8G8B8A8UnormSrgb && dxgi != DxgiB8G8R8A8Unorm && dxgi != DxgiB8G8R8A8UnormSrgb)
                throw new InvalidDataException($"{path} has DXGI format {dxgi}, expecting {DxgiR8G8B8A8Unorm} (R8G8B8A8_UNORM) or {DxgiR8G8B8A8UnormSrgb} (R8G8B8A8_UNORM_SRGB)");
            isBgra = dxgi == DxgiB8G8R8A8Unorm || dxgi == DxgiB8G8R8A8UnormSrgb;
            dataOffset += 20;
        }
        else if (bitCount != 32 || alphaMask != DdsPixelFormatAlphaMask || (pixelFlags & 0x1) == 0)
        {
            throw new InvalidDataException($"{path} is not a 32 bit DDS with an alpha channel in its top byte");
        }
        else
        {
            // A legacy header gives the channel order by its masks: red in the low byte is RGBA, red in the third byte is BGRA
            isBgra = redMask == 0x00FF0000;
        }

        if (width <= 0 || height <= 0 || (long)width * height * 4 > file.Length - dataOffset)
            throw new InvalidDataException($"{path} is too short for {width} x {height} texels");

        var texels = new byte[width * height * 4];
        Array.Copy(file, dataOffset, texels, 0, texels.Length);
        return (width, height, texels);
    }

    // Writes one mip of R8G8B8A8_UNORM with a DX10 header. For a colour map, texconv is then given -srgb, so it reads the bytes as sRGB
    internal static void WriteRgba8Dds(string path, int width, int height, byte[] texels)
    {
        var file = new byte[4 + DdsHeaderSize + 20 + texels.Length];
        var span = file.AsSpan();
        BinaryPrimitives.WriteInt32LittleEndian(span, DdsMagic);
        BinaryPrimitives.WriteInt32LittleEndian(span[4..], DdsHeaderSize);
        BinaryPrimitives.WriteUInt32LittleEndian(span[8..], 0x1 | 0x2 | 0x4 | 0x8 | 0x1000); // caps, height, width, pitch, pixel format
        BinaryPrimitives.WriteInt32LittleEndian(span[12..], height);
        BinaryPrimitives.WriteInt32LittleEndian(span[16..], width);
        BinaryPrimitives.WriteInt32LittleEndian(span[20..], width * 4); // pitch in bytes
        BinaryPrimitives.WriteInt32LittleEndian(span[28..], 1); // mip count
        BinaryPrimitives.WriteInt32LittleEndian(span[76..], 32); // pixel format size
        BinaryPrimitives.WriteUInt32LittleEndian(span[80..], 0x4); // DDPF_FOURCC
        BinaryPrimitives.WriteInt32LittleEndian(span[84..], DdsFourCcDx10);
        BinaryPrimitives.WriteInt32LittleEndian(span[108..], 0x1000); // DDSCAPS_TEXTURE
        BinaryPrimitives.WriteInt32LittleEndian(span[128..], DxgiR8G8B8A8Unorm);
        BinaryPrimitives.WriteInt32LittleEndian(span[132..], 3); // D3D10_RESOURCE_DIMENSION_TEXTURE2D
        BinaryPrimitives.WriteInt32LittleEndian(span[140..], 1); // array size
        BinaryPrimitives.WriteInt32LittleEndian(span[144..], 1); // alpha mode: straight
        Array.Copy(texels, 0, file, 4 + DdsHeaderSize + 20, texels.Length);
        File.WriteAllBytes(path, file);
    }
}
