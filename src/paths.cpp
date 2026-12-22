#include "paths.h"

#include <SDL.h>

#include <cstdlib>
#include <filesystem>
#include <vector>

namespace mb {

namespace {

bool isRegularFile(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

}  // namespace

std::string homeDirectory() {
    const char* home = std::getenv("HOME");
    if (home != nullptr && home[0] != '\0') return home;
    std::error_code ec;
    auto current = std::filesystem::current_path(ec);
    return ec ? std::string(".") : current.string();
}

std::string executableDirectory() {
    char* base = SDL_GetBasePath();
    if (base == nullptr) return {};
    std::string path = base;
    SDL_free(base);
    while (path.size() > 1 && (path.back() == '/' || path.back() == '\\')) path.pop_back();
    return path;
}

std::string findAsset(const std::string& relativePath) {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates;

    const std::string base = executableDirectory();
    if (!base.empty()) {
        candidates.emplace_back(fs::path(base) / "assets" / relativePath);
        candidates.emplace_back(fs::path(base) / ".." / "share" / "bruteseq" / "assets" / relativePath);
        candidates.emplace_back(fs::path(base) / ".." / "share" / "bruteseq" / relativePath);
    }
#ifdef BRUTESEQ_SOURCE_ASSETS_DIR
    candidates.emplace_back(fs::path(BRUTESEQ_SOURCE_ASSETS_DIR) / relativePath);
#endif
    std::error_code ec;
    const fs::path cwd = fs::current_path(ec);
    if (!ec) candidates.emplace_back(cwd / "assets" / relativePath);

    for (const auto& candidate : candidates) {
        if (isRegularFile(candidate)) {
            std::error_code absEc;
            auto absolute = fs::absolute(candidate, absEc);
            return absEc ? candidate.string() : absolute.string();
        }
    }
    return {};
}

}  // namespace mb
