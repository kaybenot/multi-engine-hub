#include "core/Releases.h"

#include <algorithm>
#include <nlohmann/json.hpp>

#include "core/Http.h"
#include "core/Paths.h"
#include "core/Version.h"

namespace hub {
using json = nlohmann::json;

const ManifestAsset* ReleaseManifest::find(const std::string& platform) const {
    for (const ManifestAsset& a : assets)
        if (a.platform == platform) return &a;
    return nullptr;
}

namespace {
std::string str(const json& j, const char* key) {
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}
uint64_t num(const json& j, const char* key) {
    auto it = j.find(key);
    return it != j.end() && it->is_number_unsigned() ? it->get<uint64_t>() : it != j.end() && it->is_number_integer() ? static_cast<uint64_t>(std::max<int64_t>(0, it->get<int64_t>())) : 0;
}
}  // namespace

bool parseReleases(const std::string& text, const std::string& platform, std::vector<EngineRelease>& out, std::string* error) {
    out.clear();
    const json j = json::parse(text, nullptr, false);
    if (!j.is_array()) {
        if (error) *error = j.is_object() && j.contains("message") ? "GitHub: " + str(j, "message") : "unexpected answer from GitHub";
        return false;
    }
    for (const json& r : j) {
        if (!r.is_object() || r.value("draft", false)) continue;
        EngineRelease rel;
        rel.tag = str(r, "tag_name");
        const auto v = Version::parse(rel.tag);
        if (!v) continue;
        rel.version = v->str();
        rel.title = str(r, "name");
        if (rel.title.empty()) rel.title = rel.tag;
        rel.notes = str(r, "body");
        rel.date = str(r, "published_at");
        rel.htmlUrl = str(r, "html_url");
        rel.prerelease = r.value("prerelease", false);
        const std::string zip = "MultiEngine-" + rel.version + "-" + platform + ".zip";
        const std::string tgz = "MultiEngine-" + rel.version + "-" + platform + ".tar.gz";
        if (auto assets = r.find("assets"); assets != r.end() && assets->is_array()) {
            for (const json& a : *assets) {
                ReleaseAsset asset{str(a, "name"), str(a, "browser_download_url"), num(a, "size")};
                if (asset.name == kManifestName) rel.manifest = asset;
                else if (asset.name == zip || asset.name == tgz) rel.archive = asset;
            }
        }
        if (rel.manifest.url.empty()) continue;  // not made by the release workflow
        out.push_back(std::move(rel));
    }
    std::stable_sort(out.begin(), out.end(), [](const EngineRelease& a, const EngineRelease& b) { return versionLess(b.version, a.version); });
    return true;
}

bool parseManifest(const std::string& text, ReleaseManifest& out, std::string* error) {
    out = ReleaseManifest{};
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object()) {
        if (error) *error = "the release manifest is not valid JSON";
        return false;
    }
    out.schema = j.value("schema", 0);
    if (out.schema < 1 || out.schema > kManifestSchema) {
        if (error) *error = out.schema > kManifestSchema ? "this release needs a newer Multi Engine Hub (manifest schema " + std::to_string(out.schema) + ")"
                                                         : "the release manifest has no schema";
        return false;
    }
    out.version = str(j, "version");
    out.tag = str(j, "tag");
    out.commit = str(j, "commit");
    out.date = str(j, "date");
    out.packageAbi = j.value("packageAbi", 0);
    if (auto assets = j.find("assets"); assets != j.end() && assets->is_array()) {
        for (const json& a : *assets) {
            ManifestAsset m{str(a, "platform"), str(a, "file"), str(a, "root"), str(a, "sha256"), str(a, "editor"), num(a, "size")};
            if (m.platform.empty() || m.file.empty()) continue;
            if (m.root.empty()) m.root = "MultiEngine-" + out.version + "-" + m.platform;
            out.assets.push_back(std::move(m));
        }
    }
    if (!Version::parse(out.version)) {
        if (error) *error = "the release manifest has no version";
        return false;
    }
    return true;
}

std::vector<std::pair<std::string, std::string>> githubHeaders(const std::string& token, bool jsonApi) {
    std::vector<std::pair<std::string, std::string>> h;
    if (jsonApi) {
        h.emplace_back("Accept", "application/vnd.github+json");
        h.emplace_back("X-GitHub-Api-Version", "2022-11-28");
    }
    if (!token.empty()) h.emplace_back("Authorization", "Bearer " + token);
    return h;
}

bool fetchReleases(const std::string& repo, const std::string& token, std::vector<EngineRelease>& out, std::string* error,
                   const std::atomic<bool>* cancel, const std::string& apiBase) {
    out.clear();
    for (int page = 1; page <= 5; ++page) {
        HttpRequest req;
        req.url = apiBase + "/repos/" + repo + "/releases?per_page=100&page=" + std::to_string(page);
        req.headers = githubHeaders(token);
        req.cancel = cancel;
        std::string body;
        const HttpResponse r = httpGet(req, body);
        if (!r.ok()) {
            std::string message;
            if (const json j = json::parse(body, nullptr, false); j.is_object()) message = j.value("message", "");
            if (error) {
                if (r.status == 403 || r.status == 429) *error = "GitHub's rate limit was reached: try again later or add a GitHub token in Settings";
                else if (r.status == 404) *error = "repository " + repo + " not found (a private repository needs a token in Settings)";
                else *error = !r.error.empty() ? r.error : "GitHub answered " + std::to_string(r.status) + (message.empty() ? "" : ": " + message);
            }
            return false;
        }
        std::vector<EngineRelease> part;
        if (!parseReleases(body, platformId(), part, error)) return false;
        out.insert(out.end(), part.begin(), part.end());
        // fewer than a full page: that was the last one (counted on the raw list, releases without a manifest included)
        const json j = json::parse(body, nullptr, false);
        if (!j.is_array() || j.size() < 100) break;
    }
    std::stable_sort(out.begin(), out.end(), [](const EngineRelease& a, const EngineRelease& b) { return versionLess(b.version, a.version); });
    return true;
}

bool fetchManifest(const EngineRelease& release, ReleaseManifest& out, std::string* error) {
    HttpRequest req;
    req.url = release.manifest.url;
    std::string body;
    const HttpResponse r = httpGet(req, body);
    if (!r.ok()) {
        if (error) *error = "cannot download " + std::string(kManifestName) + ": " + (r.error.empty() ? "HTTP " + std::to_string(r.status) : r.error);
        return false;
    }
    return parseManifest(body, out, error);
}

}  // namespace hub
