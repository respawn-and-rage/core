#include "ERProceduralMap.h"
#include "ERIndustrialMapTestUtils.h"
#include "ERPerformanceSettings.h"
#include "ERPanelRender.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Misc/App.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "UnrealClient.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/World.h"

namespace
{
ERPerformance::EPreset FlickerPreset()
{
    if(FParse::Param(FCommandLine::Get(),TEXT("ERFlickerCompetitive")))return ERPerformance::EPreset::Competitive;
    if(FParse::Param(FCommandLine::Get(),TEXT("ERFlickerPerformance")))return ERPerformance::EPreset::Performance;
    return ERPerformance::EPreset::Balanced;
}

// Hold the view through the mesh update, then strafe past the exposed edges.
void CaptureBreach(AERProceduralMap& Map,APlayerController& PC,int32& Step)
{
    const int32 Frame=Step-48;
    if(Frame>=96){FPlatformMisc::RequestExitWithStatus(false,0);return;}
    // The circular map has graded terrain and a 40 cm thick divider.
    const auto& Layout=Map.GetLayout();
    const double X=-.37*Layout.ArenaSize.X;
    const FVector Point(X,0,ERProcedural::CentralGroundHeight(Layout,{X,0})+15.);
    if(Step==0 || Frame==16)
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(ERShadowBreach),false,PC.GetPawn());
        if(Frame==16)
            ERIndustrialTest::Cut(Map,FTransform(Point),FBox(FVector(-100,-30,-40),FVector(100,30,230)),EERBlockMaterial::Brick);
        const bool Blocked=ERIndustrialTest::WallBlocked(*Map.GetWorld(),Point,Query);
        UE_LOG(LogTemp,Display,TEXT("ER_SHADOW_BREACH frame=%d blocked=%d point=%s"),Frame,int32(Blocked),*Point.ToString());
        if(Blocked!=(Step==0))
        {
            UE_LOG(LogTemp,Error,TEXT("Expected a brick crossing that opens on damage"));
            Step=-1;FPlatformMisc::RequestExitWithStatus(false,1);return;
        }
    }
    if(Step==0)
    {
        auto& Settings=ERPerformance::Get();
        Settings.SelectPreset(FlickerPreset());
        Settings.Automatic=0;
        Settings.Apply();
        auto* Camera=Map.GetWorld()->SpawnActor<ACameraActor>();
        Camera->GetCameraComponent()->FieldOfView=65;
        PC.SetViewTarget(Camera);
        if(auto* HUD=PC.GetHUD())HUD->bShowHUD=false;
    }
    // Look from the shaded side so the ground receiving the shadow stays visible.
    const FVector Eye=Point+FVector(100-4*FMath::Max(Frame-48,0),-540,210);
    PC.GetViewTarget()->SetActorLocationAndRotation(Eye,FRotator(-16,90,0));
    if(Frame>=0)
        FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Testing/Breach-%03d.png"),Frame),false,false);
    ++Step;
}

// Two partially overlapping fixed boxes use the map cube and palette. Their front
// faces share the same plane before the production render transform is applied.
bool Overlap(AERProceduralMap& Map,bool Control,FVector Centre)
{
    for(int32 I=0;I<2;++I)
    {
        const auto Material=I ? EERBlockMaterial::Brick:EERBlockMaterial::Concrete;
        const auto& Layout=Map.GetLayout();
        const auto* Sample=Layout.FixedPieces.FindByPredicate([Material](const auto& Piece)
        {
            return !Piece.Mesh && !Piece.CollisionOnly && Piece.Material==Material && Piece.Surface;
        });
        auto* Surface=Sample ? Sample->Surface : Layout.ThemeMaterials.IsValidIndex(int32(Material))
            ? Layout.ThemeMaterials[int32(Material)] : nullptr;
        if(!Surface)return false;
        const FName Name(*FString::Printf(TEXT("EROverlapSample%d"),I));
        auto* Part=FindObjectFast<UInstancedStaticMeshComponent>(&Map,Name);
        if(!Part)
        {
            Part=NewObject<UInstancedStaticMeshComponent>(&Map,Name);
            Map.AddInstanceComponent(Part);
            Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Part->SetCanEverAffectNavigation(false);
            Part->SetStaticMesh(Map.BlockMesh);
            Part->SetMaterial(0,Surface);
            Part->RegisterComponent();
        }
        Part->ClearInstances();
        const double Depth=I ? 20.:40.;
        const FTransform Box(FQuat(FVector::YAxisVector,I ? .31:0.),
            Centre+FVector(I ? 100:-100,Depth*.5,0),FVector(5,Depth/100.,3.5));
        Part->AddInstance(Control ? Box:ERPanelRender::Box(Box,Material),true);
        UE_LOG(LogTemp,Display,TEXT("ER_OVERLAP control=%d surface=%s margin=%.4f"),
            int32(Control),*GetNameSafe(Part->GetMaterial(0)),Control ? 0.:ERPanelRender::Margin(Material));
    }
    return true;
}
}

