#pragma once
// iPhone and iPad only (ios.mm, airplay.mm).
#include <filesystem>

namespace mafia::ios {
struct Options {
    int width = 0, height = 0, samples = 4;
    int frameLimit = 60;  // 0: the display's refresh
    bool movies = true, airplay = true, midiMouse = true;
    bool immortal = false;  // Tommy, Paulie and Sam take no damage
    bool movingEyes = true;  // the original close-up models, not the patch's
    bool scratches = true;  // car scratches drawn, as before the patch
    bool mods = true;       // the game folder's Mods folder is used
    bool steadyHeadlights = true;   // lit by the pixel, not by the vertex
    bool softHeadlights = false;  // without the streaks of the original's light
    bool farTraffic = false;      // cars up to 450 m away, and more of them
    bool farPeople = false;       // pedestrians up to 200 m away, and more of them
    bool farView = false;         // the city drawn up to 600 m away
    bool water = false;           // open water ripples and takes the sky's colour
    bool carReflections = false;  // cars' paint and chrome reflect the map's sky
    bool sunRays = false;         // beams of sunlight and small traced shadows
    bool modernCameraFoot = false;  // looking around moves the camera round the player
    bool modernCameraCar = false;   // and round the car
    bool gpsRadar = false;          // streets and the way in place of the radar
    bool vibration = true;  // the game's force feedback on the phone or a controller
    bool reverb = true;  // EAX room reverb through OpenAL Soft
    int touch = 1;       // on-screen controls: 0 off, 1 automatic (without a controller), 2 on
};

std::filesystem::path documents();  // shared with Finder and the Files app: the installation goes here
std::filesystem::path profile();    // Library/Application Support/mafia-re: settings and saves
Options options();                  // from the Settings app

// The audio session SDL's audio set before OpenAL Soft took over the sound: playback that the silent switch doesn't
// mute, mixed with other apps' audio
void startAudioSession();

void startMidiMouse();
// The adapter's motion and wheel since the last call, and the buttons held. False until it has spoken.
bool midiMouse(int &dx, int &dy, int &wheel, unsigned &buttons);

void startAirPlay();
bool onAirPlay();
void pictureSize(int &width, int &height);  // the shape of the display the game is on now
void presented(double time);  // when a frame was shown there
bool otherInput();  // a MIDI mouse has sent something, or a hardware keyboard or mouse is connected
void updateController(bool touchActive);  // once a frame: the phone as a controller while the game is on AirPlay

// The phone's own vibration, the strength of a low and a high motor, 0..1. Once a frame.
void vibrate(float low, float high);

// Appends a stamped line to Library/Caches/airplay.txt, which survives relaunches.
void trace(const char *line);
}
