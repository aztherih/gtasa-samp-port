// SA-MP P4 game bridge. Called on the game thread from PortSampTick when the
// network thread reports that RPC 139 (PlayerInit) arrived.
//
// Minimal for P4: put the local player at a fixed spawn point with full
// health and no wanted level, and enable the HUD. No player or vehicle sync.

#include "Core/World.h"
#include "Core/player.h"
#include "Peds/PlayerPed.h"
#include "FrontEnd/Frontend.h"
#include "Control/script.h"

#include <stdio.h>

extern "C" int PortSampGameSpawnPlayer(void)
{
    CPlayerPed *ped = FindPlayerPed();
    CTheScripts::bDisplayHud = true;
    FrontEndMenuManager.m_PrefsDisplayHud = true;

    if (!ped)
        return 0;

    CVector pos(2495.0f, -1692.0f, 13.5f);  // Grove Street, Los Santos
    CTheScripts::ClearSpaceForMissionEntity(pos, ped);
    ped->Teleport(pos, false);
    ped->SetHeading(0.0f);
    ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
    ped->m_nHealth = 100.0f;
    ped->m_nArmour = 0.0f;
    ped->CheatWantedLevel(0);
    CWorld::Players[CWorld::PlayerInFocus].PlayerState = CPlayerInfo::PLAYERSTATE_PLAYING;

    fprintf(stderr, "samp: spawned local player at %.1f %.1f %.1f, HUD enabled\n", pos.x, pos.y,
            pos.z);
    return 1;
}
