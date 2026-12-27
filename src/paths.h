// Brutality — filesystem helpers for bundled assets and user folders.
#pragma once

#include <string>

namespace mb {

std::string homeDirectory();
std::string executableDirectory();
// Returns the absolute path of an asset (e.g. "fonts/IBMPlexSans-Regular.ttf")
// in the build tree, install prefix or source tree, or an empty string.
std::string findAsset(const std::string& relativePath);

}  // namespace mb
