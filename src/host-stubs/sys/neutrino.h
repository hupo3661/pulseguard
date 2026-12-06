/* MINIMAL STUB for host-side syntax checking ONLY (make check).
 * Declares just enough of the QNX 8.0 API surface for gcc -fsyntax-only.
 * Never used in a real build — the SDP provides the real headers. */
#ifndef STUB_SYS_NEUTRINO_H
#define STUB_SYS_NEUTRINO_H
#include <stdint.h>
#include <sys/types.h>
#include <signal.h>
#include <sched.h>

#define _NTO_SIDE_CHANNEL ((unsigned)-1)
#define _NTO_TCTL_IO 1
#define _PULSE_CODE_MINAVAIL 0
#define _PULSE_CODE_MAXAVAIL 63
#ifndef EOK
#define EOK 0 /* QNX success status; defined by <errno.h> in the real SDP */
#endif

struct _pulse {
    uint16_t type;
    uint16_t subtype;
    int8_t   code;
    uint8_t  zero[3];
    union sigval value;
    int32_t  scoid;
};

struct _msg_info {
    int nd, srcnd, pid, tid, chid, scoid, coid;
    int msglen, srcmsglen, dstmsglen;
    int16_t type, flags;
};

int ChannelCreate(unsigned flags);
int ConnectAttach(unsigned nd, pid_t pid, int chid, unsigned index, int flags);
int ConnectDetach(int coid);
int MsgSend(int coid, const void *smsg, int sbytes, void *rmsg, int rbytes);
int MsgReceive(int chid, void *msg, int bytes, struct _msg_info *info);
int MsgReply(int rcvid, long status, const void *msg, int nbytes);
int MsgError(int rcvid, int err);
int ThreadCtl(int cmd, void *data);
int SchedSet(pid_t pid, int tid, int policy, const struct sched_param *param);

#endif
