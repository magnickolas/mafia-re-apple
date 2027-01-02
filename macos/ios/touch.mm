// On-screen touch controls. Two layouts follow the console versions' split, as the controller mapping does:
//
//   on foot: a floating stick under the left thumb; look and aim by dragging on the right; Fire, Aim, Reload, Jump,
//            Use, Roll and Crouch by the right thumb; Holster (hold to drop) and the weapon arrows at the top right
//   in a car: a steering slider under the left thumb; Gas and Brake pedals by the right thumb, pressed harder further
//            up; Handbrake, Horn and the speed limiter; Camera and Get out at the top right
//
// Pause and Map sit at the top centre in both, clear of the radar. Positions keep to the safe area and clear of the
// game's own HUD: health at the bottom left, the speedometer at the bottom right.
//
// The layout editor: hold Pause for a second. Drag a control to move it, pinch it (or put a second finger anywhere
// while holding it) to resize, Reset puts this layout back, Done saves. Each layout (on foot, in a car, and both again
// for the phone as an AirPlay controller) keeps its own changes in the app's defaults ("touch_layout").
#include "touch.h"
#include "../pad.h"
#include "ios.h"

#import <Foundation/Foundation.h>
#include <CoreText/CoreText.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace mafia { namespace touch {
namespace {

enum Special { none, pause, roll, holster, fire, aim, gas, brake, steerTrack, done, resetLayout };

struct Element {
    CGRect frame;          // points, y down
    bool round;            // a circle in its frame, otherwise a pill (or a pedal)
    bool pedal = false;
    const char *label;
    unsigned bit = 0;      // the controller button it holds
    Special special = none;
    bool primary = false;  // Fire: red
    bool arrow = false;    // a triangle instead of the label: label "<" or ">"
    bool editable = true;  // the editor's own buttons aren't
    bool hidden = false;   // hidden with the editor's ×: still drawn, faded, while editing
};

struct Finger {
    int element = -1;      // index into the layout
    enum { button, stick, steer, look, editMove, editIdle } kind = button;
    CGPoint start, last;
    double downAt = 0;
};

// The editor's changes to one control: its centre moved, its size scaled, or hidden
struct Change { float dx = 0, dy = 0, scale = 1; bool hidden = false; };

constexpr double holdToDrop = 0.5;     // seconds on Holster that drop the weapon instead
constexpr double holdToEdit = 1.0;     // seconds on Pause that open the layout editor
constexpr float countsPerPoint = 2.0f; // look: mouse counts per point dragged

Mode mode = Mode::automatic;
std::vector<Element> layout;
float layoutW, layoutH;
CGRect layoutSafe;
bool layoutCar, layoutController;
std::map<uintptr_t, Finger> fingers;
float lookX, lookY;
bool pauseTapped, dirty = true, editing;
int rollPending;            // -1 left, 1 right
int lastSide = 1;           // the side the player last moved to, for a roll with the stick centred
struct Pulse { unsigned bit; double until; };
std::vector<Pulse> pulses;  // taps the game must see for a few frames

std::map<std::string, Change> changes;  // by layout and label, "car/GAS"
bool changesLoaded;
unsigned builds;            // how many times the layout was made
// The pinch: two fingers, the control they resize, its scale and their distance when the second landed
int pinchElement = -1;
float pinchStartScale = 1, pinchStartDistance = 1;

double now() { return SDL_GetTicksNS() / 1e9; }

std::string layoutName() { return std::string(layoutController ? "pad-" : "") + (layoutCar ? "car" : "foot"); }
std::string key(const Element &e) { return layoutName() + "/" + e.label; }

void loadChanges() {
    if (changesLoaded) return;
    changesLoaded = true;
    NSDictionary *saved = [NSUserDefaults.standardUserDefaults dictionaryForKey:@"touch_layout"];
    for (NSString *k in saved) {
        NSArray *v = saved[k];
        if (![v isKindOfClass:NSArray.class] || v.count < 3) continue;
        changes[k.UTF8String] = {[v[0] floatValue], [v[1] floatValue], [v[2] floatValue],
                                 v.count > 3 && [v[3] boolValue]};
    }
}

void saveChanges() {
    NSMutableDictionary *out = [NSMutableDictionary dictionary];
    for (auto &[k, c] : changes)
        if (c.dx || c.dy || c.scale != 1 || c.hidden)
            out[@(k.c_str())] = @[@(c.dx), @(c.dy), @(c.scale), @(c.hidden)];
    [NSUserDefaults.standardUserDefaults setObject:out forKey:@"touch_layout"];
}

CGRect circleAt(float cx, float cy, float r) { return CGRectMake(cx - r, cy - r, 2 * r, 2 * r); }
float distance(CGPoint a, CGPoint b) { return std::hypot(float(a.x - b.x), float(a.y - b.y)); }

// Moved and scaled by the editor's change, about its centre
CGRect applyChange(const Element &e, const CGRect &r) {
    auto it = changes.find(key(e));
    if (it == changes.end()) return r;
    const Change &c = it->second;
    float w = r.size.width * c.scale, h = r.size.height * c.scale;
    return CGRectMake(CGRectGetMidX(r) + c.dx - w / 2, CGRectGetMidY(r) + c.dy - h / 2, w, h);
}

// The layout for a surface; k scales sizes (the phone as a controller gets bigger ones)
void build(float w, float h, CGRect safe, bool car, bool controller) {
    loadChanges();
    ++builds;
    layout.clear();
    layoutCar = car; layoutController = controller;
    const float k = controller ? 1.2f : 1.0f;
    const float R = float(CGRectGetMaxX(safe)), T = std::max(float(CGRectGetMinY(safe)), 10.0f), B = float(CGRectGetMaxY(safe));
    auto pill = [&](float x, float width, const char *label, unsigned bit, Special s = none) {
        layout.push_back({CGRectMake(x, T + 6, width, 32), false, false, label, bit, s});
    };
    // The top centre: the editor's buttons while editing
    if (editing) {
        Element d{CGRectMake(w / 2 - 92, T + 6, 88, 32), false, false, "Done", 0, done};
        Element r{CGRectMake(w / 2 + 4, T + 6, 88, 32), false, false, "Reset", 0, resetLayout};
        d.editable = r.editable = false;
        layout.push_back(d);
        layout.push_back(r);
    } else {
        pill(w / 2 - 82, 78, "Pause", 0, pause);
        pill(w / 2 + 4, 64, "Map", PAD_BACK);
        layout.back().editable = false;
        layout[layout.size() - 2].editable = false;
    }
    auto button = [&](float fromRight, float fromBottom, float r, const char *label, unsigned bit,
                      Special s = none, bool primary = false) {
        layout.push_back({circleAt(R - fromRight * k, B - fromBottom * k, r * k), true, false, label, bit, s, primary});
    };
    if (!car) {
        button(64, 76, 44, "FIRE", 0, fire, true);
        button(158, 50, 30, "Reload", PAD_B);
        button(140, 136, 30, "Jump", PAD_X);
        button(64, 180, 30, "Use", PAD_Y);
        button(228, 112, 26, "Roll", 0, roll);
        button(222, 32, 22, "Crouch", PAD_RB);
        button(64, 256, 22, "Aim", 0, aim);
        pill(R - 186, 90, "Holster", 0, holster);
        layout.push_back({CGRectMake(R - 92, T + 6, 44, 32), false, false, "<", PAD_UP, none, false, true});
        layout.push_back({CGRectMake(R - 44, T + 6, 44, 32), false, false, ">", PAD_DOWN, none, false, true});
    } else {
        // Pedals left of the speedometer (about 130 points of the bottom right)
        const float bottom = B - 8 * k;
        float gasW = 88 * k, gasH = 150 * k, brakeH = 110 * k;
        float gasX = R - (controller ? 60 : 158) * k - gasW;
        layout.push_back({CGRectMake(gasX, bottom - gasH, gasW, gasH), false, true, "GAS", 0, gas});
        layout.push_back({CGRectMake(gasX - 14 * k - gasW, bottom - brakeH, gasW, brakeH), false, true, "BRAKE", 0, brake});
        if (controller) {
            // A row in the space between the top pills and the pedals: Handbrake over Gas,
            // Horn over Brake, Limit further left
            const float y = ((T + 38) + (bottom - gasH)) / 2;
            const float gasMid = gasX + gasW / 2, brakeMid = gasMid - 14 * k - gasW;
            layout.push_back({circleAt(gasMid, y, 34 * k), true, false, "Handbrake", PAD_X});
            layout.push_back({circleAt(brakeMid, y, 26 * k), true, false, "Horn", PAD_L3});
            layout.push_back({circleAt(brakeMid - 90 * k, y, 22 * k), true, false, "Limit", PAD_B});
        } else {
            button(100, 196, 34, "Handbrake", PAD_X);
            button(30, 262, 24, "Horn", PAD_L3);
            button(110, 282, 22, "Limit", PAD_B);
        }
        pill(R - 178, 86, "Camera", PAD_R3);
        pill(R - 86, 86, "Get out", PAD_Y);
        // The steering slider: its own area, under the left thumb
        float half = 140 * k;
        const CGRect slider = CGRectMake(CGRectGetMinX(safe) + 20, B - 110 * k - 24, 2 * half, 48);
        layout.push_back({slider, false, false, "Steer", 0, steerTrack});
        // Looking around while held: left, right, and both at once to look behind, as the game has it
        const float lookY = CGRectGetMinY(slider) - 16 - 22 * k;
        layout.push_back({circleAt(CGRectGetMinX(slider) + 24 * k, lookY, 22 * k), true, false, "<", PAD_LB,
                          none, false, true});
        layout.push_back({circleAt(CGRectGetMidX(slider), lookY, 24 * k), true, false, "Behind", PAD_LB | PAD_RB});
        layout.push_back({circleAt(CGRectGetMaxX(slider) - 24 * k, lookY, 22 * k), true, false, ">", PAD_RB,
                          none, false, true});
    }
    for (auto &e : layout)
        if (e.editable) {
            e.frame = applyChange(e, e.frame);
            auto it = changes.find(key(e));
            e.hidden = it != changes.end() && it->second.hidden && e.special != steerTrack;
        }
    layoutW = w; layoutH = h; layoutSafe = safe;
}

const Element *track() {
    for (auto &e : layout)
        if (e.special == steerTrack) return &e;
    return nullptr;
}

int hit(CGPoint p) {
    // Last drawn on top: search backwards
    for (int i = int(layout.size()) - 1; i >= 0; --i) {
        const Element &e = layout[i];
        if (e.special == steerTrack && !editing) continue;  // the left half steers wherever it's touched
        if (e.hidden && !editing) continue;
        CGRect r = CGRectInset(e.frame, -8, -8);  // a little slack around each
        if (!CGRectContainsPoint(r, p)) continue;
        if (e.round) {
            float dx = p.x - CGRectGetMidX(e.frame), dy = p.y - CGRectGetMidY(e.frame);
            float rr = e.frame.size.width / 2 + 8;
            if (dx * dx + dy * dy > rr * rr) continue;
        }
        return i;
    }
    return -1;
}

void ensureLayout(float w, float h, CGRect safe, bool controller) {
    bool car = mafia::playerInCar;
    if (layout.empty() || w != layoutW || h != layoutH || car != layoutCar || controller != layoutController ||
        !CGRectEqualToRect(safe, layoutSafe)) {
        if (!layout.empty() && car != layoutCar) fingers.clear();  // the buttons under them changed
        build(w, h, safe, car, controller);
        dirty = true;
    }
}

void rebuild() { build(layoutW, layoutH, layoutSafe, layoutCar, layoutController); dirty = true; }

float pedalValue(const Element &e, CGPoint p) {
    // Pressed anywhere is at least a third; sliding up to the top is full
    float f = (CGRectGetMaxY(e.frame) - p.y) / e.frame.size.height;
    return std::clamp(0.35f + 0.65f * f, 0.35f, 1.0f);
}


// The editor's × (or +, to show again) at a control's top right corner
bool hideable(const Element &e) { return e.editable && e.special != steerTrack; }
CGPoint badgeAt(const Element &e) {
    const CGRect r = e.frame;
    if (e.round) {
        float rad = r.size.width / 2;
        return CGPointMake(CGRectGetMidX(r) + rad * 0.71f, CGRectGetMidY(r) - rad * 0.71f);
    }
    return CGPointMake(CGRectGetMaxX(r) - 6, CGRectGetMinY(r) + 4);
}

// The editor's touches
void editFinger(Phase phase, uintptr_t id, CGPoint p) {
    if (phase == down) {
        for (int i = int(layout.size()) - 1; i >= 0; --i)
            if (hideable(layout[i]) && distance(p, badgeAt(layout[i])) <= 16) {
                Change &c = changes[key(layout[i])];
                c.hidden = !c.hidden;
                rebuild();
                return;
            }
        Finger f;
        f.start = f.last = p;
        f.downAt = now();
        f.element = hit(p);
        f.kind = Finger::editIdle;
        if (f.element >= 0) {
            const Element &e = layout[f.element];
            if (e.special == done) { saveChanges(); editing = false; fingers.clear(); rebuild(); return; }
            if (e.special == resetLayout) {
                std::string prefix = layoutName() + "/";
                for (auto it = changes.begin(); it != changes.end();)
                    it = it->first.rfind(prefix, 0) == 0 ? changes.erase(it) : std::next(it);
                fingers.clear();
                rebuild();
                return;
            }
            if (e.editable) f.kind = Finger::editMove;
        }
        // A second finger while one holds a control: resize that control
        for (auto &[_, g] : fingers)
            if (g.kind == Finger::editMove) {
                pinchElement = g.element;
                pinchStartScale = changes[key(layout[g.element])].scale;
                pinchStartDistance = std::max(20.0f, distance(g.last, p));
                f.kind = Finger::editIdle;
                f.element = -1;
                break;
            }
        fingers[id] = f;
        dirty = true;
        return;
    }
    auto it = fingers.find(id);
    if (it == fingers.end()) return;
    Finger &f = it->second;
    if (phase == moved) {
        if (pinchElement >= 0) {
            // Both fingers' distance now against when the second landed
            std::vector<CGPoint> points;
            for (auto &[i, g] : fingers) points.push_back(i == id ? p : g.last);
            if (points.size() >= 2) {
                Change &c = changes[key(layout[pinchElement])];
                c.scale = std::clamp(pinchStartScale * distance(points[0], points[1]) / pinchStartDistance, 0.5f, 2.5f);
            }
        } else if (f.kind == Finger::editMove) {
            Change &c = changes[key(layout[f.element])];
            c.dx += p.x - f.last.x;
            c.dy += p.y - f.last.y;
        }
        f.last = p;
        rebuild();
        return;
    }
    fingers.erase(it);
    if (fingers.size() < 2) pinchElement = -1;
    dirty = true;
}
}  // namespace

