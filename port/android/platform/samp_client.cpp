// Android app-layer glue for SampNetwork.
//
// - JNI methods on SampClient control the connection and send chat.
// - PortSampTick runs once per frame on the game thread (called from
//   osw_linux.cpp's MessageLoop), drains the SampNetwork event queue, and
//   calls PortSampGameSpawnPlayer on the Spawn event (server spawn info).
// - GateActivity polls phase/failure while connecting, and starts the game
//   only after PlayerInit. GameActivity polls status/takeChat for the overlay.
//   The network thread never touches game or UI state.

#include "SampNetwork.h"
#include "samp_spawn_info.h"

#include "samp/proto/samp_key.hpp"

#include <android/log.h>
#include <jni.h>

#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>

extern "C" int PortSampGameSpawnPlayer(const PortSampSpawnInfo *info);
extern "C" void PortSampGameSetWantedLevel(int level);
extern "C" void PortSampGameGiveWeapon(int weapon, int ammo);
extern "C" void PortSampGameResetWeapons(void);
extern "C" void PortSampGameSetArmedWeapon(int weapon);
extern "C" void PortSampGameApplyRemote(const PortSampRemotePlayer *players, int playerCount,
                                         const PortSampRemoteVehicle *vehicles, int vehicleCount);
extern "C" int PortSampGameReadLocalSync(PortSampLocalSync *out);
extern "C" void PortDebugTrace(const char *stage, const char *detail);
extern "C" void PortDebugTracef(const char *stage, const char *format, ...);

namespace {

const char *kTag = "SampNet";
const size_t kMaxChatLines = 6;

std::mutex g_mutex;
std::string g_status = "Not connected";
std::deque<std::string> g_chatLines;
bool g_spawnPending = false;
bool g_spawned = false;
PortSampSpawnInfo g_spawnInfo = {};
bool g_spawnFailureLogged = false;

// Weapon RPCs can arrive before the local ped exists. Keep them here until the
// player is spawned, then apply them in order.
struct PendingWeapon {
    int kind;  // 1 = give, 2 = reset, 3 = set armed
    int weapon;
    int ammo;
};
std::deque<PendingWeapon> g_pendingWeapons;

SampNetwork::RemotePlayer g_netPlayers[PORT_SAMP_MAX_REMOTE_PLAYERS];
SampNetwork::RemoteVehicle g_netVehicles[PORT_SAMP_MAX_REMOTE_VEHICLES];
PortSampRemotePlayer g_remotePlayers[PORT_SAMP_MAX_REMOTE_PLAYERS];
PortSampRemoteVehicle g_remoteVehicles[PORT_SAMP_MAX_REMOTE_VEHICLES];

SampNetwork &net()
{
    static SampNetwork instance;
    return instance;
}

std::string jstring_to_string(JNIEnv *env, jstring value)
{
    if (!value)
        return std::string();
    const char *chars = env->GetStringUTFChars(value, nullptr);
    if (!chars)
        return std::string();
    std::string text(chars);
    env->ReleaseStringUTFChars(value, chars);
    return text;
}

void set_status_locked(const std::string &text)
{
    g_status = text;
}

void append_chat_locked(const std::string &text)
{
    if (text.empty())
        return;
    g_chatLines.push_back(text);
    while (g_chatLines.size() > kMaxChatLines)
        g_chatLines.pop_front();
}

}  // namespace

