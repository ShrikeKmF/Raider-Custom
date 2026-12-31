// Encrypted (EBO) content is never captured or cached. Level 1 cannot see which file a model came
// from (SQF has no command for it and we do not read Arma's files or memory), so this is a list of
// path prefixes known to belong to encrypted Creator DLC, plus a text file the group can extend.
// The list is a best effort, not a proof: see docs/TESTING_C.md "Encrypted content".
#include "assets/asset_cache.h"
#include "world/cache_file.h"
#include "world/map_db.h"
#include "core/log.h"
#include <windows.h>
#include <mutex>
#include <shared_mutex>

namespace rtg {
namespace {

// First folder of the model path (lower case, no leading backslash) for each Creator DLC shipped as EBO.
// All are compared against the start of the path. Written from public knowledge of each DLC's folder
// names and NOT yet checked against an installed game: docs/TESTING_C.md has the check.
const char* const kBuiltIn[] = {
    "vn\\",        // S.O.G. Prairie Fire
    "gm\\",        // Global Mobilization
    "csla_",       // CSLA Iron Curtain (several top-level folders)
    "csla\\",
    "us85_",
    "afmc_",
    "lxws\\",      // Western Sahara
    "spe\\",       // Spearhead 1944
    "ww2\\spe_",
    "lxrf\\",      // Reaction Forces
    "ef\\",        // Expeditionary Forces
    "lxef\\",
};

struct Blocklist {
    std::shared_mutex mu;
    std::vector<std::string> extra;
};
Blocklist& blocklist() {
    static Blocklist b;
    return b;
}

bool startsWith(const std::string& s, const std::string& prefix) {
    return !prefix.empty() && s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

}  // namespace

bool isEncryptedModelPath(const std::string& modelPath) {
    const std::string path = normaliseModelPath(modelPath);
    for (const char* prefix : kBuiltIn) {
        if (startsWith(path, prefix)) return true;
    }
    Blocklist& b = blocklist();
    std::shared_lock lock(b.mu);
    for (const std::string& prefix : b.extra) {
        if (startsWith(path, prefix)) return true;
    }
    return false;
}

void loadEncryptedBlocklist(const std::wstring& file) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;   // the file is optional
    std::string text;
    char chunk[4096];
    DWORD got = 0;
    constexpr size_t kMaxBytes = 1u << 20;
    while (text.size() < kMaxBytes && ReadFile(h, chunk, sizeof(chunk), &got, nullptr) && got > 0) text.append(chunk, got);
    CloseHandle(h);

    std::vector<std::string> prefixes;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        start = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t lead = 0;
        while (lead < line.size() && (line[lead] == ' ' || line[lead] == '\t')) ++lead;
        line.erase(0, lead);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        prefixes.push_back(normaliseModelPath(line));
    }
    RTG_LOGI("assets", "%zu extra encrypted-content prefixes from %s", prefixes.size(), cachefile::logName(file).c_str());
    Blocklist& b = blocklist();
    std::unique_lock lock(b.mu);
    b.extra = std::move(prefixes);
}

}  // namespace rtg
