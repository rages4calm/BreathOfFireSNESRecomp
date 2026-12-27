#ifndef BOF_WAVE_H
#define BOF_WAVE_H

/* Screen wave effects: On / Off (accessibility, src/bof_wave.c). Off holds the field ripple still at display time. */
#include "beam_frame_driver.h"

#ifdef __cplusplus
extern "C" {
#endif

void BofWaveOnMachineReady(void);
/* Before each frame runs (run-ahead's too): the camera its picture will show. */
void BofWaveBeforeFrame(void);
/* The main camera (0-1023) of the picture now drawn. */
void BofWaveCamera(unsigned *x, unsigned *y);
/* Draws the field like snes_beam_frame_driver_draw_ppu_frame_observed, holding the ripple still when the option is
 * Off and a ripple runs; otherwise it is that call. */
void BofWaveDrawFrame(SnesBeamRasterObserver *observer, void *context);

#ifdef __cplusplus
}
#endif

#endif