void start(Mode m) { mode = m; }

void reset() {
    if (!fingers.empty()) dirty = true;
    fingers.clear();
    pinchElement = -1;
    lookX = lookY = 0;
}

bool otherInput;  // a controller, keyboard or mouse, as active() last heard (every frame)

bool active(bool controllerConnected) {
    otherInput = controllerConnected;
    if (mode == Mode::off || mafia::menuOpen) return false;
    return mode == Mode::on || !controllerConnected;
}

// The touchpad (menus on AirPlay)
struct Pad1 { CGPoint start, last; };
std::map<uintptr_t, Pad1> padFingers;
double padDownAt;
size_t padMost;              // fingers down at once in this gesture
float padMoved, padDX, padDY;  // points moved in the gesture; movement not yet taken
float padWidth = 1;          // the phone surface's width in points
int padClick;                // frames the tap's click is still held
bool padWas;

// A cutscene: no controls, and a tap anywhere presses Enter, which skips it
bool skipTapped, skipWas;

bool backHeld, backWas;
uintptr_t backFinger;

bool menuBackShown() {
    return (mode == Mode::on || (mode == Mode::automatic && !otherInput)) && mafia::menuOpen && !mafia::ios::onAirPlay();
}
CGRect backRect(CGRect safe) { return CGRectMake(CGRectGetMinX(safe) + 12, CGRectGetMinY(safe) + 10, 84, 36); }

