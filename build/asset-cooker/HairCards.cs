using System.Numerics;

namespace AssetCooker;

// The hair cards of a doll's Hair sub model, as the coverage maps and the scalp caps see them.
// The cards are the connected pieces of the mesh. The hair card atlas runs along each strand in V, with the root at the low V end of a card,
// so a point of a card is t = (v - vMin) / (vMax - vMin) along its strand, 0 at the root and 1 at the tip. In the MarySue export the low V end is the end
// nearer the head for 94% of the 1158 cards, and every card's low V end is within 2 cm of the head. The tangent atlas agrees: its strand direction is along V.
static class HairCards
{
    // The strand position t, 0 at the root to 1 at the tip, of every vertex of the hair mesh. Vertices of no triangle get 0. cardCount is the number of cards
    public static float[] StrandT(DollMesh hair, out int cardCount)
    {
        var hairTriangles = AllTriangles(hair);

        var parent = new int[hair.Positions.Length];
        for (int i = 0; i < parent.Length; i++) parent[i] = i;
        int Find(int x)
        {
            while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
            return x;
        }
        for (int i = 0; i < hairTriangles.Length; i += 3)
        {
            for (int k = 1; k < 3; k++)
            {
                int ra = Find(hairTriangles[i]), rb = Find(hairTriangles[i + k]);
                if (ra != rb) parent[ra] = rb;
            }
        }

        var vMin = new float[parent.Length];
        var vMax = new float[parent.Length];
        Array.Fill(vMin, float.MaxValue);
        Array.Fill(vMax, float.MinValue);
        var used = new bool[parent.Length];
        foreach (var index in hairTriangles) used[index] = true;
        cardCount = 0;
        for (int i = 0; i < parent.Length; i++)
        {
            if (!used[i]) continue;
            int r = Find(i);
            if (r == i) cardCount++;
            vMin[r] = MathF.Min(vMin[r], hair.Uvs[i].Y);
            vMax[r] = MathF.Max(vMax[r], hair.Uvs[i].Y);
        }

        var strandT = new float[parent.Length];
        for (int i = 0; i < parent.Length; i++)
        {
            if (!used[i]) continue;
            int r = Find(i);
            float span = vMax[r] - vMin[r];
            strandT[i] = span > 1e-6f ? (hair.Uvs[i].Y - vMin[r]) / span : 0.0f;
        }

        return strandT;
    }

    public static int[] AllTriangles(DollMesh hair) => hair.Sections.SelectMany(s => s).ToArray();

    // Draws the hair triangles into the atlas, a width x height map whose UV (0,0) is the top left texel, with the strand t of their vertices interpolated across them.
    // Where cards share atlas texels their t is averaged. covered marks the texels whose centres are inside a card. The other texels are filled from their neighbours, see FillUncovered
    public static float[] RasteriseStrandT(DollMesh hair, float[] strandT, int width, int height, out bool[] covered)
    {
        var sum = new float[width * height];
        var count = new int[width * height];
        var triangles = AllTriangles(hair);

        for (int t = 0; t < triangles.Length; t += 3)
        {
            int ia = triangles[t], ib = triangles[t + 1], ic = triangles[t + 2];
            var a = new Vector2(hair.Uvs[ia].X * width, hair.Uvs[ia].Y * height);
            var b = new Vector2(hair.Uvs[ib].X * width, hair.Uvs[ib].Y * height);
            var c = new Vector2(hair.Uvs[ic].X * width, hair.Uvs[ic].Y * height);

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
                    sum[i] += Math.Clamp(wa * strandT[ia] + wb * strandT[ib] + wc * strandT[ic], 0.0f, 1.0f);
                    count[i]++;
                }
            }
        }

        covered = new bool[width * height];
        for (int i = 0; i < sum.Length; i++)
        {
            if (count[i] > 0)
            {
                sum[i] /= count[i];
                covered[i] = true;
            }
        }

        return sum;
    }

    // Gives each texel outside the cards the average of its filled neighbours, a ring at a time, so that filtering and the mips near a card edge see the card's own values.
    // Texels more than maxRings from any card get fallback
    public static void FillUncovered(float[] values, bool[] covered, int width, int height, int maxRings, float fallback)
    {
        var filled = (bool[])covered.Clone();
        for (int ring = 0; ring < maxRings; ring++)
        {
            var next = (bool[])filled.Clone();
            var result = (float[])values.Clone();
            bool changed = false;
            for (int y = 0; y < height; y++)
            {
                for (int x = 0; x < width; x++)
                {
                    int i = y * width + x;
                    if (filled[i]) continue;
                    float total = 0;
                    int n = 0;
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
                            total += values[j];
                            n++;
                        }
                    }
                    if (n > 0)
                    {
                        result[i] = total / n;
                        next[i] = true;
                        changed = true;
                    }
                }
            }
            Array.Copy(result, values, values.Length);
            filled = next;
            if (!changed) break;
        }

        for (int i = 0; i < values.Length; i++)
            if (!filled[i]) values[i] = fallback;
    }

    static float Cross(Vector2 a, Vector2 b) => a.X * b.Y - a.Y * b.X;
}
