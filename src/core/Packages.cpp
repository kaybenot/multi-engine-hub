#include "core/Packages.h"

#include <algorithm>
#include <map>
#include <nlohmann/json.hpp>

#include "core/Http.h"
#include "core/Version.h"

namespace hub {
using json = nlohmann::json;

namespace {
std::string str(const json& j, const char* key, const std::string& fallback = {}) {
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : fallback;
}
std::string lowercase(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
}  // namespace

bool engineRangeMatches(std::string_view version, std::string_view range) {
    while (!range.empty() && range.front() == ' ') range.remove_prefix(1);
    while (!range.empty() && range.back() == ' ') range.remove_suffix(1);
    if (range.empty() || range == "*") return true;
    const auto v = Version::parse(version);
    if (!v) return false;
    char op = '>';
    if (range.starts_with(">=")) range.remove_prefix(2);
    else if (range.front() == '^' || range.front() == '~' || range.front() == '=') {
        op = range.front();
        range.remove_prefix(1);
    }
    auto r = Version::parse(range);
    if (!r) return false;
    Version plain = *v;  // the engine compares numbers only
    plain.suffix.clear();
    r->suffix.clear();
    switch (op) {
        case '=': return plain == *r;
        case '~': return plain >= *r && plain.major == r->major && plain.minor == r->minor;
        case '^':
            if (plain < *r) return false;
            if (r->major > 0) return plain.major == r->major;
            return plain.major == 0 && plain.minor == r->minor;  // 0.x: minor versions may break the API
        default: return plain >= *r;
    }
}

const PackageVersion* RegistryPackage::newestFor(const std::vector<std::string>& engineVersions) const {
    for (const PackageVersion& v : versions)
        for (const std::string& e : engineVersions)
            if (engineRangeMatches(e, v.engine)) return &v;
    return nullptr;
}

bool parsePackageIndex(const std::string& text, std::vector<RegistryPackage>& out, std::string* error) {
    out.clear();
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("packages") || !j["packages"].is_array()) {
        if (error) *error = "not a package index (expected {\"packages\": [...]})";
        return false;
    }
    std::map<std::string, const json*> revoked;  // signing key in lowercase ("AB" and "ab" are the same key) -> its entry
    if (auto it = j.find("revokedKeys"); it != j.end() && it->is_array())
        for (const json& r : *it)
            if (r.is_object() && !str(r, "key").empty()) revoked.emplace(lowercase(str(r, "key")), &r);
    for (const json& e : j["packages"]) {
        if (!e.is_object() || str(e, "id").empty()) continue;
        RegistryPackage p;
        p.id = str(e, "id");
        if (std::any_of(out.begin(), out.end(), [&](const RegistryPackage& o) { return o.id == p.id; })) continue;
        p.displayName = str(e, "displayName", str(e, "name", p.id));
        p.description = str(e, "description");
        p.author = str(e, "author");
        p.category = str(e, "category", "Other");
        p.license = str(e, "license");
        p.repository = str(e, "repository", str(e, "git"));
        p.documentation = str(e, "documentation");
        p.publicKey = str(e, "publicKey");
        if (auto it = revoked.find(lowercase(p.publicKey)); it != revoked.end()) {
            p.keyRevoked = true;
            p.revokedDate = str(*it->second, "date");
            p.revokedReason = str(*it->second, "reason");
        }
        if (auto it = e.find("keywords"); it != e.end() && it->is_array())
            for (const json& k : *it)
                if (k.is_string()) p.keywords.push_back(k.get<std::string>());
        if (auto it = e.find("versions"); it != e.end() && it->is_array()) {
            for (const json& v : *it)
                if (v.is_object() && !str(v, "version").empty()) p.versions.push_back({str(v, "version"), str(v, "engine"), str(v, "url")});
        } else if (e.contains("git")) {  // engine 0.5's index: one version from git
            p.versions.push_back({str(e, "version", "0.0.0"), "", str(e, "git")});
        }
        if (p.versions.empty()) continue;
        std::stable_sort(p.versions.begin(), p.versions.end(), [](const PackageVersion& a, const PackageVersion& b) { return versionLess(b.version, a.version); });
        out.push_back(std::move(p));
    }
    std::sort(out.begin(), out.end(), [](const RegistryPackage& a, const RegistryPackage& b) { return a.displayName < b.displayName; });
    return true;
}

bool fetchPackageIndex(const std::string& url, std::vector<RegistryPackage>& out, std::string* error) {
    std::string body;
    HttpRequest request;
    request.url = url;
    const HttpResponse response = httpGet(request, body);
    if (!response.ok()) {
        if (error) *error = response.error.empty() ? "HTTP " + std::to_string(response.status) : response.error;
        return false;
    }
    return parsePackageIndex(body, out, error);
}

}  // namespace hub
