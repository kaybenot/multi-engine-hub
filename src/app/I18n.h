#pragma once
// UI texts: English in the code, translations in locales/<code>.json (compiled into the hub). Placeholders "{}"
// are filled in order by trf().
#include <string>
#include <vector>

namespace hub {

struct Language {
    std::string code;  // "en", "pl"
    std::string name;  // in its own language
};

const std::vector<Language>& languages();
void setLanguage(const std::string& code);  // unknown: English
const std::string& language();
// "en" unless the system's language has a translation
std::string systemLanguage();

const char* tr(const char* english);
template <typename... Args>
std::string trf(const char* english, const Args&... args) {
    std::string out = tr(english);
    const std::vector<std::string> values = {std::string(args)...};
    size_t pos = 0;
    for (const std::string& v : values) {
        pos = out.find("{}", pos);
        if (pos == std::string::npos) break;
        out.replace(pos, 2, v);
        pos += v.size();
    }
    return out;
}

}  // namespace hub
