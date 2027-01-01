// SA-MP 0.3.DL network client. See SampNetwork.h for the threading contract.
//
// The handshake matches the SA-MP 0.3.DL-R1 client:
//   packet 12  (ID_AUTH_KEY)      answer the server challenge (SHA-1 + mask)
//   packet 34  (CONNECTION_REQUEST_ACCEPTED) send RPC 25 PlayerConnect
//   RPC 139    (PlayerInit)       server accepted the player
//   RPC 93/101 (SendClientMessage / Chat) server chat lines

#include "SampNetwork.h"

#include "RakClient.h"
#include "SocketLayer.h"
#include "BitStream.h"
#include "PacketEnumerations.h"
#include "NetworkTypes.h"

#include "samp/proto/samp_auth.hpp"
#include "samp/proto/sha1.hpp"

#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <arpa/inet.h>

#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace {

constexpr int kProtocolVersion = 0xfde;
constexpr int kRpcJoin = 25;
constexpr int kRpcConnectionRejected = 130;
constexpr int kRpcPlayerInit = 139;
constexpr int kRpcClientMessage = 93;
constexpr int kRpcPlayerChat = 101;
constexpr int kRpcRequestClass = 128;
constexpr int kRpcRequestSpawn = 129;
constexpr int kRpcPlayerSpawn = 52;
constexpr int kRpcSetPlayerWantedLevel = 133;
constexpr int kRpcResetPlayerWeapons = 21;
constexpr int kRpcGivePlayerWeapon = 22;
constexpr int kRpcSetPlayerArmedWeapon = 67;
constexpr int kRpcWorldPlayerAdd = 32;
constexpr int kRpcServerJoin = 137;
constexpr int kRpcServerQuit = 138;
constexpr int kRpcWorldPlayerRemove = 163;
constexpr int kRpcWorldVehicleAdd = 164;
constexpr int kRpcWorldVehicleRemove = 165;
constexpr int kPollSleepMs = 5;
constexpr int kConnectTimeoutMs = 20000;

SampNetwork *g_active = nullptr;

std::string auth_response(const std::string &challenge)
{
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

std::string trim_text(const std::string &value)
{
    size_t begin = 0;
    size_t end = value.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(value[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1])))
        --end;
    return value.substr(begin, end - begin);
}

bool parse_port(const std::string &text, std::uint16_t &out)
{
    if (text.empty())
        return false;
    for (size_t i = 0; i < text.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(text[i])))
            return false;
    }
    long value = std::strtol(text.c_str(), nullptr, 10);
    if (value <= 0 || value > 65535)
        return false;
    out = static_cast<std::uint16_t>(value);
    return true;
}

std::string read_text(const unsigned char *data, int bytes, int offset, int length)
{
    if (offset < 0 || length <= 0 || offset + length > bytes)
        return std::string();
    return std::string(reinterpret_cast<const char *>(data + offset), static_cast<size_t>(length));
}

// Packet 207 (PlayerFootSync): the 68-byte LocalOnfootSyncData the SA-MP 0.3.DL
// client sends after the packet id. See SampSourceClone localplayer.cpp
// CLocalPlayer::SendOnfootData and open.mp Shared/NetCode/core.hpp.
void write_onfoot_sync(const SampNetwork::LocalSync &sync, unsigned char *out)
{
    std::memset(out, 0, 69);
    out[0] = 207;
    // leftRight (1) and upDown (3) stay zero; keys (5) are the held pad keys.
    unsigned short keys = static_cast<unsigned short>(sync.keys & 0xffff);
    std::memcpy(out + 5, &keys, 2);
    std::memcpy(out + 7, &sync.x, 4);
    std::memcpy(out + 11, &sync.y, 4);
    std::memcpy(out + 15, &sync.z, 4);
    std::memcpy(out + 19, &sync.qw, 4);
    std::memcpy(out + 23, &sync.qx, 4);
    std::memcpy(out + 27, &sync.qy, 4);
    std::memcpy(out + 31, &sync.qz, 4);
    int health = sync.health < 0 ? 0 : (sync.health > 100 ? 100 : sync.health);
    int armour = sync.armour < 0 ? 0 : (sync.armour > 100 ? 100 : sync.armour);
    out[35] = static_cast<unsigned char>(health);
    out[36] = static_cast<unsigned char>(armour);
    int weapon = sync.weapon;
    if (weapon < 0 || weapon > 46)
        weapon = 0;
    out[37] = static_cast<unsigned char>(weapon & 0x3f);
    out[38] = static_cast<unsigned char>(sync.specialAction & 0xff);
    float vx = sync.vx, vy = sync.vy, vz = sync.vz;
    if (vx * vx + vy * vy + vz * vz > 2500.0f) {
        vx = vy = vz = 0.0f;
    }
    std::memcpy(out + 39, &vx, 4);
    std::memcpy(out + 43, &vy, 4);
    std::memcpy(out + 47, &vz, 4);
    // surfing offset (51) and surfing vehicle (63) stay zero.
    unsigned int anim = sync.anim;
    if (anim & 0x80000000u)
        anim = 0;
    std::memcpy(out + 65, &anim, 4);
}

std::uint16_t read_u16(const unsigned char *data)
{
    return static_cast<std::uint16_t>(data[0] | (data[1] << 8));
}