bool menuFinger(Phase phase, uintptr_t id, float x, float y, CGRect safe) {
    if (!menuBackShown()) { backHeld = false; return false; }
    CGPoint p = CGPointMake(x, y);
    if (phase == down) {
        if (backHeld || !CGRectContainsPoint(CGRectInset(backRect(safe), -10, -10), p)) return false;
        backHeld = true;
        backFinger = id;
        dirty = true;
        return true;
    }
    if (!backHeld || id != backFinger) return false;
    if (phase == up) {
        backHeld = false;
        dirty = true;
        if (CGRectContainsPoint(CGRectInset(backRect(safe), -24, -24), p)) pauseTapped = true;
    }
    return true;
}

bool touchpadActive() { return mode != Mode::off && mafia::menuOpen && mafia::ios::onAirPlay(); }

void padFinger(Phase phase, uintptr_t id, CGPoint p, float w) {
    padWidth = w;
    if (phase == down) {
        if (padFingers.empty()) { padDownAt = now(); padMost = 0; padMoved = 0; }
        padFingers[id] = {p, p};
        padMost = std::max(padMost, padFingers.size());
        return;
    }
    auto it = padFingers.find(id);
    if (it == padFingers.end()) return;
    float dx = float(p.x - it->second.last.x), dy = float(p.y - it->second.last.y);
    it->second.last = p;
    padMoved += std::fabs(dx) + std::fabs(dy);
    if (padFingers.size() == 1) { padDX += dx; padDY += dy; }
    if (phase != up) return;
    padFingers.erase(it);
    if (!padFingers.empty()) return;
    if (now() - padDownAt < 0.3 && padMoved < 12) {
        if (padMost >= 2) pauseTapped = true;  // back, as Escape
        else padClick = 2;
    }
}

