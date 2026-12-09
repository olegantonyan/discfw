#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <unistd.h>

#define PAGE 0x1000
#define CPM_BASE 0x10000000
#define CLKGR0 (0x20 / 4)
#define CLKGR0_TCU (1u << 18)
#define OPCR (0x24 / 4)
#define OPCR_ERCS (1u << 2)
#define EXCLK_HZ 24000000u
#define TCU_BASE 0x10002000
#define WDT_TDR (0x00 / 4)
#define WDT_TCER (0x04 / 4)
#define WDT_TCNT (0x08 / 4)
#define WDT_TCSR (0x0c / 4)
#define TCU_TSCR (0x3c / 4)
#define TSCR_WDT (1u << 16)
#define TCSR_RTC_CLK 2u
#define TCSR_PRESCALE_1024 (5u << 3)
#define LOCK "/run/discflash.lock"
#define LOCK_WAIT_S 600

static volatile uint32_t *map(int fd, off_t base)
{
	void *p = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, base);

	return p == MAP_FAILED ? NULL : p;
}

static void start(volatile uint32_t *cpm, volatile uint32_t *tcu, uint32_t tcsr, uint32_t tdr)
{
	cpm[CLKGR0] &= ~CLKGR0_TCU;
	tcu[TCU_TSCR] = TSCR_WDT;
	tcu[WDT_TCER] = 0;
	tcu[WDT_TCSR] = tcsr;
	tcu[WDT_TDR] = tdr;
	tcu[WDT_TCNT] = 0;
	tcu[WDT_TCER] = 1;
}

static void wait_for_nand_write(void)
{
	int fd = open(LOCK, O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return;
	for (int i = 0; i < LOCK_WAIT_S && flock(fd, LOCK_SH | LOCK_NB); i++) {
		if (!i)
			fprintf(stderr, "discreset: waiting for the NAND write to finish\n");
		sleep(1);
	}
	close(fd);
}

static int usage(void)
{
	fprintf(stderr, "usage: discreset [--arm SECONDS | --disarm]\n");
	return 2;
}

int main(int argc, char **argv)
{
	long secs = 0;
	int fd;
	volatile uint32_t *cpm = NULL, *tcu = NULL;

	if (argc == 3 && !strcmp(argv[1], "--arm")) {
		secs = strtol(argv[2], NULL, 10);
		if (secs < 1 || secs > 1400)
			return usage();
	} else if (argc != 1 && !(argc == 2 && !strcmp(argv[1], "--disarm"))) {
		return usage();
	}
	fd = open("/dev/mem", O_RDWR | O_SYNC);
	if (fd >= 0) {
		cpm = map(fd, CPM_BASE);
		tcu = map(fd, TCU_BASE);
	}
	if (!cpm || !tcu) {
		perror("discreset: /dev/mem");
		return 1;
	}
	if (secs) {
		uint32_t hz = cpm[OPCR] & OPCR_ERCS ? 32768 : EXCLK_HZ / 512;
		start(cpm, tcu, TCSR_RTC_CLK | TCSR_PRESCALE_1024, (uint32_t)(secs * hz / 1024));
		return 0;
	}
	if (argc == 2) {
		tcu[WDT_TCER] = 0;
		return 0;
	}
	wait_for_nand_write();
	sync();
	/* The kernel's restart path halts on this board; a watchdog compare value of 0 resets at once. */
	start(cpm, tcu, TCSR_RTC_CLK, 0);
	sleep(5);
	fprintf(stderr, "discreset: still running\n");
	return 1;
}
