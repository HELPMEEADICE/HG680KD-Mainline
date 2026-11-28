// SPDX-License-Identifier: BSD-2-Clause-Patent

#define _GNU_SOURCE
#include <fcntl.h>
#include <glob.h>
#include <inttypes.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

/* Linux USBDEVFS_CONTROL layout. The probe only issues standard IN requests. */
struct usb_control {
    uint8_t request_type, request;
    uint16_t value, index, length;
    uint32_t timeout;
    void *data;
};

static int read_number(const char *path)
{
    FILE *file = fopen(path, "r");
    int number = -1;
    if (file) {
        if (fscanf(file, "%d", &number) != 1)
            number = -1;
        fclose(file);
    }
    return number;
}

static int usb_probe(void)
{
    glob_t paths = {0};
    int result = glob("/sys/bus/usb/devices/[0-9]*-*/busnum", 0, NULL, &paths);
    if (result) {
        puts("WOA1: no external USB devices to exercise");
        return 1;
    }

    unsigned int devices = 0;
    unsigned int errors = 0;
    for (size_t i = 0; i < paths.gl_pathc; i++) {
        const char *path = paths.gl_pathv[i];
        char devnum[128], device[32];
        const char *leaf = strrchr(path, '/');
        int len = snprintf(devnum, sizeof devnum, "%.*s/devnum", (int)(leaf - path), path);
        if (len < 0 || (size_t)len >= sizeof devnum) {
            errors++;
            continue;
        }
        int bus = read_number(path);
        int number = read_number(devnum);
        if (bus < 1 || bus > 999 || number < 2 || number > 127) {
            errors++;
            continue;
        }

        snprintf(device, sizeof device, "/dev/bus/usb/%03d/%03d", bus, number);
        /* usbfs requires FMODE_WRITE for ioctls, including this IN-only request. */
        int fd = open(device, O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            perror(device);
            errors++;
            continue;
        }

        unsigned char data[18];
        struct usb_control control = {0x80, 6, 0x0100, 0, sizeof data, 1000, data};
        unsigned int count;
        for (count = 0; count < 24; count++) {
            if (ioctl(fd, _IOWR('U', 0, struct usb_control), &control) != sizeof data ||
                data[0] != sizeof data || data[1] != 1)
                break;
        }
        close(fd);
        printf("WOA1: USB %s %.*s GET_DESCRIPTOR=%u/24\n", device, (int)(leaf - path), path, count);
        devices++;
        errors += count != 24;
    }
    globfree(&paths);
    return !devices || errors;
}

static int timer_probe(void)
{
    cpu_set_t allowed, cpu;
    if (sched_getaffinity(0, sizeof allowed, &allowed) < 0)
        return 1;

    unsigned int errors = 0;
    for (int index = 0; index < CPU_SETSIZE; index++) {
        if (!CPU_ISSET(index, &allowed))
            continue;
        CPU_ZERO(&cpu);
        CPU_SET(index, &cpu);
        if (sched_setaffinity(0, sizeof cpu, &cpu) < 0)
            return 1;

        uint64_t frequency, start, stop;
        struct timespec delay = {.tv_nsec = 50000000};
        __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
        __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(start));
        if (nanosleep(&delay, NULL) < 0)
            return 1;
        __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(stop));
        printf("WOA1: TIMER cpu=%d CNTFRQ=%" PRIu64 " delta_50ms=%" PRIu64 "\n",
               index, frequency, stop - start);
        errors += frequency != 24000000 || stop - start < 1188000 || stop - start > 1440000;
    }
    return errors != 0;
}

static int hex_dump(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return 1;

    int value;
    unsigned int count = 0;
    while ((value = fgetc(file)) != EOF) {
        printf("%02x", value);
        if (++count % 32 == 0)
            putchar('\n');
    }
    if (count % 32)
        putchar('\n');
    int error = ferror(file);
    fclose(file);
    return error != 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "timer"))
        return timer_probe();
    if (argc == 2 && !strcmp(argv[1], "usb"))
        return usb_probe();
    if (argc == 3 && !strcmp(argv[1], "hex"))
        return hex_dump(argv[2]);
    return 2;
}
