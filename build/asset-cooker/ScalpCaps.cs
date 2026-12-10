using System.Globalization;
using System.Numerics;

namespace AssetCooker;

// A scalp cap is a copy of a doll's head colour map with a hair coloured cap painted where the hair grows, as MetaHumans do, so that the scalp seen through the gaps
// between the alpha clipped hair cards reads as hair rather than as pale skin.
//
// The cap is found from the doll file (.doll.s), not painted by hand:
//   1. The hair cards are the connected pieces of the hair sub model. The hair card atlas runs along each strand in V, with the root at the low V end of a card,
//      so a point of a card is t = (v - vMin) / (vMax - vMin) along its strand, 0 at the root and 1 at the tip. In the MarySue export the low V end is the end
//      nearer the head for 94% of the 1158 cards, and every card's low V end is within 2 cm of the head.
//   2. The root end of each card (t up to RootFraction) is sampled every SampleSpacing metres, and each sample is projected onto the closest triangle of the head section.
//      Samples further than MaxDistance from the head are dropped, so loose strands and the fringe that hangs over the forehead do not paint the skin under them.
//   3. Each vertex of the head section gets a weight from its distance to the nearest projected root: 1 within half the Radius, falling smoothly to 0 at the Radius,
//      then smoothed over the mesh, so the hairline is soft and the same width in 3D whatever the UV stretch.
//   4. The weights are rasterised into the head texture's UV space, spread into the gutters around the UV islands so mips and filtering do not show the seams,
//      and blurred by a few texels.
//   5. The head colour is blended, in linear space, towards the hair tint (the --hair-tint of the coverage maps) times Darken, by Strength times the mask. Elsewhere the skin is unchanged.
// The result is written as a new colour map beside the head colour map, compressed as any colour map is (BC7_UNORM_SRGB, full mip chain), and the head colour map is left as it is.
sealed record ScalpCapSpec(string DollPath, string HeadSubModel, int HeadSection, string HairSubModel, string SourceStem, string OutputPath);

static class ScalpCaps
{
    // DollPath is relative to the Rococo repository (the folder with content\models), found by walking up from the working directory and from the tool,
    // or given with --scalp-doll. SourceStem (no extension) is relative to the assets root, else SourceStem + .dds under the output root. OutputPath is relative to the output root.
    // The sections of the MarySue Face are in MetaHuman order, and section 0 is the head, whose colour map is Head.dds, see TextureDoll in content\scripts\mhost\t3d\objects\t3d.objects.assorted.sxy
    public static readonly ScalpCapSpec[] Specs =
    [
        new("content/models/MarySue.doll.s", "Face", 0, "Hair", "textures/dolls/MarySue/V1/Head", "textures/dolls/MarySue/V1/HeadHairCap.dds")
    ];

    // The defaults of the --scalp-* options
    public const float DefaultStrength = 0.9f;      // share of the cap colour at the centre of the cap, 0 to 1
    public const float DefaultDarken = 0.7f;        // the cap colour is the hair tint times this, in linear space, as the scalp under the hair is in shadow
    public const float DefaultRadiusMm = 10.0f;     // distance from a hair root at which the cap fades out; it is full strength within half of this
    public const float DefaultDistanceMm = 12.0f;   // a root sample further than this from the head surface is ignored
    public const float DefaultRootFraction = 0.3f;  // how far along each card, from its root, is sampled, 0 to 1
    public const int DefaultBlurTexels = 4;         // box blur radius, in texels of a 2048 map, applied twice

    const float SampleSpacing = 0.002f; // metres between the samples along the root end of a card
    const int SmoothingPasses = 2;      // passes of neighbour averaging of the vertex weights over the head mesh
    const int GutterTexels = 8;         // how far the mask is spread past the edges of the UV islands

