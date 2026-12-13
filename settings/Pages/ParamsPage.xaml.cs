using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Navigation;
using NativeWall.Settings.Core;

namespace NativeWall.Settings.Pages;

// Параметры активных обоев: карточка на каждый параметр из [Params], группы — по комментариям «; --- …»,
// подсказки — из [Help]. Изменения применяются кнопкой «Применить»: движок пересоздаёт обои
// (пресеты Matrix подставляют свои значения). Сверху — свои пресеты пользователя (UserPresets).
public sealed partial class ParamsPage : Page
{
    // Ключ в секции обоев: значения применены целым набором (свой пресет пользователя), модулю со своими
    // пресетами (Matrix) нельзя заменять их значениями встроенного пресета. Модуль удаляет ключ, прочитав его.
    private const string ExplicitKey = "_Explicit";

    private readonly List<ParamEditor> _editors = new();
    private Dictionary<string, string> _saved = new();
    private WallpaperInfo? _wallpaper;
    private bool _presetSilent;
    private bool _explicit;          // в редакторы загружен свой пресет и ещё не применён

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
        bool sameId = w != null && _wallpaper != null && w.Id == _wallpaper.Id;
        _wallpaper = w;
        if (same)
        {
            if (!Dirty) LoadValues();
            return;
        }

        _editors.Clear();
        Cards.Children.Clear();
        _explicit = false;
        Scroller.ChangeView(null, 0, null, true);
        if (w == null)
        {
            TitleText.Text = "Нет обоев";
            MetaText.Text = "";
            DescText.Text = "Положите папку с обоями в папку wallpapers.";
            PresetsCard.Visibility = Visibility.Collapsed;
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
        PresetsCard.Visibility = _editors.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        RefreshPresets(sameId ? PresetBox.SelectedItem as string : null);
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

        var card = new Border { Style = (Style)Application.Current.Resources["CardStyle"], Child = grid };
        ToolTipService.SetToolTip(card, HelpTip(p));
        return card;
    }

    // Подсказка карточки: описание из [Help] и ключ параметра (по нему его ищут в wallpaper.ini).
    private static FrameworkElement HelpTip(Param p)
    {
        var panel = new StackPanel { Spacing = 4 };
        panel.Children.Add(new TextBlock { Text = p.Help.Length > 0 ? p.Help : p.Label, TextWrapping = TextWrapping.Wrap });
        panel.Children.Add(new TextBlock
        {
            Text = "Ключ: " + p.Key + (p.Ranged ? $"  ·  {Store.FormatNumber(p.Min)} … {Store.FormatNumber(p.Max)}" : "")
                   + (p.Default.Length > 0 ? "  ·  по умолчанию " + p.Default : ""),
            Style = (Style)Application.Current.Resources["CardDescriptionStyle"],
        });
        return panel;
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
        DeletePresetButton.IsEnabled = PresetBox.SelectedItem is string;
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
        if (_explicit && _wallpaper.IsPlugin) Store.Set(_wallpaper.Section, ExplicitKey, "1");
        _explicit = false;
        Engine.Send(Engine.CmdReload);
        LoadValues();
    }

    private void Revert_Click(object sender, RoutedEventArgs e)
    {
        _explicit = false;
        SelectPreset(null);
        LoadValues();
    }

