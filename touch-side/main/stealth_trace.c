#include "stealth_trace.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ms;
    uint16_t seq;
    uint8_t count;
    uint8_t marks;
    stealth_trace_contact_t c[5];
} stealth_trace_entry_t;

static stealth_trace_entry_t ring[STEALTH_TRACE_N];
static volatile uint32_t written;
static volatile bool enabled;

bool stealth_trace_on(void) { return enabled; }

void stealth_trace_record(uint32_t ms, uint16_t seq, uint8_t count, const stealth_trace_contact_t *c, uint8_t marks)
{
    if (!enabled) return;
    stealth_trace_entry_t *e = &ring[written % STEALTH_TRACE_N];
    e->ms = ms;
    e->seq = seq;
    e->count = count > 5 ? 5 : count;
    e->marks = marks;
    for (int i = 0; i < e->count; i++) e->c[i] = c[i];
    written++;
}

void stealth_trace_cmd(const char *line)
{
    const char *arg = line + 8;               // 跳過 "#KMTRACE"
    while (*arg == ' ') arg++;
    if (!strcmp(arg, "ON") || !strcmp(arg, "1")) {
        written = 0;
        enabled = true;
        printf("#KMTRACE ON n=%d (~2s @125Hz)\n", STEALTH_TRACE_N);
    } else if (!strcmp(arg, "OFF") || !strcmp(arg, "0")) {
        enabled = false;
        printf("#KMTRACE OFF\n");
    } else if (!strcmp(arg, "CLEAR")) {
        written = 0;
        printf("#KMTRACE CLEAR\n");
    } else if (!strcmp(arg, "DUMP")) {
        uint32_t w = written;
        uint32_t start = w > STEALTH_TRACE_N ? w - STEALTH_TRACE_N : 0;
        printf("#KMTRACE DUMP %lu\n", (unsigned long)(w - start));
        printf("#KMT ms seq n marks | id,flags,x,y ...\n");
        for (uint32_t k = start; k < w; k++) {
            const stealth_trace_entry_t *e = &ring[k % STEALTH_TRACE_N];
            printf("#KMT %lu %u %u %u", (unsigned long)e->ms, (unsigned)e->seq, (unsigned)e->count, (unsigned)e->marks);
            for (int i = 0; i < e->count; i++)
                printf(" %u,%u,%u,%u", (unsigned)e->c[i].id, (unsigned)e->c[i].flags, (unsigned)e->c[i].x, (unsigned)e->c[i].y);
            printf("\n");
        }
        printf("#KMTRACE END\n");
    } else {
        printf("#KMTRACE %s (use ON|OFF|CLEAR|DUMP)\n", enabled ? "ON" : "OFF");
    }
}
