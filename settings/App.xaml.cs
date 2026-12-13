using Microsoft.UI.Xaml;
using NativeWall.Settings.Core;

namespace NativeWall.Settings;

public partial class App : Application
{
    private Mutex? _single;
    public static MainWindow? MainWindow { get; private set; }

    public App()
    {
        InitializeComponent();
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        // Одно окно настроек: второй запуск просит движок показать уже открытое.
        _single = new Mutex(true, @"Local\NativeWall.Settings", out bool first);
        if (!first)
        {
            Engine.Send(Engine.CmdShow);
            Exit();
            return;
        }

        Store.EnsureIni();
        Engine.Start();
        MainWindow = new MainWindow();
        MainWindow.Activate();
    }
}
