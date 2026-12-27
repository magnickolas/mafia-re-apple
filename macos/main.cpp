#include "host.h"
#include "vibration.h"
#include "files.h"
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

static bool noSound;
static bool noReverb;   // EAX room reverb, which OpenAL Soft plays
static int renderWidth, renderHeight;
static int samples = 4;
static bool fullscreen;
static bool inBundle;
namespace fs = std::filesystem;
void StartEngine();
namespace mafia { Options options; unsigned frame; }
extern bool g_immortalHeroes;  // game/actors/C_human.cpp
extern bool g_restoreEyes;     // rw_data/rw_data.cpp
extern bool g_softHeadlights;  // game/vehicles/C_Vehicle.cpp
extern bool g_steadyHeadlights;  // ls3df/I3D/render/T_l.cpp
extern bool g_farTraffic;      // game/vehicles/C_trf_c.cpp
extern bool g_farPeople;       // game/ai/C_person_traffic.cpp
extern bool g_farView;         // game/mission/Mission.cpp
extern bool g_waterEffects;    // macos/water.cpp
extern bool g_carReflections;  // macos/cars.cpp
extern bool g_sunRays;         // macos/sun.cpp
extern bool g_modernCameraFoot, g_modernCameraCar;  // game/camera/g_camera.cpp
extern bool g_optionsOpen;     // game/Main.cpp
void SaveOptions();
extern bool g_restoreScratches;  // ls3df/I3D/visuals/I3d_projector.cpp

static bool positive(const char *arg, int &n) {
    auto end = arg + strlen(arg);
    auto result = std::from_chars(arg, end, n);
    return result.ec == std::errc{} && result.ptr == end && n > 0;
}

static bool validSize(int width, int height) {
    return width >= 640 && height >= 480 && width <= 4096 && height <= 4096;
}

