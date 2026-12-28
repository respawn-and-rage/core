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
#if !UE_BUILD_SHIPPING
#include "IMetalDynamicRHI.h"
#import "../../HedgehogWSI/ERHedgehogPresenter.h"
#import <QuartzCore/CADisplayLink.h>
#include <dlfcn.h>
#endif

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
    id<ERHedgehogPresenter> Presenter = nil;
    struct FAcquisition { FStamp Stamp; double Request, Acquired; };
    FAcquisition Acquisitions[64]{};
    ~FTimeline() { [Presenter release]; }
    double TickStart = 0;
    bool Audit = false;
#endif
#if WITH_EDITOR
    bool Benchmark = false;
    TWeakObjectPtr<AERPlayerController> Pinned;
    NSInteger PreviousLevel = NSNormalWindowLevel;
    BOOL IgnoredMouse = NO;
#endif
};
using FTimelinePtr = TSharedPtr<FTimeline, ESPMode::ThreadSafe>;
static FTimelinePtr Timeline;
static TWeakObjectPtr<UWorld> LabWorld;
static FView Views[64];
static uint64 Ids[64];

static id Monitor;

static void Presented(const FTimelinePtr& State, FStamp S, double Request, double Acquired, double P)
{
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
}

#if !UE_BUILD_SHIPPING
static void CollectFrames(const FTimelinePtr& State)
{
    if (!State->Presenter) return;
    uint64_t Frame;
    double Shown;
    while ([State->Presenter takeFrame:&Frame shown:&Shown])
    {
        FTimeline::FAcquisition Sample;
        {
            FScopeLock Lock(&State->Mutex);
            Sample = State->Acquisitions[Frame % 64];
        }
        if (Frame && Sample.Stamp.Frame == Frame)
            Presented(State, Sample.Stamp, Sample.Request, Sample.Acquired, Shown);
    }
}
#endif
}

// A layer owned by the local game window. Its completion blocks only hold
// the timeline, never a world, controller, view or drawable.
@interface ERLabMetalLayer : CAMetalLayer
{
@public
    ERLabPresentation::FTimelinePtr Clock;
    CAMetalLayer* Original;
#if !UE_BUILD_SHIPPING
    BOOL NativeFallback;
#endif
#if WITH_EDITOR
    CADisplayLink* BenchmarkLink;
    CGDirectDisplayID BenchmarkDisplay;
    double LastCheck;
    int32 RefreshCount;
#endif
}
@end

