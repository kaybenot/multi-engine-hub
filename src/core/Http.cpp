#include "core/Http.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "core/Paths.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>
#endif

namespace hub {
namespace fs = std::filesystem;

namespace {
constexpr const char* kUserAgent = "MultiEngineHub/1.0";

// One sink for both: memory or a file.
struct Sink {
    std::string* body = nullptr;
    std::ofstream* file = nullptr;
    bool write(const char* data, size_t n) {
        if (body) body->append(data, n);
        if (file) file->write(data, static_cast<std::streamsize>(n));
        return !file || bool(*file);
    }
};

HttpResponse fromFile(const fs::path& src, Sink& sink, const HttpRequest& req) {
    HttpResponse r;
    std::ifstream in(src, std::ios::binary);
    if (!in) {
        r.status = 404;
        r.error = "cannot read " + pathToUtf8(src);
        return r;
    }
    std::error_code ec;
    const uint64_t total = fs::file_size(src, ec);
    uint64_t done = 0;
    char buf[1 << 16];
    while (in) {
        if (req.cancel && req.cancel->load()) {
            r.error = "cancelled";
            return r;
        }
        in.read(buf, sizeof(buf));
        const auto n = static_cast<size_t>(in.gcount());
        if (n && !sink.write(buf, n)) {
            r.error = "cannot write the download";
            return r;
        }
        done += n;
        if (req.progress) req.progress(done, total);
    }
    r.status = 200;
    return r;
}

#ifdef _WIN32
std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string lastErrorText(const char* what) { return std::string(what) + " failed (error " + std::to_string(GetLastError()) + ")"; }

struct Handle {
    HINTERNET h = nullptr;
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
};

HttpResponse transfer(const HttpRequest& req, Sink& sink) {
    HttpResponse r;
    const std::wstring url = widen(req.url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256] = {}, path[4096] = {};
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 4096;
    wchar_t extra[4096] = {};
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = 4096;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
        r.error = "invalid URL: " + req.url;
        return r;
    }
    Handle session{WinHttpOpen(widen(kUserAgent).c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h) {
        r.error = lastErrorText("WinHttpOpen");
        return r;
    }
    Handle connect{WinHttpConnect(session.h, host, parts.nPort, 0)};
    if (!connect.h) {
        r.error = lastErrorText("WinHttpConnect");
        return r;
    }
    const std::wstring object = std::wstring(path) + extra;
    Handle request{WinHttpOpenRequest(connect.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)};
    if (!request.h) {
        r.error = lastErrorText("WinHttpOpenRequest");
        return r;
    }
    std::wstring headers;
    for (const auto& [k, v] : req.headers) headers += widen(k + ": " + v + "\r\n");
    if (!WinHttpSendRequest(request.h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) {
        r.error = lastErrorText("the request");
        return r;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    r.status = static_cast<int>(status);
    uint64_t total = 0;
    wchar_t lengthText[32] = {};
    DWORD lengthSize = sizeof(lengthText);
    if (WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lengthText, &lengthSize, WINHTTP_NO_HEADER_INDEX))
        total = _wcstoui64(lengthText, nullptr, 10);
    uint64_t received = 0;
    std::string chunk;
    for (;;) {
        if (req.cancel && req.cancel->load()) {
            r.status = 0;
            r.error = "cancelled";
            return r;
        }
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.h, &available)) {
            r.error = lastErrorText("reading the response");
            return r;
        }
        if (available == 0) break;
        chunk.resize(available);
        DWORD read = 0;
        if (!WinHttpReadData(request.h, chunk.data(), available, &read)) {
            r.error = lastErrorText("reading the response");
            return r;
        }
        if (!sink.write(chunk.data(), read)) {
            r.error = "cannot write the download";
            return r;
        }
        received += read;
        if (req.progress) req.progress(received, total);
    }
    return r;
}
#else
size_t onData(char* data, size_t size, size_t n, void* user) {
    return static_cast<Sink*>(user)->write(data, size * n) ? size * n : 0;
}
struct Progress {
    const HttpRequest* req;
};
int onProgress(void* user, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
    const HttpRequest* req = static_cast<Progress*>(user)->req;
    if (req->cancel && req->cancel->load()) return 1;
    if (req->progress) req->progress(static_cast<uint64_t>(now), static_cast<uint64_t>(total));
    return 0;
}

HttpResponse transfer(const HttpRequest& req, Sink& sink) {
    static const bool initialized = [] { return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK; }();
    HttpResponse r;
    if (!initialized) {
        r.error = "libcurl could not start";
        return r;
    }
    CURL* curl = curl_easy_init();
    if (!curl) {
        r.error = "libcurl could not start";
        return r;
    }
    curl_slist* headers = nullptr;
    for (const auto& [k, v] : req.headers) headers = curl_slist_append(headers, (k + ": " + v).c_str());
    Progress progress{&req};
    char errorText[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(curl, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, onData);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progress);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorText);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
    // a stalled transfer: less than 1 byte/s for a minute
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
    const CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    r.status = static_cast<int>(status);
    if (rc == CURLE_ABORTED_BY_CALLBACK) {
        r.status = 0;
        r.error = "cancelled";
    } else if (rc != CURLE_OK) {
        r.error = errorText[0] ? errorText : curl_easy_strerror(rc);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return r;
}
#endif
}  // namespace

fs::path fileUrlPath(const std::string& url) {
    constexpr std::string_view prefix = "file://";
    if (url.rfind(prefix, 0) != 0) return {};
    std::string rest = url.substr(prefix.size());
#ifdef _WIN32
    if (rest.size() > 2 && rest[0] == '/' && rest[2] == ':') rest.erase(0, 1);  // file:///C:/...
#endif
    return pathFromUtf8(rest);
}

HttpResponse httpGet(const HttpRequest& request, std::string& body) {
    body.clear();
    Sink sink{&body, nullptr};
    if (fs::path local = fileUrlPath(request.url); !local.empty()) return fromFile(local, sink, request);
    return transfer(request, sink);
}

HttpResponse httpDownload(const HttpRequest& request, const fs::path& file) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    HttpResponse r;
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        if (!out) {
            r.error = "cannot write " + pathToUtf8(file);
            return r;
        }
        Sink sink{nullptr, &out};
        fs::path local = fileUrlPath(request.url);
        r = local.empty() ? transfer(request, sink) : fromFile(local, sink, request);
    }
    if (!r.ok()) {
        if (r.error.empty()) r.error = "HTTP " + std::to_string(r.status);
        fs::remove(file, ec);
    }
    return r;
}

}  // namespace hub