extern "C" void PortSampTick(void)
{
    SampNetwork &network = net();
    SampNetwork::Event event;

    while (network.drainEvent(event)) {
        bool spawn = false;
        int wantedLevel = -1;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            switch (event.type) {
            case SampNetwork::Event::Connected:
                set_status_locked("Connected");
                PortDebugTrace("samp", "network event: connected");
                __android_log_print(ANDROID_LOG_INFO, kTag, "status: connected");
                break;
            case SampNetwork::Event::PlayerInit:
                set_status_locked("Connected (waiting for class selection)");
                PortDebugTrace("samp", "network event: PlayerInit");
                __android_log_print(ANDROID_LOG_INFO, kTag,
                                    "status: PlayerInit received, requesting class");
                break;
            case SampNetwork::Event::Spawn: {
                g_spawnInfo.team = event.spawn.team;
                g_spawnInfo.model = event.spawn.model;
                g_spawnInfo.x = event.spawn.x;
                g_spawnInfo.y = event.spawn.y;
                g_spawnInfo.z = event.spawn.z;
                g_spawnInfo.rotation = event.spawn.rotation;
                for (int i = 0; i < 3; ++i) {
                    g_spawnInfo.weapons[i] = event.spawn.weapons[i];
                    g_spawnInfo.ammo[i] = event.spawn.ammo[i];
                }
                set_status_locked("Spawn info received");
                g_spawnPending = true;
                g_spawnFailureLogged = false;
                spawn = true;
                PortDebugTracef("samp", "network event: Spawn info model=%d pos=%.1f %.1f %.1f",
                                event.spawn.model, event.spawn.x, event.spawn.y, event.spawn.z);
                __android_log_print(ANDROID_LOG_INFO, kTag,
                                    "status: spawn info received, waiting to spawn local player");
                break;
            }
            case SampNetwork::Event::ServerChat:
                append_chat_locked(event.text);
                break;
            case SampNetwork::Event::SetPlayerWantedLevel:
                PortDebugTracef("samp", "network event: SetPlayerWantedLevel %d", event.value);
                wantedLevel = event.value;
                break;
            case SampNetwork::Event::GiveWeapon: {
                PendingWeapon action = {1, event.value, event.value2};
                g_pendingWeapons.push_back(action);
                PortDebugTracef("samp", "network event: GiveWeapon %d ammo %d", event.value,
                                event.value2);
                break;
            }
            case SampNetwork::Event::ResetWeapons: {
                PendingWeapon action = {2, 0, 0};
                g_pendingWeapons.push_back(action);
                PortDebugTrace("samp", "network event: ResetWeapons");
                break;
            }
            case SampNetwork::Event::SetArmedWeapon: {
                PendingWeapon action = {3, event.value, 0};
                g_pendingWeapons.push_back(action);
                PortDebugTracef("samp", "network event: SetArmedWeapon %d", event.value);
                break;
            }
            case SampNetwork::Event::ConnectionFailed:
                set_status_locked("Connection failed: " +
                                  (event.text.empty() ? std::string("rejected") : event.text));
                PortDebugTrace("samp", "network event: connection failed");
                g_spawnPending = false;
                g_spawned = false;
                break;
            case SampNetwork::Event::Disconnected:
                set_status_locked("Disconnected");
                PortDebugTrace("samp", "network event: disconnected");
                g_spawnPending = false;
                g_spawned = false;
                break;
            }
        }
        if (wantedLevel >= 0)
            PortSampGameSetWantedLevel(wantedLevel);
        if (spawn)
            __android_log_print(ANDROID_LOG_INFO, kTag, "spawn requested on game thread");
    }

    bool pending = false;
    PortSampSpawnInfo info = {};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        pending = g_spawnPending;
        if (pending)
            info = g_spawnInfo;
    }
    if (pending) {
        // Runs on the game thread, so touching the game state here is safe.
        if (PortSampGameSpawnPlayer(&info)) {
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                g_spawnPending = false;
                g_spawned = true;
                set_status_locked("Spawned");
            }
            PortDebugTrace("samp", "PortSampGameSpawnPlayer succeeded");
            network.notifySpawned();
            __android_log_print(ANDROID_LOG_INFO, kTag, "status: local player spawned");
        } else {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!g_spawnFailureLogged) {
                g_spawnFailureLogged = true;
                PortDebugTrace("samp", "PortSampGameSpawnPlayer returned 0 (waiting)");
                __android_log_print(ANDROID_LOG_INFO, kTag,
                                    "waiting for the game world before spawning");
            }
        }
    }

    // Apply queued weapon RPCs once the local player ped exists.
    bool spawnedNow = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        spawnedNow = g_spawned;
    }
    if (spawnedNow) {
        std::deque<PendingWeapon> actions;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            actions.swap(g_pendingWeapons);
        }
        for (const PendingWeapon &action : actions) {
            if (action.kind == 1)
                PortSampGameGiveWeapon(action.weapon, action.ammo);
            else if (action.kind == 2)
                PortSampGameResetWeapons();
            else if (action.kind == 3)
                PortSampGameSetArmedWeapon(action.weapon);
        }
    }

    // Send the local player's on-foot sync state to the network thread.
    if (spawnedNow) {
        PortSampLocalSync localSync;
        if (PortSampGameReadLocalSync(&localSync)) {
            SampNetwork::LocalSync sync;
            sync.x = localSync.x;
            sync.y = localSync.y;
            sync.z = localSync.z;
            sync.qw = localSync.qw;
            sync.qx = localSync.qx;
            sync.qy = localSync.qy;
            sync.qz = localSync.qz;
            sync.vx = localSync.vx;
            sync.vy = localSync.vy;
            sync.vz = localSync.vz;
            sync.health = localSync.health;
            sync.armour = localSync.armour;
            sync.weapon = localSync.weapon;
            sync.specialAction = localSync.specialAction;
            sync.keys = localSync.keys;
            sync.anim = localSync.anim;
            network.setLocalSync(sync);
        }
    }

    // Push the remote player and vehicle snapshot to the game bridge. After a
    // disconnect the snapshot is empty, so the bridge removes the old entities.
    {
        int playerCount = network.copyRemotePlayers(g_netPlayers, PORT_SAMP_MAX_REMOTE_PLAYERS);
        int vehicleCount =
            network.copyRemoteVehicles(g_netVehicles, PORT_SAMP_MAX_REMOTE_VEHICLES);
        for (int i = 0; i < playerCount; ++i) {
            const SampNetwork::RemotePlayer &src = g_netPlayers[i];
            PortSampRemotePlayer &dst = g_remotePlayers[i];
            dst.id = src.id;
            dst.npc = src.npc;
            dst.model = src.model;
            dst.color = src.color;
            dst.active = src.active;
            dst.vehicle = src.vehicle;
            dst.seat = src.seat;
            dst.keys = src.keys;
            dst.anim = src.anim;
            dst.vx = src.vx;
            dst.vy = src.vy;
            dst.vz = src.vz;
            dst.x = src.x;
            dst.y = src.y;
            dst.z = src.z;
            dst.qw = src.qw;
            dst.qx = src.qx;
            dst.qy = src.qy;
            dst.qz = src.qz;
        }
        for (int i = 0; i < vehicleCount; ++i) {
            const SampNetwork::RemoteVehicle &src = g_netVehicles[i];
            PortSampRemoteVehicle &dst = g_remoteVehicles[i];
            dst.id = src.id;
            dst.model = src.model;
            dst.active = src.active;
            dst.x = src.x;
            dst.y = src.y;
            dst.z = src.z;
            dst.qw = src.qw;
            dst.qx = src.qx;
            dst.qy = src.qy;
            dst.qz = src.qz;
        }
        PortSampGameApplyRemote(g_remotePlayers, playerCount, g_remoteVehicles, vehicleCount);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_alyn_sampport_SampClient_connect(JNIEnv *env, jclass clazz, jstring host, jint port,
                                          jstring nickname)
{
    (void)clazz;
    // Raw strings from the text fields, before any cleanup.
    std::string rawHost = jstring_to_string(env, host);
    std::string nickText = jstring_to_string(env, nickname);
    __android_log_print(ANDROID_LOG_INFO, kTag,
                        "JNI connect raw host='%s' port=%d nickname='%s'", rawHost.c_str(),
                        static_cast<int>(port), nickText.c_str());

    std::string hostText = rawHost;
    int portValue = static_cast<int>(port);
    // Accept "ip:port" typed in the host field and default the port to 7777.
    size_t colon = hostText.rfind(':');
    if (colon != std::string::npos && hostText.find(':') == colon) {
        std::string hostPart = hostText.substr(0, colon);
        std::string portPart = hostText.substr(colon + 1);
        int parsed = std::atoi(portPart.c_str());
        if (!hostPart.empty() && parsed > 0 && parsed <= 65535) {
            hostText = hostPart;
            portValue = parsed;
        }
    }
    if (portValue == 0)
        portValue = 7777;
    if (portValue < 0 || portValue > 65535 || nickText.empty()) {
        std::lock_guard<std::mutex> lock(g_mutex);
        set_status_locked("Connection failed: enter host, port and nickname");
        return;
    }
    __android_log_print(ANDROID_LOG_INFO, kTag, "JNI connect clean host='%s' port=%d nickname='%s'",
                        hostText.c_str(), portValue, nickText.c_str());

    SampNetwork &network = net();
    network.disconnect();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_status = "Connecting to " + hostText + ":" + std::to_string(portValue) + "...";
        g_chatLines.clear();
        g_spawnPending = false;
        g_spawned = false;
        g_spawnInfo = PortSampSpawnInfo();
        g_spawnFailureLogged = false;
        g_pendingWeapons.clear();
    }
    std::string serial = samp::proto::key::generate("samp_clone", 1001);
    if (!network.connect(hostText, static_cast<std::uint16_t>(portValue), nickText, serial,
                         "0.3.DL-R1")) {
        std::string failure = network.failureText();
        std::lock_guard<std::mutex> lock(g_mutex);
        set_status_locked("Connection failed: " +
                          (failure.empty() ? std::string("could not start network thread") : failure));
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_alyn_sampport_SampClient_disconnect(JNIEnv *env, jclass clazz)
{
    (void)env;
    (void)clazz;
    SampNetwork &network = net();
    bool wasRunning = network.isRunning();
    network.disconnect();
    if (wasRunning) {
        std::lock_guard<std::mutex> lock(g_mutex);
        set_status_locked("Disconnected");
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_alyn_sampport_SampClient_sendChat(JNIEnv *env, jclass clazz, jstring text)
{
    (void)clazz;
    std::string message = jstring_to_string(env, text);
    if (message.empty())
        return;
    if (!net().sendChat(message)) {
        __android_log_print(ANDROID_LOG_WARN, kTag, "chat not queued: network not running");
    }
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_alyn_sampport_SampClient_status(JNIEnv *env, jclass clazz)
{
    (void)clazz;
    std::lock_guard<std::mutex> lock(g_mutex);
    return env->NewStringUTF(g_status.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_alyn_sampport_SampClient_takeChat(JNIEnv *env, jclass clazz)
{
    (void)clazz;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_chatLines.empty())
        return nullptr;
    std::string line = g_chatLines.front();
    g_chatLines.pop_front();
    return env->NewStringUTF(line.c_str());
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_alyn_sampport_SampClient_spawned(JNIEnv *env, jclass clazz)
{
    (void)env;
    (void)clazz;
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_spawned ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL
Java_com_alyn_sampport_SampClient_phase(JNIEnv *env, jclass clazz)
{
    (void)env;
    (void)clazz;
    return static_cast<jint>(net().phase());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_alyn_sampport_SampClient_failure(JNIEnv *env, jclass clazz)
{
    (void)clazz;
    std::string text = net().failureText();
    return env->NewStringUTF(text.c_str());
}