@implementation ERLabMetalLayer
#if WITH_EDITOR
- (void)checkRefresh:(CADisplayLink*)link
{
    ++RefreshCount;
    const double Elapsed = link.timestamp - LastCheck;
    if (Elapsed < 1.) return;
    if (LastCheck > 0)
    {
        CAMetalLayer* Output = self;
        for (CALayer* Child in self.sublayers)
            if ([Child isKindOfClass:[CAMetalLayer class]]) Output = (CAMetalLayer*)Child;
        UE_LOG(LogTemp, Display, TEXT("ER_REFRESH rate=%.2f target_ms=%.3f ue_sync=%d output_sync=%d size=%.0fx%.0f"),
            RefreshCount / Elapsed, (link.targetTimestamp - link.timestamp) * 1000.,
            int32(self.displaySyncEnabled), int32(Output.displaySyncEnabled),
            Output.drawableSize.width, Output.drawableSize.height);
        if (BenchmarkDisplay)
        {
            if (CGDisplayModeRef Current = CGDisplayCopyDisplayMode(BenchmarkDisplay))
            {
                UE_LOG(LogTemp, Display, TEXT("ER_EXCLUSIVE display=%u mode_id=%u pixels=%dx%d hz=%.3f"),
                    BenchmarkDisplay, CGDisplayModeGetIODisplayModeID(Current), int32(CGDisplayModeGetPixelWidth(Current)),
                    int32(CGDisplayModeGetPixelHeight(Current)), CGDisplayModeGetRefreshRate(Current));
                CGDisplayModeRelease(Current);
            }
        }
    }
    RefreshCount = 0;
    LastCheck = link.timestamp;
}
#endif
- (id<CAMetalDrawable>)nextDrawable
{
    const auto State = Clock;
    ERLabPresentation::FStamp S;
    { FScopeLock Lock(&State->Mutex); S = State->Pending; }
    const double Request = CACurrentMediaTime();
#if !UE_BUILD_SHIPPING
    if (State->Presenter && !NativeFallback)
    {
        id<CAMetalDrawable> Slot = [State->Presenter acquireForLayer:self frame:S.Frame];
        if (Slot)
        {
            FScopeLock Lock(&State->Mutex);
            State->Acquisitions[S.Frame % 64] = {S, Request, CACurrentMediaTime()};
            return Slot;
        }
        NativeFallback = YES;
        UE_LOG(LogTemp, Warning, TEXT("ER_HEDGEHOG native fallback after resize or acquisition failure"));
        dispatch_async(dispatch_get_main_queue(), ^{ [State->Presenter detach]; });
    }
#endif
    id<CAMetalDrawable> Drawable = [super nextDrawable];
    if (Drawable && S.Frame)
    {
        const double Acquired = CACurrentMediaTime();
        [Drawable addPresentedHandler:^(id<MTLDrawable> D) {
            ERLabPresentation::Presented(State, S, Request, Acquired, D.presentedTime);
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

void AuditWindow(UWorld* World)
{
    NSWindow* W = Window(World);
    MainThreadCall(^{
        UE_LOG(LogTemp, Display, TEXT("ER_COCOA active=%d key=%d main=%d space=%d other_key=%d visible=%d fullscreen=%d"),
            int32(NSApp.active), int32(W.keyWindow), int32(W.mainWindow), int32(W.onActiveSpace),
            int32(NSApp.keyWindow != nil && W != NSApp.keyWindow), int32(W.visible),
            int32((W.styleMask & NSWindowStyleMaskFullScreen) != 0));
    });
}

bool EnterExclusive(UWorld* World, const FString& BenchmarkDisplay)
{
    NSWindow* W = Window(World);
    if (!W || !IsRunningGame() || GIsEditor) return false;
    const auto SlateWindow = World->GetGameViewport()->GetWindow();
    if (SlateWindow->GetWindowMode() != EWindowMode::WindowedFullscreen) return false;
    __block CGDirectDisplayID ScreenID = 0;
    MainThreadCall(^{
        if ((W.styleMask & NSWindowStyleMaskFullScreen) != 0)
            ScreenID = [W.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    });
    if (!ScreenID || !CGDisplayIsActive(ScreenID)) return false;
    if (!BenchmarkDisplay.IsEmpty() && (ScreenID != CGMainDisplayID() ||
        (CGDisplayIsBuiltin(ScreenID) != 0) != (BenchmarkDisplay == TEXT("internal")))) return false;
    CGDisplayModeRef Desktop = CGDisplayCopyDisplayMode(ScreenID);
    if (!Desktop) return false;

    // ResizeFrame can replace an unlisted Retina mode with 400x300. Promote
    // the existing desktop-sized window instead, keeping the saved mode portable.
    SlateWindow->SetWindowMode(EWindowMode::Fullscreen);
    FlushRenderingCommands();
    __block bool Ready = false;
    MainThreadCall(^{
        const uint32 DesktopID = CGDisplayModeGetIODisplayModeID(Desktop);
        const bool Shielded = W.level >= CGShieldingWindowLevel();
        CGDisplayModeRef Current = CGDisplayCopyDisplayMode(ScreenID);
        if (Shielded && Current && CGDisplayModeGetIODisplayModeID(Current) != DesktopID)
        {
            CGDisplaySetDisplayMode(ScreenID, Desktop, nullptr);
            CGDisplayModeRelease(Current);
            Current = CGDisplayCopyDisplayMode(ScreenID);
        }
        Ready = Shielded && Current && CGDisplayModeGetIODisplayModeID(Current) == DesktopID;
        if (Current) CGDisplayModeRelease(Current);
        UE_LOG(LogTemp, Display, TEXT("ER_DESKTOP display=%u mode_id=%u shielded=%d ready=%d"),
            ScreenID, DesktopID, int32(Shielded), int32(Ready));
    });
    CGDisplayModeRelease(Desktop);
    if (SlateWindow->GetWindowMode() != EWindowMode::Fullscreen) return false;
    if (!Ready) SlateWindow->SetWindowMode(EWindowMode::WindowedFullscreen);
    return Ready;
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

#if !UE_BUILD_SHIPPING
static ERCreatePresenter LoadPresenter()
{
#if PLATFORM_CPU_ARM_FAMILY
#if WITH_EDITOR
    const FString Library = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Binaries/Mac/libERHedgehog.dylib"));
    static void* Handle = dlopen(TCHAR_TO_UTF8(*Library), RTLD_NOW | RTLD_LOCAL);
#else
    // Only load the copy embedded in this app, never a library from user storage.
    NSString* Library = [[NSBundle mainBundle].privateFrameworksPath stringByAppendingPathComponent:@"libERHedgehog.dylib"];
    static void* Handle = Library ? dlopen(Library.fileSystemRepresentation, RTLD_NOW | RTLD_LOCAL) : nullptr;
#endif
    // Keep Objective-C classes loaded for the process lifetime. Require the
    // version with live VSync changes or fall back to native Metal.
    return Handle ? reinterpret_cast<ERCreatePresenter>(dlsym(Handle, "ERCreateHedgehogPresenterV3")) : nullptr;
#else
    return nullptr;
#endif
}

bool HasPresenterLibrary()
{
    return LoadPresenter() != nullptr;
}

void SetVSync(bool bEnabled)
{
    const auto State = Timeline;
    if (!State || !State->Presenter) return;
    MainThreadCall(^{ [State->Presenter setDisplaySyncEnabled:bEnabled]; });
}
#endif

#if WITH_EDITOR
static void PositionBenchmark(NSWindow* W, bool BuiltIn)
{
    for (NSScreen* Screen in NSScreen.screens)
    {
        const uint32 Display = [Screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
        if ((CGDisplayIsBuiltin(Display) != 0) != BuiltIn) continue;
        const NSRect Area = Screen.visibleFrame;
        [W setFrameOrigin:NSMakePoint(NSMaxX(Area) - NSWidth(W.frame), NSMinY(Area))];
        // Occlusion causes Metal to retire drawables with presentedTime == 0.
        W.ignoresMouseEvents = YES;
        W.level = NSFloatingWindowLevel;
        [W orderFrontRegardless];
        break;
    }
}
#endif

bool Start(UWorld* World)
{
    if (Timeline || !IsRunningGame() || World->GetNetMode()==NM_DedicatedServer || !FApp::CanEverRender()) return false;
    NSWindow* W = Window(World);
    if (!W) return false;
    FlushRenderingCommands();
    const auto State = MakeShared<FTimeline, ESPMode::ThreadSafe>();
#if !UE_BUILD_SHIPPING
    State->Audit = FParse::Param(FCommandLine::Get(),TEXT("ERLabTiming"));
    const auto* GI = World->GetGameInstance<UERGameInstance>();
    const bool Requested = FParse::Param(FCommandLine::Get(), TEXT("ERHedgehogWSI")) ||
        (GI && GI->HedgehogWSIAtStartup());
    ERCreatePresenter Create = Requested && IsRHIMetal() ? LoadPresenter() : nullptr;
    id<MTLCommandQueue> Queue = nil;
    if (Create)
        GetIMetalDynamicRHI()->RHIRunOnQueue([&Queue](MTL::CommandQueue* Native) {
            Queue = (id<MTLCommandQueue>)Native;
        }, true);
    const IConsoleVariable* VSync = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"));
    const bool Sync = !VSync || VSync->GetInt() != 0;
#endif
#if WITH_EDITOR
    FString DisplayName;
    const auto SlateWindow = World->GetGameViewport()->GetWindow();
    State->Benchmark = World->GetNetMode() == NM_Standalone && State->Audit &&
        FParse::Value(FCommandLine::Get(), TEXT("ERPresentBench="), DisplayName) &&
        (DisplayName == TEXT("internal") || DisplayName == TEXT("external")) &&
        World->GetMapName().EndsWith(TEXT("L_CentralBuilding"));
    const bool Exclusive = State->Benchmark && FParse::Param(FCommandLine::Get(), TEXT("ERBenchExclusive"));
    if (Exclusive && !EnterExclusive(World, DisplayName)) return false;
    const EWindowMode::Type Mode = SlateWindow->GetWindowMode();
#endif
    MainThreadCall(^{
        NSView* V = W.contentView;
        if (![V.layer isKindOfClass:[CAMetalLayer class]]) return;
#if WITH_EDITOR
        if (State->Benchmark)
        {
            State->PreviousLevel = W.level;
            State->IgnoredMouse = W.ignoresMouseEvents;
            if (Mode == EWindowMode::Windowed) PositionBenchmark(W, DisplayName == TEXT("internal"));
        }
#endif
        ERLabMetalLayer* Layer = [ERLabMetalLayer new];
        Layer->Clock = State;
        Layer->Original = [(CAMetalLayer*)V.layer retain];
        CopySettings(Layer, Layer->Original);
        Layer.maximumDrawableCount = 2;
        V.layer = Layer;
#if !UE_BUILD_SHIPPING
        if (Create) State->Presenter = [Create(Layer, Queue, Sync) retain];
        UE_LOG(LogTemp, Display, TEXT("ER_HEDGEHOG active=%d format=%d requested=%d vsync=%d"),
            State->Presenter != nil, int32(Layer.pixelFormat), int32(Requested), int32(Sync));
#endif
#if WITH_EDITOR
        if (State->Benchmark)
        {
            const uint32 Display = [W.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
            if (Exclusive) Layer->BenchmarkDisplay = Display;
            const float Rate = float(W.screen.maximumFramesPerSecond);
            Layer->BenchmarkLink = [W.screen displayLinkWithTarget:Layer selector:@selector(checkRefresh:)];
            Layer->BenchmarkLink.preferredFrameRateRange = CAFrameRateRangeMake(Rate, Rate, Rate);
            [Layer->BenchmarkLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
            UE_LOG(LogTemp, Display, TEXT("ER_BENCH display=%u builtin=%d maxHz=%d size=%.0fx%.0f mode=%d cocoa_fullscreen=%d"),
                Display, int32(CGDisplayIsBuiltin(Display)), int32(W.screen.maximumFramesPerSecond),
                Layer.drawableSize.width, Layer.drawableSize.height, int32(Mode), int32((W.styleMask & NSWindowStyleMaskFullScreen) != 0));
        }
#endif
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
#if WITH_EDITOR
    if (AERPlayerController* PC = Timeline->Pinned.Get())
    {
        PC->SetIgnoreLookInput(false);
        PC->SetIgnoreMoveInput(false);
    }
#endif
    MainThreadCall(^{
        [NSEvent removeMonitor:Monitor];
        Monitor = nil;
        NSView* V = W.contentView;
        if ([V.layer isKindOfClass:[ERLabMetalLayer class]])
        {
            ERLabMetalLayer* Layer = (ERLabMetalLayer*)V.layer;
#if WITH_EDITOR
            [Layer->BenchmarkLink invalidate];
            if (Layer->Clock->Benchmark)
            {
                W.level = Layer->Clock->PreviousLevel;
                W.ignoresMouseEvents = Layer->Clock->IgnoredMouse;
            }
#endif
#if !UE_BUILD_SHIPPING
            [Layer->Clock->Presenter detach];
#endif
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
    CollectFrames(State);
#endif
#if WITH_EDITOR
    if (State->Benchmark && !State->Pinned.IsValid())
    {
        // Central Building seed 8318, same unobstructed spawn for both paths.
        PC->SetIgnoreLookInput(true);
        PC->SetIgnoreMoveInput(true);
        Player->SetActorLocationAndRotation(FVector(-972.3,1774.1,94.7), FRotator(0,-90,0));
        PC->SetControlRotation(FRotator(0,-90,0));
        State->Pinned = PC;
    }
#endif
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
#if !UE_BUILD_SHIPPING
    CollectFrames(Timeline);
#endif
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
