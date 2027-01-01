#include "host.h"
#include "vibration.h"
#include "files.h"
#include "options.h"
#include "Main.h"
#include <SDL3/SDL.h>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <exception>
#include <string>
#include <string_view>
#include <vector>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include <SDL3/SDL_main.h>
#include "ios/ios.h"
#include "ios/touch.h"
#endif

static bool fullscreen;
static bool inBundle;
namespace fs = std::filesystem;
void StartEngine();
extern "C" int dbgPrintf(const char *format, ...);  // log.txt
namespace mafia { Options options; unsigned frame; }
extern bool g_optionsOpen;     // game/Main.cpp
void SaveOptions();
#if TARGET_OS_IPHONE
// The Settings app's (options.cpp has the rest's places)
extern bool g_immortalHeroes, g_restoreEyes, g_restoreScratches, g_softHeadlights, g_steadyHeadlights;
extern bool g_farView, g_farTraffic, g_farPeople, g_waterEffects, g_carReflections, g_sunRays;
extern bool g_modernCameraFoot, g_modernCameraCar, g_gpsRadar;
#endif

static bool positive(const char *arg, int &n) {
    auto end = arg + strlen(arg);
    auto result = std::from_chars(arg, end, n);
    return result.ec == std::errc{} && result.ptr == end && n > 0;
}

static bool validSize(int width, int height) {
    return width >= 640 && height >= 480 && width <= 4096 && height <= 4096;
}

// Report a startup problem in the terminal and, when started from Finder, in a dialog.
static int fail(const std::string &message, int code = 2) {
    fprintf(stderr, "%s\n", message.c_str());
    if (inBundle && !mafia::options.headless)
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Mafia", message.c_str(), nullptr);
    if (SDL_WasInit(0)) SDL_Quit();
    return code;
}

// An installation folder holds a1.dta. Accept its parent too when it has a Mafia folder.
static bool installation(fs::path &dir) {
    std::error_code ec;
    if (dir.empty()) return false;
    for (const fs::path &candidate : {dir, dir / "Mafia"}) {
        if (fs::is_regular_file(candidate / "a1.dta", ec)) {
            dir = fs::weakly_canonical(candidate, ec);
            return !ec;
        }
    }
    return false;
}

// Ask once for the installation. The choice is kept in the profile.
static fs::path chooseInstallation() {
    struct Pick { bool done = false; fs::path dir; } pick;
    auto picked = [](void *data, const char *const *files, int) {
        auto *p = static_cast<Pick *>(data);
        if (files && files[0]) p->dir = files[0];
        p->done = true;
    };
    for (;;) {
        pick = Pick();
        const char *home = getenv("HOME");
        SDL_ShowOpenFolderDialog(picked, &pick, nullptr, home, false);
        while (!pick.done) SDL_WaitEventTimeout(nullptr, 100);
        if (pick.dir.empty()) return {};
        if (installation(pick.dir)) return pick.dir;
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Mafia",
            "That folder has no a1.dta. Choose the folder of your Mafia installation.", nullptr);
    }
}

