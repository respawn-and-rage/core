#include "ERLabPresentation.h"
#include "Mac/MacSystemIncludes.h"
#include "Mac/CocoaThread.h"
#include "../ERCharacter.h"
#include "../ERPlayerController.h"
#include "../ERWeapon.h"
#include "../ERMovement.h"
#include "../ERShotHistory.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Misc/App.h"
#include "HAL/IConsoleManager.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Widgets/SWindow.h"
#include "RHICommandList.h"
#include "RenderingThread.h"
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CABase.h>

namespace ERLabPresentation
{
struct FStamp
{
    uint64 Frame = 0;
    double Start = 0, Render = 0, RHI = 0;
};
struct FTimeline
{
    FCriticalSection Mutex;
    FStamp Pending;
    struct FShown { uint64 Frame = 0; double Time = 0; };
    FShown History[64];
    double Press = 0, Polled = 0;
    int32 PreviousLag = 0;
#if !UE_BUILD_SHIPPING
    double TickStart = 0;
    bool Audit = false;
#endif
};
using FTimelinePtr = TSharedPtr<FTimeline, ESPMode::ThreadSafe>;
static FTimelinePtr Timeline;
static TWeakObjectPtr<UWorld> LabWorld;
static FView Views[64];
static uint64 Ids[64];

static id Monitor;
}

// A layer owned by the local game window. Its completion blocks only hold
// the timeline, never a world, controller, view or drawable.
@interface ERLabMetalLayer : CAMetalLayer
{
@public
    ERLabPresentation::FTimelinePtr Clock;
    CAMetalLayer* Original;
}
@end

@implementation ERLabMetalLayer
- (id<CAMetalDrawable>)nextDrawable
{
    const auto State = Clock;
    ERLabPresentation::FStamp S;
    { FScopeLock Lock(&State->Mutex); S = State->Pending; }
#if !UE_BUILD_SHIPPING
    const double Request = CACurrentMediaTime();
#endif
    id<CAMetalDrawable> Drawable = [super nextDrawable];
    if (Drawable && S.Frame)
    {
#if !UE_BUILD_SHIPPING
        const double Acquired = CACurrentMediaTime();
#endif
        [Drawable addPresentedHandler:^(id<MTLDrawable> D) {
            const double P = D.presentedTime;
            if (P > 0)
            {
                FScopeLock Lock(&State->Mutex);
                State->History[S.Frame % 64] = {S.Frame, P};
            }
#if !UE_BUILD_SHIPPING
            if (State->Audit)
                UE_LOG(LogTemp, Display, TEXT("ER_PRESENT id=%llu start=%.6f rt=%.6f rhi=%.6f req=%.6f acq=%.6f shown=%.6f cb=%.6f"),
                    S.Frame,S.Start,S.Render,S.RHI,Request,Acquired,P,CACurrentMediaTime());
#endif
        }];
    }
    return Drawable;
}
- (void)dealloc
{
    [Original release];
    [super dealloc];
}
@end

