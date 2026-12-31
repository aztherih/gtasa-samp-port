package com.alyn.sampport;

/** Java bridge to the native SampNetwork client. Used by the launcher and the game. */
final class SampClient {
    static {
        // GateActivity uses this class before GameActivity starts SDL, so the
        // native libraries must be loaded here too (same order as SDLActivity).
        System.loadLibrary("SDL2");
        System.loadLibrary("main");
    }

    static final int PHASE_IDLE = 0;
    static final int PHASE_CONNECTING = 1;
    static final int PHASE_CONNECTED = 2;
    static final int PHASE_PLAYER_INIT = 3;
    static final int PHASE_FAILED = 4;
    static final int PHASE_CLOSED = 5;

    static native void connect(String host, int port, String nickname);

    static native void disconnect();

    static native void sendChat(String text);

    static native String status();

    static native String takeChat();

    /** Current connection phase (PHASE_* constant). */
    static native int phase();

    /** True once the local player ped exists from the server spawn info. */
    static native boolean spawned();

    /** Last failure text, empty when there was no failure. */
    static native String failure();

    private SampClient() {
    }
}
