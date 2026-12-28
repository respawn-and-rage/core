#include "ERLobbyProbe.h"
#include "EROnline.h"
#include "ERNetDriverEOS.h"
#include "ERPlayerController.h"
#include "ERCharacter.h"
#include "ERMatch.h"
#include "ERMenuScene.h"
#include "ERPostureMesh.h"
#include "ERSkull.h"
#include "ERServerSettings.h"
#include "ERGameplayMessages.h"
#include "Animation/AnimInstance.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ERMapCatalog.h"
#include "ERWeapon.h"
#include "ERBlockRoom.h"
#include "ERProceduralMap.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "Misc/ConfigCacheIni.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SEditableTextBox.h"

AERLobbyProbe::AERLobbyProbe() { bReplicates = true; bAlwaysRelevant = true; PrimaryActorTick.bCanEverTick = true; }
void AERLobbyProbe::Check(bool Value, const TCHAR* Label)
{
    Failed |= !Value;
    UE_LOG(LogTemp, Display, TEXT("ER_LOBBY_%s %s"), Value ? TEXT("PASS") : TEXT("FAIL"), Label);
}
void AERLobbyProbe::SampleMenuScene(const AERPlayerController& PC)
{
    auto* Scene = Cast<AERMenuScene>(PC.GetViewTarget());
    Check(Scene && (!GalleryScene.IsValid() || GalleryScene.Get() == Scene), TEXT("menu_scene_persists_across_pages"));
    GalleryStillOperators.Reset();
    if (!Scene) return;
    GalleryScene = Scene;
    TInlineComponentArray<UERPostureMesh*> Operators(Scene, true);
    TSet<const USkeletalMesh*> WeaponMeshes;
    int32 Kneeling = 0, Scoped = 0, AimingOutward = 0, BotAimGraphs = 0;
    for (auto* OperatorMesh : Operators)
    {
        const auto* Pawn = Cast<AERMenuPosePawn>(OperatorMesh->GetOwner());
        if (const auto* Anim = OperatorMesh->GetAnimInstance();
            Pawn && Pawn->GetController() && Anim && Anim->IsA(OperatorMesh->PreviewAppearance.AnimationClass))
            ++BotAimGraphs;
        Kneeling += OperatorMesh->bPreviewKneeling ? 1 : 0;
        if (OperatorMesh->bPreviewScoped && OperatorMesh->bPreviewKneeling &&
            OperatorMesh->PreviewWeapon && OperatorMesh->PreviewWeapon->ScopeMode == 2)
            ++Scoped;
        if (OperatorMesh->PreviewBreathPeriod > 0 && OperatorMesh->DoesSocketExist(TEXT("spine_02")))
            GalleryStillOperators.Add(OperatorMesh,
                OperatorMesh->GetSocketTransform(TEXT("spine_02"), RTS_Component).GetRotation());
        for (const auto& Part : OperatorMesh->GetAttachChildren())
            if (const auto* WeaponPart = Cast<USkeletalMeshComponent>(Part.Get());
                WeaponPart && WeaponPart->GetAttachSocketName() == TEXT("ER_Palm_R") && WeaponPart->GetSkeletalMeshAsset())
            {
                WeaponMeshes.Add(WeaponPart->GetSkeletalMeshAsset());
                if (OperatorMesh->PreviewAimTarget.IsSet())
                {
                    const FVector Target = OperatorMesh->PreviewAimTarget.GetValue();
                    const FVector Direction = (Target - WeaponPart->GetComponentLocation()).GetSafeNormal();
                    if (FVector::DotProduct(Scene->GetActorForwardVector(), Direction) < -.5 &&
                        FVector::DotProduct(WeaponPart->GetForwardVector(), Direction) > .995)
                        ++AimingOutward;
                }
            }
    }
    Check(GalleryStillOperators.Num() == 4, TEXT("menu_four_breathing_operators"));
    Check(WeaponMeshes.Num() == 4, TEXT("menu_four_distinct_weapon_meshes"));
    Check(Kneeling == 2 && Scoped == 1, TEXT("menu_two_standing_and_two_kneeling"));
    Check(AimingOutward == 4, TEXT("menu_all_weapons_aim_out_of_the_set"));
    Check(BotAimGraphs == 4, TEXT("menu_all_operators_use_bot_aim_graph"));
}

void AERLobbyProbe::CheckMenuSceneMotion()
{
    for (auto It = GalleryStillOperators.CreateIterator(); It; ++It)
    {
        const auto* OperatorMesh = It.Key().Get();
        if (OperatorMesh && It.Value().AngularDistance(
            OperatorMesh->GetSocketTransform(TEXT("spine_02"), RTS_Component).GetRotation()) > FMath::DegreesToRadians(.15))
            It.RemoveCurrent();
    }
}

