/* Plain spawn data shared by the Android SA-MP client and the game bridge. */
#ifndef SAMP_SPAWN_INFO_H
#define SAMP_SPAWN_INFO_H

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

#endif