bool touchpad(int width, int &dx, int &dy, bool &button) {
    if (!touchpadActive()) { padFingers.clear(); padDX = padDY = 0; padClick = 0; return false; }
    // Crossing the phone's width moves the cursor across one and a half pictures
    float k = 1.5f * width / padWidth;
    dx = int(padDX * k);
    dy = int(padDY * k);
    padDX -= dx / k;
    padDY -= dy / k;
    button = padClick > 0;
    if (padClick > 0) --padClick;
    return true;
}

void finger(Phase phase, uintptr_t id, float x, float y, float w, float h, CGRect safe) {
    bool controller = mafia::ios::onAirPlay();
    if (controller && touchpadActive()) { padFinger(phase, id, CGPointMake(x, y), w); return; }
    if (mafia::cutscenePlaying) {
        if (phase == down) skipTapped = true;
        if (phase == up && fingers.erase(id)) dirty = true;  // held since before it
        return;
    }
    ensureLayout(w, h, safe, controller);
    CGPoint p = CGPointMake(x, y);
    if (editing) { editFinger(phase, id, p); return; }
    if (phase == down) {
        Finger f;
        f.start = f.last = p;
        f.downAt = now();
        f.element = hit(p);
        if (f.element >= 0) {
            f.kind = Finger::button;
            const Element &e = layout[f.element];
            if (e.special == roll) {
                // Toward where the stick points, or the side last moved to
                int side = lastSide;
                for (auto &[_, g] : fingers)
                    if (g.kind == Finger::stick && std::fabs(g.last.x - g.start.x) > 8) side = g.last.x < g.start.x ? -1 : 1;
                rollPending = side;
            }
        } else if (x < w * 0.45f) {
            f.kind = layoutCar ? Finger::steer : Finger::stick;
        } else {
            f.kind = Finger::look;
        }
        fingers[id] = f;
        dirty = true;
        return;
    }
    auto it = fingers.find(id);
    if (it == fingers.end()) return;
    Finger &f = it->second;
    if (phase == moved) {
        // Looking: the look area, and dragging off Fire or Aim aims while shooting, as mobile shooters do
        bool aims = f.kind == Finger::look ||
                    (f.kind == Finger::button && (layout[f.element].special == fire || layout[f.element].special == aim));
        if (aims) {
            lookX += (p.x - f.last.x) * countsPerPoint;
            lookY += (p.y - f.last.y) * countsPerPoint;
        }
        f.last = p;
        if (f.kind != Finger::look) dirty = true;
        return;
    }
    // Lifted
    if (f.kind == Finger::button) {
        Special s = layout[f.element].special;
        // A tap holsters; holding drops the weapon
        if (s == holster) pulses.push_back({now() - f.downAt >= holdToDrop ? PAD_RIGHT : PAD_LEFT, now() + 0.12});
        // Pause on release, so holding it can open the editor instead
        if (s == pause && now() - f.downAt < holdToEdit) pauseTapped = true;
    }
    fingers.erase(it);
    dirty = true;
}

