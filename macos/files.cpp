#include "files.h"
#include <windows.h>
#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace mafia {
static fs::path asset_root;

void set_asset_root(const fs::path &root) { asset_root = fs::absolute(root); }

fs::path write_path(const char *name) {
    std::string path(name);
    std::replace(path.begin(), path.end(), '\\', '/');
    auto relative = fs::path(path).lexically_normal();
    if (relative.empty() || relative.is_absolute() || *relative.begin() == "..") return {};
    return relative;
}

// The game names its files as Windows does, in any case. A case-sensitive volume (an
// iPhone's, or such a Mac volume) then needs each component matched without case.
static std::string lower(std::string s) {
    for (auto &c : s) c = char(tolower((unsigned char)c));
    return s;
}

static fs::path fold(const fs::path &base, const fs::path &relative) {
    static std::mutex lock;
    static std::unordered_map<std::string, std::unordered_map<std::string, std::string>> listings;
    std::lock_guard<std::mutex> hold(lock);
    fs::path at = base;
    std::error_code ec;
    for (const auto &part : relative) {
        if (fs::exists(at / part, ec)) { at /= part; continue; }
        auto &names = listings[at.string()];
        if (names.empty())
            for (auto it = fs::directory_iterator(at, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
                names.emplace(lower(it->path().filename().string()), it->path().filename().string());
        auto found = names.find(lower(part.string()));
        if (found == names.end()) return {};
        at /= found->second;
    }
    return at;
}

fs::path read_path(const char *name) {
    auto path = write_path(name);
    std::error_code ec;
    if (path.empty() || fs::exists(path, ec)) return path;
    if (!asset_root.empty() && fs::exists(asset_root / path, ec)) return asset_root / path;
    if (auto local = fold(".", path); !local.empty()) return local;
    if (!asset_root.empty()) {
        if (auto asset = fold(asset_root, path); !asset.empty()) return asset;
        return asset_root / path;
    }
    return path;
}

// By the game's names in lower case with slashes, "models/tommy.4ds"; the images without their extension. Filled
// before the game's threads start.
static std::unordered_map<std::string, std::string> mods;
static std::unordered_set<std::string> mod_images;
static FILE *mod_log;  // mods.txt beside the saves: the mods found and their files the game opened

static std::string game_name(const char *name) {
    std::string path(name);
    std::replace(path.begin(), path.end(), '\\', '/');
    return lower(fs::path(path).lexically_normal().string());
}

void find_mods(bool use) {
    unlink("mods.txt");
    if (!use) return;
    // The archives' folders, and the loose sounds'. Nothing else is the game's data, savegame least of all.
    static const std::set<std::string> folders = {"anims", "diff", "maps", "missions", "models", "patch", "records",
        "sounds", "system", "tables"};
    std::error_code ec;
    fs::path root;
    for (auto it = fs::directory_iterator(asset_root, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
        if (lower(it->path().filename().string()) == "mods") root = it->path();
    if (root.empty()) return;
    mod_log = fopen("mods.txt", "w");
    if (!mod_log) mod_log = stderr;
    setvbuf(mod_log, nullptr, _IOLBF, 0);
    std::set<fs::path> files;  // in the names' order: of two mods with the same file, the last one's counts
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        const auto name = it->path().filename().string();
        std::error_code type;
        if (name[0] == '.' || name == "__MACOSX") it.disable_recursion_pending();
        else if (it->is_regular_file(type)) files.insert(it->path().lexically_relative(asset_root));
    }
    if (ec) fprintf(mod_log, "Mods: %s\n", ec.message().c_str());
    std::map<std::string, int> found;
    int others = 0;
    for (const auto &file : files) {
        auto part = std::next(file.begin()), first = part;
        while (part != file.end() && !folders.count(lower(part->string()))) ++part;
        if (part == file.end() || std::next(part) == file.end()) { ++others; continue; }
        ++found[part == first ? "Mods" : "Mods/" + first->string()];
        fs::path name;
        for (; part != file.end(); ++part) name /= *part;
        const auto key = lower(name.string());
        mods[key] = file.string();
        const auto type = lower(name.extension().string());
        if (type == ".bmp" || type == ".tga") mod_images.insert(key.substr(0, key.size() - 4));
    }
    for (const auto &mod : found) fprintf(mod_log, "%s: %d files\n", mod.first.c_str(), mod.second);
    if (others) fprintf(mod_log, "Mods: %d files not in a folder of the game's, such as models or maps, are ignored\n", others);
}

std::string mod_file(const char *name) {
    if (mods.empty()) return {};
    auto found = mods.find(game_name(name));
    if (found == mods.end()) return {};
    static std::mutex lock;
    static std::unordered_set<std::string> logged;
    std::lock_guard<std::mutex> hold(lock);
    if (logged.insert(found->second).second) fprintf(mod_log, "Opened %s\n", found->second.c_str());
    return found->second;
}

// ITexture.cpp names them <image>_<levels>[L].DX1 to .DX3, .555 or .565, with _<alpha image> after the image for some.
bool converted_from_mod(const char *name) {
    if (mod_images.empty()) return false;
    auto path = game_name(name);
    const auto dot = path.rfind('.'), end = path.rfind('_');
    if (dot == path.npos || end == path.npos || end > dot) return false;
    const auto type = path.substr(dot);
    if (type.compare(0, 3, ".dx") && type != ".555" && type != ".565") return false;
    path.resize(end);
    if (mod_images.count(path)) return true;
    const auto folder = path.substr(0, path.rfind('/') + 1);
    for (auto at = path.find('_'); at != path.npos; at = path.find('_', at + 1))
        if (mod_images.count(path.substr(0, at)) || mod_images.count(path.substr(at + 1)) ||
            mod_images.count(folder + path.substr(at + 1))) return true;
    return false;
}
}

static thread_local DWORD last_error;
DWORD GetLastError() { return last_error; }

HANDLE CreateFileA(const char *name, DWORD access, DWORD, void *, DWORD disposition, DWORD, HANDLE) {
    const bool writing = access & GENERIC_WRITE;
    auto path = writing ? mafia::write_path(name) : mafia::read_path(name);
    int flags = writing ? O_RDWR : O_RDONLY;
    if (disposition == OPEN_ALWAYS || disposition == CREATE_ALWAYS) flags |= O_CREAT;
    if (disposition == CREATE_ALWAYS) flags |= O_TRUNC;
    int fd = open(path.c_str(), flags, 0644);
    if (fd < 0) { last_error = errno; return INVALID_HANDLE_VALUE; }
    // Windows refuses to open a folder this way; POSIX opens it and every read then fails. Scripts name an
    // empty sound ("Sounds\"), and the WAV loader would loop forever reading chunk headers from the folder.
    struct stat st;
    if (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {
        close(fd);
        last_error = EISDIR;
        return INVALID_HANDLE_VALUE;
    }
    FILE *f = fdopen(fd, writing ? "r+b" : "rb");
    if (!f) { last_error = errno; close(fd); return INVALID_HANDLE_VALUE; }
    return f;
}

BOOL CloseHandle(HANDLE h) { return fclose(static_cast<FILE *>(h)) == 0; }

BOOL ReadFile(HANDLE h, void *data, DWORD size, DWORD *read, void *) {
    auto f = static_cast<FILE *>(h);
    *read = fread(data, 1, size, f);
    return !ferror(f);
}

BOOL WriteFile(HANDLE h, const void *data, DWORD size, DWORD *written, void *) {
    *written = fwrite(data, 1, size, static_cast<FILE *>(h));
    return *written == size;
}

DWORD SetFilePointer(HANDLE h, LONG offset, LONG *, DWORD origin) {
    auto f = static_cast<FILE *>(h);
    last_error = 0;
    if (fseeko(f, offset, origin) == 0) {
        auto pos = ftello(f);
        if (pos >= 0) return DWORD(pos);
    }
    last_error = errno;
    return INVALID_SET_FILE_POINTER;
}

static FILETIME filetime(timespec time) {
    uint64_t ticks = (time.tv_sec + 11644473600LL) * 10000000 + time.tv_nsec / 100;
    return {DWORD(ticks), DWORD(ticks >> 32)};
}

BOOL GetFileTime(HANDLE h, FILETIME *birth, FILETIME *access, FILETIME *write) {
    struct stat s;
    if (fstat(fileno(static_cast<FILE *>(h)), &s)) return false;
    if (birth) *birth = filetime(s.st_birthtimespec);
    if (access) *access = filetime(s.st_atimespec);
    if (write) *write = filetime(s.st_mtimespec);
    return true;
}

DWORD GetFileAttributesA(const char *name) {
    struct stat s;
    if (stat(mafia::read_path(name).c_str(), &s)) return INVALID_FILE_ATTRIBUTES;
    return S_ISDIR(s.st_mode) ? FILE_ATTRIBUTE_DIRECTORY :
        (s.st_mode & S_IWUSR) ? FILE_ATTRIBUTE_NORMAL : FILE_ATTRIBUTE_READONLY;
}

BOOL SetFileAttributesA(const char *name, DWORD flags) {
    auto path = mafia::write_path(name);
    struct stat s;
    if (stat(path.c_str(), &s)) return false;
    return !chmod(path.c_str(), (flags & FILE_ATTRIBUTE_READONLY) ? s.st_mode & ~S_IWUSR : s.st_mode | S_IWUSR);
}
BOOL DeleteFileA(const char *name) { return !unlink(mafia::write_path(name).c_str()); }
BOOL CopyFileA(const char *from, const char *to, BOOL exclusive) {
    std::error_code ec;
    return fs::copy_file(mafia::read_path(from), mafia::write_path(to),
        exclusive ? fs::copy_options::none : fs::copy_options::overwrite_existing, ec);
}
BOOL MoveFileA(const char *from, const char *to) {
    return !rename(mafia::write_path(from).c_str(), mafia::write_path(to).c_str());
}
BOOL CreateDirectory(const char *name, void *) { return !mkdir(mafia::write_path(name).c_str(), 0755); }

int MessageBoxA(HWND, const char *message, const char *title, UINT) {
    fprintf(stderr, "%s: %s\n", title ? title : "Mafia", message);
    return 1;
}

struct Search {
    fs::directory_iterator entries;
};
static BOOL next_entry(Search *search, WIN32_FIND_DATA *out) {
    std::error_code ec;
    auto &it = search->entries;
    while (it != fs::directory_iterator()) {
        auto name = it->path().filename().string();
        out->dwFileAttributes = it->is_directory(ec) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        it.increment(ec);
        if (ec) break;
        if (name.size() >= sizeof(out->cFileName)) continue;
        strcpy(out->cFileName, name.c_str());
        return true;
    }
    return false;
}
HANDLE FindFirstFile(const char *name, WIN32_FIND_DATA *out) {
    if (!strchr(name, '*')) {
        out->dwFileAttributes = GetFileAttributesA(name);
        if (out->dwFileAttributes == INVALID_FILE_ATTRIBUTES) return INVALID_HANDLE_VALUE;
        snprintf(out->cFileName, sizeof(out->cFileName), "%s", mafia::read_path(name).filename().c_str());
        return new Search;
    }
    std::error_code ec;
    std::string dir(name);
    std::replace(dir.begin(), dir.end(), '\\', '/');
    auto slash = dir.rfind('/');
    dir = slash == std::string::npos ? "." : dir.substr(0, slash);
    auto search = new Search{fs::directory_iterator(mafia::read_path(dir.c_str()), ec)};
    if (!ec && next_entry(search, out)) return search;
    delete search;
    return INVALID_HANDLE_VALUE;
}
BOOL FindNextFile(HANDLE h, WIN32_FIND_DATA *out) { return next_entry(static_cast<Search *>(h), out); }
void FindClose(HANDLE h) { delete static_cast<Search *>(h); }