static bool resolution(const char *value) {
    const char *end = value + strlen(value);
    auto x = std::from_chars(value, end, renderWidth);
    return x.ec == std::errc{} && x.ptr != end && (*x.ptr == 'x' || *x.ptr == 'X') &&
        positive(x.ptr + 1, renderHeight) && validSize(renderWidth, renderHeight);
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
    bool windowed = false, mods = true;
#if TARGET_OS_IPHONE
    // No command line from the home screen: the Settings app holds the options.
    inBundle = true;
    const auto device = mafia::ios::options();
    renderWidth = device.width;
    renderHeight = device.height;
    samples = device.samples;
    mafia::options.noMovies = !device.movies;
    mafia::options.frameLimit = device.frameLimit;
    g_immortalHeroes = device.immortal;
    g_restoreEyes = device.movingEyes;
    g_restoreScratches = device.scratches;
    mods = device.mods;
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
    noReverb = !device.reverb;
    mafia::vibration = device.vibration;
    mafia::touch::start(device.touch == 0 ? mafia::touch::Mode::off
                        : device.touch == 2 ? mafia::touch::Mode::on : mafia::touch::Mode::automatic);
    fullscreen = true;
#endif
    auto &opts = mafia::options;
    fs::path data, profile;
    std::string capture, replay;
    for (int i = 1; i < argc; ++i) {
        std::string_view flag = argv[i];
        if (flag == "--headless") opts.headless = true;
        else if (flag == "--no-sound") noSound = true;
        else if (flag == "--no-reverb") noReverb = true;
        else if (flag == "--no-vibration") mafia::vibration = false;
        else if (flag == "--no-movies") opts.noMovies = true;
        else if (flag == "--immortal") g_immortalHeroes = true;
        else if (flag == "--static-eyes") g_restoreEyes = false;
        else if (flag == "--no-scratches") g_restoreScratches = false;
        else if (flag == "--no-mods") mods = false;
        else if (flag == "--soft-headlights") g_softHeadlights = true;
        else if (flag == "--no-steady-headlights") g_steadyHeadlights = false;
        else if (flag == "--far-view") g_farView = true;
        else if (flag == "--far-traffic") g_farTraffic = true;
        else if (flag == "--far-people") g_farPeople = true;
        else if (flag == "--water") g_waterEffects = true;
        else if (flag == "--car-reflections") g_carReflections = true;
        else if (flag == "--sun-rays") g_sunRays = true;
        else if (flag == "--modern-camera-foot") g_modernCameraFoot = true;
        else if (flag == "--modern-camera-car") g_modernCameraCar = true;
        else if (flag == "--fullscreen") fullscreen = true;
        else if (flag == "--windowed") windowed = true;
        else if (flag == "--fps") {
            if (++i >= argc) return fail("Expected --fps N or --fps off");
            int n = 0;
            if (std::string_view(argv[i]) == "off") opts.frameLimit = 0;
            else if (positive(argv[i], n) && n >= 20 && n <= 480) opts.frameLimit = n;
            else return fail("Expected --fps 20 to 480, or off");
        }
        else if (flag == "--stats") opts.stats = true;
        else if (flag == "--trace") opts.trace = true;
        else if (flag == "--msaa") {
            if (++i >= argc || !positive(argv[i], samples) || (samples != 1 && samples != 2 && samples != 4)) {
                return fail("Expected --msaa 1, 2 or 4");
            }
        }
        else if (flag == "--resolution") {
            if (++i >= argc || !resolution(argv[i])) {
                return fail("Expected --resolution WIDTHxHEIGHT (640x480 to 4096x4096)");
            }
        }
        else if (flag == "--tutorial") opts.tutorial = opts.noMovies = true;
        else if (i+1 < argc && flag == "--assets") data = argv[++i];
        else if (i+1 < argc && flag == "--profile") profile = argv[++i];
        else if (i+1 < argc && flag == "--capture") capture = fs::absolute(argv[++i]).string();
        else if (i+1 < argc && flag == "--replay") replay = fs::absolute(argv[++i]).string();
        else if (i+1 < argc && flag == "--frames" && positive(argv[++i], opts.frames)) {}
        else if (i+1 < argc && flag == "--step-ms" && positive(argv[++i], opts.step)) {}
        else {
            const std::string usage = std::string("Usage: Mafia ") + "[--assets DIR] [--profile DIR] [--no-movies] [--tutorial] [--no-sound] [--no-reverb] [--no-vibration] [--headless]"
                " [--resolution WIDTHxHEIGHT] [--fullscreen|--windowed] [--fps N|off] [--immortal] [--static-eyes] [--no-scratches] [--no-mods] [--no-steady-headlights] [--soft-headlights] [--far-view] [--far-traffic] [--far-people] [--water] [--car-reflections] [--sun-rays] [--modern-camera-foot] [--modern-camera-car] [--msaa 1|2|4] [--stats] [--trace] [--frames N] [--capture FILE.png] [--replay FILE] [--step-ms N]";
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
    if (inBundle && !windowed && !opts.headless) fullscreen = true;
    if (windowed) fullscreen = false;
#if TARGET_OS_IPHONE
    if (profile.empty()) profile = mafia::ios::profile();
    if (data.empty()) data = mafia::ios::documents();
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");  // host.cpp turns fingers into menu clicks itself
#endif
    if (profile.empty()) {
        const char *home = getenv("HOME");
        if (!home) return fail("HOME is not set.");
        profile = fs::path(home) / "Library/Application Support/mafia-re";
    }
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
    if (fullscreen && !renderWidth && !opts.headless) {
        if (const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay())) {
            const float density = mode->pixel_density > 0 ? mode->pixel_density : 1;
            int w = int(std::lround(mode->w * density)), h = int(std::lround(mode->h * density));
            for (int d = 1; d <= 4 && w / d >= 640 && h / d >= 480; ++d)
                if (validSize(w / d, h / d) && w % d == 0 && h % d == 0) {
                    renderWidth = w / d;
                    renderHeight = h / d;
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
    mafia::find_mods(mods);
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
    s.disable_eax = noReverb;
    s.software_mixing_only = true;
    if (renderWidth) {
        s.width = renderWidth;
        s.height = renderHeight;
    }
    s.antialiasing = samples > 1 ? samples : 0;
    s.fullscreen = fullscreen;
    s.disable_sound = noSound;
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
