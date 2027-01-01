/*
 * Auto-vSoC v1 remote-port bridge (QEMU side)
 *
 * Minimal remote-port protocol v4.x implementation.  QEMU advertises
 * CAP_BUSACCESS_EXT_BASE and (unless requester-cap=off)
 * CAP_BUSACCESS_EXT_REQUESTER_ID in HELLO, negotiates the peer's
 * capabilities, and uses the extended 80/88-byte busaccess layout when
 * negotiated, falling back to the legacy 58-byte layout otherwise.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "qemu/cutils.h"
#include "qemu/error-report.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "hw/core/cpu.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/irq.h"
#include "hw/misc/autovsoc-rport.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "qom/object.h"

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

enum {
    RP_CMD_HELLO     = 1,
    RP_CMD_READ      = 3,
    RP_CMD_WRITE     = 4,
    RP_CMD_INTERRUPT = 5,
    RP_CMD_SYNC      = 6,
};

#define RP_PKT_FLAGS_RESPONSE   (1u << 1)
#define RP_RESP_OK              0
#define RP_RESP_BUS_GENERIC_ERR 1
#define RP_RESP_ADDR_ERR        2
#define RP_BUS_ATTR_EXT_BASE    (1u << 2)
#define RP_BUS_RESP_SHIFT       8
#define RP_BUS_RESP_MASK        (0xfu << 8)

#define RP_CAP_BUSACCESS_EXT_BASE         1
#define RP_CAP_BUSACCESS_EXT_REQUESTER_ID 5

#define RP_HDR_LEN                 20
#define RP_BA_BODY_LEN             38
#define RP_BA_EXT_BASE_BODY_LEN    60
#define RP_BA_EXT_REQ_BODY_LEN     68
#define RP_BA_EXT_BASE_HDR_LEN     80
#define RP_BA_EXT_REQ_HDR_LEN      88
#define RP_MAX_PKT_BODY            (1024 * 1024)
#define RP_MAX_TXN_SIZE            (64 * 1024)

typedef struct AutoVSocRportPkt {
    uint32_t cmd;
    uint32_t len;
    uint32_t id;
    uint32_t flags;
    uint32_t dev;
    uint8_t *body;
} AutoVSocRportPkt;

static void rp_hdr_put(uint8_t *p, uint32_t cmd, uint32_t len, uint32_t id,
                       uint32_t flags, uint32_t dev)
{
    stl_be_p(p + 0, cmd);
    stl_be_p(p + 4, len);
    stl_be_p(p + 8, id);
    stl_be_p(p + 12, flags);
    stl_be_p(p + 16, dev);
}

static bool rp_write_all(AutoVSocRport *s, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    size_t done = 0;

    while (done < len) {
        ssize_t r = write(s->fd, p + done, len - done);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            error_report("autovsoc-rport: write failed: %s", strerror(errno));
            close(s->fd);
            s->fd = -1;
            return false;
        }
        done += r;
    }
    return true;
}

static bool rp_read_all(AutoVSocRport *s, void *buf, size_t len)
{
    uint8_t *p = buf;
    size_t done = 0;

    while (done < len) {
        ssize_t r = read(s->fd, p + done, len - done);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            error_report("autovsoc-rport: read failed: %s", strerror(errno));
            close(s->fd);
            s->fd = -1;
            return false;
        }
        if (r == 0) {
            error_report("autovsoc-rport: peer disconnected");
            close(s->fd);
            s->fd = -1;
            return false;
        }
        done += r;
    }
    return true;
}

static bool rp_read_packet(AutoVSocRport *s, AutoVSocRportPkt *p)
{
    uint8_t hdr[RP_HDR_LEN];

    memset(p, 0, sizeof *p);
    if (!rp_read_all(s, hdr, sizeof hdr)) {
        return false;
    }
    p->cmd = ldl_be_p(hdr + 0);
    p->len = ldl_be_p(hdr + 4);
    p->id = ldl_be_p(hdr + 8);
    p->flags = ldl_be_p(hdr + 12);
    p->dev = ldl_be_p(hdr + 16);
    if (p->len > RP_MAX_PKT_BODY) {
        error_report("autovsoc-rport: oversized packet %u", p->len);
        close(s->fd);
        s->fd = -1;
        return false;
    }
    if (p->len) {
        p->body = g_malloc(p->len);
        if (!rp_read_all(s, p->body, p->len)) {
            g_free(p->body);
            p->body = NULL;
            return false;
        }
    }
    return true;
}

static void rp_free_packet(AutoVSocRportPkt *p)
{
    g_free(p->body);
    p->body = NULL;
}

static bool rp_send_hello(AutoVSocRport *s)
{
    uint8_t pkt[40];
    uint32_t caps[2] = { RP_CAP_BUSACCESS_EXT_BASE,
                         RP_CAP_BUSACCESS_EXT_REQUESTER_ID };
    uint16_t ncaps = s->requester_cap ? 2 : 1;
    uint32_t total = 32 + ncaps * 4;
    unsigned int i;

    memset(pkt, 0, sizeof pkt);
    rp_hdr_put(pkt, RP_CMD_HELLO, 12 + ncaps * 4, 0, 0, 0);
    stw_be_p(pkt + 20, 4);      /* protocol 4.3 */
    stw_be_p(pkt + 22, 3);
    stl_be_p(pkt + 24, 32);     /* caps offset */
    stw_be_p(pkt + 28, ncaps);
    stw_be_p(pkt + 30, 0);
    for (i = 0; i < ncaps; i++) {
        stl_be_p(pkt + 32 + i * 4, caps[i]);
    }
    return rp_write_all(s, pkt, total);
}

