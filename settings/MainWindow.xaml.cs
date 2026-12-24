using System.Diagnostics;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Graphics;

namespace Tiling11.Settings;

public sealed partial class MainWindow : Window
{
    private AppConfig _config = AppConfig.Load();
    private DateTime _configStamp = AppConfig.LastWriteUtc();
    private readonly DispatcherQueueTimer _saveTimer;
    private bool _loading = true;  // XAML raises change events while the window is being built
    private ReleaseInfo? _availableRelease;
    private bool _updateBusy;

    public MainWindow(string? initialPage)
    {
        InitializeComponent();

        Title = Strings.Get("app_title");
        TitleText.Text = Strings.Get("app_title");
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(AppTitleBar);
        AppWindow.TitleBar.PreferredHeightOption = TitleBarHeightOption.Tall;
        SystemBackdrop = new MicaBackdrop();

        string assets = Path.Combine(AppContext.BaseDirectory, "Assets");
        AppWindow.SetIcon(Path.Combine(assets, "tiling11.ico"));
        TitleIcon.Source = new BitmapImage(new Uri(Path.Combine(assets, "tiling11.png")));
        AboutIcon.Source = new BitmapImage(new Uri(Path.Combine(assets, "tiling11.png")));

        SizeAndCenter();

        VersionText.Text = Strings.AppVersion;
        SourceLink.Content = "github.com/" + Updater.Repository;
        SourceLink.NavigateUri = new Uri(Updater.RepositoryUrl);
        LicenseLink.NavigateUri = new Uri(Updater.RepositoryUrl + "/blob/main/LICENSE");
        UpdateCard.Description = "";

        _saveTimer = DispatcherQueue.CreateTimer();
        _saveTimer.Interval = TimeSpan.FromMilliseconds(250);
        _saveTimer.IsRepeating = false;
        _saveTimer.Tick += (_, _) => SaveNow();

        BuildShortcutList();
        LoadIntoControls();
        RefreshEngineState();
        Activated += OnActivated;
        Closed += (_, _) =>
        {
            if (_recording >= 0) Engine.Send(Engine.HotkeysResume);
            if (_saveTimer.IsRunning)
            {
                _saveTimer.Stop();
                SaveNow();
            }
        };

        SelectPage(string.IsNullOrEmpty(initialPage) ? "general" : initialPage);
    }

    // ------------------------------------------------------------------
    // Window
    // ------------------------------------------------------------------
    private void SizeAndCenter()
    {
        nint hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        double scale = Native.GetDpiForWindow(hwnd) / 96.0;
        if (scale <= 0) scale = 1;
        var area = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
        int width = Math.Min((int)(1000 * scale), area.Width);
        int height = Math.Min((int)(760 * scale), area.Height);
        AppWindow.MoveAndResize(new RectInt32(
            area.X + (area.Width - width) / 2,
            area.Y + (area.Height - height) / 2,
            width,
            height));
    }

    private void OnActivated(object sender, WindowActivatedEventArgs args)
    {
        if (args.WindowActivationState == WindowActivationState.Deactivated) return;
        RefreshEngineState();
        // The engine can change the file too (tray menu "Pause tiling").
        var stamp = AppConfig.LastWriteUtc();
        if (stamp != _configStamp && !_saveTimer.IsRunning)
        {
            _config = AppConfig.Load();
            _configStamp = stamp;
            LoadIntoControls();
        }
    }

    private void RefreshEngineState()
    {
        bool running = Engine.IsRunning;
        EngineBar.IsOpen = !running;
        RetileButton.IsEnabled = running && _config.Enabled;
    }

    private async void StartEngine_Click(object sender, RoutedEventArgs e)
    {
        if (!Engine.Start()) return;
        for (int i = 0; i < 20 && !Engine.IsRunning; i++) await Task.Delay(100);
        RefreshEngineState();
    }

    // ------------------------------------------------------------------
    // Navigation
    // ------------------------------------------------------------------
    private void SelectPage(string tag)
    {
        foreach (var item in Nav.MenuItems.Concat(Nav.FooterMenuItems).OfType<NavigationViewItem>())
        {
            if ((string)item.Tag == tag)
            {
                Nav.SelectedItem = item;
                return;
            }
        }
        Nav.SelectedItem = Nav.MenuItems[0];
    }

