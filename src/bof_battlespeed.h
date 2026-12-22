#ifndef BOF_BATTLESPEED_H
#define BOF_BATTLESPEED_H

/* Battle speed option (src/bof_battlespeed.c). */
void BofBattleSpeedOnMachineReady(void);
void BofBattleSpeedBeforeFrame(void);
/* The option is on and a battle is running: fast-forward will come and go (src/bof_ffaudio.c keeps one tune). */
int BofBattleSpeedInBattle(void);

#endif
