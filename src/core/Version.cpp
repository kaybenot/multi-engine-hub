#include "core/Version.h"

#include <charconv>

namespace hub {

std::optional<Version> Version::parse(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) text.remove_suffix(1);
    if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) text.remove_prefix(1);
    Version v;
    int* parts[] = {&v.major, &v.minor, &v.patch};
    const char* p = text.data();
    const char* end = text.data() + text.size();
    for (int i = 0; i < 3; ++i) {
        auto [next, ec] = std::from_chars(p, end, *parts[i]);
        if (ec != std::errc() || next == p) return std::nullopt;
        p = next;
        if (i < 2) {
            if (p == end || *p != '.') return std::nullopt;
            ++p;
        }
    }
    if (p != end) {
        if (*p != '-' || p + 1 == end) return std::nullopt;
        v.suffix.assign(p + 1, end);
    }
    return v;
}

std::string Version::str() const {
    std::string s = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
    if (!suffix.empty()) s += "-" + suffix;
    return s;
}

bool versionLess(std::string_view a, std::string_view b) {
    const auto va = Version::parse(a), vb = Version::parse(b);
    if (va && vb) return *va < *vb;
    if (va.has_value() != vb.has_value()) return !va.has_value();
    return a < b;
}

}  // namespace hub
