using System.Runtime.InteropServices;
using AetherUI.Layout;
using Vortice.DirectWrite;

namespace AetherUI.Windows.Graphics;

/// <summary>
/// In-memory DirectWrite font set for @font-face faces (ttf/otf). Every face is registered under the private token family
/// <see cref="FontFaceToken.Name"/> at the fixed properties weight 400 / Normal style / Normal stretch, so DirectWrite never does
/// its own matching and never emboldens (a request heavier than the registered weight would widen the advances; text formats for a
/// token must therefore always be created at 400/Normal, see <see cref="Direct2DRenderBackend"/>). The engine selected the face.
/// <para>
/// Memory: the font bytes are copied once per distinct source into native memory and stay there, together with their
/// <see cref="IDWriteFontFile"/>, until the registry is disposed (the in-memory loader does not copy). Rebuilding the set references
/// the cached files, so repeated rebuilds do not allocate font memory (a naive rebuild leaked 1608 copies over 201 rebuilds).
/// UI thread only; the installed-family probe may be called from inside style resolution on that same thread.
/// </para>
/// </summary>
internal sealed class FontFaceRegistry : IDisposable
{
    private sealed class PreparedFont(IntPtr memory, IDWriteFontFile file) : IDisposable
    {
        public IntPtr Memory { get; } = memory;
        public IDWriteFontFile File { get; } = file;

        public void Dispose()
        {
            File.Dispose();
            Marshal.FreeHGlobal(Memory);
        }
    }

    private readonly IDWriteFactory5 _factory;
    private readonly IDWriteInMemoryFontFileLoader _loader;
    private readonly Dictionary<string, PreparedFont> _prepared = new(StringComparer.Ordinal);
    private readonly HashSet<string> _rejected = new(StringComparer.Ordinal);
    private readonly Dictionary<string, bool> _installed = new(StringComparer.OrdinalIgnoreCase);
    private IDWriteFontCollection? _systemCollection;
    private IDWriteFontCollection? _collection;
    private IReadOnlyList<FontFaceRegistration> _faces = [];
    private bool _disposed;

    internal FontFaceRegistry(IDWriteFactory5 factory)
    {
        _factory = factory;
        _loader = factory.CreateInMemoryFontFileLoader();
        factory.RegisterFontFileLoader(_loader);
    }

    /// <summary>The custom collection holding the token families, or null while no face is registered.</summary>
    internal IDWriteFontCollection? Collection => _collection;

    /// <summary>Number of distinct font sources held in native memory (tests: must not grow on repeated rebuilds).</summary>
    internal int PreparedFontCount => _prepared.Count;

    /// <summary>Total native bytes held for prepared fonts.</summary>
    internal long PreparedBytes { get; private set; }

    /// <summary>Number of times <see cref="SetFaces"/> rebuilt the set.</summary>
    internal int RebuildCount { get; private set; }

    internal IReadOnlyList<FontFaceRegistration> Faces => _faces;

    internal bool IsFamilyInstalled(string family)
    {
        if (_disposed || string.IsNullOrWhiteSpace(family) || FontFaceToken.IsToken(family)) return false;
        if (_installed.TryGetValue(family, out var cached)) return cached;
        _systemCollection ??= _factory.GetSystemFontCollection(false);
        var found = _systemCollection.FindFamilyName(family, out _);
        _installed[family] = found;
        return found;
    }

    internal void RefreshInstalledFonts()
    {
        _installed.Clear();
        _systemCollection?.Dispose();
        _systemCollection = _disposed ? null : _factory.GetSystemFontCollection(true);
    }

    internal bool TryPrepareFont(string sourceKey, Func<byte[]?> readBytes)
    {
        if (_disposed) return false;
        if (_prepared.ContainsKey(sourceKey)) return true;
        if (_rejected.Contains(sourceKey)) return false;
        var bytes = readBytes();
        if (bytes is not { Length: > 0 })
        {
            return false; // missing or unreadable now: not remembered, a later pump may succeed
        }

        var memory = Marshal.AllocHGlobal(bytes.Length);
        IDWriteFontFile? file = null;
        try
        {
            Marshal.Copy(bytes, 0, memory, bytes.Length);
            file = _loader.CreateInMemoryFontFileReference(_factory, memory, (uint)bytes.Length, null);
            file.Analyze(out var supported, out var fileType, out var faceType, out var faceCount);
            // One TrueType/OpenType (glyf or CFF) face; Type1, raster, bitmap, vector and unknown formats are refused.
            var kind = faceType.ToString();
            var usable = supported && faceCount == 1 &&
                         !(kind.Contains("Type1", StringComparison.OrdinalIgnoreCase) || kind.Contains("Raster", StringComparison.OrdinalIgnoreCase) ||
                           kind.Contains("Bitmap", StringComparison.OrdinalIgnoreCase) || kind.Contains("Vector", StringComparison.OrdinalIgnoreCase) ||
                           kind.Contains("Unknown", StringComparison.OrdinalIgnoreCase));
            if (!usable)
            {
                file.Dispose();
                Marshal.FreeHGlobal(memory);
                _rejected.Add(sourceKey);
                return false;
            }
        }
        catch (Exception)
        {
            file?.Dispose();
            Marshal.FreeHGlobal(memory);
            _rejected.Add(sourceKey);
            return false;
        }

        _prepared.Add(sourceKey, new PreparedFont(memory, file));
        PreparedBytes += bytes.Length;
        return true;
    }

    /// <summary>
    /// Rebuilds the font set from the cached files, one token family per face. Returns true when the collection changed (the caller
    /// then clears every cache keyed by family). An unchanged face list does nothing.
    /// </summary>
    internal bool SetFaces(IReadOnlyList<FontFaceRegistration> faces)
    {
        if (_disposed) return false;
        if (_faces.Count == faces.Count && faces.Zip(_faces).All(static pair => pair.First == pair.Second)) return false;
        IDWriteFontCollection? next = null;
        if (faces.Count > 0)
        {
            using var builder = _factory.CreateFontSetBuilder();
            foreach (var face in faces)
            {
                if (!_prepared.TryGetValue(face.SourceKey, out var font))
                {
                    throw new InvalidOperationException($"Font source '{face.SourceKey}' was not prepared.");
                }

                using var reference = _factory.CreateFontFaceReference(font.File, 0, FontSimulations.None);
                builder.AddFontFaceReference(reference, new FontProperty[]
                {
                    new() { PropertyId = FontPropertyId.FamilyName, PropertyValue = FontFaceToken.Name(face.FaceId), LocaleName = "en-us" },
                    new() { PropertyId = FontPropertyId.Weight, PropertyValue = "400", LocaleName = string.Empty },
                }, 2);
            }

            using var set = builder.CreateFontSet();
            next = _factory.CreateFontCollectionFromFontSet(set);
        }

        var previous = _collection;
        _collection = next;
        _faces = faces.ToArray();
        RebuildCount++;
        previous?.Dispose();
        return true;
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        _collection?.Dispose();
        _collection = null;
        _systemCollection?.Dispose();
        _systemCollection = null;
        foreach (var font in _prepared.Values) font.Dispose();
        _prepared.Clear();
        try { _factory.UnregisterFontFileLoader(_loader); }
        catch (Exception) { /* factory already torn down */ }
        _loader.Dispose();
    }
}
