// SPDX-License-Identifier: GPL-2.0-only
/* Measure the active KMS CRTC's VT1 cadence using the DRM timestamps. */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>

struct register_entry {
	const char *name;
	off_t address;
};

static int read_registers(const struct register_entry *regs, unsigned int count)
{
	long page_size = sysconf(_SC_PAGESIZE);
	int fd = open("/dev/mem", O_RDONLY | O_SYNC | O_CLOEXEC);
	unsigned int i;

	if (fd < 0 || page_size <= 0) {
		perror("open /dev/mem");
		if (fd >= 0)
			close(fd);
		return 1;
	}
	for (i = 0; i < count; i++) {
		off_t offset = regs[i].address % page_size;
		void *page = mmap(NULL, page_size, PROT_READ, MAP_SHARED, fd,
				  regs[i].address - offset);

		if (page == MAP_FAILED) {
			perror(regs[i].name);
			close(fd);
			return 1;
		}
		printf("%s=0x%08" PRIx32 "\n", regs[i].name,
		       *(volatile const uint32_t *)((const char *)page + offset));
		munmap(page, page_size);
	}
	close(fd);
	return 0;
}

int main(int argc, char **argv)
{
	static const struct register_entry tx[] = {
		{ "hpll", 0xf8a22150 }, { "phy", 0xf8d30098 },
		{ "req", 0xf8ce0068 }, { "ack", 0xf8ce006c }, { "arb", 0xf8ce0070 },
		{ "n", 0xf8ce1048 }, { "sw_cts", 0xf8ce104c }, { "hw_cts", 0xf8ce1050 },
		{ "encoder", 0xf8ce1a60 },
	};
	static const struct register_entry cec[] = {
		{ "aon_clocks", 0xf8000048 }, { "aon_osc_div", 0xf8ce4020 },
		{ "aon_hpd", 0xf8ce4028 }, { "aon_irq_enable", 0xf8ce4030 },
		{ "aon_irq_pending", 0xf8ce4034 }, { "cec_timing", 0xf8ce4800 },
		{ "cec_tx_status", 0xf8ce4804 }, { "cec_ctrl", 0xf8ce4808 },
		{ "cec_rx_header", 0xf8ce480c }, { "cec_initiator", 0xf8ce481c },
		{ "cec_dest", 0xf8ce4820 }, { "cec_capture", 0xf8ce4824 },
	};
	static const struct register_entry ir[] = {
		{ "aon_clocks", 0xf8000048 }, { "ir_enable", 0xf8001000 },
		{ "ir_config", 0xf8001004 }, { "ir_irq_mask", 0xf8001028 },
		{ "ir_irq_status", 0xf800102c },
	};
	unsigned int first = 0, last = 0;
	int64_t start_us = 0, end_us = 0;
	const unsigned int frames = 121;
	int fd;

	if (argc == 2 && !strcmp(argv[1], "--tx"))
		return read_registers(tx, sizeof(tx) / sizeof(tx[0]));
	if (argc == 2 && !strcmp(argv[1], "--cec"))
		return read_registers(cec, sizeof(cec) / sizeof(cec[0]));
	if (argc == 2 && !strcmp(argv[1], "--ir"))
		return read_registers(ir, sizeof(ir) / sizeof(ir[0]));
	if (argc != 1)
		return 1;
	fd = open("/dev/dri/card0", O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		perror("open DRM");
		return 1;
	}
	for (unsigned int i = 0; i < frames; i++) {
		drmVBlank vblank = {
			.request = { .type = DRM_VBLANK_RELATIVE, .sequence = 1 },
		};
		int ret;

		do {
			ret = drmWaitVBlank(fd, &vblank);
		} while (ret < 0 && errno == EINTR);
		if (ret < 0) {
			perror("DRM_IOCTL_WAIT_VBLANK");
			close(fd);
			return 1;
		}
		if (!i) {
			first = vblank.reply.sequence;
			start_us = (int64_t)vblank.reply.tval_sec * 1000000 + vblank.reply.tval_usec;
		}
		last = vblank.reply.sequence;
		end_us = (int64_t)vblank.reply.tval_sec * 1000000 + vblank.reply.tval_usec;
	}
	close(fd);
	if (end_us <= start_us)
		return 1;
	printf("VT1 waits=%u first=%u last=%u hz=%.6f\n",
	       frames, first, last, (last - first) * 1000000.0 / (end_us - start_us));
	return 0;
}
