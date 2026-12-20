#pragma once
// HTTPS GET: WinHTTP on Windows, libcurl elsewhere. Redirects are followed (GitHub sends release downloads
// to its storage host). Blocking: call from a worker thread.
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace hub {

struct HttpRequest {
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    // called now and then while the body arrives; total is 0 when the server does not say
    std::function<void(uint64_t received, uint64_t total)> progress;
    const std::atomic<bool>* cancel = nullptr;  // set to true to stop the transfer
};

struct HttpResponse {
    int status = 0;  // HTTP status; 0 = no response (network error, cancelled)
    std::string error;
    bool ok() const { return status >= 200 && status < 300 && error.empty(); }
};

// the body into memory
HttpResponse httpGet(const HttpRequest& request, std::string& body);
// the body into a file (replaced); the file is removed when the transfer fails
HttpResponse httpDownload(const HttpRequest& request, const std::filesystem::path& file);

// "file:///C:/x/y.zip" or "file:///tmp/y.zip" -> path (tests and local mirrors); empty for other URLs
std::filesystem::path fileUrlPath(const std::string& url);

}  // namespace hub