static void rp_handle_hello(AutoVSocRport *s, const AutoVSocRportPkt *p)
{
    uint32_t caps_off;
    uint16_t caps_len;
    uint32_t i;

    s->peer_ext_base = false;
    s->peer_requester = false;
    if (p->len < 12) {
        return;
    }
    caps_off = ldl_be_p(p->body + 4);
    caps_len = lduw_be_p(p->body + 8);
    if (caps_off < RP_HDR_LEN || caps_len > 64) {
        return;
    }
    if ((uint64_t)caps_off - RP_HDR_LEN + (uint64_t)caps_len * 4 > p->len) {
        return;
    }
    for (i = 0; i < caps_len; i++) {
        uint32_t cap = ldl_be_p(p->body + (caps_off - RP_HDR_LEN) + i * 4);

        if (cap == RP_CAP_BUSACCESS_EXT_BASE) {
            s->peer_ext_base = true;
        } else if (cap == RP_CAP_BUSACCESS_EXT_REQUESTER_ID) {
            s->peer_requester = true;
        }
    }
    if (!s->peer_ext_base) {
        s->peer_requester = false;
    }
}

static bool rp_send_sync_resp(AutoVSocRport *s, uint32_t id, uint32_t dev)
{
    uint8_t pkt[28];
    int64_t clk = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - s->clk_base;

    if (clk < 0) {
        clk = 0;
    }
    rp_hdr_put(pkt, RP_CMD_SYNC, 8, id, RP_PKT_FLAGS_RESPONSE, dev);
    stq_be_p(pkt + 20, clk);
    return rp_write_all(s, pkt, sizeof pkt);
}

static bool rp_send_busaccess(AutoVSocRport *s, uint32_t cmd, uint32_t id,
                              uint32_t flags, uint32_t dev, uint64_t addr,
                              uint32_t len, uint32_t width,
                              uint32_t stream_width, uint64_t attr,
                              uint16_t requester_id,
                              const uint8_t *data)
{
    bool with_data = (cmd == RP_CMD_WRITE && !(flags & RP_PKT_FLAGS_RESPONSE)) ||
                     (cmd == RP_CMD_READ && (flags & RP_PKT_FLAGS_RESPONSE));
    bool use_ext = s->peer_ext_base;
    bool use_req = use_ext && s->requester_cap && s->peer_requester;
    uint32_t hdr_len = use_req ? RP_BA_EXT_REQ_HDR_LEN :
                       use_ext ? RP_BA_EXT_BASE_HDR_LEN : RP_HDR_LEN + RP_BA_BODY_LEN;
    uint32_t data_len = with_data ? len : 0;
    uint32_t blen = (hdr_len - RP_HDR_LEN) + data_len;
    uint32_t total = hdr_len + data_len;
    uint8_t *pkt = g_malloc0(total ? total : 1);
    int64_t clk = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - s->clk_base;
    bool ok;

    if (clk < 0) {
        clk = 0;
    }
    if (use_ext) {
        attr |= RP_BUS_ATTR_EXT_BASE;
    }
    rp_hdr_put(pkt, cmd, blen, id, flags, dev);
    stq_be_p(pkt + 20, clk);          /* timestamp */
    stq_be_p(pkt + 28, attr);         /* attributes */
    stq_be_p(pkt + 36, addr);
    stl_be_p(pkt + 44, len);
    stl_be_p(pkt + 48, width);
    stl_be_p(pkt + 52, stream_width);
    stw_be_p(pkt + 56, 0);            /* master_id */
    if (use_ext) {
        stw_be_p(pkt + 58, 0);        /* master_id bits 31:16 */
        stl_be_p(pkt + 60, 0);        /* master_id bits 63:32 */
        stl_be_p(pkt + 64, hdr_len);  /* data_offset */
        stl_be_p(pkt + 68, use_req ? RP_BA_EXT_BASE_HDR_LEN : 0);
        stl_be_p(pkt + 72, hdr_len + data_len); /* byte_enable_offset */
        stl_be_p(pkt + 76, 0);        /* byte_enable_len */
    }
    if (use_req) {
        stl_be_p(pkt + 80, requester_id & 0xffffu);
        stl_be_p(pkt + 84, 0);        /* requester_reserved */
    }
    if (data_len && data) {
        memcpy(pkt + hdr_len, data, data_len);
    }
    ok = rp_write_all(s, pkt, total);
    g_free(pkt);
    return ok;
}

