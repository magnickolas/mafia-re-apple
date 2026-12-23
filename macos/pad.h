#pragma once
// A game controller's state, and what the touch controls share with the game loop. No Windows headers, so
// Objective-C (touch.mm, metal.mm) can include it.
namespace mafia {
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
    int roll = 0;  // a side roll asked for, -1 left or 1 right (touch controls), for one call
};
Pad pad();
// Set while GM_Menu::ExecuteMenu runs: the controller then drives the menu's cursor instead of the game's controls
extern bool menuOpen;
// The player is driving: set each frame by pad_controls.cpp, for the touch controls' layout
extern bool playerInCar;
// A cutscene, the script holding the player's controls, or a loading screen (game/Main.cpp, g_m_func.cpp): the
// touch controls hide, and a tap or a controller's A presses Enter, which skips a cutscene
extern bool cutscenePlaying;
bool touchOverlay();  // iOS: the touch controls are drawn over the game this frame
}
