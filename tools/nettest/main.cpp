// Headless SA-MP 0.3.DL handshake probe for 64-bit Linux.
// Usage: nettest <ip>:<port> [nickname]
// Logs each application-level RakNet packet / RPC with its ID and size.
// Exits 0 when RPC 139 PlayerInit arrives (connected state).

#include "RakClient.h"
#include "SocketLayer.h"
#include "BitStream.h"
#include "PacketEnumerations.h"
#include "NetworkTypes.h"

#include "samp/proto/samp_auth.hpp"
#include "samp/proto/sha1.hpp"
#include "samp/proto/samp_key.hpp"

#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

namespace {

constexpr int kProtocolVersion = 0xfde;
constexpr int kRpcJoin = 25;
constexpr int kRpcConnectionRejected = 130;
constexpr int kRpcPlayerJoin = 137;
constexpr int kRpcPlayerInit = 139;
constexpr int kRpcClientMessage = 93;
constexpr int kRpcShowDialog = 61;

struct State {
    const char *nickname = "nettest";
    int port = 0;
    bool sent_join = false;
    bool connected = false;
    bool rejected = false;
    bool disconnected = false;
};

State g_state;
std::chrono::steady_clock::time_point g_start;

long elapsed_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now() - g_start).count();
}

void log_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_line(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::printf("[%6ld ms] ", elapsed_ms());
    std::vprintf(fmt, args);
    std::printf("\n");
    std::fflush(stdout);
    va_end(args);
}

std::string auth_response(const std::string &challenge) {
    samp::proto::Sha1 sha;
    sha.reset();
    sha.update(reinterpret_cast<const std::uint8_t *>(challenge.data()), challenge.size());
    sha.finalize();
    const std::uint8_t *digest = sha.digest();
    std::uint8_t out[20];
    for (int word = 0; word < 5; ++word) {
        for (int byte = 0; byte < 4; ++byte) {
            out[word * 4 + byte] = digest[word * 4 + (3 - byte)] ^
                                   samp::proto::auth::kAnswerMask[word * 4 + byte];
        }
    }
    static const char hex[] = "0123456789ABCDEF";
    char text[41];
    for (int i = 0; i < 20; ++i) {
        text[i * 2] = hex[out[i] >> 4];
        text[i * 2 + 1] = hex[out[i] & 0x0f];
    }
    text[40] = 0;
    return std::string(text);
}

void on_connection_rejected(RPCParameters *params) {
    const unsigned char *data = params->input;
    unsigned int bits = params->numberOfBitsOfData;
    int bytes = static_cast<int>((bits + 7) / 8);
    log_line("RX RPC %d ConnectionRejected bytes=%d bits=%u", kRpcConnectionRejected, bytes, bits);
    if (bytes >= 1) {
        log_line("   rejection reason=%u", static_cast<unsigned>(data[0]));
    }
    g_state.rejected = true;
}

void on_player_join(RPCParameters *params) {
    const unsigned char *data = params->input;
    unsigned int bits = params->numberOfBitsOfData;
    int bytes = static_cast<int>((bits + 7) / 8);
    log_line("RX RPC %d PlayerJoin bytes=%d bits=%u", kRpcPlayerJoin, bytes, bits);
    if (bytes >= 8) {
        WORD player = static_cast<WORD>(data[0] | (data[1] << 8));
        unsigned int color = static_cast<unsigned int>(data[2]) |
                             (static_cast<unsigned int>(data[3]) << 8) |
                             (static_cast<unsigned int>(data[4]) << 16) |
                             (static_cast<unsigned int>(data[5]) << 24);
        BYTE npc = data[6];
        BYTE length = data[7];
        std::string name;
        if (8 + length <= bytes) name.assign(reinterpret_cast<const char *>(data + 8), length);
        log_line("   player=%u color=0x%08X npc=%u name='%s'", static_cast<unsigned>(player), color,
                 static_cast<unsigned>(npc), name.c_str());
    }
}

void on_player_init(RPCParameters *params) {
    const unsigned char *data = params->input;
    unsigned int bits = params->numberOfBitsOfData;
    int bytes = static_cast<int>((bits + 7) / 8);
    log_line("RX RPC %d PlayerInit bytes=%d bits=%u", kRpcPlayerInit, bytes, bits);
    // The local player id sits after 15 leading fields (see ScrInitGame).
    // Report the first fields only; the exact id is not needed to log initiation.
    (void)data;
    log_line("   server initialization received; handshake reached connected state");
    g_state.connected = true;
}

