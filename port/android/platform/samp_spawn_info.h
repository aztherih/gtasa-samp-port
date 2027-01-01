/* Plain spawn and remote entity data shared by the Android SA-MP client and the game bridge. */
#ifndef SAMP_SPAWN_INFO_H
#define SAMP_SPAWN_INFO_H

#define PORT_SAMP_MAX_REMOTE_PLAYERS 64
#define PORT_SAMP_MAX_REMOTE_VEHICLES 64

typedef struct PortSampSpawnInfo {
    int team;
    int model;
    float x;
    float y;
    float z;
    float rotation;
    int weapons[3];
    int ammo[3];
} PortSampSpawnInfo;

typedef struct PortSampRemotePlayer {
    int id;
    int npc;
    int model;
    int color;
    int active;
    int vehicle;
    int seat;
    unsigned int keys;
    unsigned int anim;
    float vx;
    float vy;
    float vz;
    float x;
    float y;
    float z;
    float qw;
    float qx;
    float qy;
    float qz;
} PortSampRemotePlayer;

// Local player snapshot for the OnfootSync packet (207), filled on the game
// thread every frame and sent by SampNetwork at the standard send rate.
typedef struct PortSampLocalSync {
    float x;
    float y;
    float z;
    float qw;
    float qx;
    float qy;
    float qz;
    float vx;
    float vy;
    float vz;
    int health;
    int armour;
    int weapon;
    int specialAction;
    int keys;
    unsigned int anim;
} PortSampLocalSync;

typedef struct PortSampRemoteVehicle {
    int id;
    int model;
    int active;
    float x;
    float y;
    float z;
    float qw;
    float qx;
    float qy;
    float qz;
} PortSampRemoteVehicle;

#endif
