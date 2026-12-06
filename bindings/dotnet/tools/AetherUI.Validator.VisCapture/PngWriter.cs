using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace AetherUI.Validator.VisCapture;

/// <summary>Minimal 8-bit RGBA PNG writer (no size cap, overwrites).</summary>
internal static class PngWriter
{
    public static void Write(string path, byte[] rgba, int width, int height)
    {
        if (rgba.Length != checked(width * height * 4)) throw new ArgumentException("RGBA length does not match dimensions.");
        using var output = new FileStream(path, FileMode.Create, FileAccess.Write);
        output.Write([137, 80, 78, 71, 13, 10, 26, 10]);
        var header = new byte[13];
        BinaryPrimitives.WriteInt32BigEndian(header, width);
        BinaryPrimitives.WriteInt32BigEndian(header.AsSpan(4), height);
        header[8] = 8; header[9] = 6;
        Chunk(output, "IHDR", header);
        using var compressed = new MemoryStream();
        using (var zlib = new ZLibStream(compressed, CompressionLevel.Optimal, true))
            for (var y = 0; y < height; y++) { zlib.WriteByte(0); zlib.Write(rgba, y * width * 4, width * 4); }
        Chunk(output, "IDAT", compressed.ToArray());
        Chunk(output, "IEND", []);
    }

    /// <summary>Premultiplied BGRA (D2D) to straight RGBA.</summary>
    public static byte[] ToRgba(byte[] bgra, int width, int height, int stride)
    {
        var rgba = new byte[width * height * 4];
        for (var y = 0; y < height; y++)
            for (var x = 0; x < width; x++)
            {
                var s = y * stride + x * 4; var d = (y * width + x) * 4;
                int a = bgra[s + 3];
                rgba[d + 3] = (byte)a;
                for (var c = 0; c < 3; c++)
                    rgba[d + c] = a == 0 ? (byte)0 : (byte)Math.Min(255, (bgra[s + 2 - c] * 255 + a / 2) / a);
            }
        return rgba;
    }

    private static void Chunk(Stream output, string name, byte[] data)
    {
        Span<byte> number = stackalloc byte[4];
        BinaryPrimitives.WriteInt32BigEndian(number, data.Length); output.Write(number);
        var type = Encoding.ASCII.GetBytes(name); output.Write(type); output.Write(data);
        var crc = 0xffffffffu;
        foreach (var b in type.Concat(data)) { crc ^= b; for (var i = 0; i < 8; i++) crc = (crc & 1) != 0 ? 0xedb88320u ^ (crc >> 1) : crc >> 1; }
        BinaryPrimitives.WriteUInt32BigEndian(number, crc ^ 0xffffffffu); output.Write(number);
    }
}
