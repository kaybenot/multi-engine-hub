#pragma once
// Engine versions: "0.5.0", "v0.5.0", "0.5.0-dev". Compared by number, a suffix sorts before the plain version.
#include <compare>
#include <optional>
#include <string>
#include <string_view>

namespace hub {

struct Version {
    int major = 0, minor = 0, patch = 0;
    std::string suffix;  // after '-' ("dev", "rc.1"); empty for a release

    static std::optional<Version> parse(std::string_view text);
    std::string str() const;
    auto operator<=>(const Version& o) const {
        if (auto c = major <=> o.major; c != 0) return c;
        if (auto c = minor <=> o.minor; c != 0) return c;
        if (auto c = patch <=> o.patch; c != 0) return c;
        if (suffix.empty() != o.suffix.empty()) return suffix.empty() ? std::strong_ordering::greater : std::strong_ordering::less;
        return suffix <=> o.suffix;
    }
    bool operator==(const Version&) const = default;
};

// a < b by version; text that is not a version sorts first, then by text
bool versionLess(std::string_view a, std::string_view b);

}  // namespace hub
