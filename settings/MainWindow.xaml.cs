using System.Runtime.InteropServices;
using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Animation;
using Microsoft.UI.Xaml.Media.Imaging;
using NativeWall.Settings.Core;
using NativeWall.Settings.Pages;
using Windows.Graphics;

namespace NativeWall.Settings;

public sealed partial class MainWindow : Window
{
    private readonly nint _hwnd;
    private readonly Native.SubclassProc _subclass;   // держим ссылку: иначе делегат соберёт GC
    private readonly DispatcherQueueTimer _watchdog;

    public MainWindow()
    {
        InitializeComponent();

        string icon = Path.Combine(AppContext.BaseDirectory, "Assets", "app.ico");
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(AppTitleBar);
        AppWindow.SetIcon(icon);
        AppWindow.Title = "NativeWall";
        TitleIcon.ImageSource = new BitmapImage(new Uri(icon));

        _hwnd = Win32Interop.GetWindowFromWindowId(AppWindow.Id);
        double scale = Native.GetDpiForWindow(_hwnd) / 96.0;
        if (AppWindow.Presenter is OverlappedPresenter p)
        {
            p.PreferredMinimumWidth = (int)(760 * scale);
            p.PreferredMinimumHeight = (int)(520 * scale);
        }
        var size = new SizeInt32((int)(1040 * scale), (int)(760 * scale));
        var area = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
        size.Width = Math.Min(size.Width, area.Width);
        size.Height = Math.Min(size.Height, area.Height);
        AppWindow.MoveAndResize(new RectInt32(area.X + (area.Width - size.Width) / 2,
                                              area.Y + (area.Height - size.Height) / 2, size.Width, size.Height));

        // Состояние от движка приходит сообщением WM_COPYDATA в это окно.
        _subclass = WindowProc;
        Native.SetWindowSubclass(_hwnd, _subclass, 1, 0);

        AppState.EngineChanged += UpdateStatus;
        Closed += (_, _) =>
        {
            _watchdog?.Stop();
            Engine.Send(Engine.CmdUnsubscribe, from: _hwnd, timeoutMs: 1000);
        };

        // Движок могли закрыть из трея или запустить снова — проверяем раз в пару секунд.
        _watchdog = DispatcherQueue.CreateTimer();
        _watchdog.Interval = TimeSpan.FromSeconds(2);
        _watchdog.Tick += (_, _) =>
        {
            if (!Engine.IsRunning) AppState.SetOffline();
            else if (AppState.Engine.IsOffline) Subscribe();
        };
        _watchdog.Start();

        Nav.SelectedItem = Nav.MenuItems[0];
        Subscribe();
        UpdateStatus();
    }

    private void Subscribe() => Engine.Send(Engine.CmdSubscribe, from: _hwnd, timeoutMs: 3000);

    public void ShowParams() => Nav.SelectedItem = Nav.MenuItems[1];

    private nint WindowProc(nint hwnd, uint msg, nint wParam, nint lParam, nuint id, nint refData)
    {
        if (msg == Native.WM_COPYDATA)
        {
            var cd = Marshal.PtrToStructure<Native.COPYDATASTRUCT>(lParam);
            if (cd.dwData == Engine.MsgState && cd.lpData != 0)
            {
                string text = Marshal.PtrToStringUni(cd.lpData, cd.cbData / 2).TrimEnd('\0');
                // Сообщение может прийти, пока мы сами ждём ответа движка: обрабатываем позже, в очереди окна.
                DispatcherQueue.TryEnqueue(() => AppState.OnEngineState(EngineState.Parse(text)));
            }
            return 1;
        }
        return Native.DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    private void Nav_SelectionChanged(NavigationView sender, NavigationViewSelectionChangedEventArgs args)
    {
        Type page = (args.SelectedItem as NavigationViewItem)?.Tag switch
        {
            "params" => typeof(ParamsPage),
            "general" => typeof(GeneralPage),
            _ => typeof(WallpapersPage),
        };
        if (ContentFrame.CurrentSourcePageType != page)
            ContentFrame.Navigate(page, null, new EntranceNavigationTransitionInfo());
    }

    private void UpdateStatus()
    {
        var s = AppState.Engine;
        StatusButton.Visibility = Visibility.Visible;
        if (s.IsOffline)
        {
            StatusBar.Severity = InfoBarSeverity.Warning;
            StatusBar.Title = "NativeWall не запущен";
            StatusBar.Message = "Обои не рисуются, пока движок выключен.";
            StatusButton.Content = "Запустить";
        }
        else if (s.IsError)
        {
            StatusBar.Severity = InfoBarSeverity.Error;
            StatusBar.Title = "Ошибка обоев";
            StatusBar.Message = s.Detail;
            StatusButton.Content = "Перезагрузить";
        }
        else if (s.IsPaused)
        {
            StatusBar.Severity = InfoBarSeverity.Informational;
            StatusBar.Title = s.UserPaused ? "Пауза" : "Пауза автоматически";
            string reason = s.Detail.StartsWith("пауза: ") ? s.Detail["пауза: ".Length..] : "";
            StatusBar.Message = s.UserPaused ? "Обои остановлены вручную." : Capitalize(reason);
            StatusButton.Content = s.UserPaused ? "Продолжить" : "Пауза";
        }
        else
        {
            StatusBar.Severity = InfoBarSeverity.Success;
            StatusBar.Title = "Работает";
            StatusBar.Message = s.Adapter;
            StatusButton.Content = "Пауза";
        }
    }

    private static string Capitalize(string s) => s.Length > 0 ? char.ToUpper(s[0]) + s[1..] : s;

    private void StatusButton_Click(object sender, RoutedEventArgs e)
    {
        var s = AppState.Engine;
        if (s.IsOffline)
        {
            if (Engine.Start()) Subscribe();
        }
        else if (s.IsError)
        {
            Engine.Send(Engine.CmdReload);
        }
        else
        {
            Engine.Send(Engine.CmdPause, s.UserPaused ? "0" : "1");
        }
    }
}
