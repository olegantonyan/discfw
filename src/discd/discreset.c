/* The stock kernel's restart path halts this board: reboot arms the SoC watchdog (TCU) for an immediate reset. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

int main(void)
{
	int fd = open("/dev/mem", O_RDWR | O_SYNC);
	volatile uint32_t *cpm, *wdt;

	if (fd < 0) {
		perror("discreset: /dev/mem");
		return 1;
	}
	cpm = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0x10000000);
	wdt = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0x10002000);
	if (cpm == MAP_FAILED || wdt == MAP_FAILED) {
		perror("discreset: mmap");
		return 1;
	}
	sync();
	cpm[0x20 / 4] &= ~(1u << 18);
	wdt[1] = 0;
	wdt[3] = (5 << 3) | (1 << 1);
	wdt[0] = 1;
	wdt[2] = 0;
	wdt[15] = 1 << 16;
	wdt[1] = 1;
	sleep(5);
	fprintf(stderr, "discreset: still running\n");
	return 1;
}