void on_client_message(RPCParameters *params) {
    const unsigned char *data = params->input;
    unsigned int bits = params->numberOfBitsOfData;
    int bytes = static_cast<int>((bits + 7) / 8);
    log_line("RX RPC %d ClientMessage bytes=%d bits=%u", kRpcClientMessage, bytes, bits);
    if (bytes >= 8) {
        unsigned int color = static_cast<unsigned int>(data[0]) |
                             (static_cast<unsigned int>(data[1]) << 8) |
                             (static_cast<unsigned int>(data[2]) << 16) |
                             (static_cast<unsigned int>(data[3]) << 24);
        unsigned int length = static_cast<unsigned int>(data[4]) |
                              (static_cast<unsigned int>(data[5]) << 8) |
                              (static_cast<unsigned int>(data[6]) << 16) |
                              (static_cast<unsigned int>(data[7]) << 24);
        if (length > static_cast<unsigned int>(bytes - 8)) length = static_cast<unsigned int>(bytes - 8);
        std::string text(reinterpret_cast<const char *>(data + 8), length);
        log_line("   color=0x%08X message='%s'", color, text.c_str());
    }
}

void on_show_dialog(RPCParameters *params) {
    unsigned int bits = params->numberOfBitsOfData;
    int bytes = static_cast<int>((bits + 7) / 8);
    log_line("RX RPC %d ShowDialog bytes=%d bits=%u", kRpcShowDialog, bytes, bits);
}

void send_auth_key(RakClient &client, const unsigned char *packet, unsigned int bytes) {
    if (bytes < 3 || packet[0] != ID_AUTH_KEY) return;
    unsigned int length = packet[1];
    if (2 + length > bytes) length = bytes - 2;
    std::string challenge(reinterpret_cast<const char *>(packet + 2), length);
    while (!challenge.empty() && challenge.back() == '\0') challenge.pop_back();
    log_line("RX packet 12 ID_AUTH_KEY bytes=%u challenge='%s'", bytes, challenge.c_str());
    std::string response = auth_response(challenge);
    RakNet::BitStream out;
    out.Write(static_cast<unsigned char>(ID_AUTH_KEY));
    out.Write(static_cast<unsigned char>(response.size()));
    out.Write(response.data(), static_cast<int>(response.size()));
    int out_bytes = static_cast<int>(out.GetNumberOfBytesUsed());
    bool ok = client.Send(&out, SYSTEM_PRIORITY, RELIABLE, 0);
    log_line("TX packet 12 ID_AUTH_KEY response bytes=%d result=%s answer=%s", out_bytes, ok ? "ok" : "fail",
             response.c_str());
}

void send_join(RakClient &client, const unsigned char *packet, unsigned int bytes) {
    if (bytes < 1 + 4 + 2 + 2 + 4) return;
    RakNet::BitStream in(const_cast<unsigned char *>(packet), static_cast<int>(bytes), false);
    unsigned char packet_id = 0;
    unsigned int address = 0;
    unsigned short port = 0, player = 0;
    unsigned int challenge = 0;
    in.Read(packet_id);
    in.Read(address);
    in.Read(port);
    in.Read(player);
    in.Read(challenge);
    challenge ^= 0xfde;
    log_line("RX packet 34 CONNECTION_REQUEST_ACCEPTED bytes=%u address=0x%08X port=%u player=%u challenge=0x%08X",
             bytes, address, static_cast<unsigned>(port), static_cast<unsigned>(player), challenge);

    std::string name = g_state.nickname;
    std::string serial = samp::proto::key::generate("samp_clone", 1001);
    std::string version = "0.3.DL-R1";

    RakNet::BitStream out;
    out.Write(static_cast<unsigned int>(kProtocolVersion));
    out.Write(static_cast<unsigned char>(1));
    out.Write(static_cast<unsigned char>(name.size()));
    out.Write(name.data(), static_cast<int>(name.size()));
    out.Write(challenge);
    out.Write(static_cast<unsigned char>(serial.size()));
    out.Write(serial.data(), static_cast<int>(serial.size()));
    out.Write(static_cast<unsigned char>(version.size()));
    out.Write(version.data(), static_cast<int>(version.size()));
    out.Write(challenge);

    int rpc = kRpcJoin;
    int out_bytes = static_cast<int>(out.GetNumberOfBytesUsed());
    bool ok = client.RPC(&rpc, &out, HIGH_PRIORITY, RELIABLE, 0, false);
    log_line("TX RPC %d PlayerConnect bytes=%d result=%s name='%s' serial='%s' version='%s' challenge=0x%08X",
             kRpcJoin, out_bytes, ok ? "ok" : "fail", name.c_str(), serial.c_str(), version.c_str(), challenge);
    g_state.sent_join = true;
}

}  // namespace

