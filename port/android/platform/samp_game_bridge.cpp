// SA-MP game bridge. Called on the game thread from PortSampTick when the
// network thread reports an accepted spawn (RPC 128 spawn info + RPC 129).
//
// Creates the local player ped when the SA-MP game mode has no main.scm
// player, then applies the server spawn info: skin, position, heading,
// weapons, health, camera, streaming and HUD. No player or vehicle sync yet.

#include "samp_spawn_info.h"

#include "Core/debug_trace.h"
#include "Clothes/clothes.h"
#include "Core/Game.h"
#include "Core/World.h"
#include "Core/player.h"
#include "Core/Pad.h"
#include "Core/Camera.h"
#include "Peds/PlayerPed.h"
#include "Peds/CivilianPed.h"
#include "Peds/PedType.h"
#include "Peds/population.h"
#include "FrontEnd/Frontend.h"
#include "Control/script.h"
#include "Renderer/Streaming.h"
#include "ModelInfo/ModelInfo.h"
#include "ModelInfo/VehicleModelInfo.h"
#include "Vehicles/Vehicle.h"
#include "Vehicles/Automobile.h"
#include "Vehicles/Bike.h"
#include "Vehicles/Bmx.h"
#include "Vehicles/Boat.h"
#include "Vehicles/Heli.h"
#include "Vehicles/MonsterTruck.h"
#include "Vehicles/Planes.h"
#include "Vehicles/QuadBike.h"
#include "Vehicles/Trailer.h"
#include "Maths/matrix.h"
#include "Maths/Quaternion.h"
#include "Weapons/Weapon.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool SampReadyForSpawn(void)
{
    // CStreaming::Init runs while the game level loads (GS_INIT_PLAYING_GAME),
    // so this is false in the frontend and true only once the world is loaded.
    return CStreaming::IsInitialised();
}

