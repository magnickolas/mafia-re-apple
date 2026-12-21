#include "host.h"
#include "files.h"
#include "Main.h"
#include <SDL3/SDL.h>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <string_view>

static bool noSound;
static int renderWidth, renderHeight;
static int samples = 4;
static bool fullscreen;
namespace fs = std::filesystem;
void StartEngine();
namespace mafia { Options options; unsigned frame; }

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

int main(int argc, char **argv) {
    auto &opts = mafia::options;
    fs::path data, profile;
    std::string capture, replay;
    for (int i = 1; i < argc; ++i) {
        std::string_view flag = argv[i];
        if (flag == "--headless") opts.headless = true;
        else if (flag == "--no-sound") noSound = true;
        else if (flag == "--no-movies") opts.noMovies = true;
        else if (flag == "--fullscreen") fullscreen = true;
        else if (flag == "--stats") opts.stats = true;
        else if (flag == "--trace") opts.trace = true;
        else if (flag == "--msaa") {
            if (++i >= argc || !positive(argv[i], samples) || (samples != 1 && samples != 2 && samples != 4)) {
                fprintf(stderr, "Expected --msaa 1, 2 or 4\n");
                return 2;
            }
        }
        else if (flag == "--resolution") {
            if (++i >= argc || !resolution(argv[i])) {
                fprintf(stderr, "Expected --resolution WIDTHxHEIGHT (640x480 to 4096x4096)\n");
                return 2;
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
            fprintf(stderr, "Usage: %s [--assets DIR] [--profile DIR] [--no-movies] [--tutorial] [--no-sound] [--headless]"
                " [--resolution WIDTHxHEIGHT] [--fullscreen] [--msaa 1|2|4] [--stats] [--trace] [--frames N] [--capture FILE.png] [--replay FILE] [--step-ms N]\n", argv[0]);
            return flag == "--help" ? 0 : 2;
        }
    }
    if (opts.headless && !opts.frames) {
        fprintf(stderr, "--headless requires --frames N\n");
        return 2;
    }
    if (!capture.empty()) opts.capture = capture.c_str();
    if (!replay.empty()) opts.replay = replay.c_str();
    if (data.empty()) data = "assets/Mafia";
    if (!fs::is_regular_file(data / "a1.dta")) {
        fprintf(stderr, "Missing a1.dta. Use --assets /path/to/Mafia\n");
        return 2;
    }
    if (profile.empty()) {
        const char *home = getenv("HOME");
        if (!home) return 2;
        profile = fs::path(home) / "Library/Application Support/mafia-re";
    }
    auto relative = fs::weakly_canonical(profile).lexically_relative(fs::canonical(data));
    if (relative.empty() || *relative.begin() != "..") {
        fprintf(stderr, "Choose a profile outside the installation.\n");
        return 2;
    }
    mafia::set_asset_root(data);
    std::error_code ec;
    fs::create_directories(profile, ec);
    if (!ec) fs::current_path(profile, ec);
    if (ec) {
        fprintf(stderr, "Cannot use profile %s: %s\n", profile.c_str(), ec.message().c_str());
        return 2;
    }
    SDL_SetAppMetadata("Mafia", nullptr, "org.mafia-re.Mafia");
    if (opts.headless) SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    if (!SDL_Init(opts.headless ? SDL_INIT_EVENTS : SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL initialization failed: %s\n", SDL_GetError());
        return 1;
    }
    StartEngine();
    int result = MafiaMain(nullptr);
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
    s.disable_eax = true;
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
    std::ofstream out("settings.bin", std::ios::binary);
    return bool(out.write(reinterpret_cast<const char *>(&s), sizeof(s)));
}
