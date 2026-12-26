#ifndef BOF_TOUCH_H
#define BOF_TOUCH_H
/* The game's half of the Android touch controls (src/bof_touch.c). No-ops on every other system. */
#ifdef __ANDROID__
void BofTouchOnMachineReady(void);
void BofTouchAfterFrame(void);
void BofTouchKeysChanged(void);   /* the hotkeys in config.ini changed (src/bof_controls.c) */
#else
static inline void BofTouchOnMachineReady(void) {}
static inline void BofTouchAfterFrame(void) {}
static inline void BofTouchKeysChanged(void) {}
#endif
#endif
