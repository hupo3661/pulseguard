/* MINIMAL STUB for host-side syntax checking ONLY. See neutrino.h note. */
#ifndef STUB_SYS_DISPATCH_H
#define STUB_SYS_DISPATCH_H
#include <stdint.h>
#include <sys/types.h>
#include "iofunc.h"

typedef struct dispatch_s dispatch_t;
typedef struct dispatch_context_s dispatch_context_t;

struct _resmgr_context {
    int rcvid;
    int id;
    iofunc_attr_t *attr;
};

typedef struct {
    unsigned nparts_max;
    unsigned msg_max_size;
    unsigned flags;
} resmgr_attr_t;

typedef struct {
    dispatch_t *dpp;
    int chid;
    int mntid;
} name_attach_t;

#define _FTYPE_ANY 0x0001

dispatch_t *dispatch_create(void);
dispatch_context_t *dispatch_context_alloc(dispatch_t *dpp);
dispatch_context_t *dispatch_block(dispatch_context_t *ctp);
int dispatch_handler(dispatch_context_t *ctp);
int resmgr_attach(dispatch_t *dpp, resmgr_attr_t *attr, const char *path,
                  int file_type, unsigned flags,
                  const resmgr_connect_funcs_t *connect_funcs,
                  const resmgr_io_funcs_t *io_funcs, iofunc_attr_t *handle);
int resmgr_msgread(resmgr_context_t *ctp, void *msg, int nbytes, int offset);
name_attach_t *name_attach(dispatch_t *dpp, const char *path, unsigned flags);
int name_detach(name_attach_t *na, int flags);
int name_open(const char *path, int flags);
int name_close(int coid);

#endif
