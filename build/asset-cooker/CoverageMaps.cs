using System.Buffers.Binary;

namespace AssetCooker;

// A tinted coverage map is a colour map made from the alpha channel of an image, for alpha tested cards such as the hair cards of a doll.
// Unreal exports the coverage of the cards in the alpha of an atlas whose RGB is something else (a tangent, for hair), and the doll pixel shader wants a colour map
// with the coverage in alpha, as it discards the pixels whose alpha is under 0.5. So the colour is a flat tint, and the alpha is the coverage remapped so that a raw
// coverage of ClipAtRaw / 255 lands on 0.5, with everything over twice that opaque. The MetaHuman hair colour comes from material parameters, not from a texture, hence the flat tint.
// The result goes through texconv as for any colour map (BC7_UNORM_SRGB, full mip chain) with -keepcoverage 0.5, so the mips keep the share of pixels that survive the clip.
sealed record CoverageMapSpec(string SourceStem, string OutputPath);

static class CoverageMaps
{
    // To add another tinted coverage map, add a line here. Paths are relative to the assets root (SourceStem has no extension) and to the output root (OutputPath).
    // The source is the first of SourceStem + .png .tif .tiff .tga .dds under the assets root, else SourceStem + .dds under the output root,
    // which is where the cook-all folder step puts the cooked source image, so one run can cook the image and then make the coverage map from it.
    public static readonly CoverageMapSpec[] Specs =
    [
        new("textures/dolls/MarySue/V1/Hair/hair.messy.card.atlas.tangent", "textures/dolls/MarySue/V1/Hair.dds")
    ];

    public static readonly string[] SourceExtensions = [".png", ".tif", ".tiff", ".tga", ".dds"];

    // The defaults of --hair-tint (8 bit sRGB) and --hair-clip-at (raw coverage, 0 to 255, that is mapped to 0.5)
    public const int DefaultTintRed = 92;
    public const int DefaultTintGreen = 60;
    public const int DefaultTintBlue = 38;
    public const int DefaultClipAtRaw = 32;

    // The alpha clip threshold of the doll pixel shader, DOLL_ALPHA_CLIP_THRESHOLD in doll.g.api.hlsl, and the value for texconv -keepcoverage
    const float ClipThreshold = 0.5f;

    public static CookStats Run(string texconv, Options options)
    {
        var stats = new CookStats();

        foreach (var spec in Specs)
        {
            var outputPath = Path.Combine(options.OutputRoot, ToSysPath(spec.OutputPath));
            var source = FindSource(options, spec);

            if (source is null)
            {
                Console.Error.WriteLine($"Warning: no source image for {outputPath}. Looked for {spec.SourceStem} with the extensions {string.Join(" ", SourceExtensions)} under {options.AssetsRoot} and {options.OutputRoot}");
                stats.Skipped++;
                continue;
            }

            if (!options.Force && File.Exists(outputPath) && File.GetLastWriteTimeUtc(outputPath) >= File.GetLastWriteTimeUtc(source))
            {
                stats.Skipped++;
                Console.WriteLine($"skip  Cover   {outputPath}  (up to date)");
                continue;
            }

            if (options.DryRun)
            {
                stats.Cooked++;
                Console.WriteLine($"cook  Cover   {outputPath}  from the alpha of {source}, tint {options.HairTintRed},{options.HairTintGreen},{options.HairTintBlue}, clip at {options.HairClipAtRaw}");
                continue;
            }

            try
            {
                Cook(texconv, options, source, outputPath, stats);
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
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

    static void Cook(string texconv, Options options, string source, string outputPath, CookStats stats)
    {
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

            // Step 2: flat tint in RGB, remapped coverage in alpha, written as an uncompressed DDS named after the output so that texconv names its result the same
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
    const int DxgiB8G8R8A8Unorm = 87;

    // Reads the first mip of an uncompressed 8 bit per channel DDS, as the bytes of the file. The alpha is the fourth byte of a texel whether the colour is RGBA or BGRA, and the RGB is not used here
    static (int Width, int Height, byte[] Texels) ReadRgba8Dds(string path)
    {
        var file = File.ReadAllBytes(path);
        if (file.Length < 4 + DdsHeaderSize || BinaryPrimitives.ReadInt32LittleEndian(file) != DdsMagic || BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(4)) != DdsHeaderSize)
            throw new InvalidDataException($"{path} is not a DDS file");

        int height = BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(12));
        int width = BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(16));
        uint pixelFlags = BinaryPrimitives.ReadUInt32LittleEndian(file.AsSpan(80));
        int fourCc = BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(84));
        uint bitCount = BinaryPrimitives.ReadUInt32LittleEndian(file.AsSpan(88));
        uint alphaMask = BinaryPrimitives.ReadUInt32LittleEndian(file.AsSpan(104));
        int dataOffset = 4 + DdsHeaderSize;

        if (fourCc == DdsFourCcDx10)
        {
            int dxgi = BinaryPrimitives.ReadInt32LittleEndian(file.AsSpan(dataOffset));
            if (dxgi != DxgiR8G8B8A8Unorm && dxgi != DxgiB8G8R8A8Unorm)
                throw new InvalidDataException($"{path} has DXGI format {dxgi}, expecting {DxgiR8G8B8A8Unorm} (R8G8B8A8_UNORM)");
            dataOffset += 20;
        }
        else if (bitCount != 32 || alphaMask != DdsPixelFormatAlphaMask || (pixelFlags & 0x1) == 0)
        {
            throw new InvalidDataException($"{path} is not a 32 bit DDS with an alpha channel in its top byte");
        }

        if (width <= 0 || height <= 0 || (long)width * height * 4 > file.Length - dataOffset)
            throw new InvalidDataException($"{path} is too short for {width} x {height} texels");

        var texels = new byte[width * height * 4];
        Array.Copy(file, dataOffset, texels, 0, texels.Length);
        return (width, height, texels);
    }

    // Writes one mip of R8G8B8A8_UNORM with a DX10 header
    static void WriteRgba8Dds(string path, int width, int height, byte[] texels)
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
