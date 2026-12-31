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

int main(int argc, char **argv)
{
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
            }
        }

        if (sawPlayerInit && sentChat && network.chatSentCount() > 0) {
            std::printf("sampjoin: RESULT: OK (PlayerInit received, chat sent)\n");
            network.disconnect();
            return 0;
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
