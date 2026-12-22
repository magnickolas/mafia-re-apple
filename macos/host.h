#pragma once
#include <windows.h>
#include <dinput.h>

struct IDirect3DDevice8;
namespace mafia {
struct Options {
    bool headless = false;
    bool noMovies = false;
    bool tutorial = false;
    bool stats = false;
    bool trace = false;
    int frames = 0;
    int step = 0;
    int frameLimit = 60;  // frames per second at most; 0 follows the display's refresh
    const char *replay = nullptr;
    const char *capture = nullptr;
};
extern Options options;
extern unsigned frame;
extern bool quitRequested;

IDirect3DDevice8 *openDisplay(HWND &window, int width, int height, bool vsync, bool fullscreen, int samples);
void closeDisplay();
void resetFrameClock();
unsigned nextFrameTime(unsigned maximum);
void setTitle(const char *);
void events(unsigned &lastKey, unsigned &lastChar, unsigned *chars, unsigned size);
void textInput(bool);
void keyboard(BYTE *);
const char *keyName(int dik);
void relativeMouse(bool);
void mouse(DIMOUSESTATE &, POINT &, bool relative);
void warp(int x, int y);
void updateMedia();
void framePresented();
void traceGameplay(unsigned elapsed);

// A game controller (SDL's gamepad: Xbox, PlayStation, MFi and the like). Sticks are -1..1 after a dead zone,
// triggers 0..1, buttons a mask of SDL_GamepadButton bits.
// Pad::buttons' bits, SDL_GamepadButton's numbers by position (A is the bottom face button)
enum : unsigned {
    PAD_A = 1u << 0, PAD_B = 1u << 1, PAD_X = 1u << 2, PAD_Y = 1u << 3, PAD_BACK = 1u << 4, PAD_START = 1u << 6,
    PAD_L3 = 1u << 7, PAD_R3 = 1u << 8, PAD_LB = 1u << 9, PAD_RB = 1u << 10,
    PAD_UP = 1u << 11, PAD_DOWN = 1u << 12, PAD_LEFT = 1u << 13, PAD_RIGHT = 1u << 14,
};
struct Pad {
    bool connected = false;
    float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0;
    unsigned buttons = 0;
};
Pad pad();
// Set while GM_Menu::ExecuteMenu runs: the controller then drives the menu's cursor instead of the game's controls
extern bool menuOpen;
}
