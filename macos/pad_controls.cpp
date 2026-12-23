// A game controller on top of the player's keyboard and mouse bindings. C_controls::Update calls PadControls after
// it has read the bindings, and the controller's input is added to the controls' values, so the controls menu keeps
// working for the keyboard and the mouse. The layout follows the console versions: one for walking, one for driving.
//
//            on foot, passenger          driving
// left stick move                        steer (analog)
// right stick look, aim                  look around
// RT / LT    fire / sniper mode          accelerate / brake, reverse (analog)
// A          -                           -
// B          reload                      speed limiter
// X          jump                        handbrake
// Y          use, get in a car           get out
// LB / RB    inventory / crouch          look left / right
// L3 / R3    walk or run / objectives    horn / camera
// D-pad      weapon up, down, holster, drop    gear up, down, manual gears, clutch
// Back       city map                    city map
// Start      Escape (host.cpp)           Escape
//
// In the menus host.cpp moves the cursor with the sticks instead, A clicks and B goes back.
#include "host.h"
#include "mission/Mission.h"
#include "mission/game.h"
#include "vehicles/C_car.h"
#include "actors/C_human.h"
#include "ui/g_loadsave.h"
#include <algorithm>
#include <chrono>
#include <cmath>

// Mouse counts a full tilt of the right stick turns per second, which C_controls divides by the mouse scale (400)
float g_padLookSpeed = 1500.0f;

// In the driver's seat, where C_player::AI reads the driving controls. A passenger, a tram's and one standing on a
// truck's back (HUMAN_ENTERTOTRUCK, seat -1) also have a car, but shoot with the controls on foot.
static bool Driving()
{
    if (!act_mission || !act_mission->GetGame())
        return false;
    C_human *player = act_mission->GetGame()->GetPlayer();
    C_car *car = player ? player->GetCar() : nullptr;
    return car && car->GetType() == ACTOR_CAR && player->GetSeat() == 0;
}

void PadControls(float *values, float *pressed, int count)
{
    static bool held[NUM_CONTROLS];
    static auto last = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    float dt = std::min(0.1f, std::chrono::duration<float>(now - last).count());
    last = now;

    mafia::Pad p = mafia::pad();
    float pad[NUM_CONTROLS] = {};
    mafia::playerInCar = Driving();
    // A roll button (touch controls): the side key tapped twice, as the game detects a roll (C_player.cpp):
    // pressed, let go and pressed again within 200 ms, nothing else held meanwhile
    static int rollSide;
    static float rollAt;
    if (p.roll && !rollSide) { rollSide = p.roll; rollAt = 0; }
    if (p.connected) {
        auto button = [&](unsigned bit) { return p.buttons & bit ? 1.0f : 0.0f; };
        if (mafia::playerInCar) {
            rollSide = 0;
            // The analog ones in the secondary slots, where the original's defaults put the first joystick
            pad[CTRL_STEER_LEFT + CTRL_SECONDARY] = std::max(0.0f, -p.lx);
            pad[CTRL_STEER_RIGHT + CTRL_SECONDARY] = std::max(0.0f, p.lx);
            pad[CTRL_ACCELERATE + CTRL_SECONDARY] = p.rt;
            pad[CTRL_BRAKE + CTRL_SECONDARY] = p.lt;
            pad[CTRL_SPEED_LIMITER] = button(mafia::PAD_B);
            pad[CTRL_HANDBRAKE] = button(mafia::PAD_X);
            pad[CTRL_ACTION] = button(mafia::PAD_Y);
            pad[CTRL_LOOK_LEFT] = button(mafia::PAD_LB);
            pad[CTRL_LOOK_RIGHT] = button(mafia::PAD_RB);
            pad[CTRL_HORN] = button(mafia::PAD_L3);
            pad[CTRL_CAMERA] = button(mafia::PAD_R3);
            pad[CTRL_GEAR_UP] = button(mafia::PAD_UP);
            pad[CTRL_GEAR_DOWN] = button(mafia::PAD_DOWN);
            pad[CTRL_GEARING] = button(mafia::PAD_LEFT);
            pad[CTRL_CLUTCH + CTRL_SECONDARY] = button(mafia::PAD_RIGHT);
        } else {
            pad[CTRL_FORWARD] = std::max(0.0f, -p.ly);
            pad[CTRL_BACKWARD] = std::max(0.0f, p.ly);
            pad[CTRL_LEFT] = std::max(0.0f, -p.lx);
            pad[CTRL_RIGHT] = std::max(0.0f, p.lx);
            pad[CTRL_FIRE] = p.rt > 0.5f ? 1.0f : 0.0f;
            pad[CTRL_SNIPER] = p.lt > 0.5f ? 1.0f : 0.0f;
            pad[CTRL_RELOAD] = button(mafia::PAD_B);
            pad[CTRL_JUMP] = button(mafia::PAD_X);
            pad[CTRL_ACTION] = button(mafia::PAD_Y);
            pad[CTRL_INVENTORY] = button(mafia::PAD_LB);
            pad[CTRL_CROUCH] = button(mafia::PAD_RB);
            pad[CTRL_TOGGLE_RUN] = button(mafia::PAD_L3);
            pad[CTRL_OBJECTIVES] = button(mafia::PAD_R3);
            pad[CTRL_CYCLE_UP] = button(mafia::PAD_UP);
            pad[CTRL_CYCLE_DOWN] = button(mafia::PAD_DOWN);
            pad[CTRL_HIDE_WEAPON] = button(mafia::PAD_LEFT);
            pad[CTRL_DROP_WEAPON] = button(mafia::PAD_RIGHT);
            if (rollSide) {
                rollAt += dt;
                bool press = rollAt < 0.05f || (rollAt >= 0.11f && rollAt < 0.2f);
                pad[CTRL_FORWARD] = pad[CTRL_BACKWARD] = pad[CTRL_LEFT] = pad[CTRL_RIGHT] = 0;
                if (press) pad[rollSide < 0 ? CTRL_LEFT : CTRL_RIGHT] = 1;
                if (rollAt >= 0.2f) rollSide = 0;
            }
        }
        pad[CTRL_MAP] = button(mafia::PAD_BACK);
    }

    // In a menu nothing is applied, but what is held is kept, so the button that closed a menu (B is Escape there and
    // reload on foot) doesn't press again when the game resumes
    for (int i = 0; i < NUM_CONTROLS && i < count; i++) {
        bool down = pad[i] > 0.0f;
        if (down && !mafia::menuOpen) {
            values[i] = std::max(values[i], pad[i]);
            if (!held[i])
                pressed[i] = std::max(pressed[i], pad[i]);
        }
        held[i] = down;
    }

    // The right stick turns like the mouse: CTRL_AIM is the mouse's x, its secondary the y, each a move over the scale
    if (p.connected && !mafia::menuOpen && CTRL_AIM + CTRL_SECONDARY < count) {
        float x = p.rx * std::fabs(p.rx) * g_padLookSpeed * dt / 400.0f;
        float y = p.ry * std::fabs(p.ry) * g_padLookSpeed * dt / 400.0f;
        values[CTRL_AIM] = std::clamp(values[CTRL_AIM] + x, -1.0f, 1.0f);
        values[CTRL_AIM + CTRL_SECONDARY] = std::clamp(values[CTRL_AIM + CTRL_SECONDARY] + y, -1.0f, 1.0f);
        pressed[CTRL_AIM] = values[CTRL_AIM];
        pressed[CTRL_AIM + CTRL_SECONDARY] = values[CTRL_AIM + CTRL_SECONDARY];
    }
}