static bool rp_parse_busaccess(const uint8_t *body, uint32_t blen,
                               uint64_t *addr, uint64_t *attr, uint32_t *len,
                               uint32_t *width, uint32_t *stream_width,
                               uint16_t *master_id, uint16_t *requester_id,
                               uint32_t *data_off)
{
    uint64_t mid;

    if (blen < RP_BA_BODY_LEN) {
        return false;
    }
    *attr = ldq_be_p(body + 8);
    *addr = ldq_be_p(body + 16);
    *len = ldl_be_p(body + 24);
    *width = ldl_be_p(body + 28);
    *stream_width = ldl_be_p(body + 32);
    mid = lduw_be_p(body + 36);
    *data_off = RP_BA_BODY_LEN;
    *requester_id = 0;

    if (*attr & RP_BUS_ATTR_EXT_BASE) {
        uint32_t data_offset, next_offset;
        uint32_t rel;

        if (blen < RP_BA_EXT_BASE_BODY_LEN) {
            return false;
        }
        data_offset = ldl_be_p(body + 44);
        next_offset = ldl_be_p(body + 48);
        if (data_offset < RP_BA_EXT_BASE_HDR_LEN ||
            data_offset - RP_HDR_LEN > blen) {
            return false;
        }
        rel = data_offset - RP_HDR_LEN;
        *data_off = rel;
        if (blen >= RP_BA_EXT_REQ_BODY_LEN &&
            (data_offset >= RP_BA_EXT_REQ_HDR_LEN ||
             next_offset >= RP_BA_EXT_BASE_HDR_LEN)) {
            uint32_t rid = ldl_be_p(body + 60);
            uint32_t reserved = ldl_be_p(body + 64);

            if (reserved != 0) {
                return false;
            }
            *requester_id = rid & 0xffffu;
        }
    }
    *master_id = mid & 0xffffu;
    return true;
}

