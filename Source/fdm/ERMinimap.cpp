#include "ERRecon.h"
#include "TextureResource.h"
#include "ERHUDLayout.h"
#include "ERPlayerController.h"
#include "ERCharacter.h"
#include "ERBlockRoom.h"
#include "EngineUtils.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "BatchedElements.h"
#include "GlobalRenderResources.h"
#include "Misc/CommandLine.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
constexpr int32 DiscSegments=128;
struct FDiscGeometry
{
    FVector2D Points[DiscSegments],Normals[DiscSegments];
    float Limit=FMath::Cos(PI/DiscSegments);
    FDiscGeometry()
    {
        for(int32 I=0;I<DiscSegments;++I)
        {
            const float Angle=I*2*PI/DiscSegments;
            Points[I]=FVector2D(FMath::Cos(Angle),FMath::Sin(Angle));
            const float Mid=(I+.5f)*2*PI/DiscSegments;
            Normals[I]=FVector2D(FMath::Cos(Mid),FMath::Sin(Mid));
        }
    }
};

// Reacquire after canvas draws so icons, terrain and contact outlines stay ordered.
struct FMinimapBatch
{
    const FTexture* Texture;
    FBatchedElements* Elements;
    FHitProxyId HitId;
    explicit FMinimapBatch(FCanvas& Canvas, const FTexture* Image=GWhiteTexture)
        : Texture(Image), Elements(Canvas.GetBatchedElements(FCanvas::ET_Triangle,nullptr,Image,SE_BLEND_Translucent)),
          HitId(Canvas.GetHitProxyId()) {}
    int32 Vertex(const FVector2D& P, const FLinearColor& Ink, FVector2f UV=FVector2f::ZeroVector) const
    {
        return Elements->AddVertexf(FVector4f(float(P.X),float(P.Y),0,1),UV,Ink,HitId);
    }
    void Triangle(int32 A,int32 B,int32 C) const
    {
        Elements->AddTriangle(A,B,C,Texture,SE_BLEND_Translucent);
    }
};
}