    private async void Reset_Click(object sender, RoutedEventArgs e)
    {
        if (_wallpaper == null) return;
        var dlg = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = "Сбросить параметры?",
            Content = $"Все параметры обоев «{_wallpaper.Name}» вернутся к значениям из wallpaper.ini. Свои пресеты останутся.",
            PrimaryButtonText = "Сбросить",
            CloseButtonText = "Отмена",
            DefaultButton = ContentDialogButton.Close,
        };
        if (await dlg.ShowAsync() != ContentDialogResult.Primary) return;
        _explicit = false;
        SelectPreset(null);
        Store.ClearSection(_wallpaper.Section);
        Engine.Send(Engine.CmdReload);
        LoadValues();
    }

    // ------------------------------------------------------------ свои пресеты
    private void RefreshPresets(string? select)
    {
        if (_wallpaper == null) return;
        var names = UserPresets.Load(_wallpaper).Keys.ToList();
        _presetSilent = true;
        PresetBox.ItemsSource = names;
        PresetBox.SelectedItem = select != null && names.Contains(select) ? select : null;
        PresetBox.PlaceholderText = names.Count == 0 ? "Пока нет пресетов" : "Выберите пресет";
        _presetSilent = false;
        SetButtons();
    }

    private void SelectPreset(string? name)
    {
        _presetSilent = true;
        PresetBox.SelectedItem = name;
        _presetSilent = false;
        SetButtons();
    }

    // Выбор пресета подставляет его значения в редакторы; применяет их кнопка «Применить».
    private void PresetBox_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_presetSilent || _wallpaper == null || PresetBox.SelectedItem is not string name)
        {
            SetButtons();
            return;
        }
        if (!UserPresets.Load(_wallpaper).TryGetValue(name, out var values)) return;
        foreach (var ed in _editors)
            if (values.TryGetValue(ed.Param.Key, out var v)) ed.Value = v;
        _explicit = true;
        SetButtons();
    }

    private async void SavePreset_Click(object sender, RoutedEventArgs e)
    {
        if (_wallpaper == null || _editors.Count == 0) return;
        var existing = UserPresets.Load(_wallpaper);
        var nameBox = new TextBox
        {
            Header = "Название",
            PlaceholderText = "Например: Спокойный вечер",
            Text = PresetBox.SelectedItem as string ?? "",
            MaxLength = 60,
        };
        var warn = new TextBlock
        {
            Text = "Пресет с таким названием уже есть — он будет перезаписан.",
            Style = (Style)Application.Current.Resources["CardDescriptionStyle"],
        };
        var dlg = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = "Сохранить пресет",
            Content = new StackPanel
            {
                Spacing = 8,
                MinWidth = 320,
                Children =
                {
                    new TextBlock { Text = "В пресет попадут текущие значения всех параметров, в том числе ещё не применённые.", TextWrapping = TextWrapping.Wrap },
                    nameBox,
                    warn,
                },
            },
            PrimaryButtonText = "Сохранить",
            CloseButtonText = "Отмена",
            DefaultButton = ContentDialogButton.Primary,
        };
        void Validate()
        {
            string n = nameBox.Text.Trim();
            dlg.IsPrimaryButtonEnabled = n.Length > 0;
            warn.Visibility = existing.ContainsKey(n) ? Visibility.Visible : Visibility.Collapsed;
        }
        nameBox.TextChanged += (_, _) => Validate();
        Validate();
        nameBox.Loaded += (_, _) => { nameBox.Focus(FocusState.Programmatic); nameBox.SelectAll(); };
        if (await dlg.ShowAsync() != ContentDialogResult.Primary) return;

        string name = nameBox.Text.Trim();
        if (name.Length == 0) return;
        var values = _editors.ToDictionary(ed => ed.Param.Key, ed => ed.Value);
        try
        {
            UserPresets.Save(_wallpaper, name, values);
        }
        catch (Exception ex)
        {
            await new ContentDialog
            {
                XamlRoot = XamlRoot,
                Title = "Не удалось сохранить пресет",
                Content = ex.Message,
                CloseButtonText = "ОК",
            }.ShowAsync();
            return;
        }
        RefreshPresets(name);
    }

    private async void DeletePreset_Click(object sender, RoutedEventArgs e)
    {
        if (_wallpaper == null || PresetBox.SelectedItem is not string name) return;
        var dlg = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = "Удалить пресет?",
            Content = $"Пресет «{name}» будет удалён. Текущие настройки обоев не изменятся.",
            PrimaryButtonText = "Удалить",
            CloseButtonText = "Отмена",
            DefaultButton = ContentDialogButton.Close,
        };
        if (await dlg.ShowAsync() != ContentDialogResult.Primary) return;
        UserPresets.Delete(_wallpaper, name);
        RefreshPresets(null);
    }
}