/* Handle a read/write request initiated by the SystemC peer (guest memory). */
static void rp_handle_remote_access(AutoVSocRport *s, AutoVSocRportPkt *p)
{
    uint64_t addr = 0, attr = 0;
    uint32_t len = 0, width = 0, stream_width = 0;
    uint32_t data_off = 0;
    uint32_t resp = RP_RESP_BUS_GENERIC_ERR;
    bool is_write = (p->cmd == RP_CMD_WRITE);
    AddressSpace *as = NULL;
    uint16_t master_id = 0;
    uint16_t requester_id = 0;
    uint8_t *buf = NULL;
    guint i;

    if (!rp_parse_busaccess(p->body, p->len, &addr, &attr, &len,
                            &width, &stream_width, &master_id,
                            &requester_id, &data_off)) {
        return;
    }
    if (master_id == 0) {
        /* QWP-4 pre-translated/direct route. */
        as = &address_space_memory;
    } else {
        for (i = 0; s->master_as && i < s->master_as->len; i++) {
            AutoVSocRportMasterAs *m =
                &g_array_index(s->master_as, AutoVSocRportMasterAs, i);

            if (m->master_id == master_id) {
                as = m->as;
                break;
            }
        }
    }

    if (!as) {
        /* Unknown master_id must never fall back to system memory. */
        resp = RP_RESP_BUS_GENERIC_ERR;
    } else if (len <= RP_MAX_TXN_SIZE && addr + len >= addr) {
        buf = g_malloc0(len ? len : 1);
        resp = RP_RESP_OK;
        if (is_write) {
            if (p->len < data_off || p->len - data_off < len) {
                resp = RP_RESP_BUS_GENERIC_ERR;
            } else {
                memcpy(buf, p->body + data_off, len);
            }
        }
        if (resp == RP_RESP_OK) {
            MemTxResult r = address_space_rw(as, addr,
                                             MEMTXATTRS_UNSPECIFIED, buf,
                                             len, is_write);
            if (r != MEMTX_OK) {
                resp = RP_RESP_BUS_GENERIC_ERR;
            }
        }
    } else {
        resp = RP_RESP_ADDR_ERR;
    }

    rp_send_busaccess(s, p->cmd, p->id, p->flags | RP_PKT_FLAGS_RESPONSE,
                      p->dev, addr, len, width, stream_width,
                      (uint64_t)resp << RP_BUS_RESP_SHIFT, requester_id,
                      is_write ? NULL : buf);
    g_free(buf);
}

static void rp_handle_interrupt(AutoVSocRport *s, AutoVSocRportPkt *p)
{
    uint32_t line;
    uint8_t val;
    guint i;

    if (p->flags & RP_PKT_FLAGS_RESPONSE) {
        return;
    }
    if (p->len < 21) {
        return;
    }
    line = ldl_be_p(p->body + 16);
    val = p->body[20];
    for (i = 0; s->irqs && i < s->irqs->len; i++) {
        AutoVSocRportIrq *e = &g_array_index(s->irqs, AutoVSocRportIrq, i);

        if (e->dev == p->dev && e->line == line) {
            qemu_set_irq(e->irq, val != 0);
        }
    }
}

static void rp_handle_response(AutoVSocRport *s, AutoVSocRportPkt *p)
{
    int i;

    for (i = s->pending_depth - 1; i >= 0; i--) {
        struct AutoVSocRportPending *pend = &s->pending[i];
        uint64_t addr = 0, attr = 0;
        uint32_t len = 0, width = 0, stream_width = 0;
        uint32_t data_off = 0;
        uint16_t master_id = 0, requester_id = 0;
        int resp = RP_RESP_BUS_GENERIC_ERR;

        if (pend->done || pend->id != p->id) {
            continue;
        }
        if (rp_parse_busaccess(p->body, p->len, &addr, &attr, &len,
                               &width, &stream_width, &master_id,
                               &requester_id, &data_off)) {
            resp = (attr & RP_BUS_RESP_MASK) >> RP_BUS_RESP_SHIFT;
            if (!pend->is_write && resp == RP_RESP_OK) {
                if (p->len >= data_off &&
                    p->len - data_off >= pend->len) {
                    memcpy(pend->buf, p->body + data_off, pend->len);
                } else {
                    resp = RP_RESP_BUS_GENERIC_ERR;
                }
            }
        }
        pend->resp = resp;
        pend->done = true;
        return;
    }
    error_report("autovsoc-rport: response for unknown id %u", p->id);
}

static void rp_dispatch(AutoVSocRport *s, AutoVSocRportPkt *p)
{
    switch (p->cmd) {
    case RP_CMD_HELLO:
        rp_handle_hello(s, p);
        break;
    case RP_CMD_SYNC:
        if (!(p->flags & RP_PKT_FLAGS_RESPONSE)) {
            rp_send_sync_resp(s, p->id, p->dev);
        }
        break;
    case RP_CMD_READ:
    case RP_CMD_WRITE:
        if (p->flags & RP_PKT_FLAGS_RESPONSE) {
            rp_handle_response(s, p);
        } else {
            rp_handle_remote_access(s, p);
        }
        break;
    case RP_CMD_INTERRUPT:
        rp_handle_interrupt(s, p);
        break;
    default:
        break;
    }
}

