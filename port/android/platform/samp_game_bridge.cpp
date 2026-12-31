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
#include "FrontEnd/Frontend.h"
#include "Control/script.h"
#include "Renderer/Streaming.h"
#include "ModelInfo/ModelInfo.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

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

extern "C" void PortSampGameSetWantedLevel(int level)
{
    if (level < 0)
        level = 0;
    if (level > 6)
        level = 6;
    CGame::SetWantedLevel(static_cast<uint8>(level));
    GTASA_TRACEF("samp", "wanted level -> %d", level);
}
