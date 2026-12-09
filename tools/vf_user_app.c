/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "vf_pcie_ioctl.h"

static uint8_t pattern_for(unsigned cycle, unsigned index)
{
    return (uint8_t)(0x20 + ((cycle * 37 + index * 3) % 190));
}

static int submit(int fd, struct vf_ioctl_batch *batch, const char *stage)
{
    unsigned errors = 0;
    if (ioctl(fd, VF_IOCTL_SUBMIT_BATCH, batch) < 0) {
        perror("VF_IOCTL_SUBMIT_BATCH");
        return -1;
    }
    for (unsigned i = 0; i < batch->count; ++i) {
        struct vf_user_command *c = &batch->commands[i];
        if (c->completion_status != 0 || c->bytes_done != c->length ||
            (c->direction == VF_DIRECTION_FROM_DEVICE && c->data_mismatch)) {
            fprintf(stderr,
                    "%s cmd=%u q=%u status=%u bytes=%u mismatch=%u first=%02x\n",
                    stage, c->command_id, c->queue_id,
                    c->completion_status, c->bytes_done,
                    c->data_mismatch, c->first_byte);
            ++errors;
        }
    }
    if (errors)
        return -1;
    printf("PASS: %s, %u completions\n", stage, batch->count);
    return 0;
}

int main(int argc, char **argv)
{
    unsigned cycles = 4;
    int fd;
    struct vf_ioctl_batch *batch;

    if (argc > 2) {
        fprintf(stderr, "Usage: %s [cycles: 1..100]\n", argv[0]);
        return 2;
    }
    if (argc == 2) {
        char *end;
        unsigned long n;
        errno = 0;
        n = strtoul(argv[1], &end, 10);
        if (errno || !*argv[1] || *end || n < 1 || n > 100) {
            fprintf(stderr, "cycles must be between 1 and 100\n");
            return 2;
        }
        cycles = (unsigned)n;
    }

    fd = open("/dev/vf_pcie0", O_RDWR);
    if (fd < 0) {
        perror("open /dev/vf_pcie0");
        return 1;
    }
    batch = calloc(1, sizeof(*batch));
    if (!batch) {
        perror("calloc");
        close(fd);
        return 1;
    }

    for (unsigned cycle = 0; cycle < cycles; ++cycle) {
        for (unsigned direction = 0; direction <= 1; ++direction) {
            memset(batch, 0, sizeof(*batch));
            batch->count = VF_BATCH_MAX;
            for (unsigned i = 0; i < VF_BATCH_MAX; ++i) {
                struct vf_user_command *c = &batch->commands[i];
                c->queue_id = i & 1;
                c->direction = direction;
                c->device_offset = i * 64;
                c->length = 64;
                c->pattern = pattern_for(cycle, i);
            }
            if (submit(fd, batch, direction ? "readback" : "write") < 0) {
                free(batch);
                close(fd);
                return 1;
            }
        }
    }
    printf("PASS: %u transfers, 2 queues, SQ/CQ wrap-around\n",
           cycles * 2 * VF_BATCH_MAX);
    free(batch);
    close(fd);
    return 0;
}
