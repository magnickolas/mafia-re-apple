// The game's vibration on the iPhone's own Taptic Engine, for the on-screen controls: one endless Core Haptics event
// whose strength and sharpness follow the levels host.cpp passes each frame.
#import <Foundation/Foundation.h>
#import <CoreHaptics/CoreHaptics.h>
#include "ios.h"
#include <algorithm>
#include <atomic>
#include <cstdio>

namespace mafia::ios {
static CHHapticEngine *engine;
static id<CHHapticAdvancedPatternPlayer> player;
enum { STOPPED, STARTING, RUNNING };
static std::atomic<int> state{STOPPED};  // the engine's handlers run on its own thread

static bool makePlayer() {
    NSError *error = nil;
    // The parameters sent later multiply the strength, 1, and add to the sharpness, 0
    CHHapticEvent *event = [[CHHapticEvent alloc]
        initWithEventType:CHHapticEventTypeHapticContinuous
               parameters:@[
                   [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:1],
                   [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:0],
               ]
             relativeTime:0
                 duration:20];
    CHHapticPattern *pattern = [[CHHapticPattern alloc] initWithEvents:@[event] parameters:@[] error:&error];
    if (pattern) player = [engine createAdvancedPlayerWithPattern:pattern error:&error];
    player.loopEnabled = YES;
    if (!player) fprintf(stderr, "Vibration: %s\n", error.localizedDescription.UTF8String);
    return player != nil;
}

void vibrate(float low, float high) {
    static const bool supported = [] {
        if (@available(iOS 13.0, *)) return bool(CHHapticEngine.capabilitiesForHardware.supportsHaptics);
        return false;
    }();
    static bool failed, playing;
    static float sentStrength, sentSharpness;
    if (!supported || failed) return;
    @autoreleasepool {
        if (state == STOPPED) {
            // The first time, or after iOS stopped it with the app in the background. Started ahead of the first
            // shake and without waiting, so that neither a shot nor a frame comes late.
            player = nil;
            playing = false;
            if (!engine) {
                NSError *error = nil;
                engine = [[CHHapticEngine alloc] initAndReturnError:&error];
                if (!engine) {
                    fprintf(stderr, "Vibration: %s\n", error.localizedDescription.UTF8String);
                    failed = true;
                    return;
                }
                engine.playsHapticsOnly = YES;  // leaves the game's sound alone
                engine.stoppedHandler = ^(CHHapticEngineStoppedReason) { state = STOPPED; };
                engine.resetHandler = ^{ state = STOPPED; };
            }
            state = STARTING;
            [engine startWithCompletionHandler:^(NSError *error) { state = error ? STOPPED : RUNNING; }];
            return;
        }
        if (state != RUNNING) return;
        const float strength = std::max(low, high);
        if (strength <= 0) {
            if (playing) [player stopAtTime:CHHapticTimeImmediate error:nil];
            playing = false;
            return;
        }
        const float sharpness = 0.2f + 0.5f * high / (low + high);
        if (!player && !makePlayer()) { failed = true; return; }
        if (playing && strength == sentStrength && sharpness == sentSharpness) return;
        NSArray *parameters = @[
            [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl
                                                            value:strength relativeTime:0],
            [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticSharpnessControl
                                                            value:sharpness relativeTime:0],
        ];
        if (!playing) {
            [player sendParameters:parameters atTime:CHHapticTimeImmediate error:nil];  // no full-strength tick first
            playing = [player startAtTime:CHHapticTimeImmediate error:nil];
        }
        [player sendParameters:parameters atTime:CHHapticTimeImmediate error:nil];
        sentStrength = strength;
        sentSharpness = sharpness;
    }
}
}
