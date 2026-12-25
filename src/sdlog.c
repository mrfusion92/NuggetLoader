// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: write the RAM log into NUGGET.LOG in the root
 * of the SD card's first FAT partition (the Pi boot partition), for machines without a serial cable.
 *
 * The file must already exist (it ships with the SD files) and must start
 * with NL_LOG_MAGIC. Only the file's own data sectors are written, found by
 * following its cluster chain: the FAT, the directory and the file size are
 * never changed. The magic is checked in the first sector before anything
 * is written, so a wrong sector computation cannot overwrite other files.
 */
#include "nl.h"

#define NL_LOG_MAGIC	"#NUGGETLOADER\n"

static uint8_t sec[512] __attribute__((aligned(4)));

#define cluster_lba fat_cluster_lba

/*
 * The file is split into SDLOG_SLOTS slots of SDLOG_SLOT_SIZE bytes; one
 * call fills one slot: magic line, log, spaces, a final newline.
 */
int sdlog_write(uint32_t periph_base, int slot)
{
	unsigned int saved = console_mask;
	struct fat f;
	uint32_t cluster, size, pos = 0, len, s, i, start, end;
	const uint32_t magic_len = sizeof(NL_LOG_MAGIC) - 1;
	int ret = -1;

	/* Messages from here on go to the screen and serial, not the log */
	console_mask &= ~CON_LOG;
	len = nl_log_len;
	start = slot * SDLOG_SLOT_SIZE;
	end = start + SDLOG_SLOT_SIZE;

	if (sd_init(periph_base) || fat_mount(&f))
		goto out;
	if (fat_find(&f, "NUGGET.LOG", &cluster, &size) || cluster < 2) {
		nl_printf("sdlog: NUGGET.LOG not found in the root directory\n");
		goto out;
	}
	if (size < end) {
		nl_printf("sdlog: NUGGET.LOG has %u bytes, slot %d needs %u:"
			  " copy the new nugget.log to the SD card\n", size, slot, end);
		goto out;
	}
	if (sd_read(cluster_lba(&f, cluster), sec))
		goto out;
	if (strncmp((const char *)sec, NL_LOG_MAGIC, magic_len)) {
		nl_printf("sdlog: NUGGET.LOG does not start with %s", NL_LOG_MAGIC);
		goto out;
	}

	while (pos < end && cluster) {
		for (s = 0; s < f.spc && pos < end; s++, pos += 512) {
			if (pos < start)
				continue;
			/* Behind the text: an empty sector means that all the rest is empty already */
			if (pos - start > magic_len + len && pos + 512 < end) {
				if (sd_read(cluster_lba(&f, cluster) + s, sec))
					goto out;
				for (i = 0; i < 512 && sec[i] == ' '; i++)
					;
				if (i == 512)
					goto done;
			}
			for (i = 0; i < 512; i++) {
				uint32_t o = pos + i - start;
				char c = ' ';

				if (o < magic_len)
					c = NL_LOG_MAGIC[o];
				else if (o - magic_len < len)
					c = nl_log[o - magic_len];
				else if (o == SDLOG_SLOT_SIZE - 1)
					c = '\n';
				sec[i] = c;
			}
			if (sd_write(cluster_lba(&f, cluster) + s, sec))
				goto out;
		}
		cluster = fat_next(&f, cluster);
	}
	if (pos < end) {
		nl_printf("sdlog: NUGGET.LOG cluster chain too short\n");
		goto out;
	}
done:
	if (len > SDLOG_SLOT_SIZE - magic_len)
		len = SDLOG_SLOT_SIZE - magic_len;
	nl_printf("sdlog: %u bytes of log written to NUGGET.LOG slot %d\n", len, slot);
	ret = 0;
out:
	console_mask = saved;
	return ret;
}