void addTo(Pad &p) {
    double t = now();
    p.connected = true;
    if (editing || mafia::cutscenePlaying) return;
    // Pause held long enough: the editor
    for (auto &[_, f] : fingers)
        if (f.kind == Finger::button && layout[f.element].special == pause && t - f.downAt >= holdToEdit) {
            editing = true;
            fingers.clear();
            lookX = lookY = 0;
            rebuild();
            return;
        }
    float stickR = 62 * (layoutController ? 1.2f : 1.0f);
    for (auto &[_, f] : fingers) {
        switch (f.kind) {
        case Finger::stick: {
            float dx = (f.last.x - f.start.x) / stickR, dy = (f.last.y - f.start.y) / stickR;
            float m = std::sqrt(dx * dx + dy * dy);
            if (m > 1) { dx /= m; dy /= m; }
            if (m < 0.12f) dx = dy = 0;  // a dead zone
            p.lx = std::clamp(p.lx + dx, -1.0f, 1.0f);
            p.ly = std::clamp(p.ly + dy, -1.0f, 1.0f);
            if (std::fabs(dx) > 0.3f) lastSide = dx < 0 ? -1 : 1;
            break;
        }
        case Finger::steer:
            if (const Element *e = track())
                p.lx = std::clamp(float(f.last.x - CGRectGetMidX(e->frame)) / float(e->frame.size.width / 2), -1.0f, 1.0f);
            break;
        case Finger::button: {
            const Element &e = layout[f.element];
            p.buttons |= e.bit;
            if (e.special == fire) p.rt = 1;
            if (e.special == aim) p.lt = 1;
            if (e.special == gas) p.rt = std::max(p.rt, pedalValue(e, f.last));
            if (e.special == brake) p.lt = std::max(p.lt, pedalValue(e, f.last));
            break;
        }
        default: break;
        }
    }
    pulses.erase(std::remove_if(pulses.begin(), pulses.end(), [&](const Pulse &u) { return u.until < t; }), pulses.end());
    for (auto &u : pulses) p.buttons |= u.bit;
    if (rollPending) { p.roll = rollPending; rollPending = 0; }
}

bool editingLayout() { return editing; }

void look(int &dx, int &dy) {
    dx = int(lookX);
    dy = int(lookY);
    lookX -= dx;
    lookY -= dy;
}

bool skip() {
    bool t = skipTapped;
    skipTapped = false;
    return t;
}

bool escape() {
    bool e = pauseTapped;
    pauseTapped = false;
    return e;
}

bool changed() {
    // The layout follows the player getting in and out of a car without a touch
    if (!layout.empty() && mafia::playerInCar != layoutCar) dirty = true;
    if (touchpadActive() != padWas) { padWas = !padWas; dirty = true; }
    if (menuBackShown() != backWas) { backWas = !backWas; dirty = true; }
    if (mafia::cutscenePlaying != skipWas) {
        skipWas = !skipWas;
        fingers.clear();  // nothing stays held into or out of the cutscene
        lookX = lookY = 0;
        dirty = true;
    }
    return dirty;
}

// ---- drawing

