// iPhone and iPad glue: the app's folders, its options from the Settings app, and a
// mouse through a USB MIDI adapter (github.com/magnickolas/midi-mouse, vendored in
// midi_mouse/).
#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include "ios.h"
#include "midi_mouse/midi_mouse_coremidi.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <cstdio>

namespace mafia::ios {

void startAudioSession() {
    AVAudioSession *session = AVAudioSession.sharedInstance;
    NSError *error = nil;
    if (![session setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault
            // SDL's own options (SDL_coreaudio.m): with others, SDL resets the session when it opens a device
            options:AVAudioSessionCategoryOptionMixWithOthers | AVAudioSessionCategoryOptionDuckOthers
              error:&error] || ![session setActive:YES error:&error])
        fprintf(stderr, "audio session: %s\n", error.localizedDescription.UTF8String);
}

std::filesystem::path documents() {
    NSString *path = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    return path.fileSystemRepresentation;
}

// Saves and settings in Documents/Saves, beside the game folder, so Finder and the Files app can copy them.
// Earlier builds kept them in Library/Application Support/mafia-re: moved here once.
std::filesystem::path profile() {
    namespace fs = std::filesystem;
    const fs::path saves = documents() / "Saves";
    NSString *support = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    const fs::path previous = fs::path(support.fileSystemRepresentation) / "mafia-re";
    std::error_code ec;
    if (!fs::exists(saves, ec) && fs::exists(previous, ec)) {
        fs::rename(previous, saves, ec);
        if (ec) {
            ec.clear();
            fs::copy(previous, saves, fs::copy_options::recursive, ec);
            if (ec) fprintf(stderr, "moving the saves: %s\n", ec.message().c_str());
        }
    }
    return saves;
}

// Settings.bundle registers the same defaults for the Settings app.
static NSUserDefaults *defaults() {
    static NSUserDefaults *d = [] {
        NSUserDefaults *u = NSUserDefaults.standardUserDefaults;
        [u registerDefaults:@{
            @"resolution": @"screen", @"msaa": @4, @"fps": @60, @"movies": @YES,
            @"airplay": @YES, @"midi_mouse": @YES, @"immortal": @NO, @"moving_eyes": @YES, @"scratches": @YES, @"mods": @YES, @"soft_headlights": @NO, @"steady_headlights": @YES, @"far_view": @NO, @"far_traffic": @NO, @"far_people": @NO, @"water": @NO, @"car_reflections": @NO, @"sun_rays": @NO, @"modern_camera_foot": @NO, @"modern_camera_car": @NO, @"gps_radar": @NO,
            @"reverb": @YES, @"vibration": @YES, @"touch": @"auto",
        }];
        return u;
    }();
    return d;
}

Options options() {
    Options o;
    NSString *resolution = [defaults() stringForKey:@"resolution"];
    if ([resolution isEqualToString:@"1080p"]) { o.width = 1920; o.height = 1080; }
    else if ([resolution isEqualToString:@"720p"]) { o.width = 1280; o.height = 720; }
    else {
        // The screen's own pixels, landscape. SDL_GetDesktopDisplayMode gives points here.
        CGRect bounds = UIScreen.mainScreen.nativeBounds;
        int a = int(bounds.size.width), b = int(bounds.size.height);
        o.width = std::min(std::max(a, b), 4096);
        o.height = std::min(std::min(a, b), 4096);
        if ([resolution isEqualToString:@"half"]) { o.width /= 2; o.height /= 2; }
        if (o.height < 480) { o.width = o.width * 480 / std::max(o.height, 1); o.height = 480; }
    }
    o.width &= ~1;
    o.height &= ~1;
    NSInteger msaa = [defaults() integerForKey:@"msaa"];
    o.samples = msaa == 1 || msaa == 2 ? int(msaa) : 4;
    NSInteger fps = [defaults() integerForKey:@"fps"];
    o.frameLimit = fps == 0 || fps == 30 || fps == 40 || fps == 120 ? int(fps) : 60;
    o.movies = [defaults() boolForKey:@"movies"];
    o.airplay = [defaults() boolForKey:@"airplay"];
    o.midiMouse = [defaults() boolForKey:@"midi_mouse"];
    o.immortal = [defaults() boolForKey:@"immortal"];
    o.movingEyes = [defaults() boolForKey:@"moving_eyes"];
    o.scratches = [defaults() boolForKey:@"scratches"];
    o.mods = [defaults() boolForKey:@"mods"];
    o.softHeadlights = [defaults() boolForKey:@"soft_headlights"];
    o.steadyHeadlights = [defaults() boolForKey:@"steady_headlights"];
    o.farView = [defaults() boolForKey:@"far_view"];
    o.farTraffic = [defaults() boolForKey:@"far_traffic"];
    o.farPeople = [defaults() boolForKey:@"far_people"];
    o.water = [defaults() boolForKey:@"water"];
    o.carReflections = [defaults() boolForKey:@"car_reflections"];
    o.sunRays = [defaults() boolForKey:@"sun_rays"];
    o.modernCameraFoot = [defaults() boolForKey:@"modern_camera_foot"];
    o.modernCameraCar = [defaults() boolForKey:@"modern_camera_car"];
    o.gpsRadar = [defaults() boolForKey:@"gps_radar"];
    o.reverb = [defaults() boolForKey:@"reverb"];
    o.vibration = [defaults() boolForKey:@"vibration"];
    NSString *touch = [defaults() stringForKey:@"touch"];
    o.touch = [touch isEqualToString:@"off"] ? 0 : [touch isEqualToString:@"on"] ? 2 : 1;
    return o;
}

// The adapter's events arrive on CoreMIDI's thread; the game takes them once a frame.
static std::atomic<int> dx, dy, wheel;
static std::atomic<unsigned> held;
static std::atomic<bool> announced;

static void received(const midi_mouse_event *e, void *) {
    if (!announced.exchange(true)) fprintf(stderr, "midi mouse: first message received\n");
    switch (e->kind) {
    case MIDI_MOUSE_MOTION: dx += e->a; dy += e->b; break;
    case MIDI_MOUSE_SCROLL: wheel += e->b; break;
    case MIDI_MOUSE_BUTTON: {
        // The game's three buttons: left, right, middle.
        static const unsigned masks[] = {SDL_BUTTON_LMASK, SDL_BUTTON_RMASK, SDL_BUTTON_MMASK};
        if (e->button < 3) {
            if (e->down) held |= masks[e->button];
            else held &= ~masks[e->button];
        }
        break;
    }
    }
}

void startMidiMouse() {
    int32_t status = midi_mouse_coremidi_start("Mafia", received, nullptr);
    fprintf(stderr, status ? "midi mouse: CoreMIDI error %d\n" : "midi mouse: on\n", int(status));
}

bool otherInput() { return midi_mouse_coremidi_seen() || SDL_HasKeyboard() || SDL_HasMouse(); }

bool midiMouse(int &x, int &y, int &z, unsigned &buttons) {
    if (!midi_mouse_coremidi_seen()) return false;
    x = dx.exchange(0);
    y = dy.exchange(0);
    z = wheel.exchange(0);
    buttons = held;
    return true;
}

}