    private void Nav_SelectionChanged(NavigationView sender, NavigationViewSelectionChangedEventArgs args)
    {
        if (args.SelectedItem is not NavigationViewItem item) return;
        string tag = (string)item.Tag;
        PageTitle.Text = item.Content as string ?? "";
        PageGeneral.Visibility = tag == "general" ? Visibility.Visible : Visibility.Collapsed;
        PageLayout.Visibility = tag == "layout" ? Visibility.Visible : Visibility.Collapsed;
        PageAnimations.Visibility = tag == "animations" ? Visibility.Visible : Visibility.Collapsed;
        PageGames.Visibility = tag == "games" ? Visibility.Visible : Visibility.Collapsed;
        PageExclusions.Visibility = tag == "exclusions" ? Visibility.Visible : Visibility.Collapsed;
        PageShortcuts.Visibility = tag == "shortcuts" ? Visibility.Visible : Visibility.Collapsed;
        PageAbout.Visibility = tag == "about" ? Visibility.Visible : Visibility.Collapsed;
        if (_recording >= 0) StopRecording();
        if (tag == "shortcuts") RefreshShortcutConflicts();
        if (tag == "about" && _availableRelease is null && !_updateBusy) _ = CheckForUpdatesAsync();
    }

    // ------------------------------------------------------------------
    // Settings <-> controls
    // ------------------------------------------------------------------
    private void LoadIntoControls()
    {
        _loading = true;
        try
        {
            EnabledToggle.IsOn = _config.Enabled;
            StartupToggle.IsOn = _config.StartWithWindows;
            TrayToggle.IsOn = _config.ShowTrayIcon;
            NewPosCombo.SelectedIndex = _config.NewWindowsFirst ? 1 : 0;
            RestoreMaxToggle.IsOn = _config.RestoreMaximized;
            DragSwapToggle.IsOn = _config.DragSwap;
            MaxWindowsBox.Value = _config.MaxWindows;

            LayoutCombo.SelectedIndex = _config.Layout;
            SmartFitToggle.IsOn = _config.SmartFit;
            RatioSlider.Value = _config.MasterRatio;
            GapBox.Value = _config.Gap;
            MarginTopBox.Value = _config.MarginTop;
            MarginBottomBox.Value = _config.MarginBottom;
            MarginLeftBox.Value = _config.MarginLeft;
            MarginRightBox.Value = _config.MarginRight;
            ReserveBox.Value = _config.AutoHideTaskbarEdge;

            AnimToggle.IsOn = _config.AnimationEnabled;
            AnimSlider.Value = _config.AnimationMs;

            FullscreenToggle.IsOn = _config.PauseFullscreen;
            GamesToggle.IsOn = _config.DetectGames;

            AutoCheckToggle.IsOn = _config.CheckUpdates;
            AutoInstallToggle.IsOn = _config.AutoInstallUpdates;

            HotkeysToggle.IsOn = _config.HotkeysEnabled;

            RebuildExclusions();
            UpdateDependentControls();
        }
        finally
        {
            _loading = false;
        }
    }

    private void UpdateDependentControls()
    {
        RatioText.Text = $"{(int)RatioSlider.Value}%";
        AnimText.Text = $"{(int)AnimSlider.Value} ms";
        AnimSlider.IsEnabled = AnimToggle.IsOn;
        RatioSlider.IsEnabled = LayoutCombo.SelectedIndex is not (2 or 3 or 4);  // Columns, Rows and Grid have no main window
        AutoInstallToggle.IsEnabled = AutoCheckToggle.IsOn;
        RetileButton.IsEnabled = Engine.IsRunning && EnabledToggle.IsOn;
        RefreshShortcuts();
    }

    private static int Num(NumberBox box, int fallback) =>
        double.IsNaN(box.Value) ? fallback : (int)Math.Round(Math.Clamp(box.Value, box.Minimum, box.Maximum));