extern "C" int PortSampGameSpawnPlayer(const PortSampSpawnInfo *info)
{
    if (!info)
        return 0;
    if (!SampReadyForSpawn())
    {
        GTASA_TRACE("samp", "spawn waiting: world not loaded yet");
        return 0;
    }
    GTASA_TRACEF("samp", "spawn player: model=%d team=%d pos=%.1f %.1f %.1f", info->model, info->team,
                 info->x, info->y, info->z);

    CTheScripts::bDisplayHud = true;
    FrontEndMenuManager.m_PrefsDisplayHud = true;

    CPlayerPed *ped = FindPlayerPed();
    if (!ped) {
        if (!CStreaming::HasModelLoaded(0)) {
            CStreaming::RequestSpecialModel(0, "player",
                                            STRFLAG_DONTDELETE | STRFLAG_FORCE_LOAD |
                                                STRFLAG_PRIORITY_LOAD);
            CStreaming::LoadAllRequestedModels(true);
        }
        GTASA_TRACE("samp", "SetupPlayerPed(0) start");
        CPlayerPed::SetupPlayerPed(0);
        ped = FindPlayerPed();
        if (!ped)
        {
            GTASA_TRACE("samp", "spawn failed: SetupPlayerPed gave no ped");
            return 0;
        }
        GTASA_TRACE("samp", "SetupPlayerPed(0) done");
        ped->SetCharCreatedBy(MISSION_CHAR);
    }

    int model = info->model;
    if (model < 0 || model > 311)
        model = 0;
    if (model > 0 && !CStreaming::HasModelLoaded(model)) {
        if (model < NUM_MODEL_INFOS) {
            CStreaming::RequestModel(model, STRFLAG_PRIORITY_LOAD);
            CStreaming::LoadAllRequestedModels(true);
        }
        if (!CStreaming::HasModelLoaded(model))
            model = 0;
    }
    if (model == 0 && !CStreaming::HasModelLoaded(0)) {
        CStreaming::RequestSpecialModel(0, "player",
                                        STRFLAG_DONTDELETE | STRFLAG_FORCE_LOAD |
                                            STRFLAG_PRIORITY_LOAD);
        CStreaming::LoadAllRequestedModels(true);
    }

    if (model == 0) {
        // SA-MP: skin 0 is CJ. Without single-player's main.scm the clothes model is
        // never built and the raw "player" model is only a placeholder. Build CJ with
        // the default clothes, as the single-player new game does.
        static bool s_cjModelBuilt = false;
        if (!s_cjModelBuilt) {
            if (ped->GetModelIndex() != 0)
                ped->SetModelIndex(0);
            CPedClothesDesc *clothes = ped->GetPlayerData()->m_pClothes;
            clothes->SetTextureAndModel("vest", "vest", CLOTHES_TEX_SHIRT);
            clothes->SetTextureAndModel("goatee", "head", CLOTHES_TEX_HEAD);
            clothes->SetTextureAndModel("jeansdenim", "jeans", CLOTHES_TEX_TROUSERS);
            clothes->SetTextureAndModel("sneakerbincblk", "sneaker", CLOTHES_TEX_SHOES);
            GTASA_TRACE("samp", "CClothes::RebuildPlayer(0) start");
            CClothes::RebuildPlayer(ped, false);
            GTASA_TRACE("samp", "CClothes::RebuildPlayer(0) done");
            ped = FindPlayerPed();
            if (!ped)
                return 0;
            s_cjModelBuilt = true;
        }
    }

    GTASA_TRACEF("samp", "SetModelIndex(%d) start", model);
    ped->SetModelIndex(model);
    GTASA_TRACEF("samp", "SetModelIndex(%d) done", model);
    ped->ClearWeapons();
    for (int i = 0; i < 3; ++i) {
        int weapon = info->weapons[i];
        if (weapon > 0 && weapon < 47) {
            UInt32 ammo = info->ammo[i] < 0 ? 0 : static_cast<UInt32>(info->ammo[i]);
            ped->GiveWeapon(static_cast<eWeaponType>(weapon), ammo, false);
        }
    }

    CVector pos(info->x, info->y, info->z);
    GTASA_TRACE("samp", "CStreaming::LoadScene(pos) start");
    CStreaming::LoadScene(pos);
    GTASA_TRACE("samp", "CStreaming::LoadScene(pos) done");

    ped->Teleport(pos, false);
    float heading = info->rotation * 3.14159265f / 180.0f;
    ped->SetCurrentHeading(heading);
    ped->SetDesiredHeading(heading);
    ped->SetOrientation(0.0f, 0.0f, heading);
    ped->SetHeading(heading);
    ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
    ped->m_nHealth = 100.0f;
    ped->m_nArmour = 0.0f;
    ped->CheatWantedLevel(0);
    ped->SetInitialState(false);

    CTheScripts::ClearSpaceForMissionEntity(pos, ped);
    CWorld::Players[CWorld::PlayerInFocus].PlayerState = CPlayerInfo::PLAYERSTATE_PLAYING;
    CPad::GetPad(CWorld::PlayerInFocus)->DisablePlayerControls = 0;

    TheCamera.Restore();
    TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
    TheCamera.RestoreWithJumpCut();

    fprintf(stderr,
            "samp: spawned local player model=%d team=%d at %.2f %.2f %.2f rot=%.2f\n",
            model, info->team, info->x, info->y, info->z, info->rotation);
    GTASA_TRACEF("samp", "spawn completed: model=%d pos=%.1f %.1f %.1f", model, info->x, info->y, info->z);
    return 1;
}

// ---- local player on-foot sync (packet 207) --------------------------------

namespace {

// Same component conversion as SampSourceClone GameMatrixComponentsToQuaternion
// (util.cpp): right, up, at basis to w, x, y, z.
void SampMatrixComponentsToQuaternion(float m00, float m01, float m02, float m10, float m11,
                                      float m12, float m20, float m21, float m22, float *w, float *x,
                                      float *y, float *z)
{
    float term = m00 + m11 + m22 + 1.0f;
    if (term < 0.0f)
        term = 0.0f;
    float qw = sqrtf(term) * 0.5f;
    term = m00 + 1.0f - m11 - m22;
    if (term < 0.0f)
        term = 0.0f;
    float qx = sqrtf(term) * 0.5f;
    term = 1.0f - m00 + m11 - m22;
    if (term < 0.0f)
        term = 0.0f;
    float qy = sqrtf(term) * 0.5f;
    term = 1.0f - m00 - m11 + m22;
    if (term < 0.0f)
        term = 0.0f;
    float qz = sqrtf(term) * 0.5f;
    *w = qw;
    *x = (m21 - m12) < 0.0f ? -qx : qx;
    *y = (m02 - m20) < 0.0f ? -qy : qy;
    *z = (m10 - m01) < 0.0f ? -qz : qz;
}

}  // namespace

