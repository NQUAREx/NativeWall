using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Navigation;
using NativeWall.Settings.Core;

namespace NativeWall.Settings.Pages;

// Параметры активных обоев: карточка на каждый параметр из [Params], группы — по комментариям «; --- …».
// Изменения применяются кнопкой «Применить»: движок пересоздаёт обои (пресеты Matrix подставляют свои значения).
public sealed partial class ParamsPage : Page
{
    private readonly List<ParamEditor> _editors = new();
    private Dictionary<string, string> _saved = new();
    private WallpaperInfo? _wallpaper;

    public ParamsPage()
    {
        InitializeComponent();
    }

    protected override void OnNavigatedTo(NavigationEventArgs e)
    {
        AppState.WallpapersChanged += Build;
        AppState.WallpaperReloaded += OnReloaded;
        Build();
    }

    protected override void OnNavigatedFrom(NavigationEventArgs e)
    {
        AppState.WallpapersChanged -= Build;
        AppState.WallpaperReloaded -= OnReloaded;
    }

    private bool Dirty => _editors.Any(ed => _saved.TryGetValue(ed.Param.Key, out var v) && v != ed.Value);

    private void Build()
    {
        var w = AppState.Active;
        bool same = w != null && _wallpaper != null && w.Id == _wallpaper.Id
                    && w.Params.Select(p => p.Key).SequenceEqual(_wallpaper.Params.Select(p => p.Key));
        _wallpaper = w;
        if (same)
        {
            if (!Dirty) LoadValues();
            return;
        }

        _editors.Clear();
        Cards.Children.Clear();
        Scroller.ChangeView(null, 0, null, true);
        if (w == null)
        {
            TitleText.Text = "Нет обоев";
            MetaText.Text = "";
            DescText.Text = "Положите папку с обоями в папку wallpapers.";
            SetButtons();
            return;
        }

        TitleText.Text = w.Name;
        MetaText.Text = (w.Author.Length > 0 ? "Автор: " + w.Author + "  ·  " : "") + w.TypeName + "  ·  папка " + w.Id;
        DescText.Text = w.Description;
        DescText.Visibility = w.Description.Length > 0 ? Visibility.Visible : Visibility.Collapsed;

        string? group = null;
        bool first = true;
        foreach (var p in w.Params)
        {
            if (p.Group != group || first)
            {
                group = p.Group;
                Cards.Children.Add(new TextBlock
                {
                    Text = group ?? "Параметры",
                    Style = (Style)Application.Current.Resources["SectionHeaderStyle"],
                    Margin = new Thickness(1, first ? 16 : 24, 0, 4),
                });
                first = false;
            }
            var ed = ParamEditor.Create(p);
            ed.Changed += SetButtons;
            _editors.Add(ed);
            Cards.Children.Add(Card(p, ed.Control));
        }

        if (_editors.Count == 0)
        {
            Cards.Children.Add(new TextBlock
            {
                Text = "У этих обоев нет настраиваемых параметров.",
                Style = (Style)Application.Current.Resources["SectionHeaderStyle"],
            });
        }
        LoadValues();
    }

    private static Border Card(Param p, FrameworkElement control)
    {
        var text = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        text.Children.Add(new TextBlock { Text = p.Label, TextWrapping = TextWrapping.Wrap });
        string hint = p.Ranged ? $"От {Store.FormatNumber(p.Min)} до {Store.FormatNumber(p.Max)}" : "";
        if (hint.Length > 0)
            text.Children.Add(new TextBlock { Text = hint, Style = (Style)Application.Current.Resources["CardDescriptionStyle"] });

        control.VerticalAlignment = VerticalAlignment.Center;
        control.HorizontalAlignment = HorizontalAlignment.Right;
        var grid = new Grid { ColumnSpacing = 24 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.Children.Add(text);
        Grid.SetColumn(control, 1);
        grid.Children.Add(control);
        ToolTipService.SetToolTip(text, p.Key);
        return new Border { Style = (Style)Application.Current.Resources["CardStyle"], Child = grid };
    }

    private void LoadValues()
    {
        if (_wallpaper == null) return;
        _saved = new Dictionary<string, string>();
        foreach (var ed in _editors)
        {
            ed.Value = Store.GetValue(_wallpaper, ed.Param);
            _saved[ed.Param.Key] = ed.Value;   // нормализованное значение, как его показывает контрол
        }
        SetButtons();
    }

    private void SetButtons()
    {
        bool dirty = Dirty;
        ApplyButton.IsEnabled = dirty;
        RevertButton.IsEnabled = dirty;
        ResetButton.IsEnabled = _editors.Count > 0;
    }

    // Движок перезагрузил обои (наше «Применить», правка wallpaper.ini, смена пресета): показать новые значения.
    private void OnReloaded()
    {
        if (!Dirty) LoadValues();
    }

    private void Apply_Click(object sender, RoutedEventArgs e)
    {
        if (_wallpaper == null) return;
        foreach (var ed in _editors) Store.Set(_wallpaper.Section, ed.Param.Key, ed.Value);
        Engine.Send(Engine.CmdReload);
        LoadValues();
    }

    private void Revert_Click(object sender, RoutedEventArgs e) => LoadValues();

    private async void Reset_Click(object sender, RoutedEventArgs e)
    {
        if (_wallpaper == null) return;
        var dlg = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = "Сбросить параметры?",
            Content = $"Все параметры обоев «{_wallpaper.Name}» вернутся к значениям из wallpaper.ini.",
            PrimaryButtonText = "Сбросить",
            CloseButtonText = "Отмена",
            DefaultButton = ContentDialogButton.Close,
        };
        if (await dlg.ShowAsync() != ContentDialogResult.Primary) return;
        Store.ClearSection(_wallpaper.Section);
        Engine.Send(Engine.CmdReload);
        LoadValues();
    }
}