    private void Commit()
    {
        if (_loading) return;
        var c = _config;
        c.Enabled = EnabledToggle.IsOn;
        c.StartWithWindows = StartupToggle.IsOn;
        c.ShowTrayIcon = TrayToggle.IsOn;
        c.NewWindowsFirst = NewPosCombo.SelectedIndex == 1;
        c.RestoreMaximized = RestoreMaxToggle.IsOn;
        c.DragSwap = DragSwapToggle.IsOn;
        c.MaxWindows = Num(MaxWindowsBox, c.MaxWindows);
        c.Layout = Math.Clamp(LayoutCombo.SelectedIndex, 0, 9);
        c.SmartFit = SmartFitToggle.IsOn;
        c.MasterRatio = (int)Math.Round(RatioSlider.Value);
        c.Gap = Num(GapBox, c.Gap);
        c.MarginTop = Num(MarginTopBox, c.MarginTop);
        c.MarginBottom = Num(MarginBottomBox, c.MarginBottom);
        c.MarginLeft = Num(MarginLeftBox, c.MarginLeft);
        c.MarginRight = Num(MarginRightBox, c.MarginRight);
        c.AutoHideTaskbarEdge = Num(ReserveBox, c.AutoHideTaskbarEdge);
        c.AnimationEnabled = AnimToggle.IsOn;
        c.AnimationMs = (int)Math.Round(AnimSlider.Value);
        c.PauseFullscreen = FullscreenToggle.IsOn;
        c.DetectGames = GamesToggle.IsOn;
        c.CheckUpdates = AutoCheckToggle.IsOn;
        c.AutoInstallUpdates = AutoInstallToggle.IsOn;
        c.HotkeysEnabled = HotkeysToggle.IsOn;
        UpdateDependentControls();
        _saveTimer.Stop();
        _saveTimer.Start();
    }

    private void SaveNow()
    {
        try
        {
            _config.Save();
            _configStamp = AppConfig.LastWriteUtc();
            Engine.Send(Engine.ReloadConfig);
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    private void OnToggled(object sender, RoutedEventArgs e) => Commit();

    private void OnSelectionChanged(object sender, SelectionChangedEventArgs e) => Commit();

    private void OnSliderChanged(object sender, RangeBaseValueChangedEventArgs e) => Commit();

    private void OnNumberChanged(NumberBox sender, NumberBoxValueChangedEventArgs args)
    {
        if (_loading) return;
        if (double.IsNaN(args.NewValue))
        {
            // Empty input: restore the previous value instead of saving nothing.
            sender.Value = double.IsNaN(args.OldValue) ? sender.Minimum : args.OldValue;
            return;
        }
        Commit();
    }

    private void Retile_Click(object sender, RoutedEventArgs e) => Engine.Send(Engine.Retile);

    // ------------------------------------------------------------------
    // Exclusions
    // ------------------------------------------------------------------
    private void RebuildExclusions()
    {
        ExcludedList.Children.Clear();
        foreach (var exe in _config.Excluded)
        {
            var remove = new Button { Content = Strings.Get("excl_remove"), Tag = exe };
            remove.Click += RemoveExclusion_Click;
            ExcludedList.Children.Add(new SettingCard { Header = exe, Action = remove });
        }
        ExcludedEmpty.Visibility = _config.Excluded.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
    }

    private static string NormalizeExe(string text)
    {
        var name = Path.GetFileName(text.Trim().Trim('"'));
        if (name.Length == 0) return "";
        if (!name.EndsWith(".exe", StringComparison.OrdinalIgnoreCase)) name += ".exe";
        return name.ToLowerInvariant();
    }

    private void AddExclusion(string text)
    {
        var exe = NormalizeExe(text);
        if (exe.Length == 0 || exe.Contains(';') || exe.Contains('=')) return;
        if (!_config.Excluded.Contains(exe, StringComparer.OrdinalIgnoreCase))
        {
            _config.Excluded.Add(exe);
            _config.Excluded.Sort(StringComparer.OrdinalIgnoreCase);
            RebuildExclusions();
            Commit();
        }
    }

    private void AddExclusion_Click(object sender, RoutedEventArgs e)
    {
        AddExclusion(ExcludeBox.Text);
        ExcludeBox.Text = "";
    }

    private void ExcludeBox_KeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key != Windows.System.VirtualKey.Enter) return;
        AddExclusion(ExcludeBox.Text);
        ExcludeBox.Text = "";
        e.Handled = true;
    }