static bool rp_ensure_connected(AutoVSocRport *s)
{
    int fd;

    if (s->fd >= 0) {
        return true;
    }
    if (s->listen_fd < 0) {
        return false;
    }
    fprintf(stderr, "autovsoc-rport: waiting for SystemC client on %s\n",
            s->socket_path);
    do {
        fd = accept(s->listen_fd, NULL, NULL);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        error_report("autovsoc-rport: accept failed: %s", strerror(errno));
        return false;
    }
    qemu_set_cloexec(fd);
    s->fd = fd;
    s->clk_base = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if (!rp_send_hello(s)) {
        return false;
    }
    s->hello_sent = true;
    return true;
}

bool autovsoc_rport_txn_req(AutoVSocRport *s, uint32_t dev, uint64_t addr,
                            uint8_t *buf, uint32_t len, bool is_write,
                            uint16_t requester_id)
{
    int idx;
    uint32_t id;

    if (!s || !rp_ensure_connected(s) || len > RP_MAX_TXN_SIZE) {
        return false;
    }
    idx = s->pending_depth;
    if (idx >= ARRAY_SIZE(s->pending)) {
        error_report("autovsoc-rport: pending transaction overrun");
        return false;
    }
    id = s->next_id++;
    s->pending[idx].id = id;
    s->pending[idx].buf = buf;
    s->pending[idx].len = len;
    s->pending[idx].is_write = is_write;
    s->pending[idx].done = false;
    s->pending[idx].resp = RP_RESP_BUS_GENERIC_ERR;
    s->pending_depth++;

    if (!rp_send_busaccess(s, is_write ? RP_CMD_WRITE : RP_CMD_READ, id, 0,
                           dev, addr, len, 0, len, 0, requester_id,
                           is_write ? buf : NULL)) {
        s->pending_depth--;
        return false;
    }

    while (!s->pending[idx].done) {
        AutoVSocRportPkt pkt;

        if (!rp_read_packet(s, &pkt)) {
            s->pending[idx].resp = RP_RESP_BUS_GENERIC_ERR;
            s->pending[idx].done = true;
            break;
        }
        rp_dispatch(s, &pkt);
        rp_free_packet(&pkt);
    }

    if (s->pending_depth == idx + 1) {
        s->pending_depth--;
    } else {
        /* Nested transactions complete in order; be defensive anyway. */
        s->pending_depth = idx;
    }
    return s->pending[idx].resp == RP_RESP_OK;
}

bool autovsoc_rport_txn(AutoVSocRport *s, uint32_t dev, uint64_t addr,
                        uint8_t *buf, uint32_t len, bool is_write)
{
    return autovsoc_rport_txn_req(s, dev, addr, buf, len, is_write, 0);
}

void autovsoc_rport_add_irq(AutoVSocRport *s, uint32_t dev, uint32_t line,
                            qemu_irq irq)
{
    AutoVSocRportIrq e = { .dev = dev, .line = line, .irq = irq };

    if (!s->irqs) {
        s->irqs = g_array_new(FALSE, TRUE, sizeof(AutoVSocRportIrq));
    }
    g_array_append_val(s->irqs, e);
}

void autovsoc_rport_set_master_as(AutoVSocRport *s, uint16_t master_id,
                                  AddressSpace *as)
{
    AutoVSocRportMasterAs e = { .master_id = master_id, .as = as };

    if (!s->master_as) {
        s->master_as = g_array_new(FALSE, TRUE, sizeof(AutoVSocRportMasterAs));
    }
    g_array_append_val(s->master_as, e);
}

void autovsoc_rport_ctrl(AutoVSocRport *s, uint32_t module_dev)
{
    uint8_t buf[4];

    /* Never connect or block for reset notifications. */
    if (!s || s->fd < 0 || !s->hello_sent) {
        return;
    }
    stl_le_p(buf, 0);
    autovsoc_rport_txn(s, AUTOVSOC_RPORT_DEV_CTRL, module_dev, buf,
                       sizeof buf, true);
}

static void autovsoc_rport_instance_init(Object *obj)
{
    AutoVSocRport *s = AUTOVSOC_RPORT(obj);

    s->listen_fd = -1;
    s->fd = -1;
    s->requester_cap = true;
}

