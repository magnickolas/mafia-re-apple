#pragma once
#include <filesystem>
#include <string>
#include <vector>

// The options: main.cpp takes them from the command line and options.txt, which is in the profile beside the saves. On
// iOS the Settings app's come first (ios.mm).
namespace mafia {
struct Launch {
    int width = 0, height = 0, samples = 4;  // no width: the profile's size
    enum { AsStarted, Fullscreen, Windowed } screen = AsStarted;  // the app starts fullscreen, the program windowed
    bool mods = true, sound = true, reverb = true;
};
extern Launch launch;

enum class Set { Done, Unknown, Bad };
// name is without its dashes, as in both places; an empty value turns a switch on
Set setOption(const std::string &name, const std::string &value);
bool optionTakes(const std::string &name, const char *value);  // the command line's next argument is its value
const char *optionValues(const std::string &name);             // what it takes, for a message

// What the file sets; each line it can't use gives a message
std::vector<std::string> readOptions(const std::filesystem::path &file);
void writeOptionsTemplate(const std::filesystem::path &file);  // unless it is there: every line commented out
void addOptionsMenu(const std::filesystem::path &file);        // the Mac's menu item that opens it (options_menu.mm)
}
