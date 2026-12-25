#pragma once
#include <filesystem>
#include <string>

namespace mafia {
// The working directory holds writable user data. The installation is an
// additional read-only search path for archives, movies and loose files.
void set_asset_root(const std::filesystem::path &root);
std::filesystem::path read_path(const char *name);
std::filesystem::path write_path(const char *name);
// The installation's Mods folder: files that take the place of the archives' (dtaOpen in rw_data.cpp). They lie in the
// game's folders, Mods/models/tommy.4ds, or in a mod's own one, Mods/Any name/models/tommy.4ds.
// To call in the working directory: mods.txt there lists the mods and what the game opened of them.
void find_mods(bool use);
std::string mod_file(const char *name);   // the mod's file for the game's, to open instead; empty: none
bool converted_from_mod(const char *name);  // a texture's converted copy, made from an image a mod replaces
}
