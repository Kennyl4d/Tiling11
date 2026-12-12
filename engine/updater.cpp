// Lightweight update check: asks the GitHub API for the latest release tag on a short-lived
// background thread. Downloading and installing is delegated to the settings app
// (Tiling11.Settings.exe --install-update), which is only started when needed.
#include "common.h"

#include <winhttp.h>

#include <cwctype>

namespace {

struct CheckArgs {
    HWND hwnd;
    UINT message;
};

std::string HttpGetLatestRelease() {
    std::string body;
    HINTERNET session = WinHttpOpen(L"Tiling11/" TILING11_VERSION_W, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return body;
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 15000);
    HINTERNET connect = WinHttpConnect(session, T11_RELEASES_HOST, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", T11_RELEASES_PATH, nullptr, WINHTTP_NO_REFERER,
                                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                : nullptr;
    if (request &&
        WinHttpSendRequest(request, L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1L),
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr)) {
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &size, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(request, &avail) || avail == 0) break;
                size_t old = body.size();
                body.resize(old + avail);
                DWORD read = 0;
                if (!WinHttpReadData(request, &body[old], avail, &read)) {
                    body.clear();
                    break;
                }
                body.resize(old + read);
                if (body.size() > 4 * 1024 * 1024) break;  // the release JSON is a few KB
            }
        }
    }
    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return body;
}

// Extracts "tag_name": "v1.2.3" without a JSON library.
std::wstring ParseTag(const std::string& json) {
    size_t key = json.find("\"tag_name\"");
    if (key == std::string::npos) return L"";
    size_t colon = json.find(':', key);
    size_t q1 = colon == std::string::npos ? std::string::npos : json.find('"', colon);
    size_t q2 = q1 == std::string::npos ? std::string::npos : json.find('"', q1 + 1);
    if (q2 == std::string::npos) return L"";
    std::wstring tag;
    for (size_t i = q1 + 1; i < q2; ++i) tag.push_back(static_cast<wchar_t>(static_cast<unsigned char>(json[i])));
    if (!tag.empty() && (tag[0] == L'v' || tag[0] == L'V')) tag.erase(0, 1);
    return tag;
}

void ParseVersion(const std::wstring& s, int out[3]) {
    out[0] = out[1] = out[2] = 0;
    int part = 0;
    for (wchar_t c : s) {
        if (c == L'.') {
            if (++part > 2) break;
        } else if (std::iswdigit(c)) {
            out[part] = out[part] * 10 + (c - L'0');
        } else {
            break;  // ignore pre-release suffixes
        }
    }
}

DWORD WINAPI CheckThread(LPVOID param) {
    CheckArgs args = *static_cast<CheckArgs*>(param);
    delete static_cast<CheckArgs*>(param);
    std::wstring tag = ParseTag(HttpGetLatestRelease());
    if (!tag.empty() && IsNewerVersion(tag, TILING11_VERSION_W)) {
        auto* payload = new std::wstring(tag);
        if (!PostMessageW(args.hwnd, args.message, 1, reinterpret_cast<LPARAM>(payload))) delete payload;
    }
    return 0;
}

}  // namespace

bool IsNewerVersion(const std::wstring& remote, const std::wstring& local) {
    int r[3], l[3];
    ParseVersion(remote, r);
    ParseVersion(local, l);
    for (int i = 0; i < 3; ++i) {
        if (r[i] != l[i]) return r[i] > l[i];
    }
    return false;
}

void UpdaterStartCheck(HWND notifyWindow, UINT notifyMessage) {
    auto* args = new CheckArgs{notifyWindow, notifyMessage};
    HANDLE t = CreateThread(nullptr, 64 * 1024, CheckThread, args, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (t) {
        CloseHandle(t);
    } else {
        delete args;
    }
}