// A purely visual sweep with no gameplay actor, physics, effects or camera motion.
// The first frames show the empty wall. Compare the vacated pixels against them.
static void CaptureHistory(AERProceduralMap& Map,APlayerController& PC,int32& Step,const FString& Asset)
{
    constexpr int32 Warmup=48,Frames=64;
    const int32 Pass=Step/(Warmup+Frames),Frame=Step%(Warmup+Frames)-Warmup;
    if(Pass>=5){FPlatformMisc::RequestExitWithStatus(false,0);return;}
    const FVector Centre(0,0,3500);
    const FName Name(TEXT("ERHistorySample"));
    auto* Sample=FindObjectFast<USkeletalMeshComponent>(&Map,Name);
    if(!Sample)
    {
        auto* Art=LoadObject<USkeletalMesh>(nullptr,*Asset);
        if(!Art || Map.GetLayout().ThemeMaterials.Num()<=int32(EERBlockMaterial::Concrete))
        {
            UE_LOG(LogTemp,Error,TEXT("Missing history sample or wall finish"));
            Step=-1;FPlatformMisc::RequestExitWithStatus(false,1);return;
        }
        auto* Wall=NewObject<UInstancedStaticMeshComponent>(&Map);
        Map.AddInstanceComponent(Wall);
        Wall->SetStaticMesh(Map.BlockMesh);
        Wall->SetMaterial(0,Map.GetLayout().ThemeMaterials[int32(EERBlockMaterial::Concrete)]);
        if(!FParse::Param(FCommandLine::Get(),TEXT("ERBrightWall")))
        {
            auto* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
            auto* Dark=Base ? UMaterialInstanceDynamic::Create(Base,Wall) : nullptr;
            if(!Dark)
            {
                UE_LOG(LogTemp,Error,TEXT("Missing dark wall material"));
                Step=-1;FPlatformMisc::RequestExitWithStatus(false,1);return;
            }
            Dark->SetVectorParameterValue(TEXT("Color"),FLinearColor(.005f,.005f,.005f));
            Wall->SetMaterial(0,Dark);
        }
        Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Wall->RegisterComponent();
        Wall->AddInstance(FTransform(FQuat::Identity,Centre+FVector(-500,0,0),FVector(.2,18,11)),true);
        Wall->AddInstance(FTransform(FQuat::Identity,Centre+FVector(-360,0,200),FVector(3,18,.2)),true);
        Sample=NewObject<USkeletalMeshComponent>(&Map,Name);
        Map.AddInstanceComponent(Sample);
        Sample->SetMobility(EComponentMobility::Movable);
        Sample->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Sample->SetCastShadow(false);
        Sample->SetSkeletalMesh(Art);
        Sample->RegisterComponent();
        auto* Camera=Map.GetWorld()->SpawnActor<ACameraActor>();
        Camera->GetCameraComponent()->FieldOfView=65;
        Camera->SetActorLocationAndRotation(Centre+FVector(600,0,0),FRotator(0,180,0));
        PC.SetViewTarget(Camera);
        if(auto* HUD=PC.GetHUD())HUD->bShowHUD=false;
        UE_LOG(LogTemp,Display,TEXT("ER_HISTORY bounds=%s"),*Art->GetBounds().BoxExtent.ToString());
    }
    if(Frame==-Warmup)
    {
        auto& Settings=ERPerformance::Get();
        Settings.SelectPreset(FlickerPreset());
        Settings.Automatic=0;
        Settings.AA=Pass==1 ? 2:0;
        Settings.Apply();
        auto Override=[](const TCHAR* Key,int32 Value)
        {
            if(auto* C=IConsoleManager::Get().FindConsoleVariable(Key))C->Set(Value,ECVF_SetByGameOverride);
        };
        if(Pass==0)Override(TEXT("r.AntiAliasingMethod"),0);
        if(Pass>=3)
        {
            Override(TEXT("r.TSR.History.UpdateQuality"),3);
            Override(TEXT("r.TSR.RejectionAntiAliasingQuality"),2);
            Override(TEXT("r.TSR.Velocity.WeightClampingSampleCount"),2);
            Override(TEXT("r.TSR.Velocity.WeightClampingPixelSpeed"),2);
        }
        if(Pass==4)Override(TEXT("r.TSR.ShadingRejection.Flickering"),0);
        UE_LOG(LogTemp,Display,TEXT("ER_HISTORY pass=%d AA=%d"),Pass,IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"))->GetInt());
    }
    Sample->SetVisibility(Frame>=6 && Frame<56);
    const FVector Offset=Sample->GetSkeletalMeshAsset()->GetBounds().Origin;
    Sample->SetWorldLocation(Centre+FVector(0,(31-Frame)*7.,0)-Offset);
    if(Frame>=0)
        FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Testing/History-%d-%03d.png"),Pass,Frame),false,false);
    ++Step;
}

// Advance by rendered frames, independent of screenshot readback time. A local
// yaw gives the same image motion at every depth for frame registration.
void ERTickFlickerProbe(AERProceduralMap& Map,APlayerController& PC,int32& Step)
{
    if(Step<0)return;
    if(Step==0){FApp::SetFixedDeltaTime(1./60.);FApp::SetUseFixedTimeStep(true);}
    if(FParse::Param(FCommandLine::Get(),TEXT("ERFlickerBreach"))){CaptureBreach(Map,PC,Step);return;}
    FString Asset;
    if(FParse::Value(FCommandLine::Get(),TEXT("ERGhostMesh="),Asset)){CaptureHistory(Map,PC,Step,Asset);return;}
    // Let the automatic preset settle in motion before any screenshot readback.
    // Repeat the divider strafe and capture its middle 36 frames at full display size.
    const bool Adaptive=FParse::Param(FCommandLine::Get(),TEXT("ERFlickerAdaptive"));
    constexpr int32 Frames=72;
    const int32 Warmup=Adaptive ? 7*2*Frames+18 : 48;
    const int32 Pass=Adaptive ? 3 : Step/(Warmup+Frames);
    const int32 Frame=Adaptive ? Step-Warmup : Step%(Warmup+Frames)-Warmup;
    if(Pass>=6 || (Adaptive && Frame>=36)){FPlatformMisc::RequestExitWithStatus(false,0);return;}
    // The spawn can trigger a lower output size than the divider. Keep the
    // transition into the divider view separate from screenshot readback.
    const int32 SpawnFrames=Adaptive && FParse::Param(FCommandLine::Get(),TEXT("ERFlickerWarmStart")) ? 960:0;
    if(Step<SpawnFrames){++Step;return;}
    const auto& L=Map.GetLayout();
    FVector Eye,Target;
    if(Pass<2)
    {
        Target=L.CentralBuildingCenter+FVector(0,0,L.CentralBuildingSize.Z*.4);
        Eye=L.CentralBuildingCenter+FVector(-L.CentralBuildingSize.X*1.25,-L.CentralBuildingSize.Y,L.CentralBuildingSize.Z+1000);
    }
    else if(Pass<4)
    {
        const auto* Fence=L.FixedPieces.FindByPredicate([](const auto& P){return P.PawnBarrier && !P.CollisionOnly;});
        if(!Fence){UE_LOG(LogTemp,Error,TEXT("No fence"));Step=-1;FPlatformMisc::RequestExitWithStatus(false,1);return;}
        Target=Fence->Transform.GetLocation();
        const FVector Size=Fence->Transform.GetScale3D();
        FVector Normal=Fence->Transform.GetRotation().RotateVector(Size.X>Size.Y ? FVector::YAxisVector:FVector::XAxisVector);
        if(FVector::DotProduct(Normal,Target)>0)Normal=-Normal;
        Target-=FVector::VectorPlaneProject(Target,Normal).GetSafeNormal2D()*850.;
        Eye=Target+Normal*2200;
    }
    else
    {
        Target=FVector(0,0,3500);
        Eye=Target+FVector(380,-950,170);
    }
    if(Frame==-Warmup+SpawnFrames)
    {
        auto& Settings=ERPerformance::Get();
        Settings.SelectPreset(FlickerPreset());
        if(!Adaptive)Settings.Automatic=0;
        Settings.AA=(Pass==0 || Pass==2) ? 2:0;
        Settings.Apply();
        if(Pass>=4 && !Overlap(Map,Pass==4,Target))
        {UE_LOG(LogTemp,Error,TEXT("Missing overlap samples"));Step=-1;FPlatformMisc::RequestExitWithStatus(false,1);return;}
        auto* Camera=Map.GetWorld()->SpawnActor<ACameraActor>();
        Camera->GetCameraComponent()->FieldOfView=65;
        PC.SetViewTarget(Camera);
        if(auto* HUD=PC.GetHUD())HUD->bShowHUD=false;
        UE_LOG(LogTemp,Display,TEXT("ER_FLICKER pass=%d AA=%d GI=%d eye=%s target=%s"),Pass,Settings.AA,Settings.GI,*Eye.ToString(),*Target.ToString());
    }
    const int32 Phase=Step%(2*Frames);
    const int32 ViewFrame=Adaptive ? FMath::Min(Phase,2*Frames-1-Phase) : FMath::Max(Frame,0);
    const double Offset=ViewFrame-35.5;
    const bool Strafe=Pass==2 || Pass==3;
    const FQuat View=(Target-Eye).Rotation().Quaternion()*FRotator(0,Strafe ? 0.:Offset*.09,0).Quaternion();
    if(Strafe)Eye+=View.GetAxisY()*(Offset*3.);
    PC.GetViewTarget()->SetActorLocationAndRotation(Eye,View);
    if(Frame>=0)
        FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Testing/Flicker-%d-%03d.png"),Pass,ViewFrame),false,false);
    ++Step;
}
