// SA-MP 0.3.DL network client for the app layer (Android and headless Linux).
//
// SampNetwork owns one RakClient on its own thread. It never touches game or
// UI state: every received event goes into the thread-safe queue below, and the
// game/render thread drains that queue once per frame.
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class SampNetwork {
public:
    // Connection phase, updated by the network thread and safe to poll from any
    // thread (the launcher polls it before the game starts).
    enum Phase {
        Idle = 0,
        Connecting = 1,
        Connected = 2,
        PlayerInit = 3,
        Failed = 4,
        Closed = 5,
    };

    // Spawn record from RPC 128 (RequestClass reply), packed as 50 wire bytes.
    struct SpawnInfo {
        int team = 0;
        int model = 0;
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float rotation = 0.0f;
        int weapons[3] = {-1, -1, -1};
        int ammo[3] = {0, 0, 0};
    };

    // One other player or NPC in the world, filled from the server RPCs and
    // sync packets. Read with copyRemotePlayers on the game thread.
    struct RemotePlayer {
        int id = -1;
        int npc = 0;
        int model = 0;
        int color = 0;
        int active = 0;  // 1 while the server keeps the ped in the world
        int vehicle = -1;
        int seat = 0;
        unsigned int keys = 0;
        unsigned int anim = 0;
        float vx = 0.0f;
        float vy = 0.0f;
        float vz = 0.0f;
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float qw = 1.0f;
        float qx = 0.0f;
        float qy = 0.0f;
        float qz = 0.0f;
    };

    // One server vehicle, filled from RPC 164 and the sync packets.
    struct RemoteVehicle {
        int id = -1;
        int model = 0;
        int active = 0;
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float qw = 1.0f;
        float qx = 0.0f;
        float qy = 0.0f;
        float qz = 0.0f;
    };

    struct Event {
        enum Type {
            Connected,
            Disconnected,
            ServerChat,
            PlayerInit,
            ConnectionFailed,
            Spawn,
            SetPlayerWantedLevel,
            GiveWeapon,
            ResetWeapons,
            SetArmedWeapon,
        };

        Type type = Disconnected;
        std::uint32_t color = 0;
        std::string text;
        int reason = 0;
        int value = 0;
        int value2 = 0;
        SpawnInfo spawn;
    };

    // Local player state for packet 207 (OnfootSync). Filled by the game thread
    // and sent by the network thread after the server accepted the spawn.
    struct LocalSync {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float qw = 1.0f, qx = 0.0f, qy = 0.0f, qz = 0.0f;
        float vx = 0.0f, vy = 0.0f, vz = 0.0f;
        int health = 100;
        int armour = 0;
        int weapon = 0;
        int specialAction = 0;
        int keys = 0;
        unsigned int anim = 0;
    };

    SampNetwork();
    ~SampNetwork();

    SampNetwork(const SampNetwork &) = delete;
    SampNetwork &operator=(const SampNetwork &) = delete;

    // Starts the network thread and connects to the IPv4 host. The nickname,
    // client serial and client version are used in the join RPC (25).
    bool connect(const std::string &host, std::uint16_t port, const std::string &nickname,
                 const std::string &serial, const std::string &version = "0.3.DL-R1");

    // Stops the network thread and closes the connection. Safe to call when not
    // connected.
    void disconnect();

    // Queues a chat message (RPC 101, PlayerRequestChatMessage). The network
    // thread sends it on its next loop.
    bool sendChat(const std::string &text);

    // Called by the game thread after the local player was spawned. The
    // network thread sends RPC 52 (PlayerSpawn) on its next loop.
    void notifySpawned();

    // Drains one event. Call in a loop on the game/render thread once per frame.
    bool drainEvent(Event &out);

    // True once the server accepted the connection (packet 34) and the join
    // RPC was sent.
    bool isConnected() const { return connected_.load(std::memory_order_acquire); }

    // True once RPC 139 (PlayerInit) arrived.
    bool isPlayerInit() const { return playerInit_.load(std::memory_order_acquire); }

    // Number of chat messages sent (or queued and sent) so far.
    int chatSentCount() const { return chatSent_.load(std::memory_order_acquire); }

    bool isRunning() const { return running_.load(std::memory_order_acquire); }

    // Current connection phase (Phase enum).
    int phase() const { return phase_.load(std::memory_order_acquire); }

    // Copy the active remote players/vehicles into the caller arrays.
    // Returns the number of entries written (at most maxCount).
    int copyRemotePlayers(RemotePlayer *out, int maxCount) const;
    int copyRemoteVehicles(RemoteVehicle *out, int maxCount) const;

    // Latest local player state from the game thread (on-foot sync).
    void setLocalSync(const LocalSync &sync);

    // Last failure text, empty when there was no failure.
    std::string failureText() const;

private:
    void threadMain(std::string host, std::uint16_t port, std::string nickname,
                    std::string serial, std::string version);
    void pushEvent(Event event);
    void setFailure(const std::string &text);
    void log(const char *format, ...) const;

    // Remote entity state, guarded by remoteMutex_.
    void resetRemoteState();
    void handleServerJoin(const unsigned char *data, int bytes);
    void handleServerQuit(const unsigned char *data, int bytes);
    void handleWorldPlayerAdd(const unsigned char *data, int bytes);
    void handleWorldPlayerRemove(const unsigned char *data, int bytes);
    void handleWorldVehicleAdd(const unsigned char *data, int bytes);
    void handleWorldVehicleRemove(const unsigned char *data, int bytes);
    void handleSyncPacket(unsigned char id, const unsigned char *data, int bytes);

    mutable std::mutex remoteMutex_;
    std::vector<RemotePlayer> remotePlayers_;
    std::vector<RemoteVehicle> remoteVehicles_;

    mutable std::mutex syncMutex_;
    LocalSync localSync_;
    bool hasLocalSync_ = false;
    std::atomic<bool> syncEnabled_{false};

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::atomic<bool> playerInit_{false};
    std::atomic<int> chatSent_{0};
    std::atomic<bool> stop_{false};
    std::atomic<int> phase_{Idle};
    std::atomic<bool> spawnNotify_{false};

    // Network thread only (set by RPC handlers, read by the loop).
    bool wantRequestClass_ = false;
    bool pendingRequestSpawn_ = false;
    bool waitingForSpawnReply_ = false;
    bool hasSpawnInfo_ = false;
    SpawnInfo spawnInfo_;

    mutable std::mutex statusMutex_;
    std::string failure_;

    std::mutex queueMutex_;
    std::deque<Event> queue_;

    std::mutex sendMutex_;
    std::deque<std::string> outgoingChat_;
};
