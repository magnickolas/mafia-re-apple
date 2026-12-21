#include "host.h"
#include "display.h"
#include <d3d8.h>
#include "ijoy.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include "ios/ios.h"
#endif

namespace mafia {
static SDL_Window *window;
static std::array<int, SDL_SCANCODE_COUNT> dik;
static std::array<BYTE, 256> keys;
static std::array<std::wstring, 256> names;
static int wheel, replayX, replayY;
static unsigned buttons;
static bool typing;
static DWORD simulatedTime;
bool quitRequested;
static Uint64 tickNS;
static Uint64 intervalNS;

// Keep the original game's roughly 60 Hz simulation. An absolute deadline
// prevents rounding a 16.67 ms display interval down to 16 ms every frame.
// Other limits (options.frameLimit) take a whole fraction of the refresh rate when one is
// close, so frames keep an even rhythm, and otherwise the limit itself. 0 follows the display.
static void displayChanged() {
    auto *mode = window ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window)) : nullptr;
    double hz = mode && mode->refresh_rate > 0 ? mode->refresh_rate : 60.0;
    const int limit = options.frameLimit;
    if (limit == 60) {
        if (hz > 62.5) hz /= std::max(1.0, std::round(hz / 60.0));
        if (hz < 48 || hz > 62.5) hz = 60.0;
    } else {
        if (hz < 24 || hz > 480) hz = 60.0;
        if (limit > 0 && hz > limit + 2.5) {
            const double fraction = hz / std::max(1.0, std::round(hz / limit));
            hz = std::fabs(fraction - limit) < 2.5 ? fraction : limit;
        }
    }
    intervalNS = std::llround(1e9 / hz);
    resetFrameClock();
}

void resetFrameClock() { tickNS = SDL_GetTicksNS(); }

unsigned nextFrameTime(unsigned maximum) {
    const Uint64 now = SDL_GetTicksNS();
    Uint64 next = tickNS + intervalNS;
    if (next > now)
        SDL_DelayPrecise(next - now);
    else
        next += (now - next + intervalNS / 2) / intervalNS * intervalNS;
    const Uint64 elapsed = next / 1000000 - tickNS / 1000000;
    tickNS = next;
    return maximum && elapsed > maximum ? maximum : unsigned(elapsed);
}

struct Action {
    unsigned when;
    std::string key;
    int a, b;
};
static std::vector<Action> actions;
static size_t nextAction;

static void mapKeys() {
    // DirectInput DIK codes index the original game's saved bindings.
    auto map = [](SDL_Scancode s, int key) {
        dik[s] = key;
        auto name = SDL_GetScancodeName(s);
        if (name) names[key].assign(name, name + strlen(name));
    };
    for (int i = 0; i < 26; ++i) {
        constexpr int letters[] = {DIK_A,DIK_B,DIK_C,DIK_D,DIK_E,DIK_F,DIK_G,DIK_H,DIK_I,DIK_J,DIK_K,DIK_L,
            DIK_M,DIK_N,DIK_O,DIK_P,DIK_Q,DIK_R,DIK_S,DIK_T,DIK_U,DIK_V,DIK_W,DIK_X,DIK_Y,DIK_Z};
        map(SDL_Scancode(SDL_SCANCODE_A+i), letters[i]);
    }
    for (int i=0; i<10; ++i) {
        map(SDL_Scancode(SDL_SCANCODE_1+i), DIK_1+i);
        map(SDL_Scancode(SDL_SCANCODE_F1+i), DIK_F1+i);
    }
#define KEY(s,d) map(SDL_SCANCODE_##s, DIK_##d)
    KEY(F11,F11); KEY(F12,F12); KEY(ESCAPE,ESCAPE); KEY(RETURN,RETURN); KEY(BACKSPACE,BACK);
    KEY(TAB,TAB); KEY(SPACE,SPACE); KEY(LEFT,LEFT); KEY(RIGHT,RIGHT); KEY(UP,UP); KEY(DOWN,DOWN);
    KEY(LSHIFT,LSHIFT); KEY(RSHIFT,RSHIFT); KEY(LCTRL,LCONTROL); KEY(RCTRL,RCONTROL);
    KEY(LALT,LMENU); KEY(RALT,RMENU); KEY(CAPSLOCK,CAPITAL); KEY(GRAVE,GRAVE);
    KEY(MINUS,MINUS); KEY(EQUALS,EQUALS); KEY(LEFTBRACKET,LBRACKET); KEY(RIGHTBRACKET,RBRACKET);
    KEY(BACKSLASH,BACKSLASH); KEY(SEMICOLON,SEMICOLON); KEY(APOSTROPHE,APOSTROPHE);
    KEY(COMMA,COMMA); KEY(PERIOD,PERIOD); KEY(SLASH,SLASH); KEY(DELETE,DELETE); KEY(INSERT,INSERT);
    KEY(HOME,HOME); KEY(END,END); KEY(PAGEUP,PRIOR); KEY(PAGEDOWN,NEXT); KEY(PAUSE,PAUSE);
    KEY(KP_ENTER,NUMPADENTER); KEY(KP_0,NUMPAD0); KEY(KP_1,NUMPAD1); KEY(KP_2,NUMPAD2); KEY(KP_3,NUMPAD3);
    KEY(KP_4,NUMPAD4); KEY(KP_5,NUMPAD5); KEY(KP_6,NUMPAD6); KEY(KP_7,NUMPAD7); KEY(KP_8,NUMPAD8);
    KEY(KP_9,NUMPAD9); KEY(KP_PERIOD,DECIMAL); KEY(KP_PLUS,ADD); KEY(KP_MINUS,SUBTRACT);
    KEY(KP_MULTIPLY,MULTIPLY); KEY(KP_DIVIDE,DIVIDE); KEY(NUMLOCKCLEAR,NUMLOCK);
#undef KEY
}

