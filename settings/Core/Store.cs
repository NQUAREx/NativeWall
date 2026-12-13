using System.Globalization;
using System.Text;
using Microsoft.Win32;

namespace NativeWall.Settings.Core;

// Параметр обоев из [Params] wallpaper.ini: Ключ=тип|подпись|по умолчанию|мин|макс (для choice — варианты через ;).
// Help — описание из секции [Help] (Ключ=текст, «\n» — перенос строки), подсказка при наведении.
internal sealed record Param(string Key, string Type, string Label, string Default, string[] Options,
                             double Min, double Max, bool Ranged, string? Group, string Help);

internal sealed class WallpaperInfo
{
    public required string Id { get; init; }
    public required string Folder { get; init; }
    public string Name { get; init; } = "";
    public string Author { get; init; } = "";
    public string Description { get; init; } = "";
    public string Type { get; init; } = "shader";
    public List<Param> Params { get; } = new();

    public bool IsPlugin => Type.Equals("dll", StringComparison.OrdinalIgnoreCase);
    public string TypeName => IsPlugin ? "Плагин (DLL)" : "Шейдер (HLSL)";
    public string Section => "wp." + Id;
}

// %APPDATA%\NativeWall\settings.ini — тот же файл, что читает движок (UTF-16, Get/WritePrivateProfileString).
internal static class Store
{
    public static string DataDir { get; } =
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "NativeWall");
    public static string IniPath => Path.Combine(DataDir, "settings.ini");
    public static string LogPath => Path.Combine(DataDir, "nativewall.log");

    public static void EnsureIni()
    {
        Directory.CreateDirectory(DataDir);
        if (!File.Exists(IniPath))
            File.WriteAllBytes(IniPath, new byte[] { 0xFF, 0xFE });   // UTF-16 LE: иначе INI-API пишет в ANSI
    }

    public static string Get(string section, string key, string def)
    {
        var buf = new char[4096];
        uint n = Native.GetPrivateProfileStringW(section, key, def, buf, (uint)buf.Length, IniPath);
        return new string(buf, 0, (int)n);
    }

    public static void Set(string section, string key, string value) =>
        Native.WritePrivateProfileStringW(section, key, value, IniPath);

    public static void ClearSection(string section) =>
        Native.WritePrivateProfileStringW(section, null, null, IniPath);

    // [General]
    public static string ActiveWallpaper => Get("General", "Wallpaper", "matrix");

    public static bool GetFlag(string key, bool def) => Get("General", key, def ? "1" : "0") != "0";
    public static void SetFlag(string key, bool on) => Set("General", key, on ? "1" : "0");

    public static string GetValue(WallpaperInfo w, Param p) => Get(w.Section, p.Key, p.Default);

    // Автозапуск: HKCU\...\Run\NativeWall, как у движка и install.ps1.
    private const string RunKey = @"Software\Microsoft\Windows\CurrentVersion\Run";

    public static bool Autostart
    {
        get
        {
            using var k = Registry.CurrentUser.OpenSubKey(RunKey);
            return k?.GetValue("NativeWall") != null;
        }
        set
        {
            using var k = Registry.CurrentUser.OpenSubKey(RunKey, true);
            if (k == null) return;
            if (value) k.SetValue("NativeWall", $"\"{Engine.ExePath}\" /background");
            else k.DeleteValue("NativeWall", false);
        }
    }

    // ------------------------------------------------------------ wallpapers
    public static List<WallpaperInfo> ScanWallpapers()
    {
        var list = new List<WallpaperInfo>();
        if (!Directory.Exists(Engine.WallpapersDir)) return list;
        foreach (string dir in Directory.EnumerateDirectories(Engine.WallpapersDir))
        {
            string id = Path.GetFileName(dir);
            if (id.StartsWith('.')) continue;
            string ini = Path.Combine(dir, "wallpaper.ini");
            string text;
            try
            {
                using var fs = new FileStream(ini, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                using var rd = new StreamReader(fs, Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
                text = rd.ReadToEnd();
            }
            catch
            {
                continue;
            }
            list.Add(Parse(id, dir, text));
        }
        list.Sort((a, b) => string.Compare(a.Name, b.Name, StringComparison.CurrentCultureIgnoreCase));
        return list;
    }

    // Разбор как в движке (ParseIni), плюс заголовки групп: строка-комментарий «; --- название» в [Params].
    private static WallpaperInfo Parse(string id, string dir, string text)
    {
        var info = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var pars = new List<(string key, string value, string? group)>();
        var help = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        string section = "";
        string? group = null;
        foreach (string raw in text.Split('\n'))
        {
            string line = raw.Trim();
            if (line.Length == 0) continue;
            if (line[0] == ';' || line[0] == '#')
            {
                string c = line.TrimStart(';', '#').Trim();
                if (section.Equals("Params", StringComparison.OrdinalIgnoreCase) && c.StartsWith("---"))
                {
                    string g = c.Trim('-', ' ', '=');
                    group = g.Length > 0 ? char.ToUpper(g[0]) + g[1..] : null;
                }
                continue;
            }
            if (line[0] == '[' && line[^1] == ']') { section = line[1..^1].Trim(); continue; }
            int eq = line.IndexOf('=');
            if (eq < 0) continue;
            string k = line[..eq].Trim(), v = line[(eq + 1)..].Trim();
            if (section.Equals("Wallpaper", StringComparison.OrdinalIgnoreCase)) info.TryAdd(k, v);
            else if (section.Equals("Params", StringComparison.OrdinalIgnoreCase)) pars.Add((k, v, group));
            else if (section.Equals("Help", StringComparison.OrdinalIgnoreCase)) help[k] = v.Replace("\\n", "\n");
        }

        string I(string k, string def) => info.TryGetValue(k, out var v) ? v : def;
        var w = new WallpaperInfo
        {
            Id = id,
            Folder = dir,
            Name = I("Name", id),
            Author = I("Author", ""),
            Description = I("Description", ""),
            Type = I("Type", "shader"),
        };
        foreach (var (key, value, grp) in pars)
        {
            string[] parts = value.Split('|').Select(s => s.Trim()).ToArray();
            if (parts.Length < 3) continue;
            string type = parts[0];
            string[] options = Array.Empty<string>();
            double min = 0, max = 0;
            bool ranged = false;
            if (type == "choice")
            {
                if (parts.Length > 3) options = parts[3].Split(';').Select(s => s.Trim()).ToArray();
            }
            else if (parts.Length > 4)
            {
                min = ParseNumber(parts[3]);
                max = ParseNumber(parts[4]);
                ranged = max > min;
            }
            w.Params.Add(new Param(key, type, parts[1], parts[2], options, min, max, ranged, grp,
                                   help.TryGetValue(key, out var h) ? h : ""));
        }
        return w;
    }

    public static double ParseNumber(string s) =>
        double.TryParse(s.Replace(',', '.'), NumberStyles.Float, CultureInfo.InvariantCulture, out double d) ? d : 0;

    public static string FormatNumber(double d) => d.ToString("0.####", CultureInfo.InvariantCulture);
}
