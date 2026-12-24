#ifndef RTLV_AUDIO_H
#define RTLV_AUDIO_H

#include <stdint.h>

#include "rtlv_shared.h"

enum {
    RTLV_AUDIO_OFF = 0,
    RTLV_AUDIO_FM = 1,
    RTLV_AUDIO_AM = 2
};

int audioInit(RtlvRingSlot *ring, uint32_t slots, volatile RtlvStatus *status);
void audioShutdown(void);

/* 0 off, 1 FM, 2 AM. Safe to call from the render thread. */
int audioSetMode(int mode);
int audioGetMode(void);
const char *audioModeName(int mode);
int audioModeForCenter(uint32_t center_hz);
uint32_t audioBandwidthHz(int mode);
void audioGetStats(uint32_t *blocks_sent, int32_t *last_output_rc,
                     uint32_t *rms, uint32_t *peak);

#endif
