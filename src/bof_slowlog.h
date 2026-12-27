#ifndef BOF_SLOWLOG_H
#define BOF_SLOWLOG_H
/* When the game runs slower than it should: which part of a frame takes the time, written to the session log
 * (src/bof_slowlog.c). */
struct SnesHostObservation;
void BofSlowLogObserve(const struct SnesHostObservation *o);
void BofSlowLogTurboChanged(int on);
#endif