namespace ERLabPresentation
{
static NSWindow* Window(UWorld* World)
{
    auto* Client = World->GetGameViewport();
    const auto Slate = Client ? Client->GetWindow() : nullptr;
    return Slate && Slate->GetNativeWindow() ? (NSWindow*)Slate->GetNativeWindow()->GetOSWindowHandle() : nil;
}

static void CopySettings(CAMetalLayer* To, CAMetalLayer* From)
{
    To.device = From.device;
    To.pixelFormat = From.pixelFormat;
    To.framebufferOnly = From.framebufferOnly;
    To.colorspace = From.colorspace;
    To.wantsExtendedDynamicRangeContent = From.wantsExtendedDynamicRangeContent;
    To.contentsScale = From.contentsScale;
    To.frame = From.frame;
    To.drawableSize = From.drawableSize;
    To.opaque = From.opaque;
    To.masksToBounds = From.masksToBounds;
    To.displaySyncEnabled = From.displaySyncEnabled;
    To.presentsWithTransaction = From.presentsWithTransaction;
}

bool Start(UWorld* World)
{
    if (Timeline || !IsRunningGame() || World->GetNetMode()==NM_DedicatedServer || !FApp::CanEverRender()) return false;
    NSWindow* W = Window(World);
    if (!W) return false;
    FlushRenderingCommands();
    const auto State = MakeShared<FTimeline, ESPMode::ThreadSafe>();
#if !UE_BUILD_SHIPPING
    State->Audit = FParse::Param(FCommandLine::Get(),TEXT("ERLabTiming"));
#endif
    MainThreadCall(^{
        NSView* V = W.contentView;
        if (![V.layer isKindOfClass:[CAMetalLayer class]]) return;
        ERLabMetalLayer* Layer = [ERLabMetalLayer new];
        Layer->Clock = State;
        Layer->Original = [(CAMetalLayer*)V.layer retain];
        CopySettings(Layer, Layer->Original);
        Layer.maximumDrawableCount = 2;
        V.layer = Layer;
        [Layer release];
        Monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown handler:^NSEvent*(NSEvent* Event) {
            if (Event.window == W)
            {
                FScopeLock Lock(&State->Mutex);
                State->Press = Event.timestamp;
            }
            return Event;
        }];
    });
    if (!Monitor) return false;
    if (auto* Lag = IConsoleManager::Get().FindConsoleVariable(TEXT("r.OneFrameThreadLag")))
    {
        State->PreviousLag = Lag->GetInt();
        if (State->PreviousLag != 0) Lag->SetWithCurrentPriority(0);
    }
    Timeline = State;
    LabWorld = World;
    FMemory::Memzero(Ids);
    return true;
}

void Stop(UWorld* World)
{
    if (!Timeline || LabWorld.Get(true) != World) return;
    NSWindow* W = Window(World);
    FlushRenderingCommands();
    MainThreadCall(^{
        [NSEvent removeMonitor:Monitor];
        Monitor = nil;
        NSView* V = W.contentView;
        if ([V.layer isKindOfClass:[ERLabMetalLayer class]])
        {
            ERLabMetalLayer* Layer = (ERLabMetalLayer*)V.layer;
            CopySettings(Layer->Original, Layer);
            V.layer = Layer->Original;
        }
    });
    if (auto* Lag = IConsoleManager::Get().FindConsoleVariable(TEXT("r.OneFrameThreadLag")))
    {
        if (Timeline->PreviousLag != 0 && Lag->GetInt() == 0)
            Lag->SetWithCurrentPriority(Timeline->PreviousLag);
#if !UE_BUILD_SHIPPING
        if (Timeline->Audit)
            UE_LOG(LogTemp, Display, TEXT("ER_LAB_STOP previous_lag=%d lag=%d"), Timeline->PreviousLag, Lag->GetInt());
#endif
    }
    Timeline.Reset();
    LabWorld.Reset();
}

#if !UE_BUILD_SHIPPING
void BeginTick()
{
    if (Timeline) Timeline->TickStart = CACurrentMediaTime();
}
#endif

