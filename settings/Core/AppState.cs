namespace NativeWall.Settings.Core;

// Общее состояние окна: список обоев и последнее состояние движка.
internal static class AppState
{
    public static List<WallpaperInfo> Wallpapers { get; private set; } = Store.ScanWallpapers();
    public static EngineState Engine { get; private set; } = EngineState.Offline;

    public static event Action? EngineChanged;        // статус, пауза, видеокарта
    public static event Action? WallpapersChanged;    // список или активные обои
    public static event Action? WallpaperReloaded;    // движок заново загрузил обои (параметры могли поменяться)

    public static WallpaperInfo? Active
    {
        get
        {
            string id = Engine.IsOffline || Engine.Active.Length == 0 ? Store.ActiveWallpaper : Engine.Active;
            return Wallpapers.FirstOrDefault(w => w.Id.Equals(id, StringComparison.OrdinalIgnoreCase))
                   ?? Wallpapers.FirstOrDefault();
        }
    }

    public static void Rescan()
    {
        Wallpapers = Store.ScanWallpapers();
        WallpapersChanged?.Invoke();
    }

    public static void OnEngineState(EngineState s)
    {
        var old = Engine;
        Engine = s;
        if (s.WallpapersChanged) Rescan();
        else if (!s.Active.Equals(old.Active, StringComparison.OrdinalIgnoreCase)) WallpapersChanged?.Invoke();
        if (s.Generation != old.Generation) WallpaperReloaded?.Invoke();
        EngineChanged?.Invoke();
    }

    public static void SetOffline()
    {
        if (Engine.IsOffline) return;
        Engine = EngineState.Offline;
        EngineChanged?.Invoke();
    }
}
