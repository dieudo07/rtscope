/*
 * RTScope - the /dev/rtscope resource manager.
 *
 * Design note: the whole reason RTScope is easy to drive from a shell is that
 * the telemetry is *not* an ioctl back door or a proprietary socket. It is a
 * real path in the QNX pathname space, served by a resource manager, so any
 * POSIX program can talk to the real-time loop:
 *
 *     fcat /dev/rtscope              -> snapshot
 *     echo "rate 2000" > /dev/rtscope
 *     rtscope-ctl status
 *
 * Every one of those calls is a message send to this process. That is the
 * microkernel IPC path being used for its intended purpose, not simulated.
 */
#include <sys/iofunc.h>
#include <sys/resmgr.h>
#include <sys/dispatch.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "rtscope.h"

static dispatch_t             *g_dpp;
static resmgr_connect_funcs_t  g_connect_funcs;
static resmgr_io_funcs_t       g_io_funcs;
static iofunc_attr_t           g_attr;

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    char   buf[2048];
    size_t len;
    size_t off;
    size_t n;
    int    status;

    if ((status = iofunc_read_verify(ctp, msg, ocb, NULL)) != EOK)
        return status;

    len = stats_format(buf, sizeof buf);
    off = (size_t)ocb->offset;

    if (off >= len) {
        _IO_SET_READ_NBYTES(ctp, 0);
        return _RESMGR_NPARTS(0);
    }

    n = len - off;
    if (n > msg->i.nbytes)
        n = msg->i.nbytes;

    if (n > 0) {
        if (resmgr_msgwrite(ctp, buf + off, n, 0) == -1)
            return errno;
        ocb->offset += (off_t)n;
    }

    _IO_SET_READ_NBYTES(ctp, n);
    return _RESMGR_NPARTS(0);
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    char   buf[512];
    size_t n;
    int    status;

    if ((status = iofunc_write_verify(ctp, msg, ocb, NULL)) != EOK)
        return status;

    n = msg->i.nbytes;
    if (n > sizeof buf - 1)
        n = sizeof buf - 1;

    if (n > 0) {
        if (resmgr_msgread(ctp, buf, n, sizeof(msg->i)) == -1)
            return errno;
        buf[n] = '\0';
        commands_apply(buf);
    }

    _IO_SET_WRITE_NBYTES(ctp, msg->i.nbytes);
    return _RESMGR_NPARTS(0);
}

int rtscope_resmgr_setup(void)
{
    resmgr_attr_t resmgr_attr;

    g_dpp = dispatch_create();
    if (g_dpp == NULL) {
        fprintf(stderr, "rtscope: dispatch_create: %s\n", strerror(errno));
        return -1;
    }

    memset(&resmgr_attr, 0, sizeof resmgr_attr);
    resmgr_attr.nparts_max   = 1;
    resmgr_attr.msg_max_size = 2048;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_connect_funcs,
                     _RESMGR_IO_NFUNCS, &g_io_funcs);

    g_io_funcs.read  = io_read;
    g_io_funcs.write = io_write;
    /* OCB allocation stays on the default iofunc handlers: in QNX 8 the
       ocb_calloc/ocb_free hooks live in iofunc_funcs_t, not resmgr_io_funcs_t. */

    iofunc_attr_init(&g_attr, S_IFCHR | 0666, NULL, 0);

    if (resmgr_attach(g_dpp, &resmgr_attr, RTSCOPE_DEVICE, _FTYPE_ANY, 0,
                      &g_connect_funcs, &g_io_funcs, &g_attr) == -1) {
        fprintf(stderr, "rtscope: resmgr_attach %s: %s\n",
                RTSCOPE_DEVICE, strerror(errno));
        return -1;
    }

    return 0;
}

void rtscope_resmgr_run(void)
{
    dispatch_context_t *ctp;

    ctp = dispatch_context_alloc(g_dpp);
    if (ctp == NULL) {
        fprintf(stderr, "rtscope: dispatch_context_alloc: %s\n", strerror(errno));
        return;
    }

    for (;;) {
        ctp = dispatch_block(ctp);
        if (ctp != NULL)
            dispatch_handler(ctp);
    }
}