void AERReconDirector::DrawMinimap(AERHUD* HUD, AERPlayerController* PC)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ERRecon_Minimap);
    if (!HUD || !HUD->Canvas || !HUD->Canvas->Canvas || !PC || !PC->Recon || PC->IsBlockMapLoading()) return;
    for (TActorIterator<AERBlockRoom> It(GetWorld()); It; ++It)
        if (!It->IsMapReady() || It->GetMapEpoch()!=Frame.GeometryEpoch) return;
    const auto& Data = PC->Recon->Snapshot;
    const auto* PS = PC->GetPlayerState<AERPlayerState>();
    if (!PS || Data.Team != PS->Team || Data.Team == EERTeam::None || Data.Epoch != Frame.Epoch) return;
    UCanvas* Canvas = HUD->Canvas;
    const FERHUDLayout Layout(FVector2D(Canvas->SizeX,Canvas->SizeY));
    const float Scale=Layout.Scale, Radius=Layout.MinimapRadius();
    const FVector2D Center=Layout.MinimapCenter();
    const float ViewSpan=ERServer::Get(GetWorld(),"Recon.MinimapRadius")*200;
    // Look ahead in the same yaw basis used by terrain, fog and contacts.
    // The owner sits 65% of the radius below center, leaving 35% to the rim.
    const float ViewYaw=PC->GetControlRotation().Yaw;
    const FVector ViewCenter=PC->GetPawn() ? PC->GetPawn()->GetActorLocation()+FRotator(0,ViewYaw,0).Vector()*(ViewSpan*.5f*.65f) : Frame.Center;
    const FVector Offset=(ViewCenter-Frame.Center)/Frame.Span;
    const FVector2D MapOrigin(Offset.Y,-Offset.X);
    const float MapScale=Frame.Span/ViewSpan;
    auto ToView = [&](const FVector2D& P) { return (P-MapOrigin)*(2.f*MapScale); };
    auto ToUV = [&](const FVector2D& P) { return P/(2.f*MapScale)+MapOrigin+FVector2D(.5); };
    static const FDiscGeometry Disc;
    const auto Color = ERRecon::TeamColor(Data.Team);
    // Use the same local heading as the owner's marker, every rendered frame.
    float Sin, Cos; FMath::SinCos(&Sin,&Cos,FMath::DegreesToRadians(ViewYaw));
    // Fog and the cached bird image retain their shared world-space grid.
    // Rotate every displayed position around the disc using the same basis.
    auto Orient = [&](const FVector2D& P) { return FVector2D(Cos*P.X+Sin*P.Y,-Sin*P.X+Cos*P.Y); };
    auto Circle = [&](FVector2D At,float R,FLinearColor Ink,float Feather=1.f)
    {
        Feather*=Scale;
        // Subsample the same unit disc for small markers (under 0.25 px chord error).
        const int32 Segments=R>=Radius ? DiscSegments : R<=12 ? 16 : R<=48 ? 32 : R<=192 ? 64 : DiscSegments;
        const FMinimapBatch Batch(*Canvas->Canvas);
        const auto Clear=Ink.CopyWithNewOpacity(0);
        const int32 Middle=Batch.Vertex(At,Ink);
        int32 Inner[DiscSegments], Outer[DiscSegments];
        for (int32 I=0; I<Segments; ++I)
        {
            const FVector2D D=Disc.Points[I*(DiscSegments/Segments)];
            Inner[I]=Batch.Vertex(At+D*(R-Feather),Ink);
            Outer[I]=Batch.Vertex(At+D*R,Clear);
        }
        for (int32 I=0; I<Segments; ++I)
        {
            const int32 J=(I+1)%Segments;
            Batch.Triangle(Middle,Inner[I],Inner[J]);
            Batch.Triangle(Inner[I],Outer[I],Outer[J]);
            Batch.Triangle(Inner[I],Outer[J],Inner[J]);
        }
    };
    // A feathered circular shadow, followed by an antialiased dark frame.
    Circle(Center+FVector2D(0,4)*Scale,Radius+17*Scale,FLinearColor(0,0,0,.5),16);
    Circle(Center,Radius+5*Scale,FLinearColor(.005,.009,.014,.96),1.5);
    Circle(Center,Radius,FLinearColor(.015,.021,.028,1),1.25);
    const bool HasImage = CapturedEpoch == Frame.Epoch && BirdView && BirdView->GetResource();
    const FTexture* Texture=HasImage ? BirdView->GetResource() : GWhiteTexture;
    const FMinimapBatch Tiles(*Canvas->Canvas,Texture);
    const float Shade=HasImage ? .85f : .22f;
    // Transform the existing world fog grid into the local fixed-scale view,
    // then clip terrain and fog together. UVs still address the whole-map capture.
    MinimapFog.Update(Data.Explored);
    MinimapFog.Visit(MapOrigin,MapScale,1.-1.25*Scale/Radius,[&](int32 CellX,int32 CellY,int32 Size)
    {
        const float X=float(CellX)/ERRecon::Grid-.5f;
        const float Y=float(CellY)/ERRecon::Grid-.5f;
        const float Step=float(Size)/ERRecon::Grid;
        TArray<FVector2D,TInlineAllocator<16>> Polygon;
        Polygon.Append({ToView(FVector2D(X,Y)),ToView(FVector2D(X+Step,Y)),ToView(FVector2D(X+Step,Y+Step)),ToView(FVector2D(X,Y+Step))});
        bool Inside=true; for (const auto& P:Polygon) Inside &= P.SizeSquared()<=.997;
        const FVector2D Min=Polygon[0], Max=Polygon[2];
        if (!Inside) for (int32 Edge=0; Edge<DiscSegments && Polygon.Num(); ++Edge)
        {
            const FVector2D Normal=Disc.Normals[Edge];
            const float Limit=Disc.Limit;
            // Clipping only shrinks the tile. Skip planes containing its original bounds.
            const FVector2D Furthest(Normal.X>0 ? Max.X:Min.X,Normal.Y>0 ? Max.Y:Min.Y);
            if (FVector2D::DotProduct(Furthest,Normal)<=Limit) continue;
            TArray<FVector2D,TInlineAllocator<16>> Clipped;
            for (int32 I=0; I<Polygon.Num(); ++I)
            {
                const FVector2D A=Polygon[I], B=Polygon[(I+1)%Polygon.Num()];
                const float DA=FVector2D::DotProduct(A,Normal)-Limit, DB=FVector2D::DotProduct(B,Normal)-Limit;
                if (DA<=0) Clipped.Add(A);
                if ((DA<0 && DB>0) || (DA>0 && DB<0)) Clipped.Add(FMath::Lerp(A,B,DA/(DA-DB)));
            }
            Polygon=MoveTemp(Clipped);
        }
        if (Polygon.Num()<3) return;
        const auto TileVertex = [&](const FVector2D& P)
        {
            const float Alpha=FMath::Clamp((1.f-P.Size())*Radius/(1.25f*Scale),0.f,1.f);
            return Tiles.Vertex(Center+Orient(P)*Radius,FLinearColor(Shade,Shade,Shade,Alpha),FVector2f(ToUV(P)));
        };
        const int32 First=TileVertex(Polygon[0]);
        int32 Previous=TileVertex(Polygon[1]);
        for (int32 I=2; I<Polygon.Num(); ++I)
        {
            const int32 Next=TileVertex(Polygon[I]);
            Tiles.Triangle(First,Previous,Next);
            Previous=Next;
        }
    });
    auto Project = [&](const FVector& Position)
    {
        const FVector P=(Position-ViewCenter)/ViewSpan;
        return Center+Orient(FVector2D(P.Y,-P.X))*(2*Radius);
    };
    const auto* GS=GetWorld()->GetGameState();
    const double Now=GS ? GS->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
    // Packet loss must never turn the last enemy sample into a lasting tracker.
    LastDrawnEnemies=0;
    if (Now-Data.SampleTime<1) for (const auto& Contact:Data.Contacts)
    {
        FVector Position=Contact.Position;
        float Yaw=Contact.Yaw;
        if (Contact.Self && PC->GetPawn()) { Position=PC->GetPawn()->GetActorLocation(); Yaw=PC->GetControlRotation().Yaw; }
        FVector2D P=Project(Position);
        const float Distance=(P-Center).Size();
        if (Distance>Radius) continue;
        // Keep a known contact near the rim legible instead of discarding it
        // merely because its outlined marker would overlap the circular edge.
        if (Distance>Radius-9*Scale) P=Center+(P-Center)*((Radius-9*Scale)/Distance);
        const auto Ink=ERRecon::TeamColor(Contact.Team);
        if (Contact.Skull)
        {
            // Upright silhouette and jaw, independent of the map heading.
            const FVector2D Cranium = P - FVector2D(0,1.5)*Scale;
            const auto Black = FLinearColor::Black;
            Circle(Cranium,7.5f*Scale,Black);
            HUD->DrawRect(Black,P.X-5*Scale,P.Y,10*Scale,8*Scale);
            Circle(Cranium,6*Scale,Ink);
            HUD->DrawRect(Ink,P.X-3.5f*Scale,P.Y,7*Scale,6.5f*Scale);
            for (float Side : {-1.f,1.f})
            {
                Circle(P+FVector2D(Side*2.4,-1)*Scale,2.1f*Scale,Black,.65f);
                HUD->DrawLine(P.X+Side*1.25f*Scale,P.Y+4*Scale,P.X+Side*1.25f*Scale,P.Y+7*Scale,Black,Scale);
            }
            continue;
        }
        if (Contact.Drone)
        {
            for (const FVector2D D : {FVector2D(1,1),FVector2D(1,-1)}) HUD->DrawLine(P.X-D.X*4*Scale,P.Y-D.Y*4*Scale,P.X+D.X*4*Scale,P.Y+D.Y*4*Scale,Ink,1.7f*Scale);
            continue;
        }
        const bool Enemy=Contact.Team!=Data.Team;
        if (Enemy)
        {
            ++LastDrawnEnemies;
            Circle(P,8*Scale,FLinearColor(.95,.95,.95,1)); Circle(P,6.7f*Scale,FLinearColor::Black);
            const FMinimapBatch Diamond(*Canvas->Canvas);
            const int32 Left=Diamond.Vertex(P-FVector2D(5.2,0)*Scale,Ink);
            const int32 Right=Diamond.Vertex(P+FVector2D(5.2,0)*Scale,Ink);
            Diamond.Triangle(Diamond.Vertex(P+FVector2D(0,5.2)*Scale,Ink),Left,Right);
            Diamond.Triangle(Diamond.Vertex(P-FVector2D(0,5.2)*Scale,Ink),Right,Left);
        }
        else { Circle(P,(Contact.Self?7:5.5)*Scale,FLinearColor::Black); Circle(P,(Contact.Self?5.2:4.2)*Scale,Ink); }
        const float Angle=FMath::DegreesToRadians(Yaw);
        const FVector2D Forward=Orient(FVector2D(FMath::Sin(Angle),-FMath::Cos(Angle)));
        HUD->DrawLine(P.X,P.Y,P.X+Forward.X*10*Scale,P.Y+Forward.Y*10*Scale,Contact.Self?FLinearColor::White:Ink,1.5f*Scale);
    }
    if (LastHUDSample!=Data.SampleTime && FParse::Param(FCommandLine::Get(),TEXT("ERReconAudit")))
    {
        LastHUDSample=Data.SampleTime;
        UE_LOG(LogTemp,Display,TEXT("ER_RECON_HUD epoch=%u team=%d enemies_drawn=%d age=%.2f view_yaw=%.1f"),Frame.Epoch,int32(Data.Team),LastDrawnEnemies,Now-Data.SampleTime,ViewYaw);
    }
    const FMinimapBatch Rim(*Canvas->Canvas);
    int32 Rings[3][DiscSegments];
    for (int32 Band=0; Band<3; ++Band)
    {
        const float R=Radius+(Band-1)*1.5f*Scale;
        const auto Tint=Color.CopyWithNewOpacity(Band==1 ? .75f : 0.f);
        for (int32 I=0; I<DiscSegments; ++I)
            Rings[Band][I]=Rim.Vertex(Center+Disc.Points[I]*R,Tint);
    }
    for (int32 I=0; I<DiscSegments; ++I)
    {
        const int32 J=(I+1)%DiscSegments;
        for (int32 Band=0; Band<2; ++Band)
        {
            Rim.Triangle(Rings[Band][I],Rings[Band+1][I],Rings[Band+1][J]);
            Rim.Triangle(Rings[Band][I],Rings[Band+1][J],Rings[Band][J]);
        }
    }
    // Fixed respawn-facing bearing, never a tracker of enemy pawns or current player position.
    const auto* Character=Cast<AERCharacter>(PC->GetPawn());
    const float SpawnYaw=Character?Character->SpawnFacingYaw:(Data.Team==EERTeam::Alpha?0.f:180.f);
    const FVector2D BearingDirection=FERHUDLayout::SpawnBearing(SpawnYaw,ViewYaw);
    const auto EnemyColor=ERRecon::TeamColor(Data.Team==EERTeam::Alpha?EERTeam::Omega:EERTeam::Alpha);
    const FVector2D BearingTangent(-BearingDirection.Y,BearingDirection.X);
    for (float Side : {1.f,-1.f})
    {
        const auto Ink=(Side>0 ? EnemyColor:Color).CopyWithNewOpacity(.95f);
        const FVector2D Base=Center+BearingDirection*((Radius+13*Scale)*Side);
        const FVector2D HalfWidth=BearingTangent*(5*Scale*Side);
        const int32 Tip=Rim.Vertex(Center+BearingDirection*((Radius+23*Scale)*Side),Ink);
        const int32 A=Rim.Vertex(Base+HalfWidth,Ink);
        const int32 B=Rim.Vertex(Base-HalfWidth,Ink);
        Rim.Triangle(Tip,A,B);
    }
    if(HUD->DroneIcon && HUD->DroneIcon->GetResource())
    {
        const float Height=24*Scale,Width=Height*(1008.f/913.f),Gap=6*Scale;
        const float Left=Center.X-(ERRecon::Stock*Width+(ERRecon::Stock-1)*Gap)*.5f;
        const int32 Remaining=FMath::Clamp(Data.Remaining,0,ERRecon::Stock);
        for(int32 I=0;I<ERRecon::Stock;++I)
        {
            FCanvasTileItem Icon(FVector2D(Left+I*(Width+Gap),Center.Y+Radius+34*Scale),
                HUD->DroneIcon->GetResource(),FVector2D(Width,Height),
                FVector2D(113.f/1254.f,168.f/1254.f),FVector2D(1121.f/1254.f,1081.f/1254.f),
                Color.CopyWithNewOpacity(I<Remaining?.9f:.33f));
            Icon.BlendMode=SE_BLEND_Translucent;Canvas->DrawItem(Icon);
        }
    }
}