    public static CookStats Run(string texconv, Options options)
    {
        var stats = new CookStats();

        foreach (var spec in Specs)
        {
            var outputPath = Path.Combine(options.OutputRoot, ToSysPath(spec.OutputPath));
            var doll = FindDoll(options, spec);
            if (doll is null)
            {
                var looked = string.IsNullOrWhiteSpace(options.ScalpDoll) ? $"{spec.DollPath} above {Environment.CurrentDirectory} and {AppContext.BaseDirectory}. Use --scalp-doll <file>" : Path.GetFullPath(options.ScalpDoll);
                Console.Error.WriteLine($"Warning: no doll file for {outputPath}. Looked for {looked}");
                stats.Skipped++;
                continue;
            }

            var source = FindSource(options, spec);
            if (source is null)
            {
                Console.Error.WriteLine($"Warning: no head colour map for {outputPath}. Looked for {spec.SourceStem} with the extensions {string.Join(" ", CoverageMaps.SourceExtensions)} under {options.AssetsRoot} and {options.OutputRoot}");
                stats.Skipped++;
                continue;
            }

            if (!options.Force && File.Exists(outputPath))
            {
                var made = File.GetLastWriteTimeUtc(outputPath);
                if (made >= File.GetLastWriteTimeUtc(source) && made >= File.GetLastWriteTimeUtc(doll))
                {
                    stats.Skipped++;
                    Console.WriteLine($"skip  Scalp   {outputPath}  (up to date)");
                    continue;
                }
            }

            if (options.DryRun)
            {
                stats.Cooked++;
                Console.WriteLine($"cook  Scalp   {outputPath}  from {source} and the {spec.HairSubModel} of {doll}");
                continue;
            }

            try
            {
                Cook(texconv, options, spec, doll, source, outputPath, stats);
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or FormatException)
            {
                stats.Failed++;
                Console.Error.WriteLine($"FAIL  Scalp   {source}");
                Console.Error.WriteLine($"      {ex.Message}");
            }
        }

        return stats;
    }

    static string ToSysPath(string path) => path.Replace('/', Path.DirectorySeparatorChar);

    static string? FindDoll(Options options, ScalpCapSpec spec) => FindDoll(options.ScalpDoll, spec.DollPath);

    // The given file if there is one, otherwise dollPath, relative to the Rococo repository, found by walking up from the working directory and from the tool. Null if there is no such file
    internal static string? FindDoll(string? givenPath, string dollPath)
    {
        if (!string.IsNullOrWhiteSpace(givenPath))
        {
            var given = Path.GetFullPath(givenPath);
            return File.Exists(given) ? given : null;
        }

        var relative = ToSysPath(dollPath);
        foreach (var start in new[] { Environment.CurrentDirectory, AppContext.BaseDirectory })
        {
            for (var dir = new DirectoryInfo(start); dir is not null; dir = dir.Parent)
            {
                var candidate = Path.Combine(dir.FullName, relative);
                if (File.Exists(candidate))
                    return candidate;
            }
        }

        return null;
    }

    static string? FindSource(Options options, ScalpCapSpec spec)
    {
        var stem = ToSysPath(spec.SourceStem);
        foreach (var ext in CoverageMaps.SourceExtensions)
        {
            var candidate = Path.Combine(options.AssetsRoot, stem + ext);
            if (File.Exists(candidate))
                return candidate;
        }

        var cooked = Path.Combine(options.OutputRoot, stem + ".dds");
        return File.Exists(cooked) ? cooked : null;
    }

