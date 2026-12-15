/* libFuzzer target: whole session state machine. The input is split into
 * datagrams by a 2-byte length prefix; each comes from one of two senders. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "log.h"
#include "session.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static void on_send(void *ctx, const svb_addr *to, const uint8_t *buf, size_t len)
{
    (void)ctx;
    (void)to;
    (void)buf;
    (void)len;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static int init = 0;
    static svb_addr senders[2];
    if (!init) {
        svb_log_set_level(SVB_LOG_OFF);
        (void)svb_net_init();
        svb_addr_resolve("127.0.0.1", 1111, &senders[0]);
        svb_addr_resolve("127.0.0.1", 2222, &senders[1]);
        init = 1;
    }
    svb_session s;
    const svb_session_callbacks cb = {NULL, on_send, NULL, NULL, NULL, NULL};
    svb_session_init(&s, &cb, 1000, 10000, 0);
    int64_t now = 0;
    size_t pos = 0;
    while (pos + 2 <= size) {
        const size_t len = ((size_t)data[pos] << 8 | data[pos + 1]) & 0x7FF;
        const int who = data[pos] >> 7;
        pos += 2;
        const size_t n = len < size - pos ? len : size - pos;
        svb_session_on_datagram(&s, &senders[who], data + pos, n, now);
        pos += n;
        now += 300000;
        svb_session_tick(&s, now);
    }
    return 0;
}
