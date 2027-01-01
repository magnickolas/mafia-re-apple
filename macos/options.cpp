#include "options.h"
#include "host.h"
#include "vibration.h"
#include <TargetConditionals.h>
#include <algorithm>
#include <charconv>
#include <cstring>
#include <fstream>

extern bool g_immortalHeroes;    // game/actors/C_human.cpp
extern bool g_restoreEyes;       // rw_data/rw_data.cpp
extern bool g_restoreScratches;  // ls3df/I3D/visuals/I3d_projector.cpp
extern bool g_softHeadlights;    // game/vehicles/C_Vehicle.cpp
extern bool g_steadyHeadlights;  // ls3df/I3D/render/T_l.cpp
extern bool g_farView;           // game/mission/Mission.cpp
extern float g_farViewRange;
extern bool g_farTraffic;        // game/vehicles/C_trf_c.cpp
extern float g_farTrafficReach;
extern bool g_farPeople;         // game/ai/C_person_traffic.cpp
extern float g_farPeopleReach;
extern int g_shadowCount;        // game/mission/game.cpp
extern bool g_waterEffects;      // macos/water.cpp
extern bool g_carReflections;    // macos/cars.cpp
extern bool g_sunRays;           // macos/sun.cpp
extern bool g_gpsRadar;          // game/ui/gps_radar.cpp
extern bool g_modernCameraFoot, g_modernCameraCar;  // game/camera/g_camera.cpp