void AERLobbyProbe::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
#if !UE_BUILD_SHIPPING
    auto* GI = GetGameInstance<UERGameInstance>();
    auto* PC = Cast<AERPlayerController>(GetWorld()->GetFirstPlayerController());
    if (!GI || !PC || !PC->IsLocalController()) return;
    if (FParse::Param(FCommandLine::Get(), TEXT("ERWindowInputProbe")))
    {
        const double Now = FPlatformTime::Seconds();
        if (GetWorld()->GetTimeSeconds() < 3 || Now < Deadline) return;
        auto* Viewport = GetWorld()->GetGameViewport();
        auto& Slate = FSlateApplication::Get();
        if (Phase == 0)
        {
            Check(PC->bInputWindowActive && !PC->bPendingWindowInput, TEXT("startup_foreground_input_settled"));
#if PLATFORM_MAC
            Check(Viewport->GetWindow()->GetWindowMode() == EWindowMode::Fullscreen, TEXT("mac_fullscreen_exclusive"));
#endif
            Check(PC->bMenuOpen && PC->bShowMouseCursor && !Viewport->Viewport->HasMouseCapture(), TEXT("startup_menu_releases_mouse"));
            // Reproduce a late viewport activation without changing size or focus.
            const auto GameWidget = Viewport->GetGameViewportWidget();
            FWidgetPath Path;
            Check(GameWidget && Slate.GeneratePathToWidgetUnchecked(GameWidget.ToSharedRef(), Path) &&
                Slate.GetCursorUser()->SetCursorCaptor(GameWidget.ToSharedRef(), Path) && Viewport->Viewport->HasMouseCapture(),
                TEXT("simulate_late_viewport_capture"));
            Phase = 7; Deadline = Now + 1;
        }
        else if (Phase == 7)
        {
            Check(!Viewport->Viewport->HasMouseCapture(), TEXT("menu_recovers_without_resize"));
            if (const auto Play = PC->MenuFocusWidget.Pin())
            {
                const FGeometry& Geometry = Play->GetCachedGeometry();
                const FVector2f Point = Geometry.LocalToAbsolute(Geometry.GetLocalSize() * .5f);
                const auto Pointer = [&](FKey Key)
                {
                    return FPointerEvent(FSlateApplication::CursorPointerIndex, Point, Point,
                        Slate.GetPressedMouseButtons(), Key, 0.f, FModifierKeysState());
                };
                Slate.ProcessMouseMoveEvent(Pointer(EKeys::Invalid));
                Slate.ProcessMouseButtonDownEvent(Viewport->GetWindow()->GetNativeWindow(), Pointer(EKeys::LeftMouseButton));
                Slate.ProcessMouseButtonUpEvent(Pointer(EKeys::LeftMouseButton));
            }
            Check(PC->MenuPage == 1, TEXT("fullscreen_click_opens_play_offline"));
            PC->ERMenu(5);
            Phase = 1; Deadline = Now + 1;
        }
        else if (Phase == 1)
        {
            Check(PC->NameBox.IsValid(), TEXT("settings_name_widget_available"));
            if (PC->NameBox.IsValid()) Slate.SetKeyboardFocus(PC->NameBox);
            Phase = 2; Deadline = Now + 1;
        }
        else if (Phase == 2)
        {
            Check(PC->NameBox.IsValid() && (PC->NameBox->HasKeyboardFocus() || PC->NameBox->HasFocusedDescendants()), TEXT("stable_menu_preserves_text_focus"));
            PC->ShowMenu(false);
            Phase = 3; Deadline = Now + 1;
        }
        else if (Phase == 3)
        {
            Check(!PC->bShowMouseCursor && Viewport->Viewport->HasMouseCapture(), TEXT("game_captures_mouse_without_click"));
            Slate.ReleaseAllPointerCapture();
            Check(!Viewport->Viewport->HasMouseCapture(), TEXT("simulate_lost_game_capture"));
            Phase = 4; Deadline = Now + 1;
        }
        else if (Phase == 4)
        {
            Check(Viewport->Viewport->HasMouseCapture(), TEXT("game_recovers_lost_capture_without_click"));
            PC->ShowMenu(true);
            PC->ApplyDisplaySize(60);
            Phase = 5; Deadline = Now + 2;
        }
        else if (Phase == 5)
        {
            Check(PC->bInputWindowActive && !PC->bPendingWindowInput && PC->bShowMouseCursor &&
                !Viewport->Viewport->HasMouseCapture(), TEXT("resized_menu_releases_mouse"));
            Check(Viewport->GetWindow()->GetWindowMode() == EWindowMode::Windowed, TEXT("windowed_mode_restored"));
            PC->ApplyDisplaySize(100);
            Phase = 6; Deadline = Now + 3;
        }
        else
        {
#if PLATFORM_MAC
            Check(Viewport->GetWindow()->GetWindowMode() == EWindowMode::Fullscreen, TEXT("mac_fullscreen_reentered"));
#endif
            Check(PC->bInputWindowActive && !PC->bPendingWindowInput && PC->bShowMouseCursor &&
                !Viewport->Viewport->HasMouseCapture(), TEXT("fullscreen_menu_recovers_input"));
            UE_LOG(LogTemp, Display, TEXT("ER_WINDOW_INPUT_COMPLETE result=%s"), Failed ? TEXT("FAIL") : TEXT("PASS"));
            FPlatformMisc::RequestExitWithStatus(false, Failed ? 1 : 0);
        }
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("EROnlineUnconfiguredProbe")))
    {
        if (GetWorld()->GetTimeSeconds() < 2 || Phase) return;
        Phase = 1;
        auto* Online = GI->GetSubsystem<UEROnline>();
        if (GetNetMode() == NM_Standalone)
        {
            Online->Host();
            Check(!Online->IsBusy() && !Online->IsOnline() && Online->Status.Contains(TEXT("not configured")), TEXT("unconfigured_online_host_fails_without_travel"));
            Online->Search();
            Check(!Online->IsBusy() && Online->Results.IsEmpty() && Online->Status.Contains(TEXT("not configured")), TEXT("unconfigured_online_search_is_actionable"));
            Online->Cancel();
            Check(!Online->IsBusy() && Online->Status.IsEmpty(), TEXT("online_cancel_restores_idle"));
            if (Failed) { FPlatformMisc::RequestExitWithStatus(false, 1); return; }
            GI->StartLANServer();
        }
        else
        {
            auto* Driver = Cast<UERNetDriverEOS>(GetWorld()->GetNetDriver());
            Check(Driver && Driver->bIsPassthrough, TEXT("lan_host_uses_ip_with_eos_plugin_enabled"));
            Check(!Online->IsOnline() && !GetWorld()->GetGameState<AERGameState>()->bOnline, TEXT("lan_has_no_eos_dependency"));
            UE_LOG(LogTemp, Display, TEXT("ER_ONLINE_UNCONFIGURED_COMPLETE result=%s"), Failed ? TEXT("FAIL") : TEXT("PASS"));
            FPlatformMisc::RequestExitWithStatus(false, Failed ? 1 : 0);
        }
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("ERSettingsWrite")) || FParse::Param(FCommandLine::Get(), TEXT("ERSettingsRead")))
    {
        if (GetWorld()->GetTimeSeconds() < 2 || Phase) return;
        Phase = 1;
        const bool Write = FParse::Param(FCommandLine::Get(), TEXT("ERSettingsWrite"));
        auto* Settings = GEngine->GetGameUserSettings();
        if (Write)
        {
            Check(Settings->GetFullscreenMode() == EWindowMode::WindowedFullscreen, TEXT("first_launch_fullscreen"));
#if PLATFORM_MAC && !UE_BUILD_SHIPPING
            Check(!GI->HedgehogWSIAtStartup() && !GI->HedgehogWSINextLaunch(), TEXT("hedgehog_defaults_off"));
            GI->SetHedgehogWSINextLaunch(true);
            Check(!GI->HedgehogWSIAtStartup() && GI->HedgehogWSINextLaunch(), TEXT("hedgehog_enable_deferred"));
#endif
            PC->ApplyDisplaySize(60);
            GI->SetSoundVolume(.67f); GI->SetMusicVolume(.27f); GI->SaveMusicVolume();
            GI->SetMouseSensitivity(.36f); GI->SaveMouseSensitivity();
            GI->MaxPlayers = 23; GI->SaveServerSettings();
            GI->LocalName = TEXT("Saved Recruit"); GI->PlayerTeam = 1; GI->SaveProfile();
        }
        else
        {
            Check(GI->MaxPlayers == 23, TEXT("server_capacity_survives_restart"));
            Check(Settings->GetFullscreenMode() == EWindowMode::Windowed, TEXT("saved_window_mode_restored"));
#if PLATFORM_MAC && !UE_BUILD_SHIPPING
            Check(GI->HedgehogWSIAtStartup() && GI->HedgehogWSINextLaunch(), TEXT("hedgehog_enabled_after_restart"));
            GI->SetHedgehogWSINextLaunch(false);
            Check(GI->HedgehogWSIAtStartup() && !GI->HedgehogWSINextLaunch(), TEXT("hedgehog_disable_deferred"));
#endif
            const auto Display = PC->GetDisplayResolution();
            Check(Settings->GetScreenResolution() == FIntPoint(FMath::RoundToInt(Display.X * .6f), FMath::RoundToInt(Display.Y * .6f)), TEXT("saved_resolution_restored"));
            Check(FMath::IsNearlyEqual(GI->GetSoundVolume(), .67f) && FMath::IsNearlyEqual(GI->GetMusicVolume(), .27f), TEXT("sound_settings_survive_restart"));
            Check(FMath::IsNearlyEqual(GI->GetMouseSensitivity(), .36f), TEXT("input_settings_survive_restart"));
            Check(GI->LocalName == TEXT("Saved Recruit") && GI->PlayerTeam == 1, TEXT("profile_survives_restart"));
        }
        UE_LOG(LogTemp, Display, TEXT("ER_SETTINGS_COMPLETE %s result=%s ini=%s"), Write ? TEXT("write") : TEXT("read"), Failed ? TEXT("FAIL") : TEXT("PASS"), *GGameUserSettingsIni);
        FPlatformMisc::RequestExitWithStatus(false, Failed ? 1 : 0);
        return;
    }
    const double GalleryTime = GetWorld()->GetTimeSeconds();
    if (FParse::Param(FCommandLine::Get(), TEXT("ERMenuGallery")))
    {
        if (GalleryTime < 3) return;
        if (GetNetMode() == NM_ListenServer)
        {
            if (Phase == 0) { PC->ERMenu(0); SampleMenuScene(*PC); Phase = 1; Deadline = GalleryTime + 3; }
            else if (Phase == 1)
            {
                CheckMenuSceneMotion();
                if (GalleryTime > Deadline)
                {
                    Check(GalleryStillOperators.IsEmpty(), TEXT("menu_breathing_during_lobby"));
                    FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("Screenshots/Menu/lobby.png"), true, false);
                    Phase = 2; Deadline = GalleryTime + 2;
                }
            }
            else if (Phase == 2 && GalleryTime > Deadline)
            {
                UE_LOG(LogTemp, Display, TEXT("ER_MENU_GALLERY_COMPLETE result=%s"), Failed ? TEXT("FAIL") : TEXT("PASS"));
                FPlatformMisc::RequestExitWithStatus(false, Failed ? 1 : 0);
            }
            return;
        }
        static const int32 Pages[] = {0, 7, 1, 2, 4, 5, 6, 3};
        static const TCHAR* Names[] = {TEXT("home"),TEXT("credits"),TEXT("offline"),TEXT("server"),TEXT("setup"),TEXT("character"),TEXT("equipment"),TEXT("search")};
        const int32 Index = Phase / 2;
        if (Index >= UE_ARRAY_COUNT(Pages))
        {
            if (Failed) { FPlatformMisc::RequestExitWithStatus(false, 1); return; }
            GI->CancelLANSearch(); GI->StartLANServer(); return;
        }
        if (Phase % 2 == 0 && GalleryTime >= Deadline)
        {
            if (Pages[Index] == 2) GI->AlphaBots = GI->OmegaBots = 0;
            PC->ERMenu(Pages[Index]); SampleMenuScene(*PC); ++Phase; Deadline = GalleryTime + 3;
        }
        else if (Phase % 2 == 1)
        {
            CheckMenuSceneMotion();
            if (GalleryTime < Deadline) return;
            Check(GalleryStillOperators.IsEmpty(), TEXT("menu_breathing_during_page"));
            FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / (FString(TEXT("Screenshots/Menu/")) + Names[Index] + TEXT(".png")), true, false);
            ++Phase; Deadline = GalleryTime + 1;
        }
        return;
    }
    const bool bSkullHuntProbe = FParse::Param(FCommandLine::Get(), TEXT("ERSkullHuntProbe"));
    const bool Host = FParse::Param(FCommandLine::Get(), TEXT("ERLobbyProbeHost"));
    const bool Timeout = FParse::Param(FCommandLine::Get(), TEXT("ERLobbyProbeTimeout"));
    int32 VotedMap = 2; FParse::Value(FCommandLine::Get(), TEXT("ERLobbyProbeMap="), VotedMap);
    int32 Client = 0; FParse::Value(FCommandLine::Get(), TEXT("ERLobbyProbeClient="), Client);
    const double Now = GetWorld()->GetTimeSeconds();
    auto* GS = GetWorld()->GetGameState<AERGameState>();
    if (Now < 1 || !GS) return;
    if (PC->IsMenuLevel() && GetNetMode() == NM_Standalone)
    {
        if (Phase == 0)
        {
            Phase = 1;
            GI->LocalName = Host ? TEXT("LobbyHost") : FString::Printf(TEXT("LobbyClient%d"), Client);
            if (Host) { if(FParse::Param(FCommandLine::Get(),TEXT("ERMapSizingLobbyTest")))GI->ServerRules.Set("Map.ExpectedTeamSize",3); GI->AlphaBots = bSkullHuntProbe ? 0 : 1; GI->OmegaBots = 0; GI->StartLANServer(); }
            else
            {
                FString DirectPort;
                if (FParse::Value(FCommandLine::Get(), TEXT("ERLobbyProbeDirectPort="), DirectPort))
                {
                    auto* Online = GI->GetSubsystem<UEROnline>();
                    Online->ConnectDirect(TEXT("localhost?Name=Injected"), DirectPort, false);
                    Check(!Online->IsOnline() && Online->Status.Contains(TEXT("valid hostname")), TEXT("direct_rejects_travel_options"));
                    Online->ConnectDirect(TEXT("localhost"), TEXT("65536"), false);
                    Check(!Online->IsOnline() && Online->Status.Contains(TEXT("65535")), TEXT("direct_rejects_invalid_port"));
                    Online->ConnectDirect(Client == 1 ? TEXT("localhost") : TEXT("127.0.0.1"), DirectPort, false);
                    Check(Online->IsOnline(), TEXT("direct_travel_requested"));
                }
                else if (FParse::Param(FCommandLine::Get(), TEXT("ERBrowserJoin"))) PC->ERMenu(3);
                else GI->FindLANServer();
            }
        }
        auto* BrowserOnline = GI->GetSubsystem<UEROnline>();
        const bool bBrowse = FParse::Param(FCommandLine::Get(), TEXT("ERBrowserJoin"));
        if (!Host && !Timeout && (!bBrowse || Client == 2 || !BrowserOnline->IsBusy()))
        {
            // Exercise a choice both before and after the EOS callback. Never
            // join a real Internet result from this local test.
            const auto* Local = BrowserOnline->Browser.Servers().FindByPredicate([](const auto& Row) { return Row.IsLAN(); });
            if (Local)
            {
                if (bBrowse) Check(GI->IsSearchingLAN(), TEXT("browser_selects_lan"));
                BrowserOnline->JoinServer(Local->Id);
            }
        }
        if (Timeout && Phase == 1 && !GI->IsSearchingLAN())
        {
            Check(GI->LastError.Contains(TEXT("30 seconds")), TEXT("discovery_timeout_has_actionable_status"));
            Phase = 99;
            FPlatformMisc::RequestExitWithStatus(false, Failed ? 1 : 0);
        }
        return;
    }
    if (GS->bLobby)
    {
        if (!PC->GetPlayerState<AERPlayerState>()) return;
        if(FParse::Param(FCommandLine::Get(),TEXT("ERMapSizingLobbyTest")) && !GS->ServerRules.Ready)return;
        if (Phase == 0)
        {
            Check(!PC->GetPawn(), TEXT("lobby_has_no_gameplay_pawn"));
            PC->ServerSetName(Host ? TEXT("LobbyHost") : FString::Printf(TEXT("LobbyClient%d"), Client));
            PC->ServerLobbyTeam(Host ? 0 : 1);
            // Ordinary sessions choose a preset kit; per-item RPCs are ERLegacyArsenal fixtures only.
            PC->ServerSetLoadout(FName(TEXT("marksman")), FName(TEXT("defense")));
            PC->ServerMapVote(0, 0);
            Check(GS->MapOptions.IsEmpty() && PC->GetPlayerState<AERPlayerState>()->MapVote == INDEX_NONE,
                TEXT("lobby_map_vote_blocked"));
            if (bSkullHuntProbe) PC->ServerLobbyMatchModeVote(int32(Host || Client == 1 ? EERMatchMode::SkullHunt : EERMatchMode::TeamDeathmatch));
            Phase = 1; Deadline = Now + 1;
        }
        if (GS->IsVoting())
        {
            if (Phase < 20)
            {
                bool Valid = GS->MapOptions.Num() == ERMapBallot::Slots;
                TArray<uint8> Tiles;
                for (const auto& Option : GS->MapOptions)
                    Valid &= ERMaps::Enabled(Option.MapIndex) && ERMapBallot::Decode(Option.Preview, Tiles) &&
                        Tiles.Contains(ERMapBallot::Alpha) && Tiles.Contains(ERMapBallot::Omega);
                Check(Valid && GS->MapOptions[0].MapIndex == VotedMap, TEXT("three_generated_previews"));
                Check(GS->RestartServerTime - GS->GetServerWorldTimeSeconds() > 25, TEXT("vote_has_full_window"));
                PC->ServerMapVote(GS->BallotId, 1);
                Phase = 20;
            }
            if (Phase == 20 && PC->GetPlayerState<AERPlayerState>()->MapVote == 1)
            {
                if (Client != 2) PC->ServerMapVote(GS->BallotId, 0);
                PC->ServerMapVote(GS->BallotId + 1, 2);
                PC->ServerMapVote(GS->BallotId, 3);
                Phase = 21;
            }
            if (Phase == 21 && GS->MapVotes().Num() == 3 && !GS->MapVotes().Contains(2))
            {
                TArray<int32> Votes = GS->MapVotes();
                Votes.Sort();
                if (Votes == TArray<int32>{0,0,1})
                {
                    Check(true, TEXT("live_votes_changed_two_to_one"));
                    Phase = 22;
                    Deadline = Now + 1;
                }
            }
            if (Phase == 22 && Now > Deadline)
            {
                FString Folder;
                if (FApp::CanEverRender() && FParse::Value(FCommandLine::Get(), TEXT("ERBallotCapture="), Folder))
                    FScreenshotRequest::RequestScreenshot(Folder / TEXT("FirstVote.png"), true, false);
                Phase = 23;
            }
            return;
        }
        if (Phase == 1 && Now > Deadline && Host && GS->PlayerArray.Num() == 3)
        {
            PC->ServerLobbyReady(true);
            Check(!PC->GetPlayerState<AERPlayerState>()->bLobbyReady, TEXT("ready_rpc_blocked_during_lobby_wait"));
            Phase = 10;
        }
        if (Phase == 10 && GS->CanReadyInLobby())
        {
            PC->ServerLobbyReady(true);
            Check(PC->GetPlayerState<AERPlayerState>()->bLobbyReady, TEXT("ready_rpc_accepted_after_lobby_wait"));
            Check(!GS->bLobbyStarting, TEXT("one_of_three_ready_does_not_start"));
            Phase = 2; Deadline = Now + 2;
        }
        if (Phase == 1 && Now > Deadline && Client == 1 && GS->PlayerArray.Num() == 3)
        {
            bool HostReady = false;
            for (auto Item : GS->PlayerArray) if (auto* PS = Cast<AERPlayerState>(Item); PS && PS->GetPlayerName() == TEXT("LobbyHost")) HostReady = PS->bLobbyReady;
            if (HostReady)
            {
                Phase = 2; Deadline = Now + 2;
            }
        }
        else if (Phase == 2 && Client == 1 && Now > Deadline)
        { PC->ServerLobbyReady(true); Phase = 3; }
        return;
    }
    if (Phase >= 80 && Phase < 90)
    {
        if (Phase != 85)
        {
            if (!TickSkullHunt(*PC, *GS, Now)) return;
            if (Host) GS->MatchEndServerTime = GS->GetServerWorldTimeSeconds();
            Phase = 85;
        }
        if (!GS->IsVoting()) return;
        Check(GS->FinalStandings.Num() == 3 && GS->AlphaScore == 1 && GS->OmegaScore == 0 &&
            GS->MapOptions.Num() == 3, TEXT("scoreboard_and_ballot_together"));
        PC->ServerMapVote(GS->BallotId, 2);
        UE_LOG(LogTemp, Display, TEXT("ER_LOBBY_PROBE_COMPLETE result=%s"), Failed ? TEXT("FAIL") : TEXT("PASS"));
        Phase = 90; Deadline = Now + (Host ? 8 : 2);
    }
    if (!PC->IsMenuLevel() && Now > 4 && Phase < 90)
    {
        if (!PC->GetPawn() || GS->PlayerArray.Num() < 3) return;
        if (ERMaps::At(VotedMap).Procedural)
        {
            TActorIterator<AERBlockRoom> Room(GetWorld());
            if (!Room || !Room->IsMapReady() || PC->IsBlockMapLoading()) return;
            if (Host) for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
                if (auto* Remote = Cast<AERPlayerController>(It->Get()); Remote && !Remote->IsLocalController() && Remote->AcknowledgedBlockEpoch != Room->GetMapEpoch()) return;
        }
        const auto* PS = PC->GetPlayerState<AERPlayerState>();
        if (!PS) return;
        if(FParse::Param(FCommandLine::Get(),TEXT("ERMapSizingLobbyTest")))
        {
            Check(GS->ServerRules.Get("Map.ExpectedTeamSize")==2,TEXT("odd_lobby_sizes_map_for_four_players"));
            TActorIterator<AERProceduralMap> Map(GetWorld());
            Check(Map && Map->LayoutConfig.ExpectedTeamSize==2,TEXT("sizing_reaches_initial_client_geometry_descriptor"));
            Check(GS->ServerRules.Get("Map.ExpectedTeamSize")==2,TEXT("match_sizing_frozen"));
        }
        if (ERMaps::At(VotedMap).Procedural) Check(true, TEXT("generated_geometry_ready_on_all_peers"));
        Check(GetWorld()->GetMapName().Contains(FPaths::GetBaseFilename(ERMaps::At(VotedMap).Package)), TEXT("voted_map_loaded"));
        Check(PS->Team == (Host ? EERTeam::Alpha : EERTeam::Omega), TEXT("team_survives_travel"));
        Check(GS->MatchMode == (bSkullHuntProbe ? EERMatchMode::SkullHunt : EERMatchMode::TeamDeathmatch), TEXT("match_mode_survives_travel"));
        if (bSkullHuntProbe) { Phase = 80; Deadline = Now + 2; return; }
        if(FParse::Param(FCommandLine::Get(),TEXT("ERMapSizingLobbyTest")))
        {
            const auto* Pawn=Cast<AERCharacter>(PC->GetPawn());
            Check(Pawn && Pawn->Inventory.Num()==5,TEXT("current_closed_loadout_arrives"));
            if(Host)
            {
                auto* Mode=GetWorld()->GetAuthGameMode<AERGameMode>();
                Check(Mode && Mode->GetNumPlayers()==3 && Mode->GetNumTestBots()==1,TEXT("humans_and_test_bot_arrive"));
            }
            UE_LOG(LogTemp,Display,TEXT("ER_LOBBY_PROBE_COMPLETE result=%s"),Failed ? TEXT("FAIL"):TEXT("PASS"));
            Phase=90;Deadline=Now+(Host ? 8:2);return;
        }
        // The lobby choice (marksman/defense, not the rifleman/offense default) must
        // reach the match: player state, spawned preset, its inventory and skin.
        const FName Preset(TEXT("marksman")), Variant(TEXT("defense"));
        const auto* C = Cast<AERCharacter>(PC->GetPawn());
        const auto* Kit = GS->LoadoutCatalog.FindByPredicate([&](const FERResolvedLoadout& K)
            { return K.Preset == Preset && K.Variant == Variant && K.bOmega == (PS->Team == EERTeam::Omega); });
        if (!C || !Kit || C->ActivePreset.IsNone() || C->Inventory.IsEmpty()) return;
        bool bItems = C->Inventory.Num() == Kit->Items.Num();
        for (int32 Slot = 0; bItems && Slot < Kit->Items.Num(); ++Slot)
        {
            const auto* Item = C->Inventory[Slot].Get();
            if (!Item) return; // Inventory actors still replicating.
            bItems = Item->Data == Kit->Items[Slot].Data;
        }
        // Allow replication to settle before judging a mismatch.
        const bool bSettled = bItems && C->ActivePreset == Preset && C->ActiveVariant == Variant && PS->ActiveSkin == Kit->Skin;
        if (!bSettled && Deadline == 0) Deadline = Now + 15;
        if (!bSettled && Now < Deadline) return;
        Check(PS->LoadoutPreset == Preset && PS->LoadoutVariant == Variant, TEXT("loadout_choice_survives_travel"));
        Check(C->ActivePreset == Preset && C->ActiveVariant == Variant, TEXT("chosen_preset_spawned"));
        Check(bItems, TEXT("preset_inventory_spawned"));
        Check(PS->ActiveSkin == Kit->Skin, TEXT("preset_skin_applied"));
        if (Host)
        {
            auto* Mode = GetWorld()->GetAuthGameMode<AERGameMode>();
            Check(Mode && Mode->GetNumPlayers() == 3 && Mode->GetNumTestBots() == 1, TEXT("humans_and_test_bot_arrive"));
        }
        UE_LOG(LogTemp, Display, TEXT("ER_LOBBY_PROBE_COMPLETE result=%s"), Failed ? TEXT("FAIL") : TEXT("PASS"));
        Phase = 90; Deadline = Now + (Host ? 8 : 2);
    }
    if (Phase == 90 && Host && GS->IsVoting() && Now > Deadline - 7)
    {
        FString Folder;
        if (FApp::CanEverRender() && FParse::Value(FCommandLine::Get(), TEXT("ERBallotCapture="), Folder))
            FScreenshotRequest::RequestScreenshot(Folder / TEXT("FinalVote.png"), true, false);
        Phase = 94;
        if (FApp::CanEverRender() && !Folder.IsEmpty()) Phase = 91;
    }
    if (Phase == 91 && Now > Deadline - 6)
    {
        PC->OpenMatchGraph();
        Phase = 92;
    }
    if (Phase == 92 && Now > Deadline - 4)
    {
        FString Folder;
        if (FApp::CanEverRender() && FParse::Value(FCommandLine::Get(), TEXT("ERBallotCapture="), Folder))
            FScreenshotRequest::RequestScreenshot(Folder / TEXT("SkullGraph.png"), true, false);
        Phase = 93;
    }
    if (Phase == 93 && Now > Deadline - 3)
    {
        PC->OpenMenuPage(0);
        Check(PC->ShowingBallotId == GS->BallotId && GS->IsVoting() &&
            PC->GetPlayerState<AERPlayerState>()->MapVote == 2, TEXT("graph_returns_to_existing_ballot"));
        Phase = 94;
    }
    if ((Phase == 90 || Phase == 94) && Now > Deadline) FPlatformMisc::RequestExitWithStatus(false, Failed ? 1 : 0);
