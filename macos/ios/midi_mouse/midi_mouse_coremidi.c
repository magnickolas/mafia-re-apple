// midi_mouse_coremidi.c: see midi_mouse_coremidi.h. MIT License: see LICENSE.
#include "midi_mouse_coremidi.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>

static MIDIClientRef client;
static MIDIPortRef port;
static midi_mouse_callback user_callback;
static void *user_context;
static midi_mouse_parser parser; // only touched on CoreMIDI's read thread
static uint32_t lost;            // copied out of the parser for other threads
static int seen;

static MIDIEndpointRef connected[64];
static int connected_count;

static void on_event(const midi_mouse_event *event, void *context) {
  (void)context;
  __atomic_store_n(&seen, 1, __ATOMIC_RELAXED);
  user_callback(event, user_context);
}

// CoreMIDI's read callback, on its own thread.
static void read_packets(const MIDIPacketList *list, void *port_context, void *source_context) {
  (void)port_context;
  (void)source_context;
  const MIDIPacket *packet = &list->packet[0];
  for (UInt32 i = 0; i < list->numPackets; i++) {
    midi_mouse_feed(&parser, packet->data, packet->length, on_event, NULL);
    packet = MIDIPacketNext(packet);
  }
  __atomic_store_n(&lost, parser.lost, __ATOMIC_RELAXED);
}

// Connects every source not connected yet. Runs on the thread that started listening.
static void connect_sources(void) {
  ItemCount count = MIDIGetNumberOfSources();
  for (ItemCount i = 0; i < count; i++) {
    MIDIEndpointRef source = MIDIGetSource(i);
    int known = 0;
    for (int j = 0; j < connected_count; j++) known |= connected[j] == source;
    if (known || connected_count == (int)(sizeof connected / sizeof connected[0])) continue;
    if (MIDIPortConnectSource(port, source, NULL) == noErr) connected[connected_count++] = source;
  }
}

// Sources coming and going. A source that went away is forgotten, so it is connected again if it
// comes back with the same reference.
static void notify(const MIDINotification *message, void *context) {
  (void)context;
  if (message->messageID == kMIDIMsgObjectRemoved) {
    const MIDIObjectAddRemoveNotification *removed = (const MIDIObjectAddRemoveNotification *)message;
    for (int j = 0; j < connected_count; j++) {
      if (connected[j] == (MIDIEndpointRef)removed->child) connected[j--] = connected[--connected_count];
    }
  }
  if (message->messageID == kMIDIMsgSetupChanged || message->messageID == kMIDIMsgObjectAdded) {
    connect_sources();
  }
}

int32_t midi_mouse_coremidi_start(const char *client_name, midi_mouse_callback callback,
                                  void *context) {
  if (port) return 0;
  user_callback = callback;
  user_context = context;
  midi_mouse_init(&parser);
  CFStringRef name = CFStringCreateWithCString(NULL, client_name ? client_name : "MIDI mouse",
                                               kCFStringEncodingUTF8);
  OSStatus status = MIDIClientCreate(name, notify, NULL, &client);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  // The packet-list API: SysEx arrives as plain bytes, on every iOS and macOS version.
  if (status == noErr) status = MIDIInputPortCreate(client, name, read_packets, NULL, &port);
#pragma clang diagnostic pop
  CFRelease(name);
  if (status != noErr) {
    port = 0;
    return status;
  }
  connect_sources();
  return 0;
}

uint32_t midi_mouse_coremidi_lost(void) { return __atomic_load_n(&lost, __ATOMIC_RELAXED); }

int midi_mouse_coremidi_seen(void) { return __atomic_load_n(&seen, __ATOMIC_RELAXED); }