extern "C" int PortSampGameReadLocalSync(PortSampLocalSync *out)
{
    if (!out)
        return 0;
    if (!CStreaming::IsInitialised())
        return 0;
    CPlayerPed *ped = FindPlayerPed();
    if (!ped)
        return 0;
    CVector pos = ped->GetPosition();
    CMatrix &mat = ped->GetMatrix();
    out->x = pos.x;
    out->y = pos.y;
    out->z = pos.z;
    SampMatrixComponentsToQuaternion(mat.xx, mat.yx, mat.zx, mat.xy, mat.yy, mat.zy, mat.xz,
                                     mat.yz, mat.zz, &out->qw, &out->qx, &out->qy, &out->qz);
    CVector speed = ped->GetMoveSpeed();
    out->vx = speed.x;
    out->vy = speed.y;
    out->vz = speed.z;
    float health = ped->GetHealth();
    float armour = ped->GetArmour();
    out->health = (int)(health < 0.0f ? 0.0f : (health > 100.0f ? 100.0f : health));
    out->armour = (int)(armour < 0.0f ? 0.0f : (armour > 100.0f ? 100.0f : armour));
    int weapon = (int)ped->GetWeapon()->GetWeaponType();
    if (weapon < 0 || weapon > 46)
        weapon = 0;
    out->weapon = weapon;
    out->specialAction = 0;
    return 1;
}

extern "C" void PortSampGameSetWantedLevel(int level)
{
    if (level < 0)
        level = 0;
    if (level > 6)
        level = 6;
    CGame::SetWantedLevel(static_cast<uint8>(level));
    GTASA_TRACEF("samp", "wanted level -> %d", level);
}

// ---- server weapons for the local player ---------------------------------

extern "C" void PortSampGameGiveWeapon(int weapon, int ammo)
{
    CPlayerPed *ped = FindPlayerPed();
    if (!ped)
        return;
    if (weapon <= 0 || weapon >= 47)
        return;
    if (ammo < 0)
        ammo = 0;
    ped->GiveWeapon(static_cast<eWeaponType>(weapon), static_cast<UInt32>(ammo), false);
    fprintf(stderr, "samp: GiveWeapon %d ammo %d\n", weapon, ammo);
    GTASA_TRACEF("samp", "weapon given: %d ammo %d", weapon, ammo);
}

extern "C" void PortSampGameResetWeapons(void)
{
    CPlayerPed *ped = FindPlayerPed();
    if (!ped)
        return;
    ped->ClearWeapons();
    fprintf(stderr, "samp: ResetPlayerWeapons\n");
}

extern "C" void PortSampGameSetArmedWeapon(int weapon)
{
    CPlayerPed *ped = FindPlayerPed();
    if (!ped || weapon < 0 || weapon > 46)
        return;
    ped->SetCurrentWeapon(static_cast<eWeaponType>(weapon));
}

// ---- remote players, NPCs and vehicles -----------------------------------

