#ifndef RTLV_RTLSDR_VITA_H
#define RTLV_RTLSDR_VITA_H

#include <stdint.h>

#include "rtlv_shared.h"

int sdrVitaAttach(RtlvControl *control);
int sdrVitaWaitReady(uint32_t timeout_ms);

/* First call initializes the R820T2 (I2C probe, IF path, calibration, gain and
 * initial tune). Later calls retune. gain_tenth_db < 0 selects automatic gain. */
int sdrVitaInitRf(uint32_t center_hz, int gain_tenth_db, int ppm);
int sdrVitaTune(uint32_t center_hz);
int sdrVitaSetGain(int gain_tenth_db);
int sdrVitaSetPpm(int ppm);
int sdrVitaStopStream(void);

int sdrVitaRfReady(void);
uint32_t sdrVitaCenterHz(void);

#endif
