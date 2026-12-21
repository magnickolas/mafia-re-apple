// midi_mouse.h: turns a MIDI byte stream back into mouse events. Header-only, C99 or C++, no
// allocation, no platform code. The protocol: docs/protocol.md.
//
//   midi_mouse_parser p;
//   midi_mouse_init(&p);
//   ... for every chunk of MIDI bytes (CoreMIDI packets, in order):
//   midi_mouse_feed(&p, bytes, n, on_event, context);
//
// One event is 11 bytes: F0 7D 48 4D seq kind a_lo a_hi b_lo b_hi F7. Messages may be split or
// joined anywhere; other MIDI traffic is skipped. Not thread-safe: one stream, one caller at a time.
//
// MIT License: see LICENSE.
#ifndef MIDI_MOUSE_H
#define MIDI_MOUSE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum midi_mouse_kind {
  MIDI_MOUSE_MOTION = 0, // a = dx, b = dy (right and down positive), in mouse counts
  MIDI_MOUSE_BUTTON = 1, // button, down
  MIDI_MOUSE_SCROLL = 2  // a = across (right positive), b = wheel (up positive), in detents
};

// Buttons: 0 left, 1 right, 2 middle, 3 back, 4 forward; higher numbers are extra buttons.
typedef struct midi_mouse_event {
  enum midi_mouse_kind kind;
  int a, b;       // MOTION, SCROLL
  uint8_t button; // BUTTON
  uint8_t down;   // BUTTON: 1 pressed, 0 released
} midi_mouse_event;

typedef void (*midi_mouse_callback)(const midi_mouse_event *event, void *context);

typedef struct midi_mouse_parser {
  uint8_t message[16];
  size_t length;
  uint8_t inside, has_seq, next_seq;
  uint32_t lost; // messages the sequence numbers show as lost
} midi_mouse_parser;

static inline void midi_mouse_init(midi_mouse_parser *p) {
  size_t i;
  for (i = 0; i < sizeof p->message; i++) p->message[i] = 0;
  p->length = 0;
  p->inside = p->has_seq = p->next_seq = 0;
  p->lost = 0;
}

static inline int midi_mouse_value_(uint8_t lo, uint8_t hi) { return lo + (hi << 7) - 8192; }

// Decodes the message just ended; returns 1 and fills *e if it is a mouse event of a known kind.
static inline int midi_mouse_decode_(midi_mouse_parser *p, midi_mouse_event *e) {
  const uint8_t *m = p->message;
  if (p->length != 9 || m[0] != 0x7D || m[1] != 0x48 || m[2] != 0x4D) return 0;
  if (p->has_seq) p->lost += (uint8_t)(m[3] - p->next_seq) & 0x7F;
  p->has_seq = 1;
  p->next_seq = (uint8_t)((m[3] + 1) & 0x7F);
  e->a = e->b = 0;
  e->button = e->down = 0;
  switch (m[4]) {
    case 0: e->kind = MIDI_MOUSE_MOTION; break;
    case 1: e->kind = MIDI_MOUSE_BUTTON; e->button = m[5]; e->down = m[6] != 0; return 1;
    case 2: e->kind = MIDI_MOUSE_SCROLL; break;
    default: return 0; // a later kind: ignored
  }
  e->a = midi_mouse_value_(m[5], m[6]);
  e->b = midi_mouse_value_(m[7], m[8]);
  return 1;
}

// Feeds bytes in; calls back once per event, in order, before returning.
static inline void midi_mouse_feed(midi_mouse_parser *p, const uint8_t *bytes, size_t n,
                                   midi_mouse_callback callback, void *context) {
  size_t i;
  for (i = 0; i < n; i++) {
    const uint8_t byte = bytes[i];
    if (byte == 0xF0) {
      p->inside = 1;
      p->length = 0;
    } else if (byte == 0xF7 && p->inside) {
      midi_mouse_event e;
      p->inside = 0;
      if (midi_mouse_decode_(p, &e)) callback(&e, context);
    } else if (byte >= 0xF8) {
      // Real-time bytes may sit inside any message.
    } else if (byte >= 0x80) {
      p->inside = 0; // another status byte ends an unfinished message
    } else if (p->inside) {
      if (p->length < sizeof p->message) p->message[p->length] = byte;
      p->length++;
    }
  }
}

#ifdef __cplusplus
}
#endif

#endif
