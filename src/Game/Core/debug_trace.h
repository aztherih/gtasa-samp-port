// Debug trace: named checkpoints the game and the port write as they pass through
// start-up, loading and SA-MP spawn. A ring buffer keeps the last entries and
// the crash report prints them, so the step that failed is named even when the
// crash itself is deep inside a helper. See port/linux/platform/debug_trace.cpp.
#pragma once

#if defined(GTA_PORT)
extern "C" {
void PortDebugTrace(const char *stage, const char *detail);
void PortDebugTracef(const char *stage, const char *format, ...);
void PortDebugPoolFull(int size);
}

#define GTASA_TRACE(stage, detail) PortDebugTrace((stage), (detail))
#define GTASA_TRACEF(stage, ...) PortDebugTracef((stage), __VA_ARGS__)
#else
#define GTASA_TRACE(stage, detail) ((void)0)
#define GTASA_TRACEF(stage, ...) ((void)0)
#endif