    private void RemoveExclusion_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string exe }) return;
        _config.Excluded.RemoveAll(x => x.Equals(exe, StringComparison.OrdinalIgnoreCase));
        RebuildExclusions();
        Commit();
    }

    private void RunningFlyout_Opening(object sender, object e)
    {
        RunningFlyout.Items.Clear();
        int self = Environment.ProcessId;
        var names = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var p in Process.GetProcesses())
        {
            using (p)
            {
                try
                {
                    if (p.Id == self || p.MainWindowHandle == 0) continue;
                    var exe = (p.ProcessName + ".exe").ToLowerInvariant();
                    if (exe is "tiling11.exe" or "tiling11.settings.exe" or "explorer.exe" or "applicationframehost.exe") continue;
                    if (!_config.Excluded.Contains(exe, StringComparer.OrdinalIgnoreCase)) names.Add(exe);
                }
                catch (Exception ex) when (ex is InvalidOperationException or NotSupportedException
                                               or System.ComponentModel.Win32Exception) { }
            }
        }
        foreach (var name in names)
        {
            var item = new MenuFlyoutItem { Text = name };
            item.Click += (_, _) => AddExclusion(name);
            RunningFlyout.Items.Add(item);
        }
    }

    // ------------------------------------------------------------------
    // Keyboard shortcuts
    // ------------------------------------------------------------------
    private readonly List<Button> _shortcutButtons = new();
    private int _recording = -1;  // index of the shortcut being recorded, -1 when not recording

    private void BuildShortcutList()
    {
        for (int i = 0; i < Hotkeys.All.Length; i++)
        {
            var action = Hotkeys.All[i];
            var button = new Button { MinWidth = 240, Tag = i, HorizontalContentAlignment = HorizontalAlignment.Center };
            button.Click += ShortcutButton_Click;
            button.PreviewKeyDown += ShortcutButton_PreviewKeyDown;
            button.LostFocus += (_, _) =>
            {
                if (_recording >= 0 && ReferenceEquals(_shortcutButtons[_recording], button)) StopRecording();
            };
            _shortcutButtons.Add(button);
            ShortcutList.Children.Add(new SettingCard { Glyph = action.Glyph, Header = Strings.Get(action.TextKey), Action = button });
        }
    }

    private void RefreshShortcuts()
    {
        bool on = HotkeysToggle.IsOn;
        for (int i = 0; i < _shortcutButtons.Count; i++)
        {
            _shortcutButtons[i].IsEnabled = on;
            if (i != _recording) _shortcutButtons[i].Content = Hotkeys.Format(_config.Hotkeys[i]);
        }
        ShortcutResetButton.IsEnabled = on;
        if (!on)
        {
            ShortcutConflictBar.IsOpen = false;
            if (_recording >= 0) StopRecording();
        }
    }

    private void RefreshShortcutConflicts()
    {
        var failed = Hotkeys.ReadConflicts();
        var names = Hotkeys.All
            .Where((a, i) => failed.Contains(a.IniKey) && Hotkeys.Key(_config.Hotkeys[i]) != 0)
            .Select(a => Strings.Get(a.TextKey))
            .ToList();
        ShortcutConflictBar.Message = names.Count == 0 ? "" : Strings.Format("shortcut_conflict", string.Join(", ", names));
        ShortcutConflictBar.IsOpen = names.Count > 0 && HotkeysToggle.IsOn && Engine.IsRunning;
    }

    private async void CheckConflictsLater()
    {
        // The engine registers the shortcuts after it reloads the settings.
        await Task.Delay(900);
        RefreshShortcutConflicts();
    }

    private void ShortcutButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: int index }) return;
        if (_recording == index) return;
        if (_recording >= 0) StopRecording();
        _recording = index;
        _shortcutButtons[index].Content = Strings.Get("shortcut_press");
        ShortcutErrorBar.IsOpen = false;
        // While recording, the engine releases its shortcuts so that pressing one is not acted on.
        Engine.Send(Engine.HotkeysSuspend);
    }

    private void StopRecording()
    {
        if (_recording < 0) return;
        int index = _recording;
        _recording = -1;
        _shortcutButtons[index].Content = Hotkeys.Format(_config.Hotkeys[index]);
        Engine.Send(Engine.HotkeysResume);
        CheckConflictsLater();
    }

    private void ShowShortcutError(string message)
    {
        ShortcutErrorBar.Message = message;
        ShortcutErrorBar.IsOpen = true;
    }

    private void ShortcutButton_PreviewKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (_recording < 0 || sender is not Button { Tag: int index } || index != _recording) return;
        e.Handled = true;
        int vk = (int)e.Key;
        int mods = Hotkeys.CurrentModifiers();
        if (Hotkeys.IsModifierKey(vk)) return;  // wait for the main key
        if (mods == 0 && e.Key == Windows.System.VirtualKey.Escape)
        {
            StopRecording();
            return;
        }
        if (mods == 0 && e.Key is Windows.System.VirtualKey.Back or Windows.System.VirtualKey.Delete)
        {
            _config.Hotkeys[index] = 0;
            StopRecording();
            Commit();
            return;
        }
        if (vk is <= 0 or > 0xFE) return;
        int packed = Hotkeys.Make(mods, vk);
        string? problem = Hotkeys.Problem(packed);
        if (problem is not null)
        {
            ShowShortcutError(Strings.Get(problem));
            StopRecording();
            return;
        }
        for (int j = 0; j < _config.Hotkeys.Length; j++)
        {
            if (j != index && _config.Hotkeys[j] == packed)
            {
                ShowShortcutError(Strings.Format("shortcut_err_duplicate", Strings.Get(Hotkeys.All[j].TextKey)));
                StopRecording();
                return;
            }
        }
        _config.Hotkeys[index] = packed;
        StopRecording();
        Commit();
    }

    private void ResetShortcuts_Click(object sender, RoutedEventArgs e)
    {
        if (_recording >= 0) StopRecording();
        _config.Hotkeys = Hotkeys.Defaults();
        ShortcutErrorBar.IsOpen = false;
        Commit();
        CheckConflictsLater();
    }

    // ------------------------------------------------------------------
    // Updates
    // ------------------------------------------------------------------
    private void SetUpdateUi(string status, bool busy, string? buttonKey)
    {
        UpdateCard.Description = status;
        UpdateRing.IsActive = busy;
        UpdateRing.Visibility = busy ? Visibility.Visible : Visibility.Collapsed;
        UpdateButton.Visibility = buttonKey is null ? Visibility.Collapsed : Visibility.Visible;
        if (buttonKey is not null)
        {
            UpdateButton.Content = Strings.Get(buttonKey);
            UpdateButton.Style = buttonKey == "upd_install"
                ? (Style)Application.Current.Resources["AccentButtonStyle"]
                : (Style)Application.Current.Resources["DefaultButtonStyle"];
        }
    }

    private async Task CheckForUpdatesAsync()
    {
        if (_updateBusy) return;
        _updateBusy = true;
        SetUpdateUi(Strings.Get("upd_checking"), true, null);
        try
        {
            var release = await Updater.GetLatestAsync();
            if (release is not null && Updater.IsNewer(release.Version))
            {
                _availableRelease = release;
                SetUpdateUi(Strings.Format("upd_available", release.Version), false, "upd_install");
            }
            else
            {
                _availableRelease = null;
                SetUpdateUi(Strings.Get("upd_uptodate"), false, "upd_check");
            }
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or System.Text.Json.JsonException
                                       or KeyNotFoundException or InvalidOperationException)
        {
            SetUpdateUi(Strings.Get("upd_error"), false, "upd_check");
        }
        finally
        {
            _updateBusy = false;
        }
    }

    private async Task InstallUpdateAsync(ReleaseInfo release)
    {
        if (_updateBusy) return;
        _updateBusy = true;
        SetUpdateUi(Strings.Get("upd_downloading"), true, null);
        try
        {
            var progress = new Progress<double>(p =>
                UpdateCard.Description = $"{Strings.Get("upd_downloading")} {(int)(p * 100)}%");
            string path = await Updater.DownloadAsync(release, progress);
            if (_saveTimer.IsRunning)
            {
                _saveTimer.Stop();
                SaveNow();
            }
            SetUpdateUi(Strings.Get("upd_installing"), true, null);
            Updater.LaunchInstaller(path);
            await Task.Delay(500);
            Application.Current.Exit();
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or IOException
                                       or InvalidDataException or UnauthorizedAccessException
                                       or System.ComponentModel.Win32Exception)
        {
            _updateBusy = false;
            SetUpdateUi(Strings.Get("upd_failed"), false, "upd_install");
        }
    }

    private void UpdateButton_Click(object sender, RoutedEventArgs e)
    {
        if (_availableRelease is { } release)
        {
            _ = InstallUpdateAsync(release);
        }
        else
        {
            _ = CheckForUpdatesAsync();
        }
    }
}