    static void Cook(string texconv, Options options, ScalpCapSpec spec, string doll, string source, string outputPath, CookStats stats)
    {
        // The mask comes first, as it does not need texconv, and a doll without the sub models fails before any work is done
        var meshes = DollFile.ReadLod0(doll, [spec.HeadSubModel, spec.HairSubModel]);
        if (!meshes.TryGetValue(spec.HeadSubModel, out var head) || spec.HeadSection >= head.Sections.Count)
            throw new InvalidDataException($"{doll} has no section {spec.HeadSection} in LOD 0 of a sub model named {spec.HeadSubModel}");
        if (!meshes.TryGetValue(spec.HairSubModel, out var hair) || hair.Sections.Count == 0)
            throw new InvalidDataException($"{doll} has no LOD 0 triangles in a sub model named {spec.HairSubModel}");

        var work = Path.Combine(Path.GetTempPath(), "AssetCooker-" + Guid.NewGuid().ToString("N"));
        var decoded = Path.Combine(work, "decoded");
        var capped = Path.Combine(work, "capped");
        Directory.CreateDirectory(decoded);
        Directory.CreateDirectory(capped);

        try
        {
            // Step 1: texconv decodes the head colour map to 8 bit sRGB RGBA. -srgb and an _SRGB format pass the sRGB bytes through unconverted, whether the source is a PNG or a BC7_UNORM_SRGB DDS
            var decodeArgs = new List<string> { "-nologo", "-y", "-f", "R8G8B8A8_UNORM_SRGB", "-srgb", "-ft", "dds", "-o", decoded, source };
            var decodeResult = Cooker.Invoke(texconv, decodeArgs, decoded);
            var decodedPath = Path.Combine(decoded, Path.GetFileNameWithoutExtension(source) + ".dds");
            if (decodeResult.ExitCode != 0 || !File.Exists(decodedPath))
            {
                ReportFailure(source, Cooker.FormatCommandLine(texconv, decodeArgs), decodeResult);
                stats.Failed++;
                return;
            }

            var (width, height, rgba) = CoverageMaps.ReadRgba8DdsInRgbaOrder(decodedPath);

            // Step 2: the mask, in the head texture's UV space
            var settings = new MaskSettings(options.ScalpRadiusMm * 0.001f, options.ScalpDistanceMm * 0.001f, options.ScalpRootFraction, options.ScalpBlurTexels * Math.Max(width, height) / 2048.0f);
            var mask = BuildMask(head, head.Sections[spec.HeadSection], hair, settings, width, height, out var report);
            Console.WriteLine($"      Scalp   {report}");

            // Step 3: blend towards the darkened hair tint in linear space
            BlendCap(rgba, mask, options);
            var cappedPath = Path.Combine(capped, Path.GetFileNameWithoutExtension(outputPath) + ".dds");
            CoverageMaps.WriteRgba8Dds(cappedPath, width, height, rgba);

            // Step 4: compress as for any colour map
            var outputDir = Path.GetDirectoryName(outputPath) ?? options.OutputRoot;
            Directory.CreateDirectory(outputDir);
            var args = new List<string> { "-nologo", "-y", "-f", options.ColourFormat, "-m", "0", "-srgb" };
            Cooker.AddEncoderArgs(args, options);
            args.Add("-o");
            args.Add(outputDir);
            args.Add(cappedPath);

            var result = Cooker.Invoke(texconv, args, outputDir);
            if (result.ExitCode == 0 && File.Exists(outputPath))
            {
                stats.Cooked++;
                Console.WriteLine($"cook  Scalp   {outputPath}");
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
        Console.Error.WriteLine($"FAIL  Scalp   {source}");
        Console.Error.WriteLine($"      command: {commandLine}");
        Console.Error.WriteLine($"      exit: {result.ExitCode}");
        if (!string.IsNullOrWhiteSpace(result.StdOut))
            Console.Error.WriteLine(Cooker.Indent("stdout", result.StdOut));
        if (!string.IsNullOrWhiteSpace(result.StdErr))
            Console.Error.WriteLine(Cooker.Indent("stderr", result.StdErr));
    }

    readonly record struct MaskSettings(float Radius, float MaxDistance, float RootFraction, float BlurTexels);

    // Returns the cap weight, 0 to 1, of each texel of a width x height map, row by row from the top, as UV (0,0) is the top left texel
    static float[] BuildMask(DollMesh head, int[] headTriangles, DollMesh hair, MaskSettings settings, int width, int height, out string report)
    {
        var roots = ProjectHairRoots(head, headTriangles, hair, settings, out int cards, out int samples);
        var weights = WeighHeadVertices(head, headTriangles, roots, settings.Radius, out int cappedVertices);
        var mask = Rasterise(head, headTriangles, weights, width, height, out var covered);
        SpreadIntoGutters(mask, covered, width, height);
        int blur = (int)MathF.Round(settings.BlurTexels);
        if (blur > 0)
        {
            BoxBlur(mask, width, height, blur);
            BoxBlur(mask, width, height, blur);
        }

        int painted = 0;
        foreach (var m in mask)
            if (m > 0.01f) painted++;

        report = $"{cards} hair cards, {samples} root samples, {roots.Count} on the head, {cappedVertices} of {CountUsed(headTriangles)} head vertices capped, {100.0 * painted / mask.Length:0.0}% of texels painted";
        return mask;
    }

    static int CountUsed(int[] triangles) => triangles.Distinct().Count();

    // Samples the root end of every hair card and projects each sample onto the closest head triangle, keeping those within MaxDistance of the head
    static List<Vector3> ProjectHairRoots(DollMesh head, int[] headTriangles, DollMesh hair, MaskSettings settings, out int cardCount, out int sampleCount)
    {
        var hairTriangles = HairCards.AllTriangles(hair);

        // The cards are the connected pieces of the hair mesh, and t runs from 0 at the root to 1 at the tip of each, see HairCards.StrandT
        var strandT = HairCards.StrandT(hair, out cardCount);

        var grid = new TriangleGrid(head.Positions, headTriangles, settings.MaxDistance);
        int triangleCount = hairTriangles.Length / 3;
        var perTriangle = new List<Vector3>?[triangleCount];
        var perTriangleSamples = new int[triangleCount];

        Parallel.For(0, triangleCount, t =>
        {
            int ia = hairTriangles[3 * t], ib = hairTriangles[3 * t + 1], ic = hairTriangles[3 * t + 2];
            float ta = strandT[ia], tb = strandT[ib], tc = strandT[ic];
            if (MathF.Min(ta, MathF.Min(tb, tc)) > settings.RootFraction) return;

            Vector3 a = hair.Positions[ia], b = hair.Positions[ib], c = hair.Positions[ic];
            float longest = MathF.Max(Vector3.Distance(a, b), MathF.Max(Vector3.Distance(b, c), Vector3.Distance(c, a)));
            int n = Math.Clamp((int)MathF.Ceiling(longest / SampleSpacing), 1, 64);

            List<Vector3>? found = null;
            int samples = 0;
            for (int i = 0; i <= n; i++)
            {
                for (int j = 0; i + j <= n; j++)
                {
                    float wa = (float)i / n, wb = (float)j / n, wc = 1.0f - wa - wb;
                    float strand = wa * ta + wb * tb + wc * tc;
                    if (strand > settings.RootFraction) continue;

                    samples++;
                    var p = wa * a + wb * b + wc * c;
                    if (grid.TryClosestPoint(p, settings.MaxDistance, out var onHead))
                        (found ??= []).Add(onHead);
                }
            }

            perTriangle[t] = found;
            perTriangleSamples[t] = samples;
        });

        sampleCount = perTriangleSamples.Sum();
        var roots = new List<Vector3>();
        foreach (var list in perTriangle)
            if (list is not null) roots.AddRange(list);
        return roots;
    }

    // The weight of each head vertex: 1 within half the radius of a projected root, smoothly down to 0 at the radius, then averaged with its neighbours a few times
    static float[] WeighHeadVertices(DollMesh head, int[] headTriangles, List<Vector3> roots, float radius, out int cappedVertices)
    {
        var weights = new float[head.Positions.Length];
        var used = new bool[head.Positions.Length];
        foreach (var index in headTriangles) used[index] = true;

        var grid = new PointGrid(roots, radius);
        Parallel.For(0, weights.Length, i =>
        {
            if (!used[i]) return;
            float d = grid.NearestDistance(head.Positions[i], radius);
            weights[i] = 1.0f - SmoothStep(0.5f * radius, radius, d);
        });

        var neighbours = new List<int>[head.Positions.Length];
        for (int i = 0; i < headTriangles.Length; i += 3)
        {
            for (int k = 0; k < 3; k++)
            {
                int from = headTriangles[i + k], to = headTriangles[i + (k + 1) % 3];
                (neighbours[from] ??= []).Add(to);
                (neighbours[to] ??= []).Add(from);
            }
        }

        for (int pass = 0; pass < SmoothingPasses; pass++)
        {
            var next = new float[weights.Length];
            for (int i = 0; i < weights.Length; i++)
            {
                var list = neighbours[i];
                if (list is null) continue;
                float sum = 0;
                foreach (var j in list) sum += weights[j];
                next[i] = 0.5f * weights[i] + 0.5f * sum / list.Count;
            }
            weights = next;
        }

        cappedVertices = weights.Count(w => w > 0.01f);
        return weights;
    }

    static float SmoothStep(float edge0, float edge1, float x)
    {
        float t = Math.Clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    // Draws the head triangles into UV space with the vertex weights interpolated across them. covered marks the texels whose centres are inside a triangle
    static float[] Rasterise(DollMesh head, int[] headTriangles, float[] weights, int width, int height, out bool[] covered)
    {
        var mask = new float[width * height];
        covered = new bool[width * height];

        for (int t = 0; t < headTriangles.Length; t += 3)
        {
            int ia = headTriangles[t], ib = headTriangles[t + 1], ic = headTriangles[t + 2];
            var a = new Vector2(head.Uvs[ia].X * width, head.Uvs[ia].Y * height);
            var b = new Vector2(head.Uvs[ib].X * width, head.Uvs[ib].Y * height);
            var c = new Vector2(head.Uvs[ic].X * width, head.Uvs[ic].Y * height);

            float area = Cross(b - a, c - a);
            if (MathF.Abs(area) < 1e-12f) continue;

            int x0 = Math.Max(0, (int)MathF.Floor(MathF.Min(a.X, MathF.Min(b.X, c.X))));
            int x1 = Math.Min(width - 1, (int)MathF.Ceiling(MathF.Max(a.X, MathF.Max(b.X, c.X))));
            int y0 = Math.Max(0, (int)MathF.Floor(MathF.Min(a.Y, MathF.Min(b.Y, c.Y))));
            int y1 = Math.Min(height - 1, (int)MathF.Ceiling(MathF.Max(a.Y, MathF.Max(b.Y, c.Y))));

            for (int y = y0; y <= y1; y++)
            {
                for (int x = x0; x <= x1; x++)
                {
                    var p = new Vector2(x + 0.5f, y + 0.5f);
                    float wa = Cross(b - p, c - p) / area;
                    float wb = Cross(c - p, a - p) / area;
                    float wc = 1.0f - wa - wb;
                    const float edge = -1e-4f;
                    if (wa < edge || wb < edge || wc < edge) continue;

                    int i = y * width + x;
                    float w = wa * weights[ia] + wb * weights[ib] + wc * weights[ic];
                    mask[i] = covered[i] ? MathF.Max(mask[i], w) : w;
                    covered[i] = true;
                }
            }
        }

        return mask;
    }

    static float Cross(Vector2 a, Vector2 b) => a.X * b.Y - a.Y * b.X;

    // Spreads the mask outward from the UV islands into the unused texels around them, a ring at a time, so filtering and mips near a seam see the island's own values
    static void SpreadIntoGutters(float[] mask, bool[] covered, int width, int height)
    {
        var filled = (bool[])covered.Clone();
        for (int ring = 0; ring < GutterTexels; ring++)
        {
            var next = (bool[])filled.Clone();
            var values = (float[])mask.Clone();
            for (int y = 0; y < height; y++)
            {
                for (int x = 0; x < width; x++)
                {
                    int i = y * width + x;
                    if (filled[i]) continue;
                    float best = 0;
                    bool any = false;
                    for (int dy = -1; dy <= 1; dy++)
                    {
                        int ny = y + dy;
                        if (ny < 0 || ny >= height) continue;
                        for (int dx = -1; dx <= 1; dx++)
                        {
                            int nx = x + dx;
                            if (nx < 0 || nx >= width) continue;
                            int j = ny * width + nx;
                            if (!filled[j]) continue;
                            best = any ? MathF.Max(best, mask[j]) : mask[j];
                            any = true;
                        }
                    }
                    if (any)
                    {
                        values[i] = best;
                        next[i] = true;
                    }
                }
            }
            Array.Copy(values, mask, mask.Length);
            filled = next;
        }
    }

    // A separable box blur of the given radius, clamped at the edges of the map
    static void BoxBlur(float[] mask, int width, int height, int radius)
    {
        var temp = new float[mask.Length];
        float scale = 1.0f / (2 * radius + 1);

        Parallel.For(0, height, y =>
        {
            int row = y * width;
            for (int x = 0; x < width; x++)
            {
                float sum = 0;
                for (int k = -radius; k <= radius; k++)
                    sum += mask[row + Math.Clamp(x + k, 0, width - 1)];
                temp[row + x] = sum * scale;
            }
        });

        Parallel.For(0, width, x =>
        {
            for (int y = 0; y < height; y++)
            {
                float sum = 0;
                for (int k = -radius; k <= radius; k++)
                    sum += temp[Math.Clamp(y + k, 0, height - 1) * width + x];
                mask[y * width + x] = sum * scale;
            }
        });
    }

    static void BlendCap(byte[] rgba, float[] mask, Options options)
    {
        var toLinear = new float[256];
        for (int i = 0; i < 256; i++)
        {
            float s = i / 255.0f;
            toLinear[i] = s <= 0.04045f ? s / 12.92f : MathF.Pow((s + 0.055f) / 1.055f, 2.4f);
        }

        float capR = toLinear[options.HairTintRed] * options.ScalpDarken;
        float capG = toLinear[options.HairTintGreen] * options.ScalpDarken;
        float capB = toLinear[options.HairTintBlue] * options.ScalpDarken;

        static byte ToSrgb(float linear)
        {
            linear = Math.Clamp(linear, 0.0f, 1.0f);
            float s = linear <= 0.0031308f ? linear * 12.92f : 1.055f * MathF.Pow(linear, 1.0f / 2.4f) - 0.055f;
            return (byte)Math.Clamp(MathF.Round(s * 255.0f), 0.0f, 255.0f);
        }

        Parallel.For(0, mask.Length, i =>
        {
            float k = options.ScalpStrength * Math.Clamp(mask[i], 0.0f, 1.0f);
            if (k <= 0.0f) return;
            int o = 4 * i;
            rgba[o + 0] = ToSrgb(toLinear[rgba[o + 0]] + (capR - toLinear[rgba[o + 0]]) * k);
            rgba[o + 1] = ToSrgb(toLinear[rgba[o + 1]] + (capG - toLinear[rgba[o + 1]]) * k);
            rgba[o + 2] = ToSrgb(toLinear[rgba[o + 2]] + (capB - toLinear[rgba[o + 2]]) * k);
            // The alpha is left as it is
        });
    }

    // Head triangles bucketed in a uniform grid, for closest point queries within a small distance
    sealed class TriangleGrid
    {
        readonly Vector3[] positions;
        readonly int[] triangles;
        readonly float cell;
        readonly Dictionary<(int, int, int), List<int>> cells = new();

        public TriangleGrid(Vector3[] positions, int[] triangles, float cellSize)
        {
            this.positions = positions;
            this.triangles = triangles;
            cell = cellSize;

            for (int t = 0; t < triangles.Length; t += 3)
            {
                var a = positions[triangles[t]];
                var b = positions[triangles[t + 1]];
                var c = positions[triangles[t + 2]];
                var lo = Key(Vector3.Min(a, Vector3.Min(b, c)));
                var hi = Key(Vector3.Max(a, Vector3.Max(b, c)));
                for (int x = lo.Item1; x <= hi.Item1; x++)
                    for (int y = lo.Item2; y <= hi.Item2; y++)
                        for (int z = lo.Item3; z <= hi.Item3; z++)
                        {
                            if (!cells.TryGetValue((x, y, z), out var list))
                                cells[(x, y, z)] = list = [];
                            list.Add(t);
                        }
            }
        }

        (int, int, int) Key(Vector3 p) => ((int)MathF.Floor(p.X / cell), (int)MathF.Floor(p.Y / cell), (int)MathF.Floor(p.Z / cell));

        // As the cells are maxDistance wide, any triangle within maxDistance of p touches one of the 27 cells about p's cell
        public bool TryClosestPoint(Vector3 p, float maxDistance, out Vector3 closest)
        {
            var k = Key(p);
            float best = maxDistance * maxDistance;
            closest = default;
            bool found = false;
            for (int x = k.Item1 - 1; x <= k.Item1 + 1; x++)
                for (int y = k.Item2 - 1; y <= k.Item2 + 1; y++)
                    for (int z = k.Item3 - 1; z <= k.Item3 + 1; z++)
                    {
                        if (!cells.TryGetValue((x, y, z), out var list)) continue;
                        foreach (var t in list)
                        {
                            var q = ClosestPointOnTriangle(p, positions[triangles[t]], positions[triangles[t + 1]], positions[triangles[t + 2]]);
                            float d = Vector3.DistanceSquared(p, q);
                            if (d <= best)
                            {
                                best = d;
                                closest = q;
                                found = true;
                            }
                        }
                    }
            return found;
        }
    }

    // Points bucketed in a uniform grid, for nearest distance queries within a radius
    sealed class PointGrid
    {
        readonly float cell;
        readonly Dictionary<(int, int, int), List<Vector3>> cells = new();

        public PointGrid(List<Vector3> points, float cellSize)
        {
            cell = cellSize;
            foreach (var p in points)
            {
                var k = Key(p);
                if (!cells.TryGetValue(k, out var list))
                    cells[k] = list = [];
                list.Add(p);
            }
        }

        (int, int, int) Key(Vector3 p) => ((int)MathF.Floor(p.X / cell), (int)MathF.Floor(p.Y / cell), (int)MathF.Floor(p.Z / cell));

        // The distance to the nearest point, or float.MaxValue if none is within the cell size
        public float NearestDistance(Vector3 p, float radius)
        {
            var k = Key(p);
            float best = float.MaxValue;
            for (int x = k.Item1 - 1; x <= k.Item1 + 1; x++)
                for (int y = k.Item2 - 1; y <= k.Item2 + 1; y++)
                    for (int z = k.Item3 - 1; z <= k.Item3 + 1; z++)
                    {
                        if (!cells.TryGetValue((x, y, z), out var list)) continue;
                        foreach (var q in list)
                            best = MathF.Min(best, Vector3.DistanceSquared(p, q));
                    }
            return best == float.MaxValue || best > radius * radius ? float.MaxValue : MathF.Sqrt(best);
        }
    }

    // The closest point to p on the triangle abc, from Real-Time Collision Detection (Ericson), 5.1.5
    static Vector3 ClosestPointOnTriangle(Vector3 p, Vector3 a, Vector3 b, Vector3 c)
    {
        var ab = b - a;
        var ac = c - a;
        var ap = p - a;
        float d1 = Vector3.Dot(ab, ap), d2 = Vector3.Dot(ac, ap);
        if (d1 <= 0 && d2 <= 0) return a;

        var bp = p - b;
        float d3 = Vector3.Dot(ab, bp), d4 = Vector3.Dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) return b;

        float vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + d1 / (d1 - d3) * ab;

        var cp = p - c;
        float d5 = Vector3.Dot(ab, cp), d6 = Vector3.Dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) return c;

        float vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + d2 / (d2 - d6) * ac;

        float va = d3 * d6 - d5 * d4;
        if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (d4 - d3) / ((d4 - d3) + (d5 - d6)) * (c - b);

        float denom = 1.0f / (va + vb + vc);
        return a + ab * (vb * denom) + ac * (vc * denom);
    }
}

// LOD 0 of one sub model of a doll file: the positions and UVs of its vertices, and the triangles of each section as vertex index triples
sealed class DollMesh
{
    public Vector3[] Positions = [];
    public Vector2[] Uvs = [];
    public List<int[]> Sections = [];
}

// A reader for the parts of a .doll.s file that the scalp caps need. The file is an s-expression written one item to a line:
//   (Sexy.Doll ...
//    (Face                         <- a sub model, indented by one space
//     (Bones ...)
//     (LODs 4
//      (LOD 0
//       (Vertices n (Vertex i (Pos x y z) (Tan ..) (BiT ..) (Nor ..) (RGBA ..) (UV u v) (Influences ..)) ...)
//       (Sections k (Section s material m (Triangles n (a b c) ...)) ...)
static class DollFile
{
    public static Dictionary<string, DollMesh> ReadLod0(string path, string[] subModels)
    {
        var wanted = new HashSet<string>(subModels, StringComparer.Ordinal);
        var result = new Dictionary<string, DollMesh>(StringComparer.Ordinal);

        string? current = null;
        int lod = -1;
        int vertex = -1;
        List<Vector3>? positions = null;
        List<Vector2>? uvs = null;
        List<int>? section = null;
        DollMesh? mesh = null;
        int lineNumber = 0;

        void FinishSection()
        {
            if (section is not null && mesh is not null) mesh.Sections.Add([.. section]);
            section = null;
        }

        void FinishMesh()
        {
            FinishSection();
            if (mesh is not null && current is not null && positions is not null && uvs is not null)
            {
                mesh.Positions = [.. positions];
                mesh.Uvs = [.. uvs];
                result[current] = mesh;
            }
            mesh = null;
            positions = null;
            uvs = null;
        }

        foreach (var line in File.ReadLines(path))
        {
            lineNumber++;
            if (line.Length >= 3 && line[0] == ' ' && line[1] == '(' && char.IsLetter(line[2]))
            {
                // A new sub model
                FinishMesh();
                current = line.AsSpan(2).Trim().ToString();
                lod = -1;
                continue;
            }

            if (current is null || !wanted.Contains(current)) continue;

            var s = line.AsSpan().Trim();
            if (s.StartsWith("(LOD "))
            {
                lod = ParseInts(s[5..], 1, path, lineNumber)[0];
                if (lod == 0)
                {
                    mesh = new DollMesh();
                    positions = [];
                    uvs = [];
                }
                else
                {
                    FinishMesh();
                }
                continue;
            }

            if (lod != 0 || mesh is null || positions is null || uvs is null) continue;

            if (s.StartsWith("(Vertex "))
            {
                vertex = ParseInts(s[8..], 1, path, lineNumber)[0];
                while (positions.Count <= vertex) positions.Add(default);
                while (uvs.Count <= vertex) uvs.Add(default);
            }
            else if (s.StartsWith("(Pos ") && vertex >= 0)
            {
                var f = ParseFloats(s[5..^1], 3, path, lineNumber);
                positions[vertex] = new Vector3(f[0], f[1], f[2]);
            }
            else if (s.StartsWith("(UV ") && vertex >= 0)
            {
                var f = ParseFloats(s[4..^1], 2, path, lineNumber);
                uvs[vertex] = new Vector2(f[0], f[1]);
            }
            else if (s.StartsWith("(Section "))
            {
                FinishSection();
                section = [];
                vertex = -1;
            }
            else if (s.StartsWith("(Sections ") || s.StartsWith("(Triangles "))
            {
                vertex = -1;
            }
            else if (section is not null && s.Length > 2 && s[0] == '(' && (char.IsDigit(s[1]) || s[1] == '-'))
            {
                var t = ParseInts(s[1..^1], 3, path, lineNumber);
                if (t[0] < 0 || t[1] < 0 || t[2] < 0 || t[0] >= positions.Count || t[1] >= positions.Count || t[2] >= positions.Count)
                    throw new InvalidDataException($"{path} line {lineNumber}: a triangle refers to a vertex that is not in the LOD");
                section.Add(t[0]);
                section.Add(t[1]);
                section.Add(t[2]);
            }
        }

        FinishMesh();
        return result;
    }

