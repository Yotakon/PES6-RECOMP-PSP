/* PES6_DEBUG_SERVER=1: a tiny HTTP service to read and poke the guest's memory while the game runs,
 * like PPSSPP's remote debugger but without adb. See dbgmem.c for the resources. */
#ifndef PES6_DBGMEM_H
#define PES6_DBGMEM_H

int pes6_dbgmem_start(int port);   /* 0 on success; port <= 0 means 8080 */
void pes6_dbgmem_stop(void);

#endif