namespace {

enum { kRemoteSlots = 64 };

struct RemoteVehicleSlot {
    CVehicle *vehicle;
    int id;
    int model;
    int requestedModel;
    unsigned int requestFrame;
    float x, y, z;
    float qw, qx, qy, qz;
    unsigned int seen;
};

struct RemotePedSlot {
    CPed *ped;
    int id;
    int model;
    int requestedModel;
    unsigned int requestFrame;
    int vehicle;
    float x, y, z;
    float qw, qx, qy, qz;
    unsigned int seen;
};

RemoteVehicleSlot g_remoteVehicleSlots[kRemoteSlots];
RemotePedSlot g_remotePedSlots[kRemoteSlots];
unsigned int g_remoteFrame = 0;

void ApplyRemoteMatrix(CEntity *entity, float x, float y, float z, float qw, float qx,
                       float qy, float qz)
{
    CMatrix mat;
    mat.SetTranslate(x, y, z);
    CQuaternion q;
    q.x = qx;
    q.y = qy;
    q.z = qz;
    q.w = qw;
    q.Normalise();
    mat.SetRotate(q);
    entity->SetMatrix(mat);
}

CVehicle *CreateRemoteVehicle(int model, float x, float y, float z)
{
    CBaseModelInfo *base = CModelInfo::GetModelInfo(model);
    if (!base)
        return NULL;
    CVehicleModelInfo *modelInfo = static_cast<CVehicleModelInfo *>(base);
    CVehicle *vehicle = NULL;
    switch (modelInfo->GetVehicleClass()) {
    case VEHICLE_TYPE_MONSTERTRUCK:
        vehicle = new CMonsterTruck(model, RANDOM_VEHICLE);
        break;
    case VEHICLE_TYPE_QUADBIKE:
        vehicle = new CQuadBike(model, RANDOM_VEHICLE);
        break;
    case VEHICLE_TYPE_HELI:
        vehicle = new CHeli(model, RANDOM_VEHICLE);
        break;
    case VEHICLE_TYPE_PLANE:
        vehicle = new CPlane(model, RANDOM_VEHICLE);
        break;
    case VEHICLE_TYPE_BIKE:
        vehicle = new CBike(model, RANDOM_VEHICLE);
        break;
    case VEHICLE_TYPE_BMX:
        vehicle = new CBmx(model, RANDOM_VEHICLE);
        break;
    case VEHICLE_TYPE_TRAILER:
        vehicle = new CTrailer(model, RANDOM_VEHICLE);
        break;
    case VEHICLE_TYPE_BOAT:
        vehicle = new CBoat(model, RANDOM_VEHICLE);
        break;
    default:
        vehicle = new CAutomobile(model, RANDOM_VEHICLE, true);
        break;
    }
    if (!vehicle)
        return NULL;
    vehicle->SetPosition(x, y, z);
    vehicle->SetOrientation(0.0f, 0.0f, 0.0f);
    vehicle->SetStatus(STATUS_ABANDONED);
    vehicle->SetCarDoorLocks(CARLOCK_UNLOCKED);
    CWorld::Add(vehicle);
    return vehicle;
}

}  // namespace

