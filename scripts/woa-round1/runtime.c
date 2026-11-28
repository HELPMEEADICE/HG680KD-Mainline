// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* AArch64 userspace layout of drivers/firmware/efi/test/efi_test.h. */
struct efi_time {
    uint16_t year;
    uint8_t month, day, hour, minute, second, pad1;
    uint32_t nanosecond;
    int16_t timezone;
    uint8_t daylight, pad2;
};

struct get_time {
    struct efi_time *time;
    void *capabilities;
    uint64_t *status;
} __attribute__((packed));

struct set_time {
    struct efi_time *time;
    uint64_t *status;
} __attribute__((packed));

struct get_variable {
    uint16_t *name;
    uint8_t *guid;
    uint32_t *attributes;
    unsigned long *size;
    void *data;
    uint64_t *status;
} __attribute__((packed));

struct set_variable {
    uint16_t *name;
    uint8_t *guid;
    uint32_t attributes;
    unsigned long size;
    void *data;
    uint64_t *status;
} __attribute__((packed));

struct query_variable {
    uint32_t attributes;
    uint64_t *maximum, *remaining, *max_variable, *status;
} __attribute__((packed));

static int run(int fd, const char *label, unsigned long cmd, void *arg,
               uint64_t *status, uint64_t expected)
{
    *status = UINT64_MAX;
    errno = 0;
    int result = ioctl(fd, cmd, arg);
    printf("WOA1: RT %s rc=%d errno=%d EFI=%#018" PRIx64 "\n",
           label, result, errno, *status);
    return *status != expected || (!expected && result);
}

int main(void)
{
    uint16_t name[] = {'H','G','6','8','0','K','D','W','o','a','R','t',0};
    uint8_t guid[] = {0xc1,0x51,0x82,0x39,0x36,0x02,0x50,0x46,
                      0x97,0x9c,0x97,0x1f,0x5b,0xa0,0x29,0xd4};
    uint64_t status, max, remaining, maxvar;
    uint32_t input = 0x48475231, output = 0, attrs = 0;
    unsigned long size = sizeof output;
    struct efi_time now = {0};
    uint32_t caps[3] = {0};
    unsigned int failures = 0;
    int fd = open("/dev/efi_test", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        perror("/dev/efi_test");
        return 1;
    }

    struct get_time get_clock = {&now, caps, &status};
    struct set_time set_clock = {&now, &status};
    struct query_variable query = {7, &max, &remaining, &maxvar, &status};
    struct get_variable get = {name, guid, &attrs, &size, &output, &status};
    struct set_variable set = {name, guid, 7, sizeof input, &input, &status};

    if (!run(fd, "GetTime", _IOR('p', 3, struct get_time), &get_clock, &status, 0)) {
        printf("WOA1: RT RTC %04u-%02u-%02u %02u:%02u:%02u.%09u\n", now.year,
               now.month, now.day, now.hour, now.minute, now.second, now.nanosecond);
        failures += run(fd, "SetTime", _IOW('p', 4, struct set_time), &set_clock, &status, 0);
        failures += run(fd, "GetTime after SetTime", _IOR('p', 3, struct get_time),
                        &get_clock, &status, 0);
    } else {
        failures++;
    }
    if (!run(fd, "QueryVariableInfo", _IOR('p', 8, struct query_variable), &query, &status, 0)) {
        printf("WOA1: RT NV storage=%" PRIu64 " remaining=%" PRIu64 " maxvar=%" PRIu64 "\n",
               max, remaining, maxvar);
        failures += !maxvar || remaining > max;
    } else {
        failures++;
    }
    failures += run(fd, "read pre-EBS seed", _IOWR('p', 1, struct get_variable), &get, &status, 0);
    failures += output != 0x45534257 || size != sizeof output || attrs != 7;
    failures += run(fd, "SetVariable", _IOW('p', 2, struct set_variable), &set, &status, 0);
    failures += run(fd, "GetVariable", _IOWR('p', 1, struct get_variable), &get, &status, 0);
    failures += input != output || size != sizeof output || attrs != 7;
    input = ~input;
    failures += run(fd, "overwrite", _IOW('p', 2, struct set_variable), &set, &status, 0);
    size = sizeof output;
    failures += run(fd, "read overwrite", _IOWR('p', 1, struct get_variable), &get, &status, 0);
    failures += input != output;
    set.size = 0;
    failures += run(fd, "delete", _IOW('p', 2, struct set_variable), &set, &status, 0);
    size = sizeof output;
    failures += run(fd, "read deleted", _IOWR('p', 1, struct get_variable), &get, &status,
                    UINT64_C(0x800000000000000e));
    close(fd);
    printf("WOA1: RT %s (%u failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures != 0;
}
