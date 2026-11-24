#include "ERMapTemplateProbe.h"
#include "ERProceduralMap.h"
#include "ERCharacter.h"
#include "ERWeapon.h"
#include "ERMovement.h"
#include "Engine/ScopedMovementUpdate.h"
#include "ERPlayerController.h"
#include "ERMapPlayability.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/HUD.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

void AERMapTemplateProbe::TickTown(AERProceduralMap* Map)
{
    const auto& L=Map->GetLayout();
    if(!HasAuthority())
    {
        if(Phase>0 && Phase<4 && SeenPhase!=Phase && Map->IsSnapshotCurrent() && Map->GetStateDigest()==ExpectedDigest)
        {
            const bool Good=Map->ValidateCells() && ERPlayability::InitialSpawnsOccludedInWorld(GetWorld(),Map->GetActorTransform(),L);
            UE_LOG(LogTemp,Display,TEXT("ER_TOWN_CLIENT_%s phase=%d digest=%u"),Good ? TEXT("PASS"):TEXT("FAIL"),Phase,ExpectedDigest);SeenPhase=Phase;
        }
        return;
    }
    auto* PC=Cast<AERPlayerController>(UGameplayStatics::GetPlayerController(GetWorld(),0));
    auto* Pawn=PC ? Cast<AERCharacter>(PC->GetPawn()):nullptr;
    if(!Pawn || !Map->IsMapReady()){if(Elapsed>90)FPlatformMisc::RequestExitWithStatus(false,1);return;}
    auto State=[&](int32 Next){Publish(Next,Map);TownStage=Elapsed;};
    const bool Inferno=L.FeatureNames.Contains(TEXT("Inferno"));
    if(Phase==0 && Elapsed>5)
    {
        Check(Map->ValidateCells(),TEXT("town_initial_cells"));
        Check(ERPlayability::InitialSpawnsOccludedInWorld(GetWorld(),Map->GetActorTransform(),L),TEXT("town_initial_spawn_occlusion"));
        Check(L.SpawnExitRoutes.Num()==4,TEXT("town_has_four_primary_spawn_exits"));
        if(Inferno)
        {
            Check(L.TownInteriorRoutes.Num()>=2 && L.TownStreetRoutes.Num()>=2,TEXT("inferno_has_paired_houses_and_banana"));
            UE_LOG(LogTemp,Display,TEXT("ER_TOWN_INFERNO seed=%d houses=%d banana=%d"),Map->LayoutConfig.Seed,L.TownInteriorRoutes.Num(),L.TownStreetRoutes.Num());
        }
        if(L.RoomAccessRoutes.IsEmpty() || L.GroundRoutes.IsEmpty())
        {Check(false,TEXT("town_walk_metadata_missing"));FPlatformMisc::RequestExitWithStatus(false,1);return;}
        State(1);return;
    }
    if(Phase==1)
    {
        // Walk the recorded shop and street flank, then every primary spawn
        // exit on both teams. Teleport only between these independent paths.
        const int32 InteriorCount=Inferno ? L.TownInteriorRoutes.Num():1;
        const int32 SpawnBegin=InteriorCount+(Inferno ? L.TownStreetRoutes.Num():1);
        const int32 PrimaryCount=SpawnBegin+L.SpawnExitRoutes.Num();
        const int32 PathCount=PrimaryCount+(L.TownStreetRoutes.IsEmpty() ? 0:2);
        if(TownPath<PathCount)
        {
            const bool Interior=TownPath<InteriorCount;
            const bool SpawnExit=TownPath>=SpawnBegin;
            const bool FrontSlot=TownPath>=PrimaryCount;
            const auto& Interiors=Inferno ? L.TownInteriorRoutes:L.RoomAccessRoutes;
            const auto& Streets=L.TownStreetRoutes.IsEmpty() ? L.GroundRoutes:L.TownStreetRoutes;
            const auto& Path=Interior ? Interiors[TownPath]:!SpawnExit ? Streets[TownPath-InteriorCount]:
                L.SpawnExitRoutes[FrontSlot ? 2+TownPath-PrimaryCount:TownPath-SpawnBegin];
            const TCHAR* PathKind=Interior ? (Inferno ? TEXT("house"):TEXT("shop")):
                !SpawnExit ? (Inferno ? TEXT("banana"):TEXT("street_flank")):FrontSlot ? TEXT("front_slot_exit"):TEXT("spawn_exit");
            if(Path.Num()<2)
            {Check(false,TEXT("town_walk_path_missing"));TownPath=PathCount;return;}
            if(!TownWalking)
            {
                double Length=0;for(int32 I=1;I<Path.Num();++I)Length+=FVector::Dist2D(Path[I-1],Path[I]);
                TownWalkBudget=FMath::Clamp(float(8+Length/180),12.f,90.f);TownWalkStarted=Elapsed;
                FVector Start=Path[0];
                if(FrontSlot)
                {
                    // The front inner slot approaches the turn facing the screen squarely.
                    const auto& Bank=TownPath==PrimaryCount ? L.AlphaSpawns:L.OmegaSpawns;
                    for(const auto& Slot:Bank)
                        if(FVector::DistSquared2D(Slot.GetLocation(),Path[1])<FVector::DistSquared2D(Start,Path[1]))
                            Start=Slot.GetLocation();
                }
                // The joining client observes replication. A stationary pawn on a start
                // would turn the spawn-exit walk into a player-on-player collision test.
                if(SpawnExit)
                {
                    for(auto It=GetWorld()->GetPlayerControllerIterator();It;++It)
                    {
                        APawn* Guest=It->IsValid() ? It->Get()->GetPawn():nullptr;
                        if(Guest && Guest!=Pawn && FVector::DistSquared2D(Guest->GetActorLocation(),Start)<FMath::Square(1000.))
                            Check(Guest->TeleportTo(L.RoomAccessRoutes[0][0],Guest->GetActorRotation()),TEXT("town_observer_clears_spawn"));
                    }
                }
                Pawn->TeleportTo(Start,FRotator::ZeroRotator,false,true);
                Pawn->GetCharacterMovement()->StopMovementImmediately();Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
                TownPoint=1;TownWalking=true;
                UE_LOG(LogTemp,Display,TEXT("ER_TOWN_WALK_BEGIN kind=%s path=%d points=%d budget=%.1f start=%s weapon=%s"),PathKind,TownPath,Path.Num(),TownWalkBudget,*Start.ToString(),*GetNameSafe(Pawn->Weapon ? Pawn->Weapon->Data.Get():nullptr));
            }
            if(TownPoint<Path.Num())
            {
                const FVector Delta=Path[TownPoint]-Pawn->GetActorLocation();
                if(Delta.Size2D()<12 && FMath::Abs(Delta.Z)<45)++TownPoint;
                else
                {
                    PC->SetControlRotation(FRotator(0,Delta.Rotation().Yaw,0));
                    Pawn->AddMovementInput(Delta.GetSafeNormal2D(),FMath::Clamp(float(Delta.Size2D()/200),.1f,1.f));
                }
            }
            if(TownPoint==Path.Num())
            {
                const bool Grounded=Pawn->GetCharacterMovement()->IsMovingOnGround();
                Check(Grounded,Interior ? TEXT("town_pawn_crosses_interior_and_curbs"):SpawnExit ? TEXT("town_pawn_walks_spawn_exit"):TEXT("town_pawn_walks_recorded_street_flank"));
                UE_LOG(LogTemp,Display,TEXT("ER_TOWN_WALK_END kind=%s path=%d result=%s"),PathKind,TownPath,Grounded ? TEXT("PASS"):TEXT("FAIL"));
                if(Grounded && SpawnExit && !FrontSlot)++TownSpawnExitsWalked;
                Pawn->GetCharacterMovement()->StopMovementImmediately();++TownPath;TownWalking=false;
            }
            const int32 Bucket=FMath::FloorToInt32((Elapsed-TownStage)/5);
            if(Bucket!=SeenPhase)
            {SeenPhase=Bucket;UE_LOG(LogTemp,Display,TEXT("ER_TOWN_WALK path=%d point=%d position=%s velocity=%s mode=%d input_ignored=%d"),TownPath,TownPoint,*Pawn->GetActorLocation().ToString(),*Pawn->GetVelocity().ToString(),int32(Pawn->GetCharacterMovement()->MovementMode),int32(PC->IsMoveInputIgnored()));}
            if(TownWalking && Elapsed-TownWalkStarted>TownWalkBudget)
            {
                const FVector Here=Pawn->GetActorLocation();
                const FVector Travel=(Path[TownPoint]-Here)*FVector(1,1,0);
                FHitResult Hit;
                const FCollisionQueryParams Query(SCENE_QUERY_STAT(ERTownWalkTimeout),false,Pawn);
                GetWorld()->SweepSingleByChannel(Hit,Here,Here+Travel,FQuat::Identity,ECC_Pawn,
                    Pawn->GetCapsuleComponent()->GetCollisionShape(),Query);
                FHitResult MovementHit;
                {
                    FScopedMovementUpdate Restore(Pawn->GetRootComponent(),EScopedUpdate::DeferredUpdates);
                    Pawn->GetCharacterMovement()->MoveUpdatedComponent(Travel,Pawn->GetActorQuat(),true,&MovementHit);
                    Restore.RevertMove();
                }
                UE_LOG(LogTemp,Warning,TEXT("ER_TOWN_MOVEMENT_CONTACT kind=%s weapon=%s yaw=%.1f actor=%s component=%s impact=%s normal=%s"),
                    PathKind,*GetNameSafe(Pawn->Weapon ? Pawn->Weapon->Data.Get():nullptr),Pawn->GetActorRotation().Yaw,
                    *GetNameSafe(MovementHit.GetActor()),*GetNameSafe(MovementHit.GetComponent()),*MovementHit.ImpactPoint.ToString(),*MovementHit.ImpactNormal.ToString());
                UE_LOG(LogTemp,Warning,TEXT("ER_TOWN_WALK_BLOCK path=%d point=%d pawn=%s target=%s actor=%s component=%s hit=%s"),
                    TownPath,TownPoint,*Here.ToString(),*Path[TownPoint].ToString(),*GetNameSafe(Hit.GetActor()),
                    *GetNameSafe(Hit.GetComponent()),*Hit.ImpactPoint.ToString());
                Check(false,TEXT("town_walk_timeout"));Pawn->GetCharacterMovement()->StopMovementImmediately();++TownPath;TownWalking=false;
            }
            return;
        }
        if(Elapsed-TownStage<25)return;
        Check(TownSpawnExitsWalked==L.SpawnExitRoutes.Num(),TEXT("town_pawn_walked_all_primary_spawn_exits"));
        TownLadderIndex=L.GroundLadderStart;State(19);return;
    }
    if(Phase==19)
    {
        if(L.Ladders.IsValidIndex(TownLadderIndex))
        {
            const auto& Ladder=L.Ladders[TownLadderIndex];
            const FTransform Frame=Ladder.Frame*Map->GetActorTransform();
            auto* Move=CastChecked<UERMovement>(Pawn->GetCharacterMovement());
            const FVector Inward=-Frame.GetRotation().GetForwardVector();
            const float Half=Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            if(!TownClimbing)
            {
                const FRotator Facing=Inward.Rotation();
                Check(Pawn->TeleportTo(Frame.TransformPositionNoScale({75,0,Half+3}),Facing),TEXT("town_ladder_start"));
                PC->SetControlRotation(Facing);
                Move->StopMovementImmediately();Move->SetMovementMode(MOVE_Walking);
                TownWalkStarted=Elapsed;TownClimbing=true;TownAttached=false;
            }
            TownAttached|=Move->IsOnLadder();
            const FVector Local=Frame.InverseTransformPositionNoScale(Pawn->GetActorLocation());
            const bool Landed=TownAttached && Move->IsMovingOnGround() && Local.X<=-84
                && FMath::Abs(Local.Z-Half-Ladder.DeckHeight)<10;
            if(Landed || Elapsed-TownWalkStarted>8)
            {
                Check(Landed,TEXT("town_ladder_enters_upper_level_with_forward_only"));
                UE_LOG(LogTemp,Display,TEXT("ER_TOWN_LADDER index=%d attached=%d position=%s result=%s"),
                    TownLadderIndex,int32(TownAttached),*Local.ToString(),Landed ? TEXT("PASS"):TEXT("FAIL"));
                ++TownLadderIndex;TownClimbing=false;
            }
            else Pawn->AddMovementInput(Inward);
            return;
        }
        const auto& Cells=Map->GetCellWorld();TMap<FERCellId,float> Damage;
        FERCellId Cell{0,0,0,0};
        const int32 Upper=Cells.GetPanels().IndexOfByPredicate([](const FERCellPanel& P){
            return P.SkinName==TEXT("TownConstruction") && P.Material==EERBlockMaterial::Brick &&
                P.Transform.GetLocation().Z>300 && P.Size.Z>220;
        });
        if(Upper!=INDEX_NONE)
        {
            const auto& P=Cells.GetPanels()[Upper];
            Cell={Upper,P.Dims.X/2,0,P.Dims.Z/2};
        }
        if(Cells.IsAlive(Cell))Damage.Add(Cell,Cells.GetHealth(Cell)+1);
        const uint32 Before=Map->GetStateDigest();Map->ApplyCellBatch(Damage);
        Check(Map->GetStateDigest()!=Before,TEXT("town_authoritative_wall_damage"));State(20);return;
    }
    if(Phase==20 && Elapsed-TownStage>2 && !Map->IsSupportPending()){State(2);return;}
    if(Phase==2 && Elapsed-TownStage>(GetNetMode()==NM_Standalone ? 4:25))
    {
        const int32 PreviousSeed=Map->LayoutConfig.Seed;const uint32 PreviousEpoch=Map->GetMapEpoch();
        const uint32 PreviousLayout=Map->GetLayoutDigest();
        Map->LayoutConfig.Seed=PreviousSeed==73 ? 42:73;
        const bool Generated=Map->Regenerate();
        const bool EpochPublished=GetNetMode()==NM_Standalone || Map->GetMapEpoch()!=PreviousEpoch;
        Check(Generated && Map->IsMapReady() && Map->LayoutConfig.Seed!=PreviousSeed && Map->GetLayoutDigest()!=PreviousLayout &&
            Map->GetCellWorld().GetRemovedCount()==0 && Map->ValidateCells() && EpochPublished,TEXT("town_regenerate_different_seed_restores_cells"));
        Pawn->TeleportTo(Map->GetLayout().Spawn,FRotator::ZeroRotator,false,true);State(3);return;
    }
    if(Phase==3 && Elapsed-TownStage>12)
    {
        if(!FApp::CanEverRender())
        {UE_LOG(LogTemp,Display,TEXT("ER_TOWN_COMPLETE result=%s"),Failed ? TEXT("FAIL"):TEXT("PASS"));FPlatformMisc::RequestExitWithStatus(false,Failed ? 1:0);Phase=99;return;}
        Pawn->SetActorHiddenInGame(true);PC->ClientSetHUD(AHUD::StaticClass());Phase=4;
    }
    if(Phase==4)
    {
        FVector Eye,Target;
        if(TownCapture==0){Eye={L.ArenaSize.X*.55,-L.ArenaSize.Y*.6,4200};Target={0,0,100};}
        else if(TownCapture==1){Eye=L.RoomAccessRoutes[0][0]+FVector(0,-180,60);Target=L.RoomAccessRoutes[0][1]+FVector(0,0,60);}
        else {Eye=L.Routes[1][0]+FVector(0,0,65);Target=L.Routes[1].Last()+FVector(0,0,65);}
        auto* Camera=GetWorld()->SpawnActor<ACameraActor>(Eye,(Target-Eye).Rotation());Camera->GetCameraComponent()->SetFieldOfView(85);PC->SetViewTarget(Camera);Phase=5;TownStage=Elapsed;
    }
    else if(Phase==5 && Elapsed-TownStage>3)
    {
        static const TCHAR* Names[]={TEXT("Aerial"),TEXT("Shop"),TEXT("Street")};
        FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Testing/Town-%s.png"),Names[TownCapture]),false,false);Phase=6;TownStage=Elapsed;
    }
    else if(Phase==6 && Elapsed-TownStage>1)
    {
        if(++TownCapture<3){Phase=4;return;}
        UE_LOG(LogTemp,Display,TEXT("ER_TOWN_COMPLETE result=%s"),Failed ? TEXT("FAIL"):TEXT("PASS"));FPlatformMisc::RequestExitWithStatus(false,Failed ? 1:0);Phase=99;
    }
}