int main(int argc, char **argv) {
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
    g_state.port = port;
    if (argc >= 3) g_state.nickname = argv[2];

    g_start = std::chrono::steady_clock::now();
    log_line("nettest start endpoint=%s:%d nickname='%s'", host.c_str(), port, g_state.nickname);

    SocketLayer::Instance()->SetDatagramPort(static_cast<unsigned short>(port));

    RakClient client;
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcConnectionRejected), on_connection_rejected);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcPlayerJoin), on_player_join);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcPlayerInit), on_player_init);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcClientMessage), on_client_message);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcShowDialog), on_show_dialog);
    client.SetPassword("");

    bool initiated = client.Connect(host.c_str(), static_cast<unsigned short>(port), 0, 0, 2);
    log_line("TX packet 11 ID_CONNECTION_REQUEST bytes=1 result=%s", initiated ? "ok" : "fail");
    if (!initiated) {
        log_line("FAIL Connect() rejected the request");
        return 1;
    }

    const long timeout_ms = 30000;
    while (elapsed_ms() < timeout_ms) {
        Packet *packet = client.Receive();
        while (packet != 0) {
            unsigned int bytes = packet->length;
            unsigned char id = packet->data[0];
            if (id == ID_AUTH_KEY) {
                send_auth_key(client, packet->data, bytes);
            } else if (id == ID_CONNECTION_REQUEST_ACCEPTED) {
                if (!g_state.sent_join) send_join(client, packet->data, bytes);
                else log_line("RX packet %u ID_CONNECTION_REQUEST_ACCEPTED bytes=%u (duplicate)", id, bytes);
            } else if (id == ID_CONNECTION_ATTEMPT_FAILED || id == ID_NO_FREE_INCOMING_CONNECTIONS ||
                       id == ID_CONNECTION_BANNED || id == ID_INVALID_PASSWORD || id == ID_MODIFIED_PACKET ||
                       id == ID_DISCONNECTION_NOTIFICATION || id == ID_CONNECTION_LOST) {
                log_line("RX packet %u bytes=%u (%s)", id, bytes,
                         id == ID_CONNECTION_ATTEMPT_FAILED ? "CONNECTION_ATTEMPT_FAILED" :
                         id == ID_NO_FREE_INCOMING_CONNECTIONS ? "NO_FREE_INCOMING_CONNECTIONS" :
                         id == ID_CONNECTION_BANNED ? "CONNECTION_BANNED" :
                         id == ID_INVALID_PASSWORD ? "INVALID_PASSWORD" :
                         id == ID_MODIFIED_PACKET ? "MODIFIED_PACKET" :
                         id == ID_DISCONNECTION_NOTIFICATION ? "DISCONNECTION_NOTIFICATION" : "CONNECTION_LOST");
                g_state.disconnected = true;
            } else {
                log_line("RX packet %u bytes=%u bits=%u", id, bytes, packet->bitSize);
            }
            client.DeallocatePacket(packet);
            packet = client.Receive();
        }
        if (g_state.connected) break;
        if (g_state.rejected || g_state.disconnected) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    if (g_state.connected) {
        log_line("RESULT: CONNECTED");
        client.Disconnect(0, 0);
        return 0;
    }

    if (g_state.rejected) log_line("RESULT: REJECTED by server");
    else if (g_state.disconnected) log_line("RESULT: DISCONNECTED");
    else if (!g_state.sent_join) log_line("RESULT: FAILED before connection accepted (no packet 34)");
    else log_line("RESULT: FAILED waiting for RPC 139 PlayerInit (RPC 25 sent, no connected state)");
    client.Disconnect(0, 0);
    return 1;
}
