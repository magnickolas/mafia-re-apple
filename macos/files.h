#pragma once
#include <filesystem>

namespace mafia {
// The working directory holds writable user data. The installation is an
// additional read-only search path for archives, movies and loose files.
void set_asset_root(const std::filesystem::path &root);
std::filesystem::path read_path(const char *name);
std::filesystem::path write_path(const char *name);
}