#endif
}

#if !UE_BUILD_SHIPPING
bool AERLobbyProbe::TickSkullHunt(AERPlayerController& PC, const AERGameState& State, double Now)
{
    if (Failed) return true;
    TActorIterator<AERSkull> Skull(GetWorld());
    if (!HasAuthority())
    {
        if (Phase == 80 && Skull)
        {
            const auto* Coin = Skull->FindComponentByClass<UStaticMeshComponent>();
            Check(Coin && Coin->GetStaticMesh(), TEXT("skull_mesh_replicates"));
            Phase = 81;
        }
        if (State.AlphaScore < 1) return false;
        const auto* HostState = State.PlayerArray.FindByPredicate([](const APlayerState* Item)
            { return Item->GetPlayerName() == TEXT("LobbyHost"); });
        const auto* HostStats = HostState ? Cast<AERPlayerState>(HostState->Get()) : nullptr;
        if (!HostStats || HostStats->Skulls < 1) return false;
        Check(Phase == 81 && HostStats->Kills == 2 && State.OmegaScore == 0, TEXT("skulls_and_kills_replicate_separately"));
        return true;
    }

    auto* HostPawn = Cast<AERCharacter>(PC.GetPawn());
    const auto* HostStats = PC.GetPlayerState<AERPlayerState>();
    AERCharacter* Rivals[2] = {};
    for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    {
        auto* Remote = It->Get();
        const auto* PS = Remote ? Remote->GetPlayerState<AERPlayerState>() : nullptr;
        if (!PS) continue;
        if (PS->GetPlayerName() == TEXT("LobbyClient1")) Rivals[0] = Cast<AERCharacter>(Remote->GetPawn());
        if (PS->GetPlayerName() == TEXT("LobbyClient2")) Rivals[1] = Cast<AERCharacter>(Remote->GetPawn());
    }
    if (!HostPawn || !HostStats || !Rivals[0] || !Rivals[1] || !State.IsMatchInProgress() || Now < Deadline) return false;
    const float MaxHealth = ERServer::Get(GetWorld(), "Health.Max");
    if (Phase == 82)
    {
        Check(FMath::IsNearlyEqual(Rivals[1]->Health->Health, .5f * MaxHealth), TEXT("friendly_skull_no_heal"));
        const auto* AllyStats = Rivals[1]->GetPlayerState<AERPlayerState>();
        Check(!Skull && State.OmegaScore == 0 && AllyStats && AllyStats->Skulls == 0, TEXT("friendly_skull_denied_without_points"));
    }
    if (Phase == 80 || Phase == 82)
    {
        auto* Victim = Rivals[Phase == 80 ? 0 : 1];
        if (Victim->Health->IsProtected()) return false;
        Victim->Health->ReceiveDamage(10000.f, &PC, 0.f);
        Check(Victim->Health->bDead && State.AlphaScore == 0 && HostStats->Skulls == 0, TEXT("enemy_kill_grants_no_points"));
    }
    else if (Phase == 81 || Phase == 83)
    {
        Check(static_cast<bool>(Skull), TEXT("enemy_kill_drops_skull"));
        if (Failed) return true;
        auto* Collector = Phase == 81 ? Rivals[1] : HostPawn;
        Collector->Health->Health = .5f * MaxHealth;
        const FVector Target = Skull->GetActorLocation() + FVector(0, 0, Collector->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - 21);
        Check(Collector->TeleportTo(Target, Collector->GetActorRotation(), false, true), TEXT("collector_steps_onto_skull"));
    }
    if (Phase == 84)
    {
        Check(FMath::IsNearlyEqual(HostPawn->Health->Health, .7f * MaxHealth, .001f), TEXT("enemy_skull_heals_twenty_percent"));
        Check(!Skull && State.AlphaScore == 1 && HostStats->Skulls == 1 && HostStats->Kills == 2, TEXT("enemy_skull_scores_once"));
        auto* Mode = GetWorld()->GetAuthGameMode<AERGameMode>();
        for (auto* Rival : Rivals)
        {
            auto* Remote = CastChecked<AERPlayerController>(Rival->GetController());
            Remote->RespawnAllowedAt = 0;
            Mode->RequestRespawn(Remote);
        }
        Phase = 86;
        Deadline = Now + 1;
        return false;
    }
    if (Phase == 86)
    {
        if (Rivals[0]->Health->IsProtected() || Rivals[1]->Health->IsProtected()) return false;
        // Count synchronously before any player can collect a drop.
        auto CheckDrop = [&](AERCharacter* Victim, AController* Killer, const FERMessageDamage& Facts, int32 Expected, const TCHAR* Label)
        {
            Victim->Health->ReceiveDamage(10000.f, Killer, 0.f, Facts);
            int32 Count = 0;
            for (TActorIterator<AERSkull> It(GetWorld()); It; ++It) ++Count;
            Check(Victim->Health->bDead && Count == Expected, Label);
        };
        CheckDrop(Rivals[0], Rivals[1]->GetController(), {}, 1, TEXT("friendly_fire_drops_one_skull"));
        FERMessageDamage Grenade;
        Grenade.Grenade = Grenade.Explosion = true;
        CheckDrop(Rivals[1], Rivals[1]->GetController(), Grenade, 2, TEXT("own_grenade_drops_one_skull"));
        FERMessageDamage Fall;
        Fall.Fall = true;
        CheckDrop(HostPawn, nullptr, Fall, 3, TEXT("fall_drops_one_skull"));
        Check(State.AlphaScore == 1 && State.OmegaScore == 0 && HostStats->Skulls == 1, TEXT("skull_drops_give_no_points"));
        return true;
    }
    ++Phase;
    Deadline = Now + 1;
    return false;
}
#endif
