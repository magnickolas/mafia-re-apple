// The game's force feedback, made for DirectInput joysticks and wheels, as vibration. C_ff_manager creates and starts
// its effects as ever; here each one only keeps its forces, and vibrationLevels adds up those playing for a controller's
// two motors or the phone's Taptic Engine (host.cpp sends them). A force that pushes a stick to a side has no side
// here, so only its strength counts, and the wheel's springs and friction, which resist but don't shake, are silent.
#include "ijoy.h"
#include "vibration.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

namespace mafia {
bool vibration = true;
namespace {
using Clock = std::chrono::steady_clock;

class Effect;
std::vector<Effect *> effects;

class Effect : public C_FF_effect {
    uint references = 1;
    int type = FF_NONE;
    float gain = 1, magnitude = 0, end = 0;
    uint duration = 0, period = 0;  // microseconds; a duration of 0 is endless
    bool started = false;
    Clock::time_point start;

    float elapsed() const { return std::chrono::duration<float, std::micro>(Clock::now() - start).count(); }
    bool playing() const { return started && (!duration || elapsed() < duration); }

public:
    Effect() { effects.push_back(this); }
    ~Effect() { effects.erase(std::find(effects.begin(), effects.end(), this)); }

    void add(float &low, float &high) const {
        if (!playing()) return;
        const float t = elapsed();
        float l = 0, h = 0;
        switch (type) {
        case FF_CONSTANT_FORCE:  // a shot, a hit
            l = std::fabs(magnitude);
            h = l * 0.6f;
            break;
        case FF_RAMP_FORCE:  // a fall
            l = std::fabs(magnitude + (end - magnitude) * (duration ? t / duration : 0));
            h = l * 0.4f;
            break;
        case FF_SQUARE:  // a crash
            l = std::fabs(magnitude);
            h = l * 0.7f;
            break;
        case FF_SINE:
        case FF_TRIANGLE:
        case FF_SAWTOOTH_UP:
        case FF_SAWTOOTH_DOWN:
            if (duration)  // a jump: one slow sway of the stick
                l = std::fabs(magnitude * std::sin(6.2831853f * t / std::max(period, 1u))) * 0.4f;
            else {  // the road and the engine: a steady hum
                h = std::fabs(magnitude);
                l = h * 0.5f;
            }
            break;
        }
        low += l * gain;
        high += h * gain;
    }

    uint AddRef() override { return ++references; }
    uint Release() override {
        const uint left = --references;
        if (!left) delete this;
        return left;
    }
    bool Play(uint, bool) override { start = Clock::now(); return started = true; }
    bool Stop(bool) override { started = false; return true; }
    bool SetEffect(int t, float, uint d, float g, const char *, const void *) override {
        type = t; duration = d; gain = g;
        return true;
    }
    bool SetAxes(int, const uchar *) override { return true; }
    bool SetGain(float g, bool) override { gain = g; return true; }
    bool UpdateGain() override { return true; }
    bool SetDirection(float, bool) override { return true; }
    bool UpdateDirection() override { return true; }
    bool SetDuration(uint d, bool) override { duration = d; return true; }
    bool UpdateDuration() override { return true; }
    bool SetEnvelope(float, uint, float, uint, bool) override { return true; }
    bool UpdateEnvelope() override { return true; }
    bool SetConstantForce(float m, bool) override { magnitude = m; return true; }
    bool SetRampForce(float a, float b, bool) override { magnitude = a; end = b; return true; }
    bool SetPeriodic(float m, float, float, uint p, bool) override { magnitude = m; period = p; return true; }
    bool SetCondition(const S_condition *, const S_condition *, bool) override { return true; }
    bool UpdateEffect() override { return true; }
    bool GetEffectCaps(S_joy_effect_caps *, int) override { return false; }
    int GetType() override { return type; }
    bool GetStatus(uint *status) override { *status = playing() ? FF_STATUS_PLAYING : 0; return true; }
};
}

C_FF_effect *newVibration() { return new Effect; }

void vibrationLevels(float &low, float &high) {
    low = high = 0;
    for (const Effect *e : effects) e->add(low, high);
    low = std::min(low, 1.0f);
    high = std::min(high, 1.0f);
}
}
