using System.Diagnostics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Navigation;
using NativeWall.Settings.Core;

namespace NativeWall.Settings.Pages;

public sealed class WallpaperItem
{
    internal WallpaperItem(WallpaperInfo w, bool active)
    {
        Id = w.Id;
        Name = w.Name;
        Description = w.Description;
        Glyph = w.IsPlugin ? "" : "";
        Meta = w.TypeName + (w.Author.Length > 0 ? "  ·  " + w.Author : "") + "  ·  папка " + w.Id;
        ActiveVisibility = active ? Visibility.Visible : Visibility.Collapsed;
    }

    public string Id { get; }
    public string Name { get; }
    public string Description { get; }
    public string Glyph { get; }
    public string Meta { get; }
    public Visibility ActiveVisibility { get; }
}

public sealed partial class WallpapersPage : Page
{
    private bool _filling;

    public WallpapersPage()
    {
        InitializeComponent();
    }

    protected override void OnNavigatedTo(NavigationEventArgs e)
    {
        AppState.WallpapersChanged += Fill;
        Fill();
    }

    protected override void OnNavigatedFrom(NavigationEventArgs e) => AppState.WallpapersChanged -= Fill;

    private void Fill()
    {
        _filling = true;
        var active = AppState.Active;
        var items = AppState.Wallpapers.Select(w => new WallpaperItem(w, w == active)).ToList();
        List.ItemsSource = items;
        List.SelectedItem = items.FirstOrDefault(i => i.Id == active?.Id);
        List.Visibility = items.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        EmptyCard.Visibility = items.Count > 0 ? Visibility.Collapsed : Visibility.Visible;
        ConfigureButton.IsEnabled = active?.Params.Count > 0;
        _filling = false;
    }

    private void List_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_filling || List.SelectedItem is not WallpaperItem item || item.Id == AppState.Active?.Id) return;
        if (!Engine.Send(Engine.CmdActivate, item.Id))
        {
            // Движок не запущен: запоминаем выбор, он применится при запуске.
            Store.Set("General", "Wallpaper", item.Id);
        }
        Fill();
    }

    private void Configure_Click(object sender, RoutedEventArgs e) => App.MainWindow?.ShowParams();

    private void OpenFolder_Click(object sender, RoutedEventArgs e) => Shell(Engine.WallpapersDir);

    private void Refresh_Click(object sender, RoutedEventArgs e)
    {
        Engine.Send(Engine.CmdReload);
        AppState.Rescan();
    }

    private void Readme_Click(object sender, RoutedEventArgs e) => Shell(Path.Combine(Engine.Dir, "README.md"));

    internal static void Shell(string path)
    {
        try { Process.Start(new ProcessStartInfo(path) { UseShellExecute = true }); }
        catch { }
    }
}
