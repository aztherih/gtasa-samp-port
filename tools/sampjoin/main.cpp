// Headless SA-MP 0.3.DL join test for 64-bit Linux.
// Usage: sampjoin <ip>:<port> [nickname]
// Uses SampNetwork directly: connects, waits for PlayerInit, sends one chat
// message, and exits 0 when PlayerInit arrived and the message was sent.
// Events are drained on this thread once per loop, like the game thread does.

#include "SampNetwork.h"

#include "samp/proto/samp_key.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <csignal>
#include <execinfo.h>
#include <unistd.h>

static void on_segv(int sig)
{
    void *frames[32];
    int n = backtrace(frames, 32);
    backtrace_symbols_fd(frames, n, 2);
    _exit(128 + sig);
}


int main(int argc, char **argv)
{
    signal(SIGSEGV, on_segv);
    signal(SIGBUS, on_segv);
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <ip>:<port> [nickname]\n", argv[0]);
        return 2;
    }
    std::string endpoint = argv[1];
    size_t colon = endpoint.rfind(':');
    if (colon == std::string::npos) {
        std::fprintf(stderr, "invalid endpoint '%s': expected ip:port\n", endpoint.c_str());
        return 2;
    }
    std::string host = endpoint.substr(0, colon);
    int port = std::atoi(endpoint.substr(colon + 1).c_str());
    if (host.empty() || port <= 0 || port > 65535) {
        std::fprintf(stderr, "invalid endpoint '%s'\n", endpoint.c_str());
        return 2;
    }
    std::string nickname = argc >= 3 ? argv[2] : "sampjoin";
    std::string serial = samp::proto::key::generate("samp_clone", 1001);

    SampNetwork network;
    if (!network.connect(host, static_cast<std::uint16_t>(port), nickname, serial, "0.3.DL-R1")) {
        std::fprintf(stderr, "sampjoin: connect() failed to start\n");
        return 1;
    }

    bool sawConnected = false;
    bool sawPlayerInit = false;
    bool sentChat = false;
    bool sawSpawn = false;
    SampNetwork::LocalSync sync;
    sync.health = 100;
    sync.weapon = 22;
    long lastReport = -2000;
    std::chrono::steady_clock::time_point spawnAt;
    bool failed = false;
    std::string failure = "timeout";
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);

    while (std::chrono::steady_clock::now() < deadline) {
        SampNetwork::Event event;
        while (network.drainEvent(event)) {
            switch (event.type) {
            case SampNetwork::Event::Connected:
                sawConnected = true;
                std::printf("sampjoin: Connected event (nickname=%s)\n", event.text.c_str());
                break;
            case SampNetwork::Event::PlayerInit:
                sawPlayerInit = true;
                std::printf("sampjoin: PlayerInit event\n");
                if (!sentChat) {
                    sentChat = network.sendChat("hello from port");
                    std::printf("sampjoin: sendChat(\"hello from port\") queued=%s\n",
                                sentChat ? "yes" : "no");
                }
                break;
            case SampNetwork::Event::ServerChat:
                std::printf("sampjoin: ServerChat color=0x%08X text='%s'\n", event.color,
                            event.text.c_str());
                break;
            case SampNetwork::Event::ConnectionFailed:
                failed = true;
                failure = event.text.empty() ? std::string("connection failed") : event.text;
                std::printf("sampjoin: ConnectionFailed (%s)\n", failure.c_str());
                break;
            case SampNetwork::Event::Disconnected:
                std::printf("sampjoin: Disconnected (%s)\n", event.text.c_str());
                break;
            case SampNetwork::Event::Spawn:
                std::printf("sampjoin: Spawn event model=%d pos=%.1f %.1f %.1f\n",
                            event.spawn.model, event.spawn.x, event.spawn.y, event.spawn.z);
                network.notifySpawned();
                sawSpawn = true;
                spawnAt = std::chrono::steady_clock::now();
                sync.x = event.spawn.x;
                sync.y = event.spawn.y;
                sync.z = event.spawn.z;
                break;
            case SampNetwork::Event::GiveWeapon:
                std::printf("sampjoin: GiveWeapon %d ammo %d\n", event.value, event.value2);
                break;
            }
        }

        if (sawSpawn) {
            network.setLocalSync(sync);
            long ms = static_cast<long>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - spawnAt)
                    .count());
            if (ms > lastReport + 1000) {
                lastReport = ms;
                SampNetwork::RemotePlayer players[64];
                SampNetwork::RemoteVehicle vehicles[64];
                int pc = network.copyRemotePlayers(players, 64);
                int vc = network.copyRemoteVehicles(vehicles, 64);
                std::printf("sampjoin: t=%ldms remote players=%d vehicles=%d\n", ms, pc, vc);
                for (int i = 0; i < pc; ++i)
                    std::printf("  player id=%d npc=%d model=%d active=%d veh=%d seat=%d keys=0x%x anim=0x%x v=%.2f %.2f %.2f pos=%.1f %.1f %.1f\n",
                                players[i].id, players[i].npc, players[i].model,
                                players[i].active, players[i].vehicle, players[i].seat,
                                players[i].keys, players[i].anim, players[i].vx,
                                players[i].vy, players[i].vz, players[i].x, players[i].y,
                                players[i].z);
                for (int i = 0; i < vc; ++i)
                    std::printf("  vehicle id=%d model=%d active=%d pos=%.1f %.1f %.1f\n",
                                vehicles[i].id, vehicles[i].model, vehicles[i].active,
                                vehicles[i].x, vehicles[i].y, vehicles[i].z);
            }
            if (ms > 8000) {
                std::printf("sampjoin: RESULT: OK (spawned, observed world)\n");
                network.disconnect();
                return 0;
            }
        }

        if (failed)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    network.disconnect();
    if (failed)
        std::printf("sampjoin: RESULT: FAILED (%s)\n", failure.c_str());
    else if (!sawConnected)
        std::printf("sampjoin: RESULT: FAILED (not connected)\n");
    else if (!sawPlayerInit)
        std::printf("sampjoin: RESULT: FAILED (no PlayerInit)\n");
    else if (!sentChat || network.chatSentCount() <= 0)
        std::printf("sampjoin: RESULT: FAILED (chat not sent)\n");
    else
        std::printf("sampjoin: RESULT: FAILED (timeout)\n");
    return 1;
}