static void autovsoc_rport_realize(DeviceState *dev, Error **errp)
{
    AutoVSocRport *s = AUTOVSOC_RPORT(dev);
    struct sockaddr_un addr;
    struct stat st;
    int fd;

    if (!s->socket_path || !s->socket_path[0]) {
        error_setg(errp, "autovsoc-rport: 'socket' property is required");
        return;
    }
    if (strlen(s->socket_path) >= sizeof(addr.sun_path)) {
        error_setg(errp, "autovsoc-rport: socket path too long");
        return;
    }
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    pstrcpy(addr.sun_path, sizeof addr.sun_path, s->socket_path);

    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        error_setg_errno(errp, errno, "autovsoc-rport: socket");
        return;
    }
    qemu_set_cloexec(fd);
    if (lstat(s->socket_path, &st) == 0) {
        if (!S_ISSOCK(st.st_mode)) {
            error_setg(errp, "autovsoc-rport: %s exists and is not a socket",
                       s->socket_path);
            close(fd);
            return;
        }
        unlink(s->socket_path);
    }
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        error_setg_errno(errp, errno, "autovsoc-rport: bind %s",
                         s->socket_path);
        close(fd);
        return;
    }
    if (listen(fd, 1) < 0) {
        error_setg_errno(errp, errno, "autovsoc-rport: listen");
        close(fd);
        unlink(s->socket_path);
        return;
    }
    s->listen_fd = fd;
    fprintf(stderr, "autovsoc-rport: listening on %s\n", s->socket_path);
}

static const Property autovsoc_rport_properties[] = {
    DEFINE_PROP_STRING("socket", AutoVSocRport, socket_path),
    DEFINE_PROP_BOOL("requester-cap", AutoVSocRport, requester_cap, true),
};

static void autovsoc_rport_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_rport_realize;
    device_class_set_props(dc, autovsoc_rport_properties);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_rport_info = {
    .name = TYPE_AUTOVSOC_RPORT,
    .parent = TYPE_DEVICE,
    .instance_size = sizeof(AutoVSocRport),
    .instance_init = autovsoc_rport_instance_init,
    .class_init = autovsoc_rport_class_init,
};

/* Proxy device: forwards one MMIO window to the remote SystemC target. */

static bool autovsoc_rport_proxy_is_ext(const AutoVSocRportProxy *s)
{
    return s->dev_id >= 100 && s->dev_id <= 199;
}

static uint16_t autovsoc_rport_proxy_requester(MemTxAttrs attrs)
{
    if (attrs.requester_id) {
        return (uint16_t)attrs.requester_id;
    }
    if (current_cpu) {
        return (uint16_t)(current_cpu->cpu_index + 1);
    }
    return 0;
}

static MemTxResult autovsoc_rport_proxy_read_attrs(void *opaque, hwaddr addr,
                                                    uint64_t *data,
                                                    unsigned int size,
                                                    MemTxAttrs attrs)
{
    AutoVSocRportProxy *s = opaque;
    uint8_t buf[8] = { 0 };
    uint64_t val = 0;
    unsigned int i;

    *data = 0;
    if (size > sizeof buf) {
        return autovsoc_rport_proxy_is_ext(s) ? MEMTX_ERROR : MEMTX_OK;
    }
    if (autovsoc_rport_proxy_is_ext(s)) {
        uint64_t region = s->size ? s->size : 0x1000;
        uint16_t rid = autovsoc_rport_proxy_requester(attrs);

        if (size != 4 && size != 8) {
            return MEMTX_ERROR;
        }
        if ((addr & (size - 1)) != 0 || addr > region ||
            size > region - addr || !s->rport) {
            return MEMTX_ERROR;
        }
        if (size == 4) {
            if (!autovsoc_rport_txn_req(s->rport, s->dev_id,
                                        s->addr_base + addr, buf, 4, false,
                                        rid)) {
                return MEMTX_ERROR;
            }
            *data = (uint32_t)ldl_le_p(buf);
            return MEMTX_OK;
        }
        if (!autovsoc_rport_txn_req(s->rport, s->dev_id,
                                    s->addr_base + addr, buf, 4, false, rid) ||
            !autovsoc_rport_txn_req(s->rport, s->dev_id,
                                    s->addr_base + addr + 4, buf + 4, 4,
                                    false, rid)) {
            return MEMTX_ERROR;
        }
        *data = (uint64_t)(uint32_t)ldl_le_p(buf) |
                ((uint64_t)(uint32_t)ldl_le_p(buf + 4) << 32);
        return MEMTX_OK;
    }
    if (s->rport &&
        autovsoc_rport_txn(s->rport, s->dev_id, s->addr_base + addr,
                           buf, size, false)) {
        for (i = 0; i < size; i++) {
            val |= (uint64_t)buf[i] << (8 * i);
        }
    }
    *data = val;
    return MEMTX_OK;
}

