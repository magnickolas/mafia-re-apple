#pragma once
// On-screen touch controls (iPhone and iPad): a virtual controller. Touches fill in a mafia::Pad, which
// pad_controls.cpp maps to the game's controls like a real controller's, plus mouse-like look movement.
// The same layout is drawn over the game, or full screen on the phone while the game plays on AirPlay.
#include <CoreGraphics/CoreGraphics.h>
#include <cstdint>
#include <vector>

namespace mafia { struct Pad; }

namespace mafia { namespace touch {
enum class Mode { off, automatic, on };  // the Settings app's choice; automatic hides them with a controller
void start(Mode mode);

enum Phase { down, moved, up };
// A finger on a surface of w x h points, safe area included (pass the full bounds when there is none)
void finger(Phase phase, uintptr_t id, float x, float y, float w, float h, CGRect safe);
void reset();  // all fingers lifted (a menu opened, the app went to the background)

// Controls in use this frame: on, not in a menu, and in automatic mode no controller connected
bool active(bool controllerConnected);
// The overlay belongs over the game (false while the phone itself is the controller, on AirPlay)
bool overGame();

void addTo(Pad &p);             // the virtual controller's sticks, pedals and buttons
void look(int &dx, int &dy);    // look movement in mouse counts since the last call
bool escape();                  // the pause button was tapped (once)
bool skip();                    // a tap while a cutscene plays, when nothing is shown (once): Enter
bool editingLayout();

// In a menu while the game plays on AirPlay, the phone is a touchpad for the cursor: drag moves it,
// a tap clicks, a two-finger tap goes back (Escape). touchpad() gives the movement in game pixels
// for a picture `width` pixels wide since the last call, and whether the left button is down.
bool touchpadActive();

// In a menu on the device itself, a Back button (Escape) at the top left, hidden in automatic mode as the controls are
bool menuBackShown();
bool menuFinger(Phase phase, uintptr_t id, float x, float y, CGRect safe);  // true: the finger is Back's
bool touchpad(int width, int &dx, int &dy, bool &button);           // the layout editor is open (held Pause): no input reaches the game

// Drawing: changed since the last draw, and the drawing itself into a context w x h points (y down)
bool changed();
void draw(CGContextRef ctx, float w, float h, CGRect safe, bool controller);
// The parts, in whole points, whose picture over the game isn't as at the last call: to clear and draw again, each
// clipped to. Drawing the whole screen took an iPad Air more time than the game did.
std::vector<CGRect> damage(float w, float h, CGRect safe);
} }