int main(int argc, char **argv) {
    if (const char *base = SDL_GetBasePath())
        inBundle = std::string_view(base).find(".app/Contents/") != std::string_view::npos;
    auto &launch = mafia::launch;
#if TARGET_OS_IPHONE
    // No command line from the home screen: the Settings app holds the options.
    inBundle = true;
    const auto device = mafia::ios::options();
    launch.width = device.width;
    launch.height = device.height;
    launch.samples = device.samples;
    mafia::options.noMovies = !device.movies;
    mafia::options.frameLimit = device.frameLimit;
    g_immortalHeroes = device.immortal;
    g_restoreEyes = device.movingEyes;
    g_restoreScratches = device.scratches;
    launch.mods = device.mods;
    g_softHeadlights = device.softHeadlights;
    g_steadyHeadlights = device.steadyHeadlights;
    g_farView = device.farView;
    g_farTraffic = device.farTraffic;
    g_farPeople = device.farPeople;
    g_waterEffects = device.water;
    g_carReflections = device.carReflections;
    g_sunRays = device.sunRays;
    g_modernCameraFoot = device.modernCameraFoot;
    g_modernCameraCar = device.modernCameraCar;
    g_gpsRadar = device.gpsRadar;
    launch.reverb = device.reverb;
    mafia::vibration = device.vibration;
    mafia::touch::start(device.touch == 0 ? mafia::touch::Mode::off
                        : device.touch == 2 ? mafia::touch::Mode::on : mafia::touch::Mode::automatic);
    launch.screen = mafia::Launch::Fullscreen;
#endif
    auto &opts = mafia::options;
    fs::path data, profile;
    std::string capture, replay;
    for (int i = 1; i + 1 < argc; ++i) {
        if (!strcmp(argv[i], "--profile")) profile = argv[i + 1];
        if (!strcmp(argv[i], "--headless")) opts.headless = true;
    }
#if TARGET_OS_IPHONE
    if (profile.empty()) profile = mafia::ios::profile();
#else
    if (profile.empty()) {
        const char *home = getenv("HOME");
        if (!home) return fail("HOME is not set.");
        profile = fs::path(home) / "Library/Application Support/mafia-re";
    }
#endif
    // The command line comes after the file, and wins
    const fs::path optionsFile = profile / "options.txt";
    const auto problems = mafia::readOptions(optionsFile);
    for (int i = 1; i < argc; ++i) {
        std::string_view flag = argv[i];
        if (flag == "--headless") opts.headless = true;
        else if (flag == "--windowed") launch.screen = mafia::Launch::Windowed;
        else if (flag == "--static-eyes") mafia::setOption("moving-eyes", "off");
        else if (flag == "--stats") opts.stats = true;
        else if (flag == "--trace") opts.trace = true;
        else if (flag == "--tutorial") opts.tutorial = opts.noMovies = true;
        else if (i+1 < argc && flag == "--assets") data = argv[++i];
        else if (i+1 < argc && flag == "--profile") ++i;
        else if (i+1 < argc && flag == "--capture") capture = fs::absolute(argv[++i]).string();
        else if (i+1 < argc && flag == "--replay") replay = fs::absolute(argv[++i]).string();
        else if (i+1 < argc && flag == "--frames" && positive(argv[++i], opts.frames)) {}
        else if (i+1 < argc && flag == "--step-ms" && positive(argv[++i], opts.step)) {}
        else {
            using mafia::Set;
            Set set = Set::Unknown;
            std::string name;
            if (flag.rfind("--no-", 0) == 0) {
                name = flag.substr(5);
                // Only the switches: --no-fps isn't one
                if (!mafia::optionTakes(name, nullptr)) set = mafia::setOption(name, "off");
            } else if (flag.rfind("--", 0) == 0) {
                name = flag.substr(2);
                const char *next = i + 1 < argc ? argv[i + 1] : nullptr;
                const bool takes = mafia::optionTakes(name, next);
                set = mafia::setOption(name, takes && next ? next : "");
                if (takes) ++i;
            }
            if (set == Set::Done) continue;
            if (set == Set::Bad) return fail("--" + name + " takes " + mafia::optionValues(name));
            const std::string usage = "Usage: Mafia [--assets DIR] [--profile DIR] [--resolution WIDTHxHEIGHT] [--fullscreen|--windowed]"
                " [--fps N|off] [--msaa 1|2|4] [--far-view [METRES]] [--far-traffic [METRES]] [--far-people [METRES]] [--shadows N]"
                " [--water] [--car-reflections] [--sun-rays] [--soft-headlights] [--no-steady-headlights] [--no-scratches] [--static-eyes]"
                " [--modern-camera-foot] [--modern-camera-car] [--gps-radar] [--immortal] [--no-mods] [--no-movies] [--no-sound] [--no-reverb] [--no-vibration]"
                " [--tutorial] [--headless] [--stats] [--trace] [--frames N] [--capture FILE.png] [--replay FILE] [--step-ms N]\n"
                "--no-NAME turns a switch off that options.txt in the profile turns on.";
            if (flag == "--help") { printf("%s\n", usage.c_str()); return 0; }
            return fail("Unknown option " + std::string(flag) + "\n\n" + usage);
        }
    }
    if (opts.headless && !opts.frames) {
        fprintf(stderr, "--headless requires --frames N\n");
        return 2;
    }
    if (!capture.empty()) opts.capture = capture.c_str();
    if (!replay.empty()) opts.replay = replay.c_str();
    // Finder launches the app without arguments, so play fullscreen unless asked otherwise.
    fullscreen = launch.screen == mafia::Launch::Fullscreen ||
        (launch.screen == mafia::Launch::AsStarted && inBundle && !opts.headless);
#if TARGET_OS_IPHONE
    if (data.empty()) data = mafia::ios::documents();
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");  // host.cpp turns fingers into menu clicks itself
#endif
    SDL_SetAppMetadata("Mafia", nullptr, "org.mafia-re.Mafia");
    if (opts.headless) {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        setenv("ALSOFT_DRIVERS", "null", 0);     // OpenAL Soft's silent output, unless a test picks another
    }
    if (!SDL_Init(opts.headless ? SDL_INIT_EVENTS : SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
        return fail(std::string("SDL initialization failed: ") + SDL_GetError(), 1);
#if !TARGET_OS_IPHONE
    // Fullscreen without --resolution: the screen's own pixels, halved (or more) past the game's 4096 limit
    // so the picture stays sharp. A window keeps the size the profile remembers.
    if (fullscreen && !launch.width && !opts.headless) {
        if (const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay())) {
            const float density = mode->pixel_density > 0 ? mode->pixel_density : 1;
            int w = int(std::lround(mode->w * density)), h = int(std::lround(mode->h * density));
            for (int d = 1; d <= 4 && w / d >= 640 && h / d >= 480; ++d)
                if (validSize(w / d, h / d) && w % d == 0 && h % d == 0) {
                    launch.width = w / d;
                    launch.height = h / d;
                    break;
                }
        }
    }
#endif
    const fs::path remembered = profile / "game-folder.txt";
    if (!data.empty()) {
        if (!installation(data)) {
#if TARGET_OS_IPHONE
            return fail("The game's files are missing. Connect the device to a computer and copy the Mafia "
                "folder (the one with a1.dta) into this app's files: Finder, the device, Files, Mafia.");
#endif
            return fail("Missing a1.dta in " + data.string() + ". Use --assets /path/to/Mafia");
        }
    } else {
        std::vector<fs::path> candidates;
        if (const char *env = getenv("MAFIA_ASSETS")) candidates.emplace_back(env);
        {
            std::ifstream saved(remembered);
            std::string line;
            if (std::getline(saved, line)) candidates.emplace_back(line);
        }
        if (inBundle) {
            // SDL's base path is Mafia.app/Contents/Resources/. Look beside the app.
            fs::path beside = fs::path(SDL_GetBasePath()).parent_path().parent_path().parent_path().parent_path();
            candidates.push_back(beside / "Mafia");
            candidates.push_back(beside / "assets/Mafia");
        }
        candidates.emplace_back("assets/Mafia");
        for (auto &candidate : candidates)
            if (installation(candidate)) { data = candidate; break; }
        bool chosen = false;
        if (data.empty() && !opts.headless) {
            data = chooseInstallation();
            chosen = !data.empty();
        }
        if (data.empty()) {
            return fail("Missing a1.dta. Use --assets /path/to/Mafia");
        }
        data = fs::absolute(data);
        if (chosen) {
            std::error_code ec;
            fs::create_directories(profile, ec);
            std::ofstream(remembered) << data.string() << "\n";
        }
    }
    auto relative = fs::weakly_canonical(profile).lexically_relative(fs::canonical(data));
    if (relative.empty() || *relative.begin() != "..") {
        return fail("Choose a profile outside the installation.");
    }
    mafia::set_asset_root(data);
    std::error_code ec;
    fs::create_directories(profile, ec);
    if (!ec) fs::current_path(profile, ec);
    if (ec) {
        return fail("Cannot use profile " + profile.string() + ": " + ec.message());
    }
    mafia::find_mods(launch.mods);
    if (!opts.headless) {
        mafia::writeOptionsTemplate("options.txt");
#if !TARGET_OS_IPHONE
        mafia::addOptionsMenu(fs::current_path(ec) / "options.txt");
#endif
    }
#if TARGET_OS_IPHONE
    // The engine starts log.txt afresh; keep the last run's for after a quiet exit.
    fs::rename("log.txt", "log-previous.txt", ec);
    ec.clear();
    std::set_terminate([] {
        std::string what = "game stopped by an uncaught exception";
        if (auto e = std::current_exception()) {
            try { std::rethrow_exception(e); }
            catch (const std::exception &x) { what += std::string(": ") + x.what(); }
            catch (...) {}
        }
        mafia::ios::trace(what.c_str());
        std::abort();
    });
    mafia::ios::startAudioSession();
    if (device.midiMouse) mafia::ios::startMidiMouse();
    if (device.airplay) mafia::ios::startAirPlay();
#endif
    // Swiping the app away sends it to the background first, then kills it: keep what an open options menu changed
    SDL_AddEventWatch([](void *, SDL_Event *e) {
        if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND && g_optionsOpen) SaveOptions();
        return true;
    }, nullptr);
    StartEngine();
    for (auto &problem : problems) {
        fprintf(stderr, "%s\n", problem.c_str());
        dbgPrintf("%s", problem.c_str());
    }
    int result = MafiaMain(nullptr);
#if TARGET_OS_IPHONE
    {
        const std::string line = "game ended: MafiaMain returned " + std::to_string(result) +
                                 (mafia::quitRequested ? ", quit requested" : "");
        mafia::ios::trace(line.c_str());
    }
#endif
    SDL_Quit();
    if (opts.frames && !mafia::quitRequested && mafia::frame < unsigned(opts.frames)) {
        fprintf(stderr, "Exited after %u frames. See %s/log.txt\n", mafia::frame, profile.c_str());
        return 1;
    }
    return result;
}

bool LoadSettings(S_settings &s) {
    std::ifstream input("settings.bin", std::ios::binary);
    if (!input.read(reinterpret_cast<char *>(&s), sizeof(s)) || s.magic != SETTINGS_MAGIC ||
        !validSize(s.width, s.height)) {
        s = S_settings();
        s.width = 1920;
        s.height = 1080;
        s.vsync = true;
        s.texture_true_color = true;
    }
    s.texture_compressed = false;
    s.w_buffer = false;
    s.disable_eax = !mafia::launch.reverb;
    s.software_mixing_only = true;
    if (mafia::launch.width) {
        s.width = mafia::launch.width;
        s.height = mafia::launch.height;
    }
    s.antialiasing = mafia::launch.samples > 1 ? mafia::launch.samples : 0;
    s.fullscreen = fullscreen;
    s.disable_sound = !mafia::launch.sound;
    return true;
}

bool SaveSettings(S_settings &s) {
    if (mafia::options.headless) return true;
    // Through a second file, so that being killed halfway leaves the old settings whole
    std::ofstream out("settings.new", std::ios::binary);
    out.write(reinterpret_cast<const char *>(&s), sizeof(s));
    out.close();
    return out && !std::rename("settings.new", "settings.bin");
}
