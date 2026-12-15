/* libFuzzer target: protocol decoder. */
#include <stddef.h>
#include <stdint.h>

#include "svb/pose_protocol.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    svb_datagram d;
    (void)svb_proto_decode(data, size, &d);
    return 0;
}
