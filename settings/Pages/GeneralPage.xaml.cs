using System.Diagnostics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using Microsoft.UI.Xaml.Navigation;
using NativeWall.Settings.Core;

namespace NativeWall.Settings.Pages;

public sealed partial class GeneralPage : Page
{
    private bool _loading;

    public GeneralPage()
    {
        InitializeComponent();
        AppIcon.Source = new BitmapImage(new Uri(Path.Combine(AppContext.BaseDirectory, "Assets", "app.ico")));
        DataDirText.Text = Store.DataDir;
        string version = File.Exists(Engine.ExePath) ? FileVersionInfo.GetVersionInfo(Engine.ExePath).ProductVersion ?? "" : "";
        VersionText.Text = (version.Length > 0 ? "Версия " + version + "  ·  " : "") + "движок Direct3D 11, интерфейс WinUI 3";
    }

    protected override void OnNavigatedTo(NavigationEventArgs e)
    {
        _loading = true;
        AutostartSwitch.IsOn = Store.Autostart;
        CoveredSwitch.IsOn = Store.GetFlag("PauseWhenCovered", true);
        BatterySwitch.IsOn = Store.GetFlag("PauseOnBattery", false);
        SaverSwitch.IsOn = Store.GetFlag("PauseOnBatterySaver", true);
        _loading = false;
        AppState.EngineChanged += UpdateEngine;
        UpdateEngine();
    }

    protected override void OnNavigatedFrom(NavigationEventArgs e) => AppState.EngineChanged -= UpdateEngine;

    private void UpdateEngine() =>
        AdapterText.Text = AppState.Engine.IsOffline ? "Неизвестно: NativeWall не запущен" : AppState.Engine.Adapter + "  ·  самая экономичная (встроенная)";

    private void Autostart_Toggled(object sender, RoutedEventArgs e)
    {
        if (!_loading) Store.Autostart = AutostartSwitch.IsOn;
    }

    private void Flag_Toggled(object sender, RoutedEventArgs e)
    {
        if (_loading || sender is not ToggleSwitch ts || ts.Tag is not string key) return;
        Store.SetFlag(key, ts.IsOn);
        Engine.Send(Engine.CmdGeneral);
    }

    private void OpenLog_Click(object sender, RoutedEventArgs e) => WallpapersPage.Shell(Store.LogPath);

    private void OpenData_Click(object sender, RoutedEventArgs e) => WallpapersPage.Shell(Store.DataDir);

    private async void Exit_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = "Завершить NativeWall?",
            Content = "Живые обои остановятся, вернётся обычный фон рабочего стола. Запустить снова можно из меню «Пуск».",
            PrimaryButtonText = "Завершить",
            CloseButtonText = "Отмена",
            DefaultButton = ContentDialogButton.Close,
        };
        if (await dlg.ShowAsync() != ContentDialogResult.Primary) return;
        if (!Engine.Send(Engine.CmdExit)) App.MainWindow?.Close();
    }
}
