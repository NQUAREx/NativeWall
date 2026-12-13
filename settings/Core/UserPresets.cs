using System.Text;
using System.Text.Json;

namespace NativeWall.Settings.Core;

// Свои пресеты пользователя: именованные наборы значений всех параметров обоев.
// Хранятся отдельно для каждых обоев в %APPDATA%\NativeWall\presets\<id>.json: { "имя": { "Ключ": "значение" } }.
// Работают для любых обоев; это функция окна настроек, движок и модули о них не знают.
internal static class UserPresets
{
    private static readonly JsonSerializerOptions Json = new()
    {
        WriteIndented = true,
        Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping,   // кириллица как есть
    };

    private static string PathFor(WallpaperInfo w) => Path.Combine(Store.DataDir, "presets", w.Id + ".json");

    public static SortedDictionary<string, Dictionary<string, string>> Load(WallpaperInfo w)
    {
        var result = new SortedDictionary<string, Dictionary<string, string>>(StringComparer.CurrentCultureIgnoreCase);
        try
        {
            string path = PathFor(w);
            if (!File.Exists(path)) return result;
            var data = JsonSerializer.Deserialize<Dictionary<string, Dictionary<string, string>>>(File.ReadAllText(path, Encoding.UTF8), Json);
            if (data != null)
                foreach (var (name, values) in data)
                    if (values != null) result[name] = values;
        }
        catch
        {
            // повреждённый файл — как будто пресетов нет; при сохранении перезапишется
        }
        return result;
    }

    private static void Write(WallpaperInfo w, SortedDictionary<string, Dictionary<string, string>> all)
    {
        string path = PathFor(w);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string tmp = path + ".tmp";
        File.WriteAllText(tmp, JsonSerializer.Serialize(all, Json), new UTF8Encoding(false));
        File.Move(tmp, path, overwrite: true);
    }

    public static void Save(WallpaperInfo w, string name, Dictionary<string, string> values)
    {
        var all = Load(w);
        all[name] = values;
        Write(w, all);
    }

    public static void Delete(WallpaperInfo w, string name)
    {
        var all = Load(w);
        if (all.Remove(name)) Write(w, all);
    }
}
