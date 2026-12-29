#ifndef ONEFAMILY_AUDIO_H
#define ONEFAMILY_AUDIO_H

#include <stdint.h>

/* Loopback UDP port used by the game audio-tap plugin and the daemon. */
#define OF_AUDIO_UDP_PORT       7530u
#define OF_AUDIO_PACKET_MAGIC   0x3141464Fu /* "OFA1" */
#define OF_AUDIO_PACKET_VERSION 1u

/* The plugin sends fixed 10 ms stereo S16LE frames at 48 kHz. */
#define OF_AUDIO_FRAME_RATE     48000u
#define OF_AUDIO_FRAME_FRAMES   480u
#define OF_AUDIO_MAX_FRAMES     1024u

/* Created by the daemon while a supported DualSense is ready for speaker audio. */
#define OF_AUDIO_MARKER_FILE    "/data/onefamily/dualsense_audio"

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint16_t frames;
    uint32_t user_id;
    uint16_t seq;
    uint16_t flags;
} OneFamilyAudioHeader;

_Static_assert(sizeof(OneFamilyAudioHeader) == 16, "audio header size");

#endif /* ONEFAMILY_AUDIO_H */
