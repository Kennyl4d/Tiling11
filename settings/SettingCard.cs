using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Markup;

namespace Tiling11.Settings;

/// <summary>A Windows 11 Settings style row: icon, title, description and a control on the right.</summary>
[ContentProperty(Name = nameof(Action))]
public sealed partial class SettingCard : UserControl
{
    private readonly FontIcon _icon = new() { FontSize = 20, VerticalAlignment = VerticalAlignment.Center, Visibility = Visibility.Collapsed };
    private readonly TextBlock _header = new() { TextWrapping = TextWrapping.Wrap };
    private readonly TextBlock _description = new() { Visibility = Visibility.Collapsed };
    private readonly ContentPresenter _action = new() { VerticalAlignment = VerticalAlignment.Center, HorizontalAlignment = HorizontalAlignment.Right };

    public SettingCard()
    {
        _description.Style = (Style)Application.Current.Resources["CardDescriptionStyle"];

        var text = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Spacing = 2 };
        text.Children.Add(_header);
        text.Children.Add(_description);

        var grid = new Grid { ColumnSpacing = 16 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(_icon, 0);
        Grid.SetColumn(text, 1);
        Grid.SetColumn(_action, 2);
        grid.Children.Add(_icon);
        grid.Children.Add(text);
        grid.Children.Add(_action);

        Content = new Border
        {
            Style = (Style)Application.Current.Resources["CardBorderStyle"],
            Child = grid,
        };
    }

    public string Header
    {
        get => _header.Text;
        set => _header.Text = value;
    }

    public string Description
    {
        get => _description.Text;
        set
        {
            _description.Text = value;
            _description.Visibility = string.IsNullOrEmpty(value) ? Visibility.Collapsed : Visibility.Visible;
        }
    }

    public string Glyph
    {
        get => _icon.Glyph;
        set
        {
            _icon.Glyph = value;
            _icon.Visibility = string.IsNullOrEmpty(value) ? Visibility.Collapsed : Visibility.Visible;
        }
    }

    public object? Action
    {
        get => _action.Content;
        set => _action.Content = value;
    }
}
