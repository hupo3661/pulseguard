/* MINIMAL STUB for host-side syntax checking ONLY. See neutrino.h note. */
#ifndef STUB_SYS_IOFUNC_H
#define STUB_SYS_IOFUNC_H
#include <stdint.h>
#include <sys/types.h>

#ifndef S_IFNAM
#define S_IFNAM 0x5000 /* QNX name-special file type; absent on Linux */
#endif

typedef struct _resmgr_context resmgr_context_t;

typedef struct _iofunc_attr {
    unsigned flags;
    int32_t  nlink;
    mode_t   mode;
} iofunc_attr_t;

typedef struct _iofunc_ocb {
    iofunc_attr_t *attr;
    int32_t offset;
    int32_t flags;
} iofunc_ocb_t;

typedef struct _io_read  { uint16_t type; uint16_t combine_len; uint32_t nbytes; uint32_t xtype; } io_read_hdr_t;
typedef struct _io_write { uint16_t type; uint16_t combine_len; uint32_t nbytes; uint32_t xtype; } io_write_hdr_t;
typedef union { io_read_hdr_t i; } io_read_t;
typedef union { io_write_hdr_t i; } io_write_t;

typedef struct _resmgr_connect_funcs {
    int nfuncs;
    void *open;
} resmgr_connect_funcs_t;

typedef struct _resmgr_io_funcs {
    int nfuncs;
    int (*read)(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb);
    int (*write)(resmgr_context_t *ctp, io_write_t *msg, iofunc_ocb_t *ocb);
} resmgr_io_funcs_t;

#define _RESMGR_CONNECT_NFUNCS 26
#define _RESMGR_IO_NFUNCS      24
#define _RESMGR_NPARTS(n)      (n)
#define _RESMGR_NOREPLY        (-2)
#define _IO_XTYPE_OFFSET       0x0100
#define _IO_SET_READ_NBYTES(ctp, n)  ((void)0)
#define _IO_SET_WRITE_NBYTES(ctp, n) ((void)0)
#define IOFUNC_ATTR_ATIME 0x01
#define IOFUNC_ATTR_MTIME 0x02
#define IOFUNC_ATTR_CTIME 0x04

void iofunc_attr_init(iofunc_attr_t *attr, mode_t mode, iofunc_attr_t *mount, void *client);
void iofunc_func_init(int nconnect, resmgr_connect_funcs_t *connect,
                      int nio, resmgr_io_funcs_t *io);
int iofunc_read_verify(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb, int *nparts);
int iofunc_write_verify(resmgr_context_t *ctp, io_write_t *msg, iofunc_ocb_t *ocb, int *nparts);

#endif
