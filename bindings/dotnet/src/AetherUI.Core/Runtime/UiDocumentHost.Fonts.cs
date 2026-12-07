using AetherUI.Core.Native;
using AetherUI.Layout;

namespace AetherUI.Runtime;

/// <summary>
/// Document host region: @font-face face pump (ABI 0.42). The engine publishes a face table; this host loads the first usable
/// src of each face, registers the bytes with the text backend (<see cref="IFontFaceRegistry"/>) and reports loaded/failed once
/// per face, all before the style resolution that follows, so the first resolve already sees the final face states.
/// It also installs the host font probe (is a family installed?).
/// </summary>
public sealed partial class UiDocumentHost
{
    private readonly IFontFaceRegistry? _fontRegistry;
    private uint _fontTableVersion;
    // face id -> source key of the faces already reported loaded to the engine (ids are never reused by the engine)
    private readonly Dictionary<uint, string> _loadedFaceKeys = [];
    private int _fontPumpCount;

    /// <summary>Number of times the face pump found a changed face table (diagnostics and tests).</summary>
    public int FontPumpCount => _fontPumpCount;

    private void InstallFontProbe()
    {
        if (_fontRegistry is null) return;
        var registry = _fontRegistry;
        // The probe answers from the registry's cache/system collection only; it never touches the style runtime.
        _nativeStyleRuntime.SetFontProbe(family => registry.IsFamilyInstalled(family));
    }

    /// <summary>
    /// Tells the host that the set of installed fonts changed (a font was installed or removed): drops cached installed-family
    /// answers, installs the font probe again (the engine caches probe answers per installation) and schedules a style pass.
    /// </summary>
    public void NotifyInstalledFontsChanged()
    {
        ThrowIfDisposed();
        if (_fontRegistry is null) return;
        _fontRegistry.RefreshInstalledFonts();
        InstallFontProbe();
        InvalidateVisual();
    }

    /// <summary>
    /// Runs the face pump when the engine's face table changed since the last pump. True when faces were (re)registered, in which
    /// case the engine dropped its cached styles and the caller must run a full resolve.
    /// </summary>
    private bool PumpFontFacesIfChanged()
    {
        var version = _nativeStyleRuntime.FontFaceTableVersion;
        if (version == _fontTableVersion) return false;
        _fontTableVersion = version;
        _fontPumpCount++;
        if (_fontRegistry is null) return false;

        var faces = _nativeStyleRuntime.GetFontFaces();
        var registrations = new List<FontFaceRegistration>(faces.Count);
        var results = new List<(uint Id, uint State)>(faces.Count);
        var keys = new Dictionary<uint, string>(faces.Count);
        foreach (var face in faces)
        {
            if (face.State == 1 && _loadedFaceKeys.TryGetValue(face.FaceId, out var known))
            {
                registrations.Add(new FontFaceRegistration(face.FaceId, known));
                keys[face.FaceId] = known;
                continue;
            }

            uint state = 2;
            foreach (var src in face.Sources)
            {
                // local() is recorded by the engine but never loaded; unsupported formats (woff/woff2/svg/eot) are skipped.
                if (src.Kind != 0 || !src.Supported) continue;
                if (!FontFaceSources.TryResolve(src.UrlOrName, _options, out var source)) continue;
                if (!_fontRegistry.TryPrepareFont(source.Key, source.Read)) continue;
                registrations.Add(new FontFaceRegistration(face.FaceId, source.Key));
                keys[face.FaceId] = source.Key;
                state = 1;
                break;
            }

            results.Add((face.FaceId, state));
        }

        // Register before reporting: the engine publishes the token as soon as the face is loaded.
        _fontRegistry.SetFaces(registrations);
        _loadedFaceKeys.Clear();
        foreach (var (id, key) in keys) _loadedFaceKeys[id] = key;
        foreach (var (id, state) in results)
        {
            _nativeStyleRuntime.SetFontFaceState(id, state);
        }

        // set_state may not bump the table version, but a state change can: take the version again so a later no-op pass stays quiet.
        _fontTableVersion = _nativeStyleRuntime.FontFaceTableVersion;
        return true;
    }
}
