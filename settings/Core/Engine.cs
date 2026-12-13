using System.Diagnostics;
using System.Runtime.InteropServices;

namespace NativeWall.Settings.Core;

// Связь с движком NativeWall.exe: команды через WM_COPYDATA его скрытому окну (протокол описан в src\app.h).
internal static class Engine
{
    public const int CmdActivate = 1, CmdReload = 2, CmdPause = 3, CmdGeneral = 4,
                     CmdSubscribe = 5, CmdUnsubscribe = 6, CmdExit = 7, CmdShow = 8;
    public const int MsgState = 100;

    private const string CtlClass = "NativeWallCtl";

    // Программа лежит в папке движка: <папка>\settings\NativeWall.Settings.exe.
    public static string Dir { get; } = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, ".."));
    public static string ExePath => Path.Combine(Dir, "NativeWall.exe");
    public static string WallpapersDir => Path.Combine(Dir, "wallpapers");

    public static nint Window => Native.FindWindowW(CtlClass, null);
    public static bool IsRunning => Window != 0;

    // Синхронно: когда вызов вернулся, движок уже применил команду (и записал settings.ini).
    public static bool Send(int cmd, string arg = "", nint from = 0, uint timeoutMs = 10000)
    {
        nint w = Window;
        if (w == 0) return false;
        nint mem = Marshal.StringToHGlobalUni(arg);
        try
        {
            var cd = new Native.COPYDATASTRUCT { dwData = cmd, cbData = (arg.Length + 1) * 2, lpData = mem };
            return Native.SendMessageTimeoutW(w, Native.WM_COPYDATA, from, ref cd, Native.SMTO_ABORTIFHUNG, timeoutMs, out _) != 0;
        }
        finally
        {
            Marshal.FreeHGlobal(mem);
        }
    }

    public static bool Start()
    {
        if (IsRunning) return true;
        if (!File.Exists(ExePath)) return false;
        try
        {
            Process.Start(new ProcessStartInfo(ExePath, "/background") { WorkingDirectory = Dir, UseShellExecute = false });
        }
        catch
        {
            return false;
        }
        for (int i = 0; i < 50 && !IsRunning; ++i) Thread.Sleep(100);
        return IsRunning;
    }
}

// Состояние движка, как он его присылает (см. UiSendState в src\main.cpp).
internal sealed record EngineState(string State, bool UserPaused, string Active, int Generation,
                                   bool WallpapersChanged, string Adapter, string Detail)
{
    public static readonly EngineState Offline = new("offline", false, "", -1, false, "—", "");

    public bool IsOffline => State == "offline";
    public bool IsError => State == "error";
    public bool IsPaused => State == "paused";

    public static EngineState Parse(string s)
    {
        var map = new Dictionary<string, string>();
        string detail = "";
        int pos = 0;
        while (pos < s.Length)
        {
            int nl = s.IndexOf('\n', pos);
            string line = nl < 0 ? s[pos..] : s[pos..nl];
            int eq = line.IndexOf('=');
            if (eq > 0)
            {
                string key = line[..eq];
                if (key == "detail") { detail = s[(pos + eq + 1)..]; break; }
                map[key] = line[(eq + 1)..];
            }
            if (nl < 0) break;
            pos = nl + 1;
        }
        string Get(string k) => map.TryGetValue(k, out var v) ? v : "";
        return new EngineState(Get("state"), Get("userPaused") == "1", Get("active"),
                               int.TryParse(Get("generation"), out int g) ? g : 0,
                               Get("wallpapersChanged") == "1", Get("adapter"), detail.Trim());
    }
}
