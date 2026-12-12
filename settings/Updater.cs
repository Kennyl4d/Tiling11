using System.Diagnostics;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text.Json;

namespace Tiling11.Settings;

internal sealed record ReleaseInfo(string Version, string SetupName, string SetupUrl, string SumsUrl);

/// <summary>
/// Self-updater. Reads the latest GitHub release, downloads the installer, verifies it against
/// the SHA256SUMS file published with the release and runs it silently: the installer closes
/// Tiling11, replaces the files and starts it again, with no window and no user interaction.
/// </summary>
internal static class Updater
{
    public const string Repository = "Kennyl4d/Tiling11";
    public const string RepositoryUrl = "https://github.com/" + Repository;
    private const string LatestApi = "https://api.github.com/repos/" + Repository + "/releases/latest";

    private static readonly HttpClient Http = CreateClient();

    private static HttpClient CreateClient()
    {
        var client = new HttpClient { Timeout = TimeSpan.FromMinutes(5) };
        client.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("Tiling11", Strings.AppVersion));
        return client;
    }

    public static bool IsNewer(string remote) =>
        System.Version.TryParse(remote, out var r) && System.Version.TryParse(Strings.AppVersion, out var l) && r > l;

    /// <summary>Returns the latest published release, or null when it has no usable installer.</summary>
    public static async Task<ReleaseInfo?> GetLatestAsync(CancellationToken ct = default)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, LatestApi);
        request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
        using var response = await Http.SendAsync(request, ct).ConfigureAwait(false);
        response.EnsureSuccessStatusCode();
        await using var stream = await response.Content.ReadAsStreamAsync(ct).ConfigureAwait(false);
        using var doc = await JsonDocument.ParseAsync(stream, cancellationToken: ct).ConfigureAwait(false);
        var root = doc.RootElement;
        var tag = root.GetProperty("tag_name").GetString() ?? "";
        var version = tag.TrimStart('v', 'V');

        string? setupName = null, setupUrl = null, sumsUrl = null;
        foreach (var asset in root.GetProperty("assets").EnumerateArray())
        {
            var name = asset.GetProperty("name").GetString() ?? "";
            var url = asset.GetProperty("browser_download_url").GetString() ?? "";
            if (name.Equals($"Tiling11-{version}-Setup.exe", StringComparison.OrdinalIgnoreCase))
            {
                setupName = name;
                setupUrl = url;
            }
            else if (name.Equals("SHA256SUMS", StringComparison.OrdinalIgnoreCase))
            {
                sumsUrl = url;
            }
        }
        if (setupName is null || setupUrl is null || sumsUrl is null) return null;
        return new ReleaseInfo(version, setupName, setupUrl, sumsUrl);
    }

    /// <summary>Downloads and verifies the installer. Returns its local path.</summary>
    public static async Task<string> DownloadAsync(ReleaseInfo release, IProgress<double>? progress, CancellationToken ct = default)
    {
        var dir = Path.Combine(Path.GetTempPath(), "Tiling11-update");
        Directory.CreateDirectory(dir);
        var target = Path.Combine(dir, release.SetupName);

        var sums = await Http.GetStringAsync(release.SumsUrl, ct).ConfigureAwait(false);
        string? expected = null;
        foreach (var line in sums.Split('\n'))
        {
            var parts = line.Trim().Split((char[]?)null, 2, StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length == 2 && parts[1].TrimStart('*').Equals(release.SetupName, StringComparison.OrdinalIgnoreCase))
            {
                expected = parts[0].ToLowerInvariant();
            }
        }
        if (expected is null) throw new InvalidDataException("Installer checksum not published.");

        using (var response = await Http.GetAsync(release.SetupUrl, HttpCompletionOption.ResponseHeadersRead, ct).ConfigureAwait(false))
        {
            response.EnsureSuccessStatusCode();
            long? total = response.Content.Headers.ContentLength;
            await using var input = await response.Content.ReadAsStreamAsync(ct).ConfigureAwait(false);
            await using var output = new FileStream(target, FileMode.Create, FileAccess.Write, FileShare.None, 81920, useAsync: true);
            var buffer = new byte[81920];
            long done = 0;
            int read;
            while ((read = await input.ReadAsync(buffer, ct).ConfigureAwait(false)) > 0)
            {
                await output.WriteAsync(buffer.AsMemory(0, read), ct).ConfigureAwait(false);
                done += read;
                if (total > 0) progress?.Report((double)done / total.Value);
            }
        }

        string actual;
        await using (var file = File.OpenRead(target))
        {
            actual = Convert.ToHexString(await SHA256.HashDataAsync(file, ct).ConfigureAwait(false)).ToLowerInvariant();
        }
        if (actual != expected)
        {
            File.Delete(target);
            throw new InvalidDataException("Installer checksum mismatch.");
        }
        return target;
    }

    /// <summary>Starts the installer in silent mode. The caller should exit right after.</summary>
    public static void LaunchInstaller(string path)
    {
        var info = new ProcessStartInfo(path, "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-")
        {
            UseShellExecute = true,
        };
        Process.Start(info)?.Dispose();
    }

    /// <summary>Used by the engine for automatic updates: no window is shown.</summary>
    public static async Task RunHeadlessAsync()
    {
        try
        {
            var release = await GetLatestAsync().ConfigureAwait(false);
            if (release is null || !IsNewer(release.Version)) return;
            var path = await DownloadAsync(release, null).ConfigureAwait(false);
            LaunchInstaller(path);
        }
        catch (Exception ex) when (ex is HttpRequestException or IOException or InvalidDataException or
                                   JsonException or TaskCanceledException or KeyNotFoundException or
                                   InvalidOperationException or UnauthorizedAccessException or
                                   System.ComponentModel.Win32Exception)
        {
            // Automatic updates are best effort: the next daily check tries again.
        }
    }
}