IDirect3DDevice8 *openDisplay(HWND &handle, int width, int height, bool vsync, bool fullscreen, int samples) {
    mapKeys();
    if (options.replay) {
        std::ifstream script(options.replay);
        if (!script) throw std::runtime_error("Cannot open replay");
        for (std::string line; std::getline(script, line);) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream row(line);
            Action a = {};
            if (!(row >> a.when >> a.key >> a.a) || (a.key == "mouse" && !(row >> a.b)) ||
                (!actions.empty() && actions.back().when > a.when))
                throw std::runtime_error("Invalid replay: " + line);
            actions.push_back(a);
        }
    }
    if (!options.headless) {
        // SDL sizes the window in points. Keep the game surface in pixels.
        auto display = SDL_GetPrimaryDisplay();
        const auto *mode = SDL_GetDesktopDisplayMode(display);
        float scale = mode && mode->pixel_density > 1 ? 1 / mode->pixel_density : 1;
        SDL_Rect bounds;
        if (SDL_GetDisplayUsableBounds(display, &bounds))
            scale = std::min({scale, 0.94f * bounds.w / width, 0.94f * bounds.h / height});
        if (options.replay) SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
        window = SDL_CreateWindow("Mafia", std::lround(width * scale), std::lround(height * scale),
            SDL_WINDOW_METAL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
            (options.replay ? SDL_WINDOW_NOT_FOCUSABLE : 0) |
            (fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
        if (!window) {
            fprintf(stderr, "SDL window: %s\n", SDL_GetError());
            return nullptr;
        }
    }
    displayChanged();
    if (!metal::start(window, width, height, vsync && !options.headless, options.stats, samples)) {
        closeDisplay();
        return nullptr;
    }
    handle = window ? (void *)window : (void *)&options;
    return new IDirect3DDevice8;
}
void closeDisplay() {
    metal::stop();
    if (window) SDL_DestroyWindow(window);
    window = nullptr;
}
void setTitle(const char *title) { if (window) SDL_SetWindowTitle(window, title); }
void textInput(bool on) {
    typing = on;
    if (!window) return;
    if (on) SDL_StartTextInput(window); else SDL_StopTextInput(window);
}

static void finish(int code) {
    if (window) SDL_SetWindowRelativeMouseMode(window, false);
    fflush(nullptr);
    std::_Exit(code);
}
void events(unsigned &lastKey, unsigned &lastChar, unsigned *chars, unsigned size) {
    auto input = [&](int key, bool pressed, unsigned c) {
        if (key) keys[key] = pressed ? 0x80 : 0;
        if (!pressed) return;
        lastKey = key;
        lastChar = c;
        if (c)
            for (unsigned j = 1; j < size; ++j)
                if (!chars[j]) { chars[j] = c; break; }
    };
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: quitRequested = true; break;
        case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
        case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED: displayChanged(); break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: keys.fill(0); break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            auto s = e.key.scancode;
            if (s == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_GUI)) {
                if (e.key.down && !e.key.repeat)
                    SDL_SetWindowFullscreen(window, !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
                break;
            }
            int k = dik[s];
            if (!k || (e.key.repeat && !typing)) break;
            auto sym = e.key.key;
            unsigned c = sym < 128 ? sym : 0;
            if (typing && c >= 32 && c < 127) {
                keys[k] = e.key.down ? 0x80 : 0;
            } else input(k, e.key.down, c);
            break;
        }
        case SDL_EVENT_TEXT_INPUT:
            if (typing && e.text.text && (unsigned char)e.text.text[0] < 128) {
                auto k = SDL_GetScancodeFromKey((SDL_Keycode)tolower(e.text.text[0]), nullptr);
                auto old = keys[dik[k]];
                input(dik[k], true, e.text.text[0]);
                keys[dik[k]] = old;
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL: wheel += int(e.wheel.y * 120); break;
        }
    }
    while (nextAction < actions.size() && actions[nextAction].when <= frame) {
        auto &a = actions[nextAction++];
        if (a.key == "quit") quitRequested = true;
        else if (a.key == "mouse") { replayX += a.a; replayY += a.b; }
        else if (a.key == "buttons") buttons = a.a;
        else {
            auto s = SDL_GetScancodeFromName(a.key.c_str());
            if (!dik[s]) throw std::runtime_error("Unknown replay key " + a.key);
            auto sym = SDL_GetKeyFromScancode(s, SDL_KMOD_NONE, false);
            input(dik[s], a.a, sym < 128 ? sym : 0);
        }
    }
}
void keyboard(BYTE *out) { memcpy(out, keys.data(), keys.size()); }
const char *keyName(int k) {
    return k > 0 && k < 256 ? reinterpret_cast<const char *>(names[k].c_str()) : nullptr;
}
void relativeMouse(bool on) {
    if (window && !options.replay) SDL_SetWindowRelativeMouseMode(window, on);
}
// Invert the centered, aspect-preserving viewport in metal::present.
struct WindowMapping {
    float scale = 1, left = 0, top = 0;
    WindowMapping() {
        int w, h;
        if (!SDL_GetWindowSize(window, &w, &h) || w <= 0 || h <= 0) return;
        scale = std::min(float(w) / metal::width(), float(h) / metal::height());
        left = (w - metal::width() * scale) / 2;
        top = (h - metal::height() * scale) / 2;
    }
};
void mouse(DIMOUSESTATE &state, POINT &pos, bool relative) {
    float x = 0, y = 0;
    unsigned held = window && !options.replay ? SDL_GetRelativeMouseState(&x, &y) : buttons;
    int midiX = 0, midiY = 0;
#if TARGET_OS_IPHONE
    // A USB MIDI mouse adapter adds its own counts, wheel and buttons.
    int midiWheel;
    unsigned midiButtons;
    if (ios::midiMouse(midiX, midiY, midiWheel, midiButtons)) {
        wheel += midiWheel * 120;
        held |= midiButtons;
    }
#endif
    state.lX = lroundf(x) + replayX + midiX;
    state.lY = lroundf(y) + replayY + midiY;
    state.lZ = wheel;
    replayX = replayY = wheel = 0;
    state.rgbButtons[0] = held & SDL_BUTTON_LMASK ? 0x80 : 0;
    state.rgbButtons[1] = held & SDL_BUTTON_RMASK ? 0x80 : 0;
    state.rgbButtons[2] = held & SDL_BUTTON_MMASK ? 0x80 : 0;
    if (relative) { pos.x += state.lX; pos.y += state.lY; }
    else if (window) {
        SDL_GetMouseState(&x, &y);
        WindowMapping view;
        pos = {std::clamp(int((x - view.left) / view.scale) + midiX, 0, metal::width() - 1),
               std::clamp(int((y - view.top) / view.scale) + midiY, 0, metal::height() - 1)};
        // Keep SDL's pointer, which taps also move, where the adapter took the cursor.
        if (midiX || midiY) warp(pos.x, pos.y);
    }
}
void warp(int x, int y) {
    if (!window) return;
    WindowMapping view;
    SDL_WarpMouseInWindow(window, x * view.scale + view.left, y * view.scale + view.top);
}