void Record(AERPlayerController* PC, AERCharacter* Player, AERCharacter* Target)
{
    if (!Timeline || !PC->PlayerCameraManager || PC->GetViewTarget()!=Player || !Player->Weapon) return;
    const uint64 Id = GFrameCounter;
    const auto State = Timeline;
#if !UE_BUILD_SHIPPING
    const double StartTime = State->TickStart;
#else
    const double StartTime = CACurrentMediaTime();
#endif
    ENQUEUE_RENDER_COMMAND(ERLabMarker)([Id, StartTime, State](FRHICommandListImmediate& List) {
        const double Render = CACurrentMediaTime();
        List.EnqueueLambda([Id, StartTime, Render, State](FRHICommandListBase&) {
            FScopeLock Lock(&State->Mutex);
            State->Pending = {Id, StartTime, Render, CACurrentMediaTime()};
        });
    });
    Ids[Id%64] = Id;
    auto& View = Views[Id%64];
    static_cast<FERFireView&>(View) = CastChecked<UERMovement>(Player->GetCharacterMovement())->CaptureView();
    View.Eye = PC->PlayerCameraManager->GetCameraLocation();
    View.Rotation = PC->PlayerCameraManager->GetCameraRotation();
    View.Player = Player;
    View.Target = Target;
#if !UE_BUILD_SHIPPING
    if (!State->Audit || !Target) return;
    View.Frame = Id;
    if (Target->GetLocalRole()==ROLE_SimulatedProxy)
    {
        const auto& Snapshot=Target->GetReplicatedMovement();
        const FVector Root=Target->GetMesh()->GetComponentLocation();
        UE_LOG(LogTemp,Display,TEXT("ER_PROXY_POSE frame=%llu time=%.6f root=%.3f,%.3f stamp=%.6f pos=%.3f vel=%.3f scene=%.6f brake=%.3f"),
            Id,View.Time,Root.X,Root.Y,Target->MotionSampleTime,Snapshot.Location.Y,Snapshot.LinearVelocity.Y,View.SceneTime,CastChecked<UERMovement>(Target->GetCharacterMovement())->VisualBrakeY);
    }
    View.HeadBone = Target->GetMesh()->GetBoneLocation(TEXT("head"));
    View.Spine = Target->GetMesh()->GetBoneLocation(TEXT("spine_03"));
    const auto* Body = Target->GetMesh()->GetBodyInstance(TEXT("head"));
    if (Body && Body->GetBodySetup())
        View.Head = Target->GetMesh()->GetSocketTransform(TEXT("head")).TransformPosition(Body->GetBodySetup()->AggGeom.CalcAABB(FTransform::Identity).GetCenter());
    View.Speed = Target->GetVelocity().Size2D();
#endif
}

static const FView* Lookup(double Time)
{
    FTimeline::FShown Best;
    for (const auto& Entry : Timeline->History)
        if (Entry.Time <= Time && Entry.Time > Best.Time) Best = Entry;
    return Best.Frame && Ids[Best.Frame%64] == Best.Frame ? &Views[Best.Frame%64] : nullptr;
}

void Input(uint64 Timestamp)
{
    if (!Timeline) return;
    const uint64 Now = FPlatformTime::Cycles64();
    const double Age = Timestamp && Timestamp <= Now ? FPlatformTime::ToSeconds64(Now - Timestamp) : 0.;
    FScopeLock Lock(&Timeline->Mutex);
    Timeline->Polled = CACurrentMediaTime() - Age;
}

const FView* Visible(const AERCharacter* Player, bool Press)
{
    if (!Timeline || !Player || Player->GetWorld()!=LabWorld.Get() || !Player->IsLocallyControlled() ||
        !Player->Weapon) return nullptr;
    const FView* View;
    {
        FScopeLock Lock(&Timeline->Mutex);
        const double Now = CACurrentMediaTime();
        double Time = Now;
        if (Press)
        {
            const double Poll = Timeline->Polled;
            if (Poll>0)
                Time = Timeline->Press <= Poll && Poll-Timeline->Press < .05 ? Timeline->Press : Poll;
            Timeline->Press = Timeline->Polled = 0;
        }
        if (Time > Now || Now-Time > FERShotHistory::MaxRewind) return nullptr;
        View = Lookup(Time);
    }
    if (!View || View->Player.Get()!=Player || View->Revision!=Player->WeaponSelectionRevision ||
        View->Zoom!=Player->Weapon->ScopeLevel || Player->GetWorld()->GetTimeSeconds()-View->Time > FERShotHistory::MaxRewind)
        return nullptr;
#if !UE_BUILD_SHIPPING
    if (Press && Timeline->Audit)
        UE_LOG(LogTemp, Display, TEXT("ER_VISIBLE_CLICK age_ms=%.2f"), (Player->GetWorld()->GetTimeSeconds()-View->Time)*1000);
    if (Timeline->Audit && FParse::Param(FCommandLine::Get(),TEXT("ERCompareCurrent"))) return nullptr;
#endif
    return View;
}
#if !UE_BUILD_SHIPPING
const FView* ProbeView()
{
    if (!Timeline) return nullptr;
    FScopeLock Lock(&Timeline->Mutex);
    return Lookup(CACurrentMediaTime());
}
#endif
}
