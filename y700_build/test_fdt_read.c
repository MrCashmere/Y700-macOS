// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only the parser object is instrumented. Count actual byte loads at the
// terminator of the fixture's last key, independent of host execution speed.
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include "ErhaiBoardReserved.h"

static const void *watched;
static unsigned loads;

void __sanitizer_cov_load1(void *addr)
{
	if (addr == watched)
		++loads;
}

static void ranges(const char *name, const struct em_range *rows, em_u32 count)
{
	printf(", \"%s\": [", name);
	for (em_u32 i = 0; i < count; ++i)
		printf("%s[%" PRIu64 ",%" PRIu64 "]", i ? "," : "", rows[i].start, rows[i].end);
	printf("]");
}

int main(int argc, char **argv)
{
	struct em_memory_layout layout;
	assert(argc == 2);
	size_t size = strtoul(argv[1], NULL, 10);
	assert(size && size <= EM_MAX_FDT_SIZE);
	em_u8 *blob = malloc(size);
	assert(blob && fread(blob, 1, size, stdin) == size && getchar() == EOF);
	watched = blob + size - 1;
	int ok = em_parse_fdt(blob, size, kErhaiBoardReserved, ERHAI_BOARD_RESERVED_COUNT, &layout);
	free(blob);
	printf("{\"ok\": %d, \"loads\": %u", ok, loads);
	if (ok) {
		printf(", \"size\": %u, \"dram\": %" PRIu64, layout.fdt_total_size, layout.dram_size);
		ranges("banks", layout.banks, layout.bank_count);
		ranges("outside", layout.outside, layout.outside_count);
		ranges("main", layout.main, layout.main_count);
		ranges("excluded", layout.excluded, layout.excluded_count);
	}
	puts("}");
	return 0;
}