// Measure real frame intervals even when the game clock is driven by a replay.
static void reportTiming() {
    static std::array<Uint64, 120> intervals;
    static Uint64 previous, start;
    static size_t count;
    Uint64 now = SDL_GetTicksNS();
    if (!previous) start = now;
    else intervals[count++] = now - previous;
    previous = now;
    if (count != intervals.size()) return;
    std::sort(intervals.begin(), intervals.end());
    if (window && (SDL_GetWindowFlags(window) & SDL_WINDOW_OCCLUDED)) fprintf(stderr, "Window occluded\n");
    fprintf(stderr, "Frame %u: %.1f fps, median %.2f ms, p95 %.2f ms, max %.2f ms\n",
        frame, count * 1e9 / (now - start), intervals[count/2] / 1e6,
        intervals[count*95/100-1] / 1e6, intervals.back() / 1e6);
    start = now;
    count = 0;
}

void framePresented() {
    updateMedia();
    ++frame;
    if (options.stats) reportTiming();
    simulatedTime += options.step;
    if (options.frames && frame >= (unsigned)options.frames) {
        bool ok = !options.capture || metal::capture(options.capture);
        fprintf(stderr, "Presented %u frames\n", frame);
        finish(ok ? 0 : 1);
    }
}
}

DWORD timeGetTime() { return mafia::options.step ? mafia::simulatedTime : DWORD(SDL_GetTicks()); }
DWORD GetTickCount() { return timeGetTime(); }
BOOL QueryPerformanceFrequency(LARGE_INTEGER *v) { v->QuadPart = 1000000000; return true; }
BOOL QueryPerformanceCounter(LARGE_INTEGER *v) {
    v->QuadPart = mafia::options.step ? int64_t(timeGetTime())*1000000 : SDL_GetTicksNS();
    return true;
}
void Sleep(DWORD ms) {
    if (mafia::options.step) mafia::simulatedTime += ms;
    else if (ms) SDL_Delay(ms);
}
void GetLocalTime(SYSTEMTIME *st) {
    timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    tm t;
    localtime_r(&ts.tv_sec, &t);
    *st = {WORD(t.tm_year+1900), WORD(t.tm_mon+1), WORD(t.tm_wday), WORD(t.tm_mday),
        WORD(t.tm_hour), WORD(t.tm_min), WORD(t.tm_sec), WORD(ts.tv_nsec/1000000)};
}
static void formatTime(char *out, const char *fmt) {
    time_t now = time(nullptr);
    tm t;
    localtime_r(&now, &t);
    strftime(out, 9, fmt, &t);
}
void _strdate(char *out) { formatTime(out, "%m/%d/%y"); }
void _strtime(char *out) { formatTime(out, "%H:%M:%S"); }
BOOL MessageBeep(UINT) { return false; }
int ShowCursor(BOOL on) {
    if (mafia::window) { if (on) SDL_ShowCursor(); else SDL_HideCursor(); }
    return on ? 0 : -1;
}
int WideCharToMultiByte(UINT, DWORD, const wchar_t *src, int, char *out, int size, const char *, BOOL *) {
    int i = 0;
    while (i < size && src[i]) { out[i] = char(src[i]); ++i; }
    return i;
}
char *itoa(int value, char *s, int radix) {
    sprintf(s, radix == 16 ? "%x" : "%d", value);
    return s;
}

// Keyboard and mouse are independent of IJoy. The game supports an absent joystick driver.
extern "C" bool CreateJoyBase(C_JoyBase **out, HINSTANCE, HWND, IDirectInput7A *, uint) {
    *out = nullptr;
    return false;
}
