// midi_mouse_coremidi.h: listens to every CoreMIDI source on iOS or macOS and hands over mouse
// events. Built on midi_mouse.h. Link CoreMIDI and CoreFoundation.
//
//   static void on_event(const midi_mouse_event *e, void *context) { ... }
//   midi_mouse_coremidi_start("My Game", on_event, NULL);   // main thread, once
//
// The callback runs on CoreMIDI's own thread, so queue the events to your game thread (or post
// them as your engine's mouse events, as an SDL3 app can with SDL_PushEvent). Adapters plugged in
// later are picked up: CoreMIDI reports new sources, and every source not yet connected is then
// connected.
//
// MIT License: see LICENSE.
#ifndef MIDI_MOUSE_COREMIDI_H
#define MIDI_MOUSE_COREMIDI_H

#include <stdint.h>

#include "midi_mouse.h"

#ifdef __cplusplus
extern "C" {
#endif

// 0 when listening; a CoreMIDI error otherwise. A second call does nothing and returns 0.
int32_t midi_mouse_coremidi_start(const char *client_name, midi_mouse_callback callback,
                                  void *context);

// Messages the sequence numbers show as lost since the start.
uint32_t midi_mouse_coremidi_lost(void);

// Whether any mouse event has arrived since the start.
int midi_mouse_coremidi_seen(void);

#ifdef __cplusplus
}
#endif

#endif
