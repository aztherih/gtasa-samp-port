// Debug trace ring buffer (platform/debug_trace.cpp).
//
// PortDebugTrace/PortDebugTracef record a named step ("stage", "detail") with a
// monotonic timestamp. The last TRACE_CAP steps stay in a fixed array, written
// lock-free (each slot has a sequence word the reader checks), so the crash
// report can print them from a signal handler without allocating or locking.
// When $GTASA_PORT_TRACE is set, each step is also printed at once.
//
// PortDebugPoolFull is called by CPool::New when a pool has no free slot; it
// writes a line to the log and records the trace, so a pool overflow shows up
// even when it later causes a crash somewhere else.
#include "platform.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace {

const int TRACE_CAP = 512;
const int TRACE_DUMP = 48;  // newest entries printed in a crash report
const int TRACE_STAGE = 24;
const int TRACE_DETAIL = 160;

struct TraceEntry
{
    unsigned long long seq;  // index + 1 while the slot is valid, 0 while being written
    unsigned long long ms;   // milliseconds since the first trace call
    char stage[TRACE_STAGE];
    char detail[TRACE_DETAIL];
};

TraceEntry g_entries[TRACE_CAP];
volatile unsigned long long g_head;  // total entries written (next index)
unsigned long long g_startMs;
volatile int g_started;

unsigned long long NowMs()
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (unsigned long long)ts.tv_sec * 1000ULL + (unsigned long long)(ts.tv_nsec / 1000000);
}

void CopyText(char *dst, int cap, const char *src)
{
    int i = 0;
    if (!src)
        src = "";
    while (src[i] && i < cap - 1)
    {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

void WriteEntry(const char *stage, const char *detail)
{
    unsigned long long seq = __atomic_fetch_add(&g_head, 1ULL, __ATOMIC_RELAXED);
    TraceEntry *entry = &g_entries[seq % (unsigned long long)TRACE_CAP];
    __atomic_store_n(&entry->seq, 0ULL, __ATOMIC_RELEASE);
    if (!__atomic_load_n(&g_started, __ATOMIC_RELAXED))
        g_startMs = NowMs();
    __atomic_store_n(&g_started, 1, __ATOMIC_RELAXED);
    unsigned long long now = NowMs();
    entry->ms = now >= g_startMs ? now - g_startMs : 0;
    CopyText(entry->stage, TRACE_STAGE, stage);
    CopyText(entry->detail, TRACE_DETAIL, detail);
    __atomic_store_n(&entry->seq, seq + 1ULL, __ATOMIC_RELEASE);
}

}  // namespace

extern "C" void PortDebugTrace(const char *stage, const char *detail)
{
    if (!stage)
        stage = "";
    if (!detail)
        detail = "";
    WriteEntry(stage, detail);
    if (getenv("GTASA_PORT_TRACE"))
    {
        fprintf(stderr, "[trace] %s: %s\n", stage, detail);
        fflush(stderr);
    }
}

extern "C" void PortDebugTracef(const char *stage, const char *format, ...)
{
    char detail[TRACE_DETAIL];
    va_list args;
    va_start(args, format);
    vsnprintf(detail, sizeof(detail), format ? format : "", args);
    va_end(args);
    PortDebugTrace(stage, detail);
}

extern "C" void PortDebugPoolFull(int size)
{
    char detail[TRACE_DETAIL];
    snprintf(detail, sizeof(detail), "no free slot in pool of %d (all used)", size);
    PortDebugTrace("pool", detail);
    fprintf(stderr, "*** POOL FULL: %s\n", detail);
    fflush(stderr);
}

// Writes the last trace entries, oldest first, as text. Returns the length
// written (the text ends with a newline), or the length that would have been
// written if it was cut at cap - 1.
extern "C" int PortDebugTraceDump(char *out, int cap)
{
    int length = 0;
    if (!out || cap <= 0)
        return 0;
    out[0] = 0;
    unsigned long long head = __atomic_load_n(&g_head, __ATOMIC_ACQUIRE);
    unsigned long long first = head > (unsigned long long)TRACE_CAP ? head - (unsigned long long)TRACE_CAP : 0;
    unsigned long long dumpFirst = head > (unsigned long long)TRACE_DUMP ? head - (unsigned long long)TRACE_DUMP : 0;
    if (dumpFirst < first)
        dumpFirst = first;
    int count = 0;
    for (unsigned long long index = dumpFirst; index < head; index++)
    {
        TraceEntry *entry = &g_entries[index % (unsigned long long)TRACE_CAP];
        if (__atomic_load_n(&entry->seq, __ATOMIC_ACQUIRE) != index + 1ULL)
            continue;
        count++;
    }
    length = snprintf(out, (size_t)cap, "--- trace: last %d step%s before the crash ---\n", count, count == 1 ? "" : "s");
    for (unsigned long long index = dumpFirst; index < head; index++)
    {
        TraceEntry *entry = &g_entries[index % (unsigned long long)TRACE_CAP];
        if (__atomic_load_n(&entry->seq, __ATOMIC_ACQUIRE) != index + 1ULL)
            continue;
        char line[TRACE_STAGE + TRACE_DETAIL + 40];
        snprintf(line, sizeof(line), "  %8.3f s  %-12s  %s\n", (double)entry->ms / 1000.0, entry->stage, entry->detail);
        int lineLength = (int)strlen(line);
        if (length < cap - 1)
        {
            int room = cap - 1 - length;
            int take = lineLength < room ? lineLength : room;
            memcpy(out + length, line, (size_t)take);
            length += take;
            out[length] = 0;
        }
        else
        {
            length += lineLength;
        }
    }
    return length;
}
