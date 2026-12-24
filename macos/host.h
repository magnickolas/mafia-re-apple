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
bool pictureSize(int &width, int &height);  // the size to draw at, if the display now needs another
void resizeDisplay(int width, int height);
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
bool tapped();
bool menuCursor(int &x, int &y);  // a tap put the menu cursor here this frame (iOS)        // a tap or mouse click since the last call (skips a movie)
void updateMedia();
void framePresented();
void traceGameplay(unsigned elapsed);
}
// The controller state, shared with the Objective-C touch controls
#include "pad.h"
