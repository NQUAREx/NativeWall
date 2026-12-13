using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;
using NativeWall.Settings.Core;
using Windows.Globalization.NumberFormatting;
using Windows.UI;

namespace NativeWall.Settings.Pages;

// Элемент управления для одного параметра обоев: тип из wallpaper.ini → родной контрол WinUI.
internal sealed class ParamEditor
{
    private readonly Func<string> _get;
    private readonly Action<string> _set;
    private bool _silent;

    public Param Param { get; }
    public FrameworkElement Control { get; }
    public event Action? Changed;

    private ParamEditor(Param p, FrameworkElement control, Func<string> get, Action<string> set)
    {
        Param = p;
        Control = control;
        _get = get;
        _set = set;
    }

    public string Value
    {
        get => _get();
        set
        {
            _silent = true;
            try { _set(value); }
            finally { _silent = false; }
        }
    }

    private void Raise()
    {
        if (!_silent) Changed?.Invoke();
    }

    public static ParamEditor Create(Param p)
    {
        ParamEditor? ed = null;
        void Notify() => ed?.Raise();

        switch (p.Type)
        {
            case "bool":
            {
                var ts = new ToggleSwitch { OnContent = "Вкл.", OffContent = "Выкл.", MinWidth = 0 };
                ts.Toggled += (_, _) => Notify();
                ed = new ParamEditor(p, ts, () => ts.IsOn ? "1" : "0", v => ts.IsOn = v == "1" || v.Equals("true", StringComparison.OrdinalIgnoreCase));
                break;
            }
            case "choice":
            {
                var cb = new ComboBox { MinWidth = 220, ItemsSource = p.Options };
                cb.SelectionChanged += (_, _) => Notify();
                ed = new ParamEditor(p, cb,
                    () => cb.SelectedItem as string ?? p.Default,
                    v => cb.SelectedItem = p.Options.Contains(v) ? v : p.Options.FirstOrDefault());
                break;
            }
            case "color":
                ed = CreateColor(p, Notify);
                break;
            case "int":
            case "float":
                ed = CreateNumber(p, Notify);
                break;
            default:
            {
                var tb = new TextBox { Width = 240 };
                tb.TextChanged += (_, _) => Notify();
                ed = new ParamEditor(p, tb, () => tb.Text, v => tb.Text = v);
                break;
            }
        }
        return ed;
    }

    // Цвет: кнопка с образцом, по нажатию — системный ColorPicker во всплывающем окне.
    private static ParamEditor CreateColor(Param p, Action notify)
    {
        var swatch = new Border
        {
            Width = 22,
            Height = 22,
            CornerRadius = new CornerRadius(4),
            BorderThickness = new Thickness(1),
            BorderBrush = (Brush)Application.Current.Resources["ControlStrokeColorDefaultBrush"],
        };
        var hex = new TextBlock { VerticalAlignment = VerticalAlignment.Center, FontFamily = new FontFamily("Consolas") };
        var picker = new ColorPicker
        {
            IsAlphaEnabled = false,
            IsMoreButtonVisible = false,
            IsColorSliderVisible = true,
            IsColorChannelTextInputVisible = true,
            IsHexInputVisible = true,
            ColorSpectrumShape = ColorSpectrumShape.Ring,
        };
        var button = new Button
        {
            Padding = new Thickness(6, 5, 12, 5),
            Content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10, Children = { swatch, hex } },
            Flyout = new Flyout { Content = picker, Placement = FlyoutPlacementMode.Bottom },
        };
        string value = "#000000";
        void Show(Color c)
        {
            value = $"#{c.R:X2}{c.G:X2}{c.B:X2}";
            swatch.Background = new SolidColorBrush(c);
            hex.Text = value;
        }
        bool settingPicker = false;
        picker.ColorChanged += (_, e) =>
        {
            Show(e.NewColor);
            if (!settingPicker) notify();
        };
        return new ParamEditor(p, button, () => value, v =>
        {
            Color c = ParseColor(v);
            settingPicker = true;
            picker.Color = c;
            settingPicker = false;
            Show(c);
        });
    }

    private static Color ParseColor(string s)
    {
        s = s.Trim().TrimStart('#');
        uint v = uint.TryParse(s, System.Globalization.NumberStyles.HexNumber, null, out uint x) ? x : 0;
        return ColorHelper.FromArgb(255, (byte)(v >> 16), (byte)(v >> 8), (byte)v);
    }

    // Число: с диапазоном — ползунок + поле ввода, без диапазона — только поле.
    private static ParamEditor CreateNumber(Param p, Action notify)
    {
        bool isInt = p.Type == "int";
        double step = isInt ? 1 : NiceStep(p.Max - p.Min);
        int digits = isInt ? 0 : Math.Max(0, (int)Math.Round(-Math.Log10(step)));
        var box = new NumberBox
        {
            Width = 110,
            SmallChange = step,
            LargeChange = step * 10,
            SpinButtonPlacementMode = p.Ranged ? NumberBoxSpinButtonPlacementMode.Hidden : NumberBoxSpinButtonPlacementMode.Compact,
            ValidationMode = NumberBoxValidationMode.InvalidInputOverwritten,
            NumberFormatter = new DecimalFormatter
            {
                IntegerDigits = 1,
                FractionDigits = digits,
                NumberRounder = new IncrementNumberRounder { Increment = step, RoundingAlgorithm = RoundingAlgorithm.RoundHalfAwayFromZero },
            },
        };
        Slider? slider = null;
        if (p.Ranged)
        {
            box.Minimum = p.Min;
            box.Maximum = p.Max;
            slider = new Slider
            {
                Width = 220,
                Minimum = p.Min,
                Maximum = p.Max,
                StepFrequency = step,
                SmallChange = step,
                LargeChange = step * 10,
                VerticalAlignment = VerticalAlignment.Center,
            };
        }

        bool syncing = false;
        double current = 0;
        void SetBoth(double v, bool fromUser)
        {
            if (double.IsNaN(v)) v = current;
            if (p.Ranged) v = Math.Clamp(v, p.Min, p.Max);
            // Ползунок и поле ввода — по шагу; значение из файла (v не от пользователя) не трогаем, кроме int.
            if (isInt) v = Math.Round(v);
            else if (fromUser) v = Math.Round(Math.Round(v / step) * step, digits);
            current = v;
            syncing = true;
            if (slider != null && slider.Value != v) slider.Value = v;
            if (box.Value != v) box.Value = v;
            syncing = false;
            if (fromUser) notify();
        }
        box.ValueChanged += (_, e) => { if (!syncing) SetBoth(e.NewValue, true); };
        if (slider != null) slider.ValueChanged += (_, e) => { if (!syncing) SetBoth(e.NewValue, true); };

        FrameworkElement control = slider == null
            ? box
            : new StackPanel { Orientation = Orientation.Horizontal, Spacing = 12, Children = { slider, box } };
        return new ParamEditor(p, control,
            () => isInt ? ((long)Math.Round(current)).ToString() : Store.FormatNumber(current),
            v => SetBoth(Store.ParseNumber(v), false));
    }

    private static double NiceStep(double range)
    {
        if (range <= 0) return 0.01;
        if (range <= 5) return 0.01;
        if (range <= 50) return 0.1;
        return 1;
    }
}