namespace {
CGColorRef gray(float w, float a) {
    static CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGFloat c[] = {w, w, w, a};
    return (CGColorRef)CFAutorelease(CGColorCreate(space, c));
}
CGColorRef rgba(float r, float g, float b, float a) {
    static CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGFloat c[] = {r, g, b, a};
    return (CGColorRef)CFAutorelease(CGColorCreate(space, c));
}

void text(CGContextRef ctx, const char *s, CGPoint c, float size, float alpha) {
    CTFontRef font = CTFontCreateWithName(CFSTR("Helvetica-Bold"), size, nullptr);
    CFStringRef str = CFStringCreateWithCString(nullptr, s, kCFStringEncodingUTF8);
    const void *keys[] = {kCTFontAttributeName, kCTForegroundColorAttributeName};
    const void *values[] = {font, gray(1, alpha)};
    CFDictionaryRef attrs = CFDictionaryCreate(nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    CFAttributedStringRef as = CFAttributedStringCreate(nullptr, str, attrs);
    CTLineRef line = CTLineCreateWithAttributedString(as);
    CGRect b = CTLineGetBoundsWithOptions(line, kCTLineBoundsUseOpticalBounds);
    CGContextSaveGState(ctx);
    // The context is y down; CoreText draws y up
    CGContextTranslateCTM(ctx, c.x, c.y);
    CGContextScaleCTM(ctx, 1, -1);
    CGContextSetTextPosition(ctx, -b.size.width / 2 - b.origin.x, -b.size.height / 2 - b.origin.y);
    CTLineDraw(line, ctx);
    CGContextRestoreGState(ctx);
    CFRelease(line); CFRelease(as); CFRelease(attrs); CFRelease(str); CFRelease(font);
}

// A triangle centred by eye: its visual centre is a third of its width from the flat side
void triangle(CGContextRef ctx, CGPoint c, bool left, float scale = 1) {
    const float h = 12 * scale, w = 11 * scale;
    float flat = left ? c.x + w / 3 : c.x - w / 3, tip = left ? flat - w : flat + w;
    CGContextBeginPath(ctx);
    CGContextMoveToPoint(ctx, flat, c.y - h / 2);
    CGContextAddLineToPoint(ctx, flat, c.y + h / 2);
    CGContextAddLineToPoint(ctx, tip, c.y);
    CGContextClosePath(ctx);
    CGContextSetFillColorWithColor(ctx, gray(1, 0.95f));
    CGContextFillPath(ctx);
}

void circle(CGContextRef ctx, CGPoint c, float r, CGColorRef fill, CGColorRef stroke) {
    CGRect rect = CGRectMake(c.x - r, c.y - r, 2 * r, 2 * r);
    CGContextSetFillColorWithColor(ctx, fill);
    CGContextFillEllipseInRect(ctx, rect);
    if (stroke) {
        CGContextSetStrokeColorWithColor(ctx, stroke);
        CGContextSetLineWidth(ctx, 1.5f);
        CGContextStrokeEllipseInRect(ctx, CGRectInset(rect, 0.75f, 0.75f));
    }
}

void shape(CGContextRef ctx, const Element &e, bool held, float pressure, float steerAt) {
    CGRect r = e.frame;
    float corner = e.pedal ? 18 : std::min(r.size.width, r.size.height) / 2;
    CGPathRef path = e.round ? CGPathCreateWithEllipseInRect(r, nullptr)
                             : CGPathCreateWithRoundedRect(r, corner, corner, nullptr);
    CGColorRef fill = e.primary ? rgba(0.75f, 0.1f, 0.12f, held ? 0.8f : 0.55f)
                                : gray(held ? 0.35f : 0, e.special == steerTrack ? 0.25f : held ? 0.5f : 0.32f);
    if (editing && e.editable) fill = rgba(0.2f, 0.4f, 0.75f, held ? 0.6f : 0.4f);
    CGContextAddPath(ctx, path);
    CGContextSetFillColorWithColor(ctx, fill);
    CGContextFillPath(ctx);
    if (e.pedal && pressure > 0) {
        // How hard it's pressed, from the bottom
        CGContextSaveGState(ctx);
        CGContextAddPath(ctx, path);
        CGContextClip(ctx);
        float hgt = r.size.height * pressure;
        CGContextSetFillColorWithColor(ctx, e.special == gas ? rgba(0.2f, 0.65f, 0.3f, 0.6f) : rgba(0.75f, 0.1f, 0.12f, 0.6f));
        CGContextFillRect(ctx, CGRectMake(r.origin.x, CGRectGetMaxY(r) - hgt, r.size.width, hgt));
        CGContextRestoreGState(ctx);
    }
    CGContextAddPath(ctx, path);
    CGContextSetStrokeColorWithColor(ctx, gray(1, held ? 0.85f : e.special == steerTrack ? 0.45f : 0.55f));
    CGContextSetLineWidth(ctx, 1.5f);
    if (editing && e.editable) {
        CGFloat dash[] = {6, 4};
        CGContextSetLineDash(ctx, 0, dash, 2);
    }
    CGContextStrokePath(ctx);
    CGContextSetLineDash(ctx, 0, nullptr, 0);
    CGPathRelease(path);
    CGPoint c = CGPointMake(CGRectGetMidX(r), CGRectGetMidY(r));
    float scale = std::clamp(float(r.size.height) / 32, 0.7f, 2.0f);
    if (e.special == steerTrack) {
        float h = r.size.height / 2;
        triangle(ctx, CGPointMake(r.origin.x + h, c.y), true, scale / 1.5f);
        triangle(ctx, CGPointMake(CGRectGetMaxX(r) - h, c.y), false, scale / 1.5f);
        float kx = std::clamp(steerAt, float(r.origin.x + h + 4), float(CGRectGetMaxX(r) - h - 4));
        circle(ctx, CGPointMake(kx, c.y), h * 1.15f, gray(1, held ? 0.45f : 0.3f), nullptr);
        if (editing) text(ctx, "Steer", CGPointMake(c.x, CGRectGetMaxY(r) + 12), 10, 0.8f);
        return;
    }
    if (e.arrow) triangle(ctx, c, e.label[0] == '<', scale);
    else if (e.pedal) text(ctx, e.label, CGPointMake(c.x, r.origin.y + 22), 14, 0.95f);
    else {
        float size = e.primary ? 15 * float(r.size.width) / 88 : e.round ? std::clamp(float(r.size.width) / 5.5f, 9.0f, 16.0f) : 12 * scale;
        text(ctx, e.label, c, std::strlen(e.label) > 7 && e.round ? size * 0.85f : size, 0.95f);
    }
}
constexpr float stickRadius = 62, knobRadius = 26;

// What a control looks like: where it's drawn, and what its picture depends on
struct Look {
    CGRect area;
    float a, b, c;
    bool operator==(const Look &o) const { return CGRectEqualToRect(area, o.area) && a == o.a && b == o.b && c == o.c; }
};
std::vector<Look> looks;
int looksScreen = -1;
unsigned looksBuild;
}  // namespace

std::vector<CGRect> damage(float w, float h, CGRect safe) {
    enum { back, cutscene, editor, controls };
    ensureLayout(w, h, safe, false);
    const int screen = menuBackShown() ? back : mafia::cutscenePlaying ? cutscene : editing ? editor : controls;
    std::vector<Look> now;
    if (screen == controls) {
        const Finger *left = nullptr, *steering = nullptr;
        for (auto &[_, f] : fingers) {
            if (f.kind == Finger::stick) left = &f;
            if (f.kind == Finger::steer) steering = &f;
        }
        if (!layoutCar) {
            const CGPoint c = left ? left->start : CGPointMake(CGRectGetMinX(safe) + 40 + stickRadius, CGRectGetMaxY(safe) - 40 - stickRadius);
            // The knob's centre stays inside the stick
            now.push_back({circleAt(c.x, c.y, stickRadius + knobRadius), float(left != nullptr),
                           left ? float(left->last.x) : 0, left ? float(left->last.y) : 0});
        }
        for (size_t i = 0; i < layout.size(); ++i) {
            const Element &e = layout[i];
            Look l{e.frame, 0, 0, 0};
            if (e.special == steerTrack) {
                l.area = CGRectInset(e.frame, 0, -e.frame.size.height * 0.1f);  // the knob is higher than its track
                if (steering) { l.a = 1; l.b = steering->last.x; }
            }
            for (auto &[_, f] : fingers)
                if (f.kind == Finger::button && f.element == int(i)) {
                    l.a = 1;
                    if (e.pedal) l.c = pedalValue(e, f.last);
                }
            now.push_back(l);
        }
    }
    std::vector<CGRect> parts;
    const bool anew = screen != looksScreen || builds != looksBuild || now.size() != looks.size();
    if (anew || screen != controls) {
        if (anew || dirty) parts.push_back(CGRectMake(0, 0, w, h));
    } else {
        auto add = [&](const CGRect &r) {
            const CGRect part = CGRectIntersection(CGRectIntegral(CGRectInset(r, -2, -2)), CGRectMake(0, 0, w, h));
            if (!CGRectIsEmpty(part)) parts.push_back(part);  // the editor can move a control off the screen
        };
        for (size_t i = 0; i < now.size(); ++i)
            if (!(now[i] == looks[i])) {
                add(looks[i].area);
                if (!CGRectEqualToRect(now[i].area, looks[i].area)) add(now[i].area);
            }
    }
    looks = std::move(now);
    looksScreen = screen;
    looksBuild = builds;
    dirty = false;
    return parts;
}

void draw(CGContextRef ctx, float w, float h, CGRect safe, bool controller) {
    if (!controller && menuBackShown()) {
        dirty = false;
        @autoreleasepool {
            CGRect r = backRect(safe);
            CGPathRef path = CGPathCreateWithRoundedRect(r, r.size.height / 2, r.size.height / 2, nullptr);
            CGContextAddPath(ctx, path);
            CGContextSetFillColorWithColor(ctx, gray(backHeld ? 0.45f : 0.1f, backHeld ? 0.6f : 0.45f));
            CGContextFillPath(ctx);
            CGContextAddPath(ctx, path);
            CGContextSetStrokeColorWithColor(ctx, gray(1, 0.6f));
            CGContextSetLineWidth(ctx, 1.5f);
            CGContextStrokePath(ctx);
            CGPathRelease(path);
            triangle(ctx, CGPointMake(CGRectGetMinX(r) + 20, CGRectGetMidY(r)), true, 0.8f);
            text(ctx, "Back", CGPointMake(CGRectGetMidX(r) + 8, CGRectGetMidY(r)), 14, 0.95f);
        }
        return;
    }
    ensureLayout(w, h, safe, controller);
    dirty = false;
    @autoreleasepool {
        if (controller) {
            // Over MafiaGroundView (airplay.mm)
            if (mafia::cutscenePlaying && !touchpadActive()) {
                text(ctx, "Tap to skip", CGPointMake(w / 2, h / 2), 14, 0.5f);
                return;
            }
            if (touchpadActive()) {
                text(ctx, "Touchpad", CGPointMake(w / 2, h / 2 - 22), 22, 0.85f);
                text(ctx, "Drag to move the cursor  ·  tap to click  ·  two-finger tap to go back",
                     CGPointMake(w / 2, h / 2 + 14), 12, 0.6f);
                return;
            }
            text(ctx, layoutCar ? "Playing on AirPlay  ·  in a car" : "Playing on AirPlay  ·  on foot",
                 CGPointMake(w / 2, CGRectGetMaxY(safe) - 16), 11, 0.5f);
        }
        if (mafia::cutscenePlaying && !controller) return;  // nothing over a cutscene
        if (editing) {
            CGContextSetFillColorWithColor(ctx, gray(0, 0.35f));
            CGContextFillRect(ctx, CGRectMake(0, 0, w, h));
            text(ctx, "Drag a control to move it. Pinch, or hold it and touch with a second finger, to resize.",
                 CGPointMake(w / 2, h / 2 - 9), 12, 0.85f);
            text(ctx, "Tap × to hide a control, + to show it again.", CGPointMake(w / 2, h / 2 + 9), 12, 0.85f);
        }
        float stickR = stickRadius * (controller ? 1.2f : 1.0f);
        const CGRect visible = CGContextGetClipBoundingBox(ctx);
        // The floating stick, where the thumb landed, or a hint where it appears
        const Finger *left = nullptr;
        float steerAt = -1;
        for (auto &[_, f] : fingers) {
            if (f.kind == Finger::stick) left = &f;
            if (f.kind == Finger::steer) steerAt = f.last.x;
        }
        if (!layoutCar) {
            if (left) {
                circle(ctx, left->start, stickR, gray(0, 0.22f), gray(1, 0.45f));
                float dx = left->last.x - left->start.x, dy = left->last.y - left->start.y;
                float m = std::sqrt(dx * dx + dy * dy);
                if (m > stickR) { dx *= stickR / m; dy *= stickR / m; }
                circle(ctx, CGPointMake(left->start.x + dx, left->start.y + dy), 26, gray(1, 0.4f), nullptr);
            } else {
                CGPoint c = CGPointMake(CGRectGetMinX(safe) + 40 + stickR, CGRectGetMaxY(safe) - 40 - stickR);
                circle(ctx, c, stickR, gray(0, 0.12f), gray(1, 0.22f));
                circle(ctx, c, 26, gray(1, 0.15f), nullptr);
            }
        }
        for (size_t i = 0; i < layout.size(); ++i) {
            bool held = false;
            float pressure = 0;
            for (auto &[_, f] : fingers)
                if ((f.kind == Finger::button || f.kind == Finger::editMove) && f.element == int(i)) {
                    held = true;
                    if (layout[i].pedal && !editing) pressure = pedalValue(layout[i], f.last);
                }
            const Element &e = layout[i];
            if (e.hidden && !editing) continue;
            if (!CGRectIntersectsRect(CGRectInset(e.frame, -24, -24), visible)) continue;
            CGContextSaveGState(ctx);
            if (e.hidden) CGContextSetAlpha(ctx, 0.35f);
            if (e.special == steerTrack) {
                held = steerAt >= 0;
                shape(ctx, e, held, 0, held ? steerAt : float(CGRectGetMidX(e.frame)));
            } else {
                shape(ctx, e, held, pressure, 0);
            }
            CGContextRestoreGState(ctx);
            if (editing && hideable(e)) {
                CGPoint b = badgeAt(e);
                circle(ctx, b, 10, e.hidden ? rgba(0.2f, 0.55f, 0.3f, 0.95f) : rgba(0.7f, 0.12f, 0.12f, 0.95f),
                       gray(1, 0.9f));
                text(ctx, e.hidden ? "+" : "×", b, 13, 1);
            }
        }
    }
}

bool overGame() { return !mafia::ios::onAirPlay(); }
} }  // namespace mafia::touch