static MemTxResult autovsoc_rport_proxy_write_attrs(void *opaque, hwaddr addr,
                                                     uint64_t value,
                                                     unsigned int size,
                                                     MemTxAttrs attrs)
{
    AutoVSocRportProxy *s = opaque;
    uint8_t buf[8];
    unsigned int i;

    if (size > sizeof buf) {
        return autovsoc_rport_proxy_is_ext(s) ? MEMTX_ERROR : MEMTX_OK;
    }
    if (autovsoc_rport_proxy_is_ext(s)) {
        uint64_t region = s->size ? s->size : 0x1000;
        uint16_t rid = autovsoc_rport_proxy_requester(attrs);

        if (size != 4 && size != 8) {
            return MEMTX_ERROR;
        }
        if ((addr & (size - 1)) != 0 || addr > region ||
            size > region - addr || !s->rport) {
            return MEMTX_ERROR;
        }
        stl_le_p(buf, (uint32_t)value);
        if (!autovsoc_rport_txn_req(s->rport, s->dev_id,
                                    s->addr_base + addr, buf, 4, true, rid)) {
            return MEMTX_ERROR;
        }
        if (size == 8) {
            stl_le_p(buf + 4, (uint32_t)(value >> 32));
            if (!autovsoc_rport_txn_req(s->rport, s->dev_id,
                                        s->addr_base + addr + 4, buf + 4, 4,
                                        true, rid)) {
                return MEMTX_ERROR;
            }
        }
        return MEMTX_OK;
    }
    for (i = 0; i < size; i++) {
        buf[i] = value >> (8 * i);
    }
    if (s->rport) {
        autovsoc_rport_txn(s->rport, s->dev_id, s->addr_base + addr,
                           buf, size, true);
    }
    return MEMTX_OK;
}

static const MemoryRegionOps autovsoc_rport_proxy_ops = {
    .read_with_attrs = autovsoc_rport_proxy_read_attrs,
    .write_with_attrs = autovsoc_rport_proxy_write_attrs,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
    .impl.min_access_size = 1,
    .impl.max_access_size = 8,
};

static void autovsoc_rport_proxy_realize(DeviceState *dev, Error **errp)
{
    AutoVSocRportProxy *s = AUTOVSOC_RPORT_PROXY(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);
    uint32_t size = s->size ? s->size : 0x1000;

    if (!s->rport) {
        error_setg(errp, "autovsoc-rport-proxy: 'rport' link is required");
        return;
    }
    memory_region_init_io(&s->iomem, OBJECT(s), &autovsoc_rport_proxy_ops, s,
                          TYPE_AUTOVSOC_RPORT_PROXY, size);
    sysbus_init_mmio(sbd, &s->iomem);
}

static void autovsoc_rport_proxy_reset(DeviceState *dev)
{
    AutoVSocRportProxy *s = AUTOVSOC_RPORT_PROXY(dev);

    if (s->rport) {
        autovsoc_rport_ctrl(s->rport, s->dev_id);
    }
}

static void autovsoc_rport_proxy_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    static const Property props[] = {
        DEFINE_PROP_LINK("rport", AutoVSocRportProxy, rport,
                         TYPE_AUTOVSOC_RPORT, AutoVSocRport *),
        DEFINE_PROP_UINT32("dev-id", AutoVSocRportProxy, dev_id, 0),
        DEFINE_PROP_UINT64("addr-base", AutoVSocRportProxy, addr_base, 0),
        DEFINE_PROP_UINT32("size", AutoVSocRportProxy, size, 0x1000),
    };

    dc->realize = autovsoc_rport_proxy_realize;
    device_class_set_legacy_reset(dc, autovsoc_rport_proxy_reset);
    device_class_set_props(dc, props);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_rport_proxy_info = {
    .name = TYPE_AUTOVSOC_RPORT_PROXY,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocRportProxy),
    .class_init = autovsoc_rport_proxy_class_init,
};

static void autovsoc_rport_register_types(void)
{
    type_register_static(&autovsoc_rport_info);
    type_register_static(&autovsoc_rport_proxy_info);
}

type_init(autovsoc_rport_register_types)
