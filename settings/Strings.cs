using System.Globalization;
using Microsoft.UI.Xaml.Markup;

namespace Tiling11.Settings;

/// <summary>
/// Localized strings. The language follows the Windows display language and falls back to
/// English when it is not one of the supported languages. There is intentionally no way to
/// pick a different language. The rules match engine/i18n.cpp.
/// </summary>
internal static partial class Strings
{
    private static Dictionary<string, string>? _current;

    private static Dictionary<string, string> Current => _current ??= Table[DetectLanguage()];

    public static string Get(string key) =>
        Current.TryGetValue(key, out var value) ? value :
        Table["en"].TryGetValue(key, out var english) ? english : key;

    public static string Format(string key, string arg0) => Get(key).Replace("{0}", arg0);

    internal static string DetectLanguage() => MapLanguage(CultureInfo.CurrentUICulture.Name);

    internal static string MapLanguage(string name)
    {
        name = name.Replace('_', '-').ToLowerInvariant();
        bool Starts(string prefix) => name == prefix || name.StartsWith(prefix + "-", StringComparison.Ordinal);

        if (Starts("zh"))
        {
            bool traditional = name.Contains("hant") || name.Contains("-tw") || name.Contains("-hk") || name.Contains("-mo");
            return traditional ? "zh_TW" : "zh_CN";
        }
        if (Starts("pt")) return "pt_BR";
        foreach (var code in new[] { "it", "cs", "de", "es", "fr", "ja", "ko", "pl", "ru", "tr" })
        {
            if (Starts(code)) return code;
        }
        return "en";
    }
}

/// <summary>XAML markup extension: <c>Text="{l:Tr Key=nav_general}"</c>.</summary>
[MarkupExtensionReturnType(ReturnType = typeof(string))]
public sealed partial class Tr : MarkupExtension
{
    public string Key { get; set; } = "";

    protected override object ProvideValue() => Strings.Get(Key);
}