    static int[] ParseInts(ReadOnlySpan<char> text, int count, string path, int lineNumber)
    {
        var values = new int[count];
        int n = 0;
        while (n < count)
        {
            text = text.TrimStart(' ');
            if (text.IsEmpty) break;
            int end = text.IndexOf(' ');
            var part = end < 0 ? text : text[..end];
            text = end < 0 ? ReadOnlySpan<char>.Empty : text[end..];
            if (!int.TryParse(part, NumberStyles.Integer, CultureInfo.InvariantCulture, out values[n++]))
                throw new InvalidDataException($"{path} line {lineNumber}: expected an integer, found '{part}'");
        }
        if (n < count) throw new InvalidDataException($"{path} line {lineNumber}: expected {count} integers");
        return values;
    }

    static float[] ParseFloats(ReadOnlySpan<char> text, int count, string path, int lineNumber)
    {
        var values = new float[count];
        int n = 0;
        while (n < count)
        {
            text = text.TrimStart(' ');
            if (text.IsEmpty) break;
            int end = text.IndexOf(' ');
            var part = end < 0 ? text : text[..end];
            text = end < 0 ? ReadOnlySpan<char>.Empty : text[end..];
            if (!float.TryParse(part, NumberStyles.Float, CultureInfo.InvariantCulture, out values[n++]))
                throw new InvalidDataException($"{path} line {lineNumber}: expected a number, found '{part}'");
        }
        if (n < count) throw new InvalidDataException($"{path} line {lineNumber}: expected {count} numbers");
        return values;
    }
}