extern "C" void PortSampGameApplyRemote(const PortSampRemotePlayer *players, int playerCount,
                                         const PortSampRemoteVehicle *vehicles, int vehicleCount)
{
    if (!CStreaming::IsInitialised() || !FindPlayerPed())
        return;
    ++g_remoteFrame;
    if (g_remoteFrame == 0)
        g_remoteFrame = 1;

    // Vehicles first: peds in a vehicle are shown by the vehicle itself.
    for (int i = 0; i < vehicleCount; ++i) {
        const PortSampRemoteVehicle &in = vehicles[i];
        if (!in.active || in.model < 400 || in.model > 611)
            continue;
        int slot = -1;
        for (int s = 0; s < kRemoteSlots; ++s) {
            if (g_remoteVehicleSlots[s].id == in.id && g_remoteVehicleSlots[s].vehicle) {
                slot = s;
                break;
            }
            if (slot < 0 && !g_remoteVehicleSlots[s].vehicle)
                slot = s;
        }
        if (slot < 0)
            continue;
        RemoteVehicleSlot &entry = g_remoteVehicleSlots[slot];
        if (!entry.vehicle || entry.id != in.id || entry.model != in.model) {
            if (entry.vehicle) {
                CWorld::Remove(entry.vehicle);
                delete entry.vehicle;
                entry.vehicle = NULL;
            }
            if (!CStreaming::HasModelLoaded(in.model)) {
                // Ask the streaming thread once, then wait for a later frame.
                // Never block the game thread waiting for a disk read.
                if (entry.requestedModel != in.model ||
                    g_remoteFrame - entry.requestFrame > 120) {
                    entry.requestedModel = in.model;
                    entry.requestFrame = g_remoteFrame;
                    CStreaming::RequestModel(in.model,
                                             STRFLAG_DONTDELETE | STRFLAG_PRIORITY_LOAD);
                    if (g_remoteFrame < 64)
                        fprintf(stderr, "samp: request vehicle model %d for id=%d\n", in.model,
                                in.id);
                }
                continue;
            }
            entry.vehicle = CreateRemoteVehicle(in.model, in.x, in.y, in.z);
            entry.id = in.id;
            entry.model = in.model;
            if (!entry.vehicle)
                continue;
            fprintf(stderr, "samp: remote vehicle created id=%d model=%d\n", in.id, in.model);
        }
        entry.x = in.x;
        entry.y = in.y;
        entry.z = in.z;
        entry.qw = in.qw;
        entry.qx = in.qx;
        entry.qy = in.qy;
        entry.qz = in.qz;
        entry.seen = g_remoteFrame;
        ApplyRemoteMatrix(entry.vehicle, entry.x, entry.y, entry.z, entry.qw, entry.qx, entry.qy,
                          entry.qz);
        entry.vehicle->SetMoveSpeed(0.0f, 0.0f, 0.0f);
        entry.vehicle->SetTurnSpeed(0.0f, 0.0f, 0.0f);
    }
    for (int s = 0; s < kRemoteSlots; ++s) {
        RemoteVehicleSlot &entry = g_remoteVehicleSlots[s];
        if (entry.vehicle && entry.seen != g_remoteFrame) {
            CWorld::Remove(entry.vehicle);
            delete entry.vehicle;
            fprintf(stderr, "samp: remote vehicle removed id=%d\n", entry.id);
            entry.vehicle = NULL;
            entry.id = -1;
            entry.model = 0;
        }
    }

    // On-foot players and NPCs.
    for (int i = 0; i < playerCount; ++i) {
        const PortSampRemotePlayer &in = players[i];
        if (!in.active || in.vehicle >= 0 || in.model < 1 || in.model > 311)
            continue;
        int slot = -1;
        for (int s = 0; s < kRemoteSlots; ++s) {
            if (g_remotePedSlots[s].id == in.id && g_remotePedSlots[s].ped) {
                slot = s;
                break;
            }
            if (slot < 0 && !g_remotePedSlots[s].ped)
                slot = s;
        }
        if (slot < 0)
            continue;
        RemotePedSlot &entry = g_remotePedSlots[slot];
        if (!entry.ped || entry.id != in.id || entry.model != in.model) {
            if (entry.ped) {
                CPopulation::RemovePed(entry.ped);
                entry.ped = NULL;
            }
            if (!CStreaming::HasModelLoaded(in.model)) {
                if (entry.requestedModel != in.model ||
                    g_remoteFrame - entry.requestFrame > 120) {
                    entry.requestedModel = in.model;
                    entry.requestFrame = g_remoteFrame;
                    CStreaming::RequestModel(in.model,
                                             STRFLAG_DONTDELETE | STRFLAG_PRIORITY_LOAD);
                }
                continue;
            }
            CPed *ped = new CCivilianPed(PEDTYPE_CIVMALE, static_cast<UInt32>(in.model));
            if (!ped)
                continue;
            ped->SetCharCreatedBy(MISSION_CHAR);
            ped->SetPosition(in.x, in.y, in.z);
            ped->SetOrientation(0.0f, 0.0f, 0.0f);
            CWorld::Add(ped);
            entry.ped = ped;
            entry.id = in.id;
            entry.model = in.model;
            fprintf(stderr, "samp: remote ped created id=%d model=%d\n", in.id, in.model);
        }
        entry.x = in.x;
        entry.y = in.y;
        entry.z = in.z;
        entry.qw = in.qw;
        entry.qx = in.qx;
        entry.qy = in.qy;
        entry.qz = in.qz;
        entry.vehicle = in.vehicle;
        entry.seen = g_remoteFrame;
        ApplyRemoteMatrix(entry.ped, entry.x, entry.y, entry.z, entry.qw, entry.qx, entry.qy,
                          entry.qz);
        entry.ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
    }
    for (int s = 0; s < kRemoteSlots; ++s) {
        RemotePedSlot &entry = g_remotePedSlots[s];
        if (entry.ped && entry.seen != g_remoteFrame) {
            CPopulation::RemovePed(entry.ped);
            fprintf(stderr, "samp: remote ped removed id=%d\n", entry.id);
            entry.ped = NULL;
            entry.id = -1;
            entry.model = 0;
        }
    }
}