namespace mafia {
Launch launch;

namespace {
struct Switch {
    const char *name;
    bool *value;
    bool inverse;
    float *distance;  // the metres it may take instead of on
    int least;
};
const Switch switches[] = {
    {"far-view", &g_farView, false, &g_farViewRange, 300},
    {"far-traffic", &g_farTraffic, false, &g_farTrafficReach, 200},
    {"far-people", &g_farPeople, false, &g_farPeopleReach, 100},
    {"water", &g_waterEffects},
    {"car-reflections", &g_carReflections},
    {"sun-rays", &g_sunRays},
    {"soft-headlights", &g_softHeadlights},
    {"steady-headlights", &g_steadyHeadlights},
    {"scratches", &g_restoreScratches},
    {"moving-eyes", &g_restoreEyes},
    {"modern-camera-foot", &g_modernCameraFoot},
    {"modern-camera-car", &g_modernCameraCar},
    {"gps-radar", &g_gpsRadar},
    {"immortal", &g_immortalHeroes},
    {"mods", &launch.mods},
    {"movies", &options.noMovies, true},
    {"sound", &launch.sound},
    {"reverb", &launch.reverb},
    {"vibration", &vibration},
};
const Switch *find(const std::string &name) {
    for (auto &s : switches)
        if (name == s.name) return &s;
    return nullptr;
}
bool number(const std::string &text, int &n) {
    const char *end = text.data() + text.size();
    auto r = std::from_chars(text.data(), end, n);
    return r.ec == std::errc{} && r.ptr == end;
}
}

Set setOption(const std::string &name, const std::string &value) {
    int n = 0;
    if (const Switch *s = find(name)) {
        bool on = value != "off";
        if (s->distance && number(value, n)) {
            if (n < s->least) return Set::Bad;
            *s->distance = float(n);
        } else if (!value.empty() && value != "on" && value != "off")
            return Set::Bad;
        *s->value = on != s->inverse;
        return Set::Done;
    }
    if (name == "shadows") {
        if (!number(value, n) || n < 0) return Set::Bad;
        g_shadowCount = n;
    } else if (name == "fps") {
        if (value == "off") n = 0;
        else if (!number(value, n) || n < 20) return Set::Bad;
        options.frameLimit = n;
    } else if (name == "msaa") {
        if (!number(value, n) || (n != 1 && n != 2 && n != 4)) return Set::Bad;
        launch.samples = n;
    } else if (name == "resolution") {
        const size_t x = value.find_first_of("xX");
        int w = 0, h = 0;
        if (x == std::string::npos || !number(value.substr(0, x), w) || !number(value.substr(x + 1), h) ||
            w < 640 || h < 480 || w > 4096 || h > 4096)
            return Set::Bad;
        launch.width = w;
        launch.height = h;
#if !TARGET_OS_IPHONE
    } else if (name == "fullscreen") {
        if (!value.empty() && value != "on" && value != "off") return Set::Bad;
        launch.screen = value == "off" ? Launch::Windowed : Launch::Fullscreen;
#endif
    } else
        return Set::Unknown;
    return Set::Done;
}

bool optionTakes(const std::string &name, const char *value) {
    if (name == "shadows" || name == "fps" || name == "msaa" || name == "resolution") return true;
    const Switch *s = find(name);
    int n;
    return (s || name == "fullscreen") && value &&
        (!strcmp(value, "on") || !strcmp(value, "off") || (s && s->distance && number(value, n)));
}

const char *optionValues(const std::string &name) {
    if (name == "shadows") return "a number, 0 or more";
    if (name == "fps") return "20 or more, or off";
    if (name == "msaa") return "1, 2 or 4";
    if (name == "resolution") return "WIDTHxHEIGHT, 640x480 to 4096x4096";
    if (name == "far-view") return "metres, 300 or more, on or off";
    if (name == "far-traffic") return "metres, 200 or more, on or off";
    if (name == "far-people") return "metres, 100 or more, on or off";
    return "on or off";
}

std::vector<std::string> readOptions(const std::filesystem::path &file) {
    std::vector<std::string> problems;
    std::ifstream in(file);
    std::string line;
    for (int at = 1; std::getline(in, line); ++at) {
        if (at == 1 && line.rfind("\xef\xbb\xbf", 0) == 0) line.erase(0, 3);
        line.erase(std::min(line.find('#'), line.size()));
        std::vector<std::string> words;
        // "fps 60", "fps = 60" and "--fps 60" are the same
        for (size_t i = 0; i < line.size();) {
            const size_t start = line.find_first_not_of(" \t\r=", i);
            if (start == std::string::npos) break;
            i = std::min(line.find_first_of(" \t\r=", start), line.size());
            words.push_back(line.substr(start, i - start));
            for (char &c : words.back()) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        }
        if (words.empty()) continue;
        std::string name = words[0], value = words.size() > 1 ? words[1] : "";
        if (name.rfind("--", 0) == 0) name.erase(0, 2);
        const Set set = words.size() > 2 ? Set::Bad : setOption(name, value);
        if (set == Set::Unknown)
            problems.push_back("options.txt, line " + std::to_string(at) + ": no option " + name);
        else if (set == Set::Bad)
            problems.push_back("options.txt, line " + std::to_string(at) + ": " + name + " takes " + optionValues(name));
    }
    return problems;
}

void writeOptionsTemplate(const std::filesystem::path &file) {
    std::error_code ec;
    if (std::filesystem::exists(file, ec) || ec) return;
    std::ofstream(file) <<
        "# Mafia's options. Remove the # in front of a line to use it.\n"
#if TARGET_OS_IPHONE
        "# Lines here win over the switches in Settings > Apps > Mafia.\n"
#else
        "# Options on the command line win over the lines here.\n"
#endif
        "# Changes take effect the next time the game starts.\n"
        "# To turn something off, write \"off\": water off\n"
        "\n"
        "# Distances in metres. Farther needs a faster processor and more memory.\n"
        "# Cars and people appear no farther than you can see, and there are more of them to fill the distance.\n"
        "#far-view 600          # 300 or more; wins over Draw Distance in the game's menu\n"
        "#far-traffic 450       # 200 or more\n"
        "#far-people 200        # 100 or more\n"
        "\n"
        "# How many cars, and as many people, have a shadow (0 or more). Wins over Shadows in the game's menu\n"
#if TARGET_OS_IPHONE
        "#shadows 15\n"
#else
        "#shadows 40\n"
#endif
        "\n"
        "# Looks\n"
        "#water on\n"
        "#car-reflections on\n"
        "#sun-rays on\n"
        "#soft-headlights on\n"
        "#steady-headlights off\n"
        "#scratches off\n"
        "#moving-eyes off\n"
        "\n"
        "# Picture\n"
        "#fps 60                # 20 or more, or off. The game was tuned at 60\n"
        "#msaa 4                # antialiasing: 1 (none), 2 or 4\n"
        "#resolution 1280x720   # 640x480 to 4096x4096\n"
#if !TARGET_OS_IPHONE
        "#fullscreen off\n"
#endif
        "\n"
        "# Game\n"
        "#modern-camera-foot on\n"
        "#modern-camera-car on\n"
        "#gps-radar on          # streets and the way to your destination in place of the radar\n"
        "#immortal on\n"
        "#mods off\n"
        "#movies off\n"
        "#sound off\n"
        "#reverb off\n"
        "#vibration off\n";
}
}