std::uint32_t read_u32(const unsigned char *data)
{
    return static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

std::int32_t read_i32(const unsigned char *data)
{
    return static_cast<std::int32_t>(read_u32(data));
}

float read_f32(const unsigned char *data)
{
    std::uint32_t bits = read_u32(data);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// Remote sync rotation (SampSourceClone netgame.cpp NativeSyncBitStream::ReadQuaternion).
void read_quaternion(RakNet::BitStream &in, float &w, float &x, float &y, float &z)
{
    bool wNegative = false, xNegative = false, yNegative = false, zNegative = false;
    unsigned short cx = 0, cy = 0, cz = 0;
    in.Read(wNegative);
    in.Read(xNegative);
    in.Read(yNegative);
    in.Read(zNegative);
    in.Read(cx);
    in.Read(cy);
    in.Read(cz);
    x = static_cast<float>(cx) * (1.0f / 65535.0f);
    y = static_cast<float>(cy) * (1.0f / 65535.0f);
    z = static_cast<float>(cz) * (1.0f / 65535.0f);
    if (xNegative)
        x = -x;
    if (yNegative)
        y = -y;
    if (zNegative)
        z = -z;
    float difference = 1.0f - x * x - y * y - z * z;
    if (difference < 0.0f)
        difference = 0.0f;
    w = std::sqrt(difference);
    if (wNegative)
        w = -w;
}

bool read_vec3(RakNet::BitStream &in, float &x, float &y, float &z)
{
    char raw[12];
    if (!in.Read(raw, 12))
        return false;
    std::memcpy(&x, raw + 0, 4);
    std::memcpy(&y, raw + 4, 4);
    std::memcpy(&z, raw + 8, 4);
    return true;
}

// One unit float of a compressed velocity: u16 * (1 / 32767.5) - 1.
bool read_unit_float(RakNet::BitStream &in, float &value)
{
    unsigned short c = 0;
    if (!in.Read(c))
        return false;
    value = static_cast<float>(c) * (1.0f / 32767.5f) - 1.0f;
    return true;
}

// Remote velocity (SampSourceClone netgame.cpp NativeSyncBitStream::ReadVelocity):
// a magnitude float followed by three unit floats when the magnitude is not zero.
bool read_velocity(RakNet::BitStream &in, float &x, float &y, float &z)
{
    float magnitude = 0.0f;
    if (!in.Read(magnitude))
        return false;
    if (magnitude > 0.00001f && magnitude < 1.0e9f) {
        float cx = 0.0f, cy = 0.0f, cz = 0.0f;
        if (!read_unit_float(in, cx) || !read_unit_float(in, cy) || !read_unit_float(in, cz))
            return false;
        x = cx * magnitude;
        y = cy * magnitude;
        z = cz * magnitude;
    } else {
        x = 0.0f;
        y = 0.0f;
        z = 0.0f;
    }
    return true;
}

SampNetwork::RemotePlayer *find_remote_player(std::vector<SampNetwork::RemotePlayer> &players, int id)
{
    for (size_t i = 0; i < players.size(); ++i)
        if (players[i].id == id)
            return &players[i];
    return nullptr;
}

SampNetwork::RemoteVehicle *find_remote_vehicle(std::vector<SampNetwork::RemoteVehicle> &vehicles, int id)
{
    for (size_t i = 0; i < vehicles.size(); ++i)
        if (vehicles[i].id == id)
            return &vehicles[i];
    return nullptr;
}

}  // namespace

namespace {

// LocalSpawnInfo wire layout (packed, 50 bytes): team u8, model i32,
// customModel i32, unknown u8, position 3xf32, rotation f32, weapons 3xi32,
// ammo 3xi32.
SampNetwork::SpawnInfo parse_spawn_info(const unsigned char *data)
{
    SampNetwork::SpawnInfo info;
    auto read_i32 = [data](int offset) {
        return static_cast<int>(static_cast<std::uint32_t>(data[offset]) |
                                (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                                (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                                (static_cast<std::uint32_t>(data[offset + 3]) << 24));
    };
    auto read_f32 = [data](int offset) {
        std::uint32_t bits = static_cast<std::uint32_t>(data[offset]) |
                             (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                             (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                             (static_cast<std::uint32_t>(data[offset + 3]) << 24);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    };
    info.team = data[0];
    info.model = read_i32(1);
    info.x = read_f32(10);
    info.y = read_f32(14);
    info.z = read_f32(18);
    info.rotation = read_f32(22);
    info.weapons[0] = read_i32(26);
    info.weapons[1] = read_i32(30);
    info.weapons[2] = read_i32(34);
    info.ammo[0] = read_i32(38);
    info.ammo[1] = read_i32(42);
    info.ammo[2] = read_i32(46);
    return info;
}

}  // namespace

std::string SampNetwork::failureText() const
{
    std::lock_guard<std::mutex> lock(statusMutex_);
    return failure_;
}

void SampNetwork::setFailure(const std::string &text)
{
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        failure_ = text;
    }
    phase_.store(Failed, std::memory_order_release);
}

SampNetwork::SampNetwork() = default;

SampNetwork::~SampNetwork()
{
    disconnect();
}

void SampNetwork::log(const char *format, ...) const
{
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "SampNet", "%s", line);
#else
    std::printf("[SampNet] %s\n", line);
    std::fflush(stdout);
#endif
}

void SampNetwork::pushEvent(Event event)
{
    std::lock_guard<std::mutex> lock(queueMutex_);
    queue_.push_back(std::move(event));
}

bool SampNetwork::drainEvent(Event &out)
{
    std::lock_guard<std::mutex> lock(queueMutex_);
    if (queue_.empty())
        return false;
    out = std::move(queue_.front());
    queue_.pop_front();
    return true;
}

void SampNetwork::resetRemoteState()
{
    std::lock_guard<std::mutex> lock(remoteMutex_);
    remotePlayers_.clear();
    remoteVehicles_.clear();
}

int SampNetwork::copyRemotePlayers(RemotePlayer *out, int maxCount) const
{
    if (!out || maxCount <= 0)
        return 0;
    std::lock_guard<std::mutex> lock(remoteMutex_);
    int count = 0;
    for (size_t i = 0; i < remotePlayers_.size() && count < maxCount; ++i)
        out[count++] = remotePlayers_[i];
    return count;
}

void SampNetwork::setLocalSync(const LocalSync &sync)
{
    std::lock_guard<std::mutex> lock(syncMutex_);
    localSync_ = sync;
    hasLocalSync_ = true;
}

int SampNetwork::copyRemoteVehicles(RemoteVehicle *out, int maxCount) const
{
    if (!out || maxCount <= 0)
        return 0;
    std::lock_guard<std::mutex> lock(remoteMutex_);
    int count = 0;
    for (size_t i = 0; i < remoteVehicles_.size() && count < maxCount; ++i)
        out[count++] = remoteVehicles_[i];
    return count;
}

void SampNetwork::handleServerJoin(const unsigned char *data, int bytes)
{
    if (bytes < 8)
        return;
    int id = read_u16(data);
    int color = static_cast<int>(read_u32(data + 2));
    int npc = data[6] ? 1 : 0;
    int length = data[7];
    if (length > 24)
        length = 24;
    std::string name = read_text(data, bytes, 8, length);
    {
        std::lock_guard<std::mutex> lock(remoteMutex_);
        RemotePlayer *player = find_remote_player(remotePlayers_, id);
        if (!player) {
            RemotePlayer entry;
            entry.id = id;
            remotePlayers_.push_back(entry);
            player = &remotePlayers_.back();
        }
        player->color = color;
        player->npc = npc;
    }
    log("RX RPC %d ServerJoin id=%d npc=%d color=%08x name='%s'", kRpcServerJoin, id, npc,
        color, name.c_str());
}

void SampNetwork::handleServerQuit(const unsigned char *data, int bytes)
{
    if (bytes < 2)
        return;
    int id = read_u16(data);
    {
        std::lock_guard<std::mutex> lock(remoteMutex_);
        for (size_t i = 0; i < remotePlayers_.size(); ++i) {
            if (remotePlayers_[i].id == id) {
                remotePlayers_.erase(remotePlayers_.begin() + static_cast<long>(i));
                break;
            }
        }
    }
    log("RX RPC %d ServerQuit id=%d", kRpcServerQuit, id);
}

void SampNetwork::handleWorldPlayerAdd(const unsigned char *data, int bytes)
{
    if (bytes < 54)
        return;
    int id = read_u16(data);
    int team = data[2];
    int model = read_i32(data + 3);
    float x = read_f32(data + 11);
    float y = read_f32(data + 15);
    float z = read_f32(data + 19);
    float rot = read_f32(data + 23);
    int color = static_cast<int>(read_u32(data + 27));
    // Server rotation is in degrees about the Z axis.
    float half = rot * 3.14159265f / 360.0f;
    {
        std::lock_guard<std::mutex> lock(remoteMutex_);
        RemotePlayer *player = find_remote_player(remotePlayers_, id);
        if (!player) {
            RemotePlayer entry;
            entry.id = id;
            remotePlayers_.push_back(entry);
            player = &remotePlayers_.back();
        }
        player->active = 1;
        player->model = model;
        player->color = color;
        player->x = x;
        player->y = y;
        player->z = z;
        player->qw = std::cos(half);
        player->qx = 0.0f;
        player->qy = 0.0f;
        player->qz = std::sin(half);
        player->vehicle = -1;
    }
    log("RX RPC %d WorldPlayerAdd id=%d team=%d model=%d pos=%.1f %.1f %.1f rot=%.1f",
        kRpcWorldPlayerAdd, id, team, model, x, y, z, rot);
}

void SampNetwork::handleWorldPlayerRemove(const unsigned char *data, int bytes)
{
    if (bytes < 2)
        return;
    int id = read_u16(data);
    std::lock_guard<std::mutex> lock(remoteMutex_);
    if (RemotePlayer *player = find_remote_player(remotePlayers_, id)) {
        player->active = 0;
        player->vehicle = -1;
    }
}

void SampNetwork::handleWorldVehicleAdd(const unsigned char *data, int bytes)
{
    if (bytes < 40)
        return;
    int id = read_u16(data);
    int model = read_i32(data + 2);
    float x = read_f32(data + 6);
    float y = read_f32(data + 10);
    float z = read_f32(data + 14);
    float rot = read_f32(data + 18);
    float half = rot * 3.14159265f / 360.0f;
    {
        std::lock_guard<std::mutex> lock(remoteMutex_);
        RemoteVehicle *vehicle = find_remote_vehicle(remoteVehicles_, id);
        if (!vehicle) {
            RemoteVehicle entry;
            entry.id = id;
            remoteVehicles_.push_back(entry);
            vehicle = &remoteVehicles_.back();
        }
        vehicle->active = 1;
        vehicle->model = model;
        vehicle->x = x;
        vehicle->y = y;
        vehicle->z = z;
        vehicle->qw = std::cos(half);
        vehicle->qx = 0.0f;
        vehicle->qy = 0.0f;
        vehicle->qz = std::sin(half);
    }
    log("RX RPC %d WorldVehicleAdd id=%d model=%d pos=%.1f %.1f %.1f rot=%.1f", kRpcWorldVehicleAdd,
        id, model, x, y, z, rot);
}

void SampNetwork::handleWorldVehicleRemove(const unsigned char *data, int bytes)
{
    if (bytes < 2)
        return;
    int id = read_u16(data);
    {
        std::lock_guard<std::mutex> lock(remoteMutex_);
        for (size_t i = 0; i < remoteVehicles_.size(); ++i) {
            if (remoteVehicles_[i].id == id) {
                remoteVehicles_.erase(remoteVehicles_.begin() + static_cast<long>(i));
                break;
            }
        }
    }
    log("RX RPC %d WorldVehicleRemove id=%d", kRpcWorldVehicleRemove, id);
}

void SampNetwork::handleSyncPacket(unsigned char id, const unsigned char *data, int bytes)
{
    if (bytes < 4)
        return;
    if (id != 40 && id != 200 && id != 207 && id != 209 && id != 211)
        return;
    RakNet::BitStream in(const_cast<unsigned char *>(data), bytes, false);
    unsigned char packetId = 0;
    if (data[0] == 40) {
        int timestamp = 0;
        in.IgnoreBits(8);
        in.Read(timestamp);
    }
    if (!in.Read(packetId))
        return;
    unsigned short playerId = 0;
    if (!in.Read(playerId))
        return;

    if (packetId == 207) {
        bool hasLeftRight = false, hasUpDown = false;
        unsigned short leftRight = 0, upDown = 0, keys = 0;
        in.Read(hasLeftRight);
        if (hasLeftRight)
            in.Read(leftRight);
        in.Read(hasUpDown);
        if (hasUpDown)
            in.Read(upDown);
        in.Read(keys);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (!read_vec3(in, x, y, z))
            return;
        float qw = 1.0f, qx = 0.0f, qy = 0.0f, qz = 0.0f;
        read_quaternion(in, qw, qx, qy, qz);
        // Remaining onfoot fields (SampSourceClone Packet_OnfootSync): health/armour
        // nibbles, weapon, special action, velocity, surfing flag and animation.
        unsigned char healthByte = 0, weapon = 0, specialAction = 0;
        in.Read(healthByte);
        in.Read(weapon);
        in.Read(specialAction);
        int health = (healthByte >> 4) == 15 ? 100 : (healthByte >> 4) * 7;
        int armour = (healthByte & 15) == 15 ? 100 : (healthByte & 15) * 7;
        float vx = 0.0f, vy = 0.0f, vz = 0.0f;
        read_velocity(in, vx, vy, vz);
        bool surfing = false;
        if (in.Read(surfing) && surfing) {
            unsigned short surfVehicle = 0;
            char surfOffset[12];
            in.Read(surfVehicle);
            in.Read(surfOffset, 12);
        }
        bool hasAnim = false;
        unsigned int anim = 0;
        if (in.Read(hasAnim) && hasAnim) {
            char raw[4];
            if (in.Read(raw, 4))
                std::memcpy(&anim, raw, 4);
        }
        if (anim & 0x80000000u)
            anim = 0;
        std::lock_guard<std::mutex> lock(remoteMutex_);
        RemotePlayer *player = find_remote_player(remotePlayers_, playerId);
        if (!player)
            return;
        player->active = 1;
        player->x = x;
        player->y = y;
        player->z = z;
        player->qw = qw;
        player->qx = qx;
        player->qy = qy;
        player->qz = qz;
        player->vehicle = -1;
        player->seat = 0;
        player->keys = keys;
        player->anim = anim;
        player->vx = vx;
        player->vy = vy;
        player->vz = vz;
        (void)health;
        (void)armour;
        (void)weapon;
        (void)specialAction;
    } else if (packetId == 200) {
        unsigned short vehicleId = 0, leftRight = 0, upDown = 0, keys = 0;
        if (!in.Read(vehicleId))
            return;
        in.Read(leftRight);
        in.Read(upDown);
        in.Read(keys);
        float qw = 1.0f, qx = 0.0f, qy = 0.0f, qz = 0.0f;
        read_quaternion(in, qw, qx, qy, qz);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (!read_vec3(in, x, y, z))
            return;
        std::lock_guard<std::mutex> lock(remoteMutex_);
        if (RemoteVehicle *vehicle = find_remote_vehicle(remoteVehicles_, vehicleId)) {
            vehicle->active = 1;
            vehicle->x = x;
            vehicle->y = y;
            vehicle->z = z;
            vehicle->qw = qw;
            vehicle->qx = qx;
            vehicle->qy = qy;
            vehicle->qz = qz;
        }
        if (RemotePlayer *player = find_remote_player(remotePlayers_, playerId)) {
            player->active = 1;
            player->x = x;
            player->y = y;
            player->z = z;
            player->qw = qw;
            player->qx = qx;
            player->qy = qy;
            player->qz = qz;
            player->vehicle = vehicleId;
            player->seat = 0;
            player->vx = 0.0f;
            player->vy = 0.0f;
            player->vz = 0.0f;
        }
    } else if (packetId == 211) {
        char block[24];
        if (!in.Read(block, 24))
            return;
        unsigned short vehicleId = static_cast<unsigned short>(block[0] & 0xff | (block[1] & 0xff) << 8);
        unsigned char seat = static_cast<unsigned char>(block[2] & 0x3f);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        std::memcpy(&x, block + 12, 4);
        std::memcpy(&y, block + 16, 4);
        std::memcpy(&z, block + 20, 4);
        std::lock_guard<std::mutex> lock(remoteMutex_);
        if (RemotePlayer *player = find_remote_player(remotePlayers_, playerId)) {
            player->active = 1;
            player->vehicle = vehicleId;
            player->seat = seat;
            player->x = x;
            player->y = y;
            player->z = z;
        }
    } else if (packetId == 209) {
        char block[67];
        if (!in.Read(block, 67))
            return;
        unsigned short vehicleId = static_cast<unsigned short>(block[0] & 0xff | (block[1] & 0xff) << 8);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        std::memcpy(&x, block + 27, 4);
        std::memcpy(&y, block + 31, 4);
        std::memcpy(&z, block + 35, 4);
        std::lock_guard<std::mutex> lock(remoteMutex_);
        if (RemoteVehicle *vehicle = find_remote_vehicle(remoteVehicles_, vehicleId)) {
            vehicle->active = 1;
            vehicle->x = x;
            vehicle->y = y;
            vehicle->z = z;
        }
    }
}

bool SampNetwork::connect(const std::string &host, std::uint16_t port,
                          const std::string &nickname, const std::string &serial,
                          const std::string &version)
{
    // Log the raw values before any cleanup, so a bad input is visible in logcat.
    log("SampNetwork::connect raw host='%s' port=%u nickname='%s' serial_len=%u version='%s'",
        host.c_str(), static_cast<unsigned>(port), nickname.c_str(),
        static_cast<unsigned>(serial.size()), version.c_str());

    if (running_.load(std::memory_order_acquire)) {
        log("SampNetwork::connect rejected: a connection is already running");
        return false;
    }

    // Clean the input: trim spaces, split host:port typed in the host field,
    // and use the default port 7777 when the port is empty.
    std::string cleanHost = trim_text(host);
    std::string cleanNick = trim_text(nickname);
    std::uint16_t cleanPort = port;
    size_t colon = cleanHost.rfind(':');
    if (colon != std::string::npos && cleanHost.find(':') == colon) {
        std::string hostPart = trim_text(cleanHost.substr(0, colon));
        std::string portPart = trim_text(cleanHost.substr(colon + 1));
        std::uint16_t parsed = 0;
        if (!hostPart.empty() && parse_port(portPart, parsed)) {
            cleanHost = hostPart;
            cleanPort = parsed;
        }
    }
    if (cleanPort == 0)
        cleanPort = 7777;
    if (cleanHost.empty() || cleanNick.empty()) {
        std::string reason = "Connection failed: enter host and nickname";
        log("SampNetwork::connect rejected: empty host or nickname (host='%s' nickname='%s')",
            cleanHost.c_str(), cleanNick.c_str());
        setFailure(reason);
        Event event;
        event.type = Event::ConnectionFailed;
        event.reason = -4;
        event.text = reason;
        pushEvent(event);
        return false;
    }
    log("SampNetwork::connect clean host='%s' port=%u nickname='%s'", cleanHost.c_str(),
        static_cast<unsigned>(cleanPort), cleanNick.c_str());

    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        queue_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(sendMutex_);
        outgoingChat_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        failure_.clear();
    }
    resetRemoteState();
    syncEnabled_.store(false);
    {
        std::lock_guard<std::mutex> lock(syncMutex_);
        localSync_ = LocalSync();
        hasLocalSync_ = false;
    }
    connected_.store(false);
    playerInit_.store(false);
    chatSent_.store(0);
    stop_.store(false);
    phase_.store(Connecting, std::memory_order_release);
    running_.store(true);
    thread_ = std::thread(&SampNetwork::threadMain, this, cleanHost, cleanPort, cleanNick, serial,
                          version);
    return true;
}

void SampNetwork::disconnect()
{
    stop_.store(true);
    if (thread_.joinable()) {
        if (thread_.get_id() != std::this_thread::get_id())
            thread_.join();
        else
            thread_.detach();
    }
    running_.store(false);
    connected_.store(false);
    phase_.store(Idle, std::memory_order_release);
    resetRemoteState();
}

bool SampNetwork::sendChat(const std::string &text)
{
    if (!running_.load(std::memory_order_acquire) || text.empty())
        return false;
    std::lock_guard<std::mutex> lock(sendMutex_);
    outgoingChat_.push_back(text);
    return true;
}

void SampNetwork::notifySpawned()
{
    if (running_.load(std::memory_order_acquire))
        spawnNotify_.store(true, std::memory_order_release);
}

void SampNetwork::threadMain(std::string host, std::uint16_t port, std::string nickname,
                             std::string serial, std::string version)
{
    log("connect host=%s port=%u nickname='%s' serial_len=%u version='%s'",
        host.c_str(), static_cast<unsigned>(port), nickname.c_str(),
        static_cast<unsigned>(serial.size()), version.c_str());

    // Resolve the IPv4 address on the network thread, not on the UI thread.
    // A numeric IPv4 address needs no DNS lookup: parse it directly.
    char ip[INET_ADDRSTRLEN];
    ip[0] = 0;
    struct in_addr numeric;
    if (inet_pton(AF_INET, host.c_str(), &numeric) == 1) {
        inet_ntop(AF_INET, &numeric, ip, sizeof(ip));
        log("host '%s' is numeric IPv4, skipping DNS -> %s", host.c_str(), ip);
    } else {
        struct addrinfo hints;
        std::memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        struct addrinfo *result = nullptr;
        errno = 0;
        int rc = getaddrinfo(host.c_str(), nullptr, &hints, &result);
        int savedErrno = errno;
        if (rc != 0 || result == nullptr) {
            const char *gaiText = rc != 0 ? gai_strerror(rc) : "no result";
            log("Connection failed: cannot resolve IPv4 host '%s' getaddrinfo=%d (%s) errno=%d (%s)",
                host.c_str(), rc, gaiText, savedErrno, std::strerror(savedErrno));
            std::string reason = "Cannot resolve host '" + host +
                                 "' (getaddrinfo " + std::to_string(rc) + ": " + gaiText + ")";
            setFailure(reason);
            Event event;
            event.type = Event::ConnectionFailed;
            event.reason = -1;
            event.text = "Cannot resolve host (code " + std::to_string(rc) + ")";
            pushEvent(event);
            running_.store(false);
            return;
        }
        inet_ntop(AF_INET, &reinterpret_cast<struct sockaddr_in *>(result->ai_addr)->sin_addr,
                  ip, sizeof(ip));
        freeaddrinfo(result);
        log("resolved host '%s' -> %s", host.c_str(), ip);
    }

    SocketLayer::Instance()->SetDatagramPort(port);

    RakClient client;
    g_active = this;
    wantRequestClass_ = false;
    pendingRequestSpawn_ = false;
    waitingForSpawnReply_ = false;
    hasSpawnInfo_ = false;
    spawnInfo_ = SpawnInfo();
    spawnNotify_.store(false, std::memory_order_release);

    auto on_rejected = [](RPCParameters *params) {
        const unsigned char *data = params->input;
        int bytes = static_cast<int>((params->numberOfBitsOfData + 7) / 8);
        int reason = bytes >= 1 ? static_cast<int>(data[0]) : 0;
        if (g_active) {
            g_active->log("RX RPC %d ConnectionRejected bytes=%d reason=%d",
                          kRpcConnectionRejected, bytes, reason);
            g_active->log("Connection rejected reason=%d", reason);
            std::string rejectText = "Connection rejected (reason " + std::to_string(reason) + ")";
            g_active->setFailure(rejectText);
            Event event;
            event.type = Event::ConnectionFailed;
            event.reason = reason;
            event.text = rejectText;
            g_active->connected_.store(false);
            g_active->pushEvent(event);
            g_active->stop_.store(true);
        }
    };
    auto on_player_init = [](RPCParameters *params) {
        int bytes = static_cast<int>((params->numberOfBitsOfData + 7) / 8);
        if (g_active) {
            g_active->log("RX RPC %d PlayerInit bytes=%d bits=%u", kRpcPlayerInit, bytes,
                          params->numberOfBitsOfData);
            g_active->log("Connection accepted: PlayerInit received");
            g_active->playerInit_.store(true, std::memory_order_release);
            g_active->phase_.store(PlayerInit, std::memory_order_release);
            g_active->wantRequestClass_ = true;
            Event event;
            event.type = Event::PlayerInit;
            g_active->pushEvent(event);
        }
    };
    auto on_request_class = [](RPCParameters *params) {
        const unsigned char *data = params->input;
        int bytes = static_cast<int>((params->numberOfBitsOfData + 7) / 8);
        if (g_active) {
            int outcome = bytes >= 1 ? static_cast<int>(data[0]) : 0;
            g_active->log("RX RPC %d RequestClass bytes=%d outcome=%d", kRpcRequestClass, bytes,
                          outcome);
            if (outcome && bytes >= 51) {
                g_active->spawnInfo_ = parse_spawn_info(data + 1);
                g_active->hasSpawnInfo_ = true;
                g_active->pendingRequestSpawn_ = true;
                g_active->log("spawn info: team=%d model=%d pos=%.2f %.2f %.2f rot=%.2f "
                              "weapons=%d/%d/%d ammo=%d/%d/%d",
                              g_active->spawnInfo_.team, g_active->spawnInfo_.model,
                              g_active->spawnInfo_.x, g_active->spawnInfo_.y,
                              g_active->spawnInfo_.z, g_active->spawnInfo_.rotation,
                              g_active->spawnInfo_.weapons[0], g_active->spawnInfo_.weapons[1],
                              g_active->spawnInfo_.weapons[2], g_active->spawnInfo_.ammo[0],
                              g_active->spawnInfo_.ammo[1], g_active->spawnInfo_.ammo[2]);
            } else {
                g_active->pendingRequestSpawn_ = false;
                g_active->log("RequestClass refused by server (outcome=%d bytes=%d)", outcome,
                              bytes);
            }
        }
    };
    auto on_request_spawn = [](RPCParameters *params) {
        const unsigned char *data = params->input;
        int bytes = static_cast<int>((params->numberOfBitsOfData + 7) / 8);
        if (g_active) {
            int outcome = bytes >= 1 ? static_cast<int>(data[0]) : 0;
            g_active->log("RX RPC %d RequestSpawn bytes=%d outcome=%d waiting=%d",
                          kRpcRequestSpawn, bytes, outcome,
                          g_active->waitingForSpawnReply_ ? 1 : 0);
            if (outcome == 2 ||
                (outcome && g_active->waitingForSpawnReply_)) {
                if (g_active->hasSpawnInfo_) {
                    Event event;
                    event.type = Event::Spawn;
                    event.spawn = g_active->spawnInfo_;
                    g_active->pushEvent(event);
                } else {
                    g_active->log("RequestSpawn accepted but no spawn info is stored");
                }
            }
            g_active->waitingForSpawnReply_ = false;
        }
    };
    auto on_client_message = [](RPCParameters *params) {
        const unsigned char *data = params->input;
        int bytes = static_cast<int>((params->numberOfBitsOfData + 7) / 8);
        if (bytes < 8) {
            if (g_active)
                g_active->log("RX RPC %d SendClientMessage bytes=%d (short)", kRpcClientMessage, bytes);
            return;
        }
        std::uint32_t color = static_cast<std::uint32_t>(data[0]) |
                              (static_cast<std::uint32_t>(data[1]) << 8) |
                              (static_cast<std::uint32_t>(data[2]) << 16) |
                              (static_cast<std::uint32_t>(data[3]) << 24);
        std::uint32_t length = static_cast<std::uint32_t>(data[4]) |
                               (static_cast<std::uint32_t>(data[5]) << 8) |
                               (static_cast<std::uint32_t>(data[6]) << 16) |
                               (static_cast<std::uint32_t>(data[7]) << 24);
        if (length > static_cast<std::uint32_t>(bytes - 8))
            length = static_cast<std::uint32_t>(bytes - 8);
        std::string text = read_text(data, bytes, 8, static_cast<int>(length));
        if (g_active) {
            g_active->log("RX RPC %d SendClientMessage bytes=%d color=0x%08X text='%s'",
                          kRpcClientMessage, bytes, color, text.c_str());
            Event event;
            event.type = Event::ServerChat;
            event.color = color;
            event.text = text;
            g_active->pushEvent(event);
        }
    };
    auto on_player_chat = [](RPCParameters *params) {
        const unsigned char *data = params->input;
        int bytes = static_cast<int>((params->numberOfBitsOfData + 7) / 8);
        // PlayerChat: player id (u16), length (u8), text.
        if (bytes < 3) {
            if (g_active)
                g_active->log("RX RPC %d PlayerChat bytes=%d (short)", kRpcPlayerChat, bytes);
            return;
        }
        int length = data[2];
        std::string text = read_text(data, bytes, 3, length);
        if (g_active) {
            g_active->log("RX RPC %d PlayerChat bytes=%d player=%u text='%s'", kRpcPlayerChat,
                          bytes, static_cast<unsigned>(data[0] | (data[1] << 8)), text.c_str());
            Event event;
            event.type = Event::ServerChat;
            event.color = 0xFFFFFFFFu;
            event.text = text;
            g_active->pushEvent(event);
        }
    };

    auto on_set_player_wanted_level = [](RPCParameters *params) {
        const unsigned char *data = params->input;
        int bytes = static_cast<int>((params->numberOfBitsOfData + 7) / 8);
        if (bytes < 1)
            return;
        int level = static_cast<int>(data[0]);
        if (g_active) {
            g_active->log("RX RPC %d SetPlayerWantedLevel bytes=%d level=%d",
                          kRpcSetPlayerWantedLevel, bytes, level);
            Event event;
            event.type = Event::SetPlayerWantedLevel;
            event.value = level;
            g_active->pushEvent(event);
        }
    };

    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcConnectionRejected), on_rejected);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcPlayerInit), on_player_init);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcClientMessage), on_client_message);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcPlayerChat), on_player_chat);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcRequestClass), on_request_class);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcRequestSpawn), on_request_spawn);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcSetPlayerWantedLevel), on_set_player_wanted_level);
    auto on_server_join = [](RPCParameters *params) {
        if (g_active)
            g_active->handleServerJoin(params->input,
                                      static_cast<int>((params->numberOfBitsOfData + 7) / 8));
    };
    auto on_server_quit = [](RPCParameters *params) {
        if (g_active)
            g_active->handleServerQuit(params->input,
                                       static_cast<int>((params->numberOfBitsOfData + 7) / 8));
    };
    auto on_world_player_add = [](RPCParameters *params) {
        if (g_active)
            g_active->handleWorldPlayerAdd(params->input,
                                           static_cast<int>((params->numberOfBitsOfData + 7) / 8));
    };
    auto on_world_player_remove = [](RPCParameters *params) {
        if (g_active)
            g_active->handleWorldPlayerRemove(
                params->input, static_cast<int>((params->numberOfBitsOfData + 7) / 8));
    };
    auto on_world_vehicle_add = [](RPCParameters *params) {
        if (g_active)
            g_active->handleWorldVehicleAdd(params->input,
                                            static_cast<int>((params->numberOfBitsOfData + 7) / 8));
    };
    auto on_world_vehicle_remove = [](RPCParameters *params) {
        if (g_active)
            g_active->handleWorldVehicleRemove(
                params->input, static_cast<int>((params->numberOfBitsOfData + 7) / 8));
    };
    auto on_give_player_weapon = [](RPCParameters *params) {
        const unsigned char *data = params->input;
        int bytes = static_cast<int>((params->numberOfBitsOfData + 7) / 8);
        if (bytes < 8 || !g_active)
            return;
        int weapon = read_i32(data + 0);
        int ammo = read_i32(data + 4);
        g_active->log("RX RPC %d GivePlayerWeapon weapon=%d ammo=%d", kRpcGivePlayerWeapon,
                      weapon, ammo);
        Event event;
        event.type = Event::GiveWeapon;
        event.value = weapon;
        event.value2 = ammo;
        g_active->pushEvent(event);
    };
    auto on_reset_player_weapons = [](RPCParameters *params) {
        (void)params;
        if (!g_active)
            return;
        Event event;
        event.type = Event::ResetWeapons;
        g_active->pushEvent(event);
    };
    auto on_set_player_armed_weapon = [](RPCParameters *params) {
        const unsigned char *data = params->input;
        int bytes = static_cast<int>((params->numberOfBitsOfData + 7) / 8);
        if (bytes < 4 || !g_active)
            return;
        Event event;
        event.type = Event::SetArmedWeapon;
        event.value = read_i32(data + 0);
        g_active->pushEvent(event);
    };
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcServerJoin), on_server_join);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcServerQuit), on_server_quit);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcWorldPlayerAdd), on_world_player_add);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcWorldPlayerRemove), on_world_player_remove);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcWorldVehicleAdd), on_world_vehicle_add);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcWorldVehicleRemove), on_world_vehicle_remove);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcGivePlayerWeapon), on_give_player_weapon);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcResetPlayerWeapons), on_reset_player_weapons);
    client.RegisterAsRemoteProcedureCall(const_cast<int *>(&kRpcSetPlayerArmedWeapon), on_set_player_armed_weapon);
    client.SetPassword("");

    bool initiated = client.Connect(ip, port, 0, 0, 2);
    log("TX packet 11 ID_CONNECTION_REQUEST bytes=1 result=%s", initiated ? "ok" : "fail");
    if (!initiated) {
        log("Connection failed: Connect() rejected the request (host=%s ip=%s port=%u)",
            host.c_str(), ip, static_cast<unsigned>(port));
        const std::string reason = "Connect failed (RakClient rejected the request)";
        setFailure(reason);
        Event event;
        event.type = Event::ConnectionFailed;
        event.reason = -2;
        event.text = "Connect failed";
        pushEvent(event);
        g_active = nullptr;
        running_.store(false);
        return;
    }

    const auto start = std::chrono::steady_clock::now();
    bool sentJoin = false;
    bool wasConnected = false;
    bool finished = false;
    bool loggedFirstSync = false;
    std::chrono::steady_clock::time_point lastSyncSend;

    while (!stop_.load(std::memory_order_acquire)) {
        long elapsed = static_cast<long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
                .count());
        if (!wasConnected && elapsed > kConnectTimeoutMs) {
            log("Connection failed: timeout after %d ms host=%s ip=%s port=%u", kConnectTimeoutMs,
                host.c_str(), ip, static_cast<unsigned>(port));
            setFailure("Connection timed out after 20 s");
            Event event;
            event.type = Event::ConnectionFailed;
            event.reason = -3;
            event.text = "Connection timed out";
            pushEvent(event);
            finished = true;
            break;
        }

        if (wasConnected && wantRequestClass_) {
            wantRequestClass_ = false;
            RakNet::BitStream out;
            out.Write(static_cast<int>(0));  // first class selection
            int rpc = kRpcRequestClass;
            bool ok = client.RPC(&rpc, &out, HIGH_PRIORITY, RELIABLE, 0, false);
            log("TX RPC %d RequestClass selection=0 result=%s", kRpcRequestClass,
                ok ? "ok" : "fail");
        }
        if (wasConnected && pendingRequestSpawn_) {
            pendingRequestSpawn_ = false;
            RakNet::BitStream out;
            int rpc = kRpcRequestSpawn;
            bool ok = client.RPC(&rpc, &out, HIGH_PRIORITY, RELIABLE, 0, false);
            waitingForSpawnReply_ = ok;
            log("TX RPC %d RequestSpawn result=%s", kRpcRequestSpawn, ok ? "ok" : "fail");
        }
        if (wasConnected && spawnNotify_.exchange(false, std::memory_order_acq_rel)) {
            RakNet::BitStream out;
            int rpc = kRpcPlayerSpawn;
            bool ok = client.RPC(&rpc, &out, HIGH_PRIORITY, RELIABLE_ORDERED, 0, false);
            log("TX RPC %d PlayerSpawn result=%s", kRpcPlayerSpawn, ok ? "ok" : "fail");
            if (ok)
                syncEnabled_.store(true, std::memory_order_release);
        }

        // Send on-foot sync (packet 207) at the standard client rate. open.mp
        // streams players and vehicles to a player only after that player's
        // own sync updates run, so the world stays empty without this.
        if (wasConnected && syncEnabled_.load(std::memory_order_acquire)) {
            LocalSync sync;
            bool have = false;
            {
                std::lock_guard<std::mutex> lock(syncMutex_);
                have = hasLocalSync_;
                sync = localSync_;
            }
            if (have) {
                auto now = std::chrono::steady_clock::now();
                if (lastSyncSend.time_since_epoch().count() == 0 ||
                    now - lastSyncSend >= std::chrono::milliseconds(40)) {
                    lastSyncSend = now;
                    unsigned char packet[69];
                    write_onfoot_sync(sync, packet);
                    client.Send(reinterpret_cast<const char *>(packet), 69, HIGH_PRIORITY,
                                UNRELIABLE_SEQUENCED, 1);
                    if (!loggedFirstSync) {
                        loggedFirstSync = true;
                        log("TX packet 207 OnfootSync pos=%.1f %.1f %.1f health=%d weapon=%d",
                            sync.x, sync.y, sync.z, sync.health, sync.weapon);
                    }
                }
            }
        }

        // Send queued chat messages on this thread (RakClient is not thread-safe).
        std::deque<std::string> chat;
        {
            std::lock_guard<std::mutex> lock(sendMutex_);
            chat.swap(outgoingChat_);
        }
        for (const std::string &text : chat) {
            if (wasConnected) {
                std::string clipped = text.substr(0, 255);
                RakNet::BitStream out;
                out.Write(static_cast<unsigned char>(clipped.size()));
                out.Write(clipped.data(), static_cast<int>(clipped.size()));
                int rpc = kRpcPlayerChat;
                bool ok = client.RPC(&rpc, &out, HIGH_PRIORITY, RELIABLE, 0, false);
                int outBytes = static_cast<int>(out.GetNumberOfBytesUsed());
                log("TX RPC %d PlayerRequestChatMessage bytes=%d text='%s' result=%s",
                    kRpcPlayerChat, outBytes, clipped.c_str(), ok ? "ok" : "fail");
                if (ok)
                    chatSent_.fetch_add(1, std::memory_order_release);
            }
        }

        Packet *packet = client.Receive();
        while (packet != nullptr) {
            unsigned int bytes = packet->length;
            unsigned char id = bytes > 0 ? packet->data[0] : 0;
            log("RX packet %u bytes=%u", id, bytes);

            if (id == 40 || id == 200 || id == 207 || id == 209 || id == 211) {
                handleSyncPacket(id, packet->data, static_cast<int>(bytes));
            } else if (id == ID_AUTH_KEY) {
                if (bytes >= 2) {
                    unsigned int length = packet->data[1];
                    if (2 + length > bytes)
                        length = bytes - 2;
                    std::string challenge =
                        read_text(packet->data, static_cast<int>(bytes), 2, static_cast<int>(length));
                    while (!challenge.empty() && challenge.back() == '\0')
                        challenge.pop_back();
                    std::string response = auth_response(challenge);
                    RakNet::BitStream out;
                    out.Write(static_cast<unsigned char>(ID_AUTH_KEY));
                    out.Write(static_cast<unsigned char>(response.size()));
                    out.Write(response.data(), static_cast<int>(response.size()));
                    int outBytes = static_cast<int>(out.GetNumberOfBytesUsed());
                    bool ok = client.Send(&out, SYSTEM_PRIORITY, RELIABLE, 0);
                    log("TX packet 12 ID_AUTH_KEY bytes=%d result=%s", outBytes,
                        ok ? "ok" : "fail");
                }
            } else if (id == ID_CONNECTION_REQUEST_ACCEPTED) {
                if (!sentJoin && bytes >= 1 + 4 + 2 + 2 + 4) {
                    RakNet::BitStream in(const_cast<unsigned char *>(packet->data),
                                         static_cast<int>(bytes), false);
                    unsigned char packetId = 0;
                    unsigned int address = 0;
                    unsigned short serverPort = 0, player = 0;
                    unsigned int challenge = 0;
                    in.Read(packetId);
                    in.Read(address);
                    in.Read(serverPort);
                    in.Read(player);
                    in.Read(challenge);
                    challenge ^= kProtocolVersion;

                    RakNet::BitStream out;
                    out.Write(static_cast<unsigned int>(kProtocolVersion));
                    out.Write(static_cast<unsigned char>(1));
                    out.Write(static_cast<unsigned char>(nickname.size()));
                    out.Write(nickname.data(), static_cast<int>(nickname.size()));
                    out.Write(challenge);
                    out.Write(static_cast<unsigned char>(serial.size()));
                    out.Write(serial.data(), static_cast<int>(serial.size()));
                    out.Write(static_cast<unsigned char>(version.size()));
                    out.Write(version.data(), static_cast<int>(version.size()));
                    out.Write(challenge);
                    int rpc = kRpcJoin;
                    int outBytes = static_cast<int>(out.GetNumberOfBytesUsed());
                    bool ok = client.RPC(&rpc, &out, HIGH_PRIORITY, RELIABLE, 0, false);
                    log("TX RPC %d PlayerConnect bytes=%d nickname='%s' version='%s' result=%s",
                        kRpcJoin, outBytes, nickname.c_str(), version.c_str(), ok ? "ok" : "fail");
                    sentJoin = true;
                    wasConnected = true;
                    connected_.store(true, std::memory_order_release);
                    phase_.store(Connected, std::memory_order_release);
                    log("Connection accepted by server %s:%u nickname='%s' server version='%s'",
                        ip, static_cast<unsigned>(serverPort), nickname.c_str(), version.c_str());
                    Event event;
                    event.type = Event::Connected;
                    event.text = nickname;
                    pushEvent(event);
                }
            } else if (id == ID_CONNECTION_ATTEMPT_FAILED ||
                       id == ID_NO_FREE_INCOMING_CONNECTIONS ||
                       id == ID_CONNECTION_BANNED || id == ID_INVALID_PASSWORD ||
                       id == ID_MODIFIED_PACKET) {
                const char *reason =
                    id == ID_CONNECTION_ATTEMPT_FAILED ? "CONNECTION_ATTEMPT_FAILED" :
                    id == ID_NO_FREE_INCOMING_CONNECTIONS ? "NO_FREE_INCOMING_CONNECTIONS" :
                    id == ID_CONNECTION_BANNED ? "CONNECTION_BANNED" :
                    id == ID_INVALID_PASSWORD ? "INVALID_PASSWORD" : "MODIFIED_PACKET";
                log("Connection rejected: %s (packet %u)", reason, id);
                setFailure(reason);
                Event event;
                event.type = Event::ConnectionFailed;
                event.reason = static_cast<int>(id);
                event.text = reason;
                connected_.store(false);
                pushEvent(event);
                finished = true;
            } else if (id == ID_DISCONNECTION_NOTIFICATION || id == ID_CONNECTION_LOST) {
                log("Disconnected by server (packet %u %s)", id,
                    id == ID_DISCONNECTION_NOTIFICATION ? "DISCONNECTION_NOTIFICATION"
                                                        : "CONNECTION_LOST");
                Event event;
                event.type = Event::Disconnected;
                event.reason = static_cast<int>(id);
                event.text = id == ID_DISCONNECTION_NOTIFICATION ? "Disconnected by server"
                                                                 : "Connection lost";
                connected_.store(false);
                phase_.store(Closed, std::memory_order_release);
                pushEvent(event);
                finished = true;
            }

            client.DeallocatePacket(packet);
            if (finished)
                break;
            packet = client.Receive();
        }
        if (finished)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(kPollSleepMs));
    }

    syncEnabled_.store(false);
    client.Disconnect(0, 0);
    g_active = nullptr;
    if (wasConnected && !finished) {
        Event event;
        event.type = Event::Disconnected;
        event.text = "Disconnected";
        pushEvent(event);
    }
    if (phase_.load(std::memory_order_acquire) == Connecting)
        setFailure("Connection ended before the server answered");
    connected_.store(false);
    running_.store(false);
}
