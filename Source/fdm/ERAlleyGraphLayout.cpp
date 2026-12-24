#include "ERAlleyGraphLayout.h"
#include <queue>
#include <functional>
#include "ERMapPlayability.h"
#include "ERLayoutSolids.h"
#include "ERProceduralMap.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace
{
constexpr double WallThickness=28;
constexpr double GroundBase=-535;
constexpr double Tread=36;
constexpr double LandingMargin=135;
constexpr double MaxRiser=18;

struct FPortal
{
    FVector2D Direction;
    double Angle, Width;
};
struct FRegion
{
    FVector2D Center;
    double Z=0, Radius=0;
    bool Plaza=false;
    TArray<FPortal> Portals;
};
struct FLink
{
    int32 A, B;
    double Width;
    bool Covered, Threshold;
    double RoofClearance;
};

struct FStaggeredJunction
{
    int32 Region=INDEX_NONE;
    int32 Neighbors[2]{INDEX_NONE,INDEX_NONE};
    double SpineHalf=0.;
    double MouthHalf[2]{0.,0.};
    TArray<FVector> Centerline;
};

bool ReadGraph(TArray<FRegion>& Regions,TArray<FLink>& Links,FStaggeredJunction& Junction)
{
    FString Text;
    const FString Path=FPaths::ProjectConfigDir()/TEXT("AlleysBlockout.json");
    TSharedPtr<FJsonObject> Root;
    if(!FFileHelper::LoadFileToString(Text,*Path) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root) || !Root)return false;
    const TArray<TSharedPtr<FJsonValue>> *Nodes=nullptr,*Edges=nullptr,*Positions=nullptr;
    double WidthScale=1.;
    if(Root->HasField(TEXT("corridor_width_scale")) &&
       (!Root->TryGetNumberField(TEXT("corridor_width_scale"),WidthScale) ||
        !FMath::IsFinite(WidthScale) || WidthScale<.6 || WidthScale>1.))return false;

    if(!Root->TryGetArrayField(TEXT("nodes"),Nodes) || !Root->TryGetArrayField(TEXT("edges"),Edges) ||
        !Root->TryGetArrayField(TEXT("original_embedding_m"),Positions) ||
        Nodes->Num()!=23 || Edges->Num()!=27 || Positions->Num()!=Nodes->Num())return false;
    for(int32 I=0;I<Nodes->Num();++I)
    {
        const auto Node=(*Nodes)[I]->AsObject();
        const TArray<TSharedPtr<FJsonValue>>* Coordinates=nullptr;
        double Id=0,Z=0,X=0,Y=0;
        bool Plaza=false;
        if(!Node || !Node->TryGetNumberField(TEXT("id"),Id) || Id!=I+1 ||
            !Node->TryGetNumberField(TEXT("elevation_m"),Z) ||
            !Node->TryGetBoolField(TEXT("plaza_candidate"),Plaza) ||
            !(*Positions)[I]->TryGetArray(Coordinates) || Coordinates->Num()!=2 ||
            !(*Coordinates)[0]->TryGetNumber(X) || !(*Coordinates)[1]->TryGetNumber(Y) ||
            !FMath::IsFinite(X) || !FMath::IsFinite(Y) || !FMath::IsFinite(Z) ||
            FMath::Abs(X)>250 || FMath::Abs(Y)>250 || FMath::Abs(Z)>20)return false;
        FRegion& Region=Regions.AddDefaulted_GetRef();
        Region.Center=FVector2D(X,Y)*100.;
        Region.Z=FMath::RoundToDouble(Z*100.);
        Region.Plaza=Plaza;
    }
    TSet<FIntPoint> Pairs;
    for(const auto& Value:*Edges)
    {
        const auto Edge=Value->AsObject();
        double From=0,To=0,Width=0;
        FString Kind;
        if(!Edge || !Edge->TryGetNumberField(TEXT("from"),From) || !Edge->TryGetNumberField(TEXT("to"),To) ||
            !Edge->TryGetStringField(TEXT("kind_hint"),Kind) || From<1 || To<=From || To>Regions.Num() ||
            FMath::FloorToDouble(From)!=From || FMath::FloorToDouble(To)!=To)return false;
        // The extracted wide cross-sections at open spaces have no prescribed corridor width.
        if(Kind==TEXT("open_space_transition"))Width=9.5;
        else if(!Edge->TryGetNumberField(TEXT("width_for_blockout_m"),Width))return false;
        if(!FMath::IsFinite(Width) || Width<2.4 || Width>10)return false;
        Width*=WidthScale;
        const int32 A=int32(From)-1,B=int32(To)-1;
        if(Pairs.Contains({A,B}))return false;
        Pairs.Add({A,B});
        Links.Add({A,B,Width*100.,Kind==TEXT("covered_passage"),Kind==TEXT("covered_transition"),285.});
        const FVector2D Direction=(Regions[B].Center-Regions[A].Center).GetSafeNormal();
        if(Direction.IsNearlyZero())return false;
        for(const int32 Index:{A,B})
        {
            const FVector2D Out=Index==A ? Direction:-Direction;
            Regions[Index].Portals.Add({Out,FMath::Atan2(Out.Y,Out.X),Width*100.});
        }
    }
    for(int32 I=0;I<Regions.Num();++I)
    {
        FRegion& Region=Regions[I];
        auto& Ports=Region.Portals;
        if(Ports.IsEmpty())return false;
        Ports.Sort([](const FPortal& A,const FPortal& B){return A.Angle<B.Angle;});
        Region.Radius=I==0 || I==14 ? 620. : Region.Plaza ? 420. : 310.;
        for(int32 P=0;P<Ports.Num();++P)
        {
            const auto& A=Ports[P];
            const auto& B=Ports[(P+1)%Ports.Num()];
            const double Gap=B.Angle-A.Angle+(P==Ports.Num()-1 ? 2*PI:0.);
            Region.Radius=FMath::Max(Region.Radius,A.Width*.5+92.);
            if(Gap<PI)Region.Radius=FMath::Max(Region.Radius,(FMath::Max(A.Width,B.Width)*.5+55.)/FMath::Max(.044,FMath::Tan(Gap*.5)));
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* Junctions=nullptr;
    if(!Root->TryGetArrayField(TEXT("junctions"),Junctions) || Junctions->Num()!=1)return false;
    const auto Entry=(*Junctions)[0]->AsObject();
    int32 RegionId=0;
    FString Kind;
    const TArray<TSharedPtr<FJsonValue>> *Ports=nullptr,*Line=nullptr;
    const TSharedPtr<FJsonObject>* Spine=nullptr;
    double SpineWidth=0;
    if(!Entry || !Entry->TryGetNumberField(TEXT("node_id"),RegionId) || !Regions.IsValidIndex(RegionId-1) ||
       !Entry->TryGetStringField(TEXT("kind"),Kind) || Kind!=TEXT("staggered_t_junction") ||
       !Entry->TryGetObjectField(TEXT("spine"),Spine) || !(*Spine)->TryGetNumberField(TEXT("width_m"),SpineWidth) ||
       SpineWidth<3 || SpineWidth>12 || !Entry->TryGetArrayField(TEXT("ports"),Ports) || Ports->Num()!=2 ||
       !Entry->TryGetArrayField(TEXT("internal_route_m"),Line) || Line->Num()!=4)return false;
    Junction.Region=RegionId-1;
    Junction.SpineHalf=SpineWidth*50.;
    FRegion& Hub=Regions[Junction.Region];
    for(int32 I=0;I<2;++I)
    {
        const auto Port=(*Ports)[I]->AsObject();
        int32 Neighbor=0;
        if(!Port || !Port->TryGetNumberField(TEXT("adjacent_node_id"),Neighbor) || !Regions.IsValidIndex(Neighbor-1) ||
           !Pairs.Contains({FMath::Min(Neighbor,RegionId)-1,FMath::Max(Neighbor,RegionId)-1}))return false;
        double Width=0.;
        const TArray<TSharedPtr<FJsonValue>>* Threshold=nullptr;
        if(!Port->TryGetNumberField(TEXT("width_m"),Width) || !FMath::IsFinite(Width) || Width<2.4 || Width>10. ||
           !Port->TryGetArrayField(TEXT("threshold_m"),Threshold) || Threshold->Num()!=3)return false;
        const TArray<TSharedPtr<FJsonValue>>* Endpoint=nullptr;
        if(!(*Line)[I*3]->TryGetArray(Endpoint) || Endpoint->Num()!=3)return false;
        for(int32 Axis=0;Axis<3;++Axis)
        {
            double A=0.,B=0.;
            if(!(*Threshold)[Axis]->TryGetNumber(A) || !(*Endpoint)[Axis]->TryGetNumber(B) || !FMath::IsNearlyEqual(A,B))return false;
        }
        Junction.Neighbors[I]=Neighbor-1;
        Junction.MouthHalf[I]=Width*50.;
    }
    for(const auto& Value:*Line)
    {
        const TArray<TSharedPtr<FJsonValue>>* P=nullptr;
        double X=0,Y=0,Z=0;
        if(!Value->TryGetArray(P) || P->Num()!=3 || !(*P)[0]->TryGetNumber(X) || !(*P)[1]->TryGetNumber(Y) ||
            !(*P)[2]->TryGetNumber(Z) || Z!=0 || !FMath::IsFinite(X) || !FMath::IsFinite(Y) || FVector2D(X,Y).Size()>20.)return false;
        // Reserve the authored junction independently of the shorter adjoining corridors.
        Hub.Radius=FMath::Max(Hub.Radius,FVector2D(X,Y).Size()*100.+190.);
        Junction.Centerline.Emplace(Hub.Center+FVector2D(X,Y)*100.,Hub.Z+100.);
    }
    if(Junction.Neighbors[0]==Junction.Neighbors[1] ||
       Junction.Centerline[3].Y-Junction.Centerline[0].Y<=Junction.MouthHalf[0]+Junction.MouthHalf[1])return false;
    return true;
}

FVector2D Left(FVector2D V){return {-V.Y,V.X};}

void Box(FERProceduralLayout& L,FVector2D At,double Bottom,double Top,FVector2D Size,
    EERBlockMaterial Material,FVector2D Along)
{
    FERLayoutFixedPiece P;
    P.Material=Material;
    P.Transform=FTransform(FRotator(0,FMath::RadiansToDegrees(FMath::Atan2(Along.Y,Along.X)),0),
        FVector(At,(Bottom+Top)*.5),FVector(Size,Top-Bottom)/100.);
    L.FixedPieces.Add(P);
}

void Wall(FERProceduralLayout& L,FVector2D A,FVector2D B,double Bottom,double Top)
{
    const FVector2D Span=B-A;
    if(Span.Size()<.5)return;
    Box(L,(A+B)*.5,Bottom,Top,{Span.Size()+1.,WallThickness},EERBlockMaterial::Brick,Span.GetSafeNormal());
}

void FloorSpan(FERProceduralLayout& L,FVector2D A,FVector2D B,FVector2D LeftOffset,double StartZ,double EndZ)
{
    L.FlatGroundQuads.Append({FVector(A-LeftOffset,StartZ),FVector(A+LeftOffset,StartZ),
        FVector(B+LeftOffset,EndZ),FVector(B-LeftOffset,EndZ)});
}


constexpr double FoundationBase=-60.;
void AddRoadFoundation(FERProceduralLayout& Layout,const FVector& A,const FVector& B,
    double Width,double Footing=FoundationBase)
{
    // The ground mesh supplies the road finish. A buried slab follows the grade
    // and a level footing closes the low end down to the common foundation.
    const FVector Low=A.Z<B.Z ? A:B;
    const FVector High=A.Z<B.Z ? B:A;
    const FVector Run=High-Low;
    const FRotator Rotation=Run.Rotation();
    const FVector Normal=Rotation.RotateVector(FVector::UpVector);
    const double Depth=(High.Z-Footing)/Normal.Z;
    const FVector Center=(Low+High)*.5-FVector(0,0,.5)-Normal*(Depth*.5);
    FERLayoutFixedPiece& Slab=Layout.FixedPieces.AddDefaulted_GetRef();
    Slab.Material=EERBlockMaterial::Stone;
    Slab.Transform=FTransform(Rotation,Center,FVector(Run.Size(),Width,Depth)/100.);
    Box(Layout,FVector2D((Low+High)*.5),Footing,Low.Z-.5,
        {Run.Size2D(),Width},EERBlockMaterial::Stone,FVector2D(Run).GetSafeNormal());
}

void AddDistrictGate(FERProceduralLayout& Layout,FVector2D Center,FVector2D Forward,double GateTop,
    const FERCellSettings& Cells,double GapHalf=14.)
{
    const FVector2D AcrossGate=Left(Forward);
    const auto Masonry=[&](double Y,double Width,double Depth,double Bottom,double Top)
    {
        Box(Layout,Center+AcrossGate*Y,Bottom,Top,{Width,Depth},EERBlockMaterial::Stone,Forward);
    };

    // The gate sits inside the level part of the underpass. Leave a full standing
    // opening below the spring line and follow the semicircle up to the vault.
    constexpr double Radius=175.,Spring=235.;
    for(const double Side:{-1.,1.})
    {
        Masonry(Side*262.5,62,175,0,GateTop);
        Masonry(Side*198,79,46,Spring-16,Spring);
        constexpr int32 Bands=24;
        constexpr double Width=Radius/Bands;
        for(int32 I=0;I<Bands;++I)
        {
            const double Offset=(I+.5)*Width;
            const double Soffit=Spring+FMath::Sqrt(Radius*Radius-Offset*Offset);
            Masonry(Side*Offset,62,Width,Soffit,GateTop);
        }

        if(GapHalf>14.)
        {
            // A projecting surround follows the intrados on both faces.
            Masonry(Side*193.,89,36,0,Spring-16);
            Masonry(Side*193.,105,54,0,36);
            Masonry(Side*193.,105,54,Spring-32,Spring);
            for(int32 I=0;I<9;++I)
            {
                const double Angle=(I+.5)*UE_DOUBLE_PI/18.;
                const FVector2D Base=Center+AcrossGate*(Side*194.*FMath::Sin(Angle));
                const FVector Radial(AcrossGate*(Side*FMath::Sin(Angle)),FMath::Cos(Angle));
                auto& Trim=Layout.FixedPieces.AddDefaulted_GetRef();
                Trim.Material=EERBlockMaterial::Stone;
                Trim.VisualOnly=true;
                Trim.Transform=FTransform(FRotationMatrix::MakeFromXZ(FVector(Forward,0),Radial).ToQuat(),
                    FVector(Base,Spring+194.*FMath::Cos(Angle)),FVector(.91,.325,.36));
            }
        }
        const FVector2D Hinge=Center+AcrossGate*(Side*Radius);
        const FVector2D Tip=Center+(Forward*(GapHalf>14. ? 159.:135.)+AcrossGate*GapHalf)*Side;
        const FVector2D Along=(Tip-Hinge).GetSafeNormal();
        const double Length=(Tip-Hinge).Size();
        // Local Z runs from hinge to tip, so the support system anchors only
        // the jamb edge. Local X is vertical and local Y spans the thickness.
        const FVector Span(Along,0),Up=FVector::UpVector,Across=Span^Up;
        const auto LeafPart=[&](EERBlockMaterial Material,double Bottom,double Height,
                                double Offset,double Thickness,double Inset,bool HingeSupport)
        {
            const FVector Origin=FVector(Hinge,Bottom)+Across*Offset+Span*Inset;
            const int32 Id=Layout.Panels.Num()*8;
            auto& Part=Layout.Panels.AddDefaulted_GetRef();
            Part.Id=Id;
            Part.Material=Material;
            Part.Transform=FTransform(FMatrix(Up,Across,Span,Origin));
            Part.Transform.SetScale3D(FVector::OneVector);
            Part.Size=FVector(Height,Thickness,Length-2.*Inset);
            Part.Cell=FVector(FERCellWorld::FitCell(Height,Cells.CellSize),Thickness,
                              FERCellWorld::FitCell(Part.Size.Z,Cells.CellSize));
            Part.bAnchorBottom=HingeSupport;
        };
        LeafPart(EERBlockMaterial::Wood,2.,GapHalf>14. ? 265.:223.,-5.,10.,0.,true);
        // Two separate skins touch the timber. Neither bridges an empty leaf
        // as a permanent collider when its supporting boards disappear.
        for(const double Z:{38.,GapHalf>14. ? 225.:175.})
            for(const double Offset:{-7.,5.})
                LeafPart(EERBlockMaterial::Metal,Z,9.,Offset,2.,4.,false);
    }

}

void BuildRegion(FERProceduralLayout& L,const FRegion& Region)
{
    // Each corridor meets a full-width opening. Connect the door corners with
    // short radial faces so the walls fit the adjacent streets.
    TArray<FVector2D> Corners;
    TSet<int32> OpenSides;
    auto DoorHalf=[](const FPortal& Portal){return Portal.Width*.5+WallThickness*.5;};
    for(int32 I=0;I<Region.Portals.Num();++I)
    {
        const auto& A=Region.Portals[I];
        const auto& B=Region.Portals[(I+1)%Region.Portals.Num()];
        const FVector2D Door=Region.Center+A.Direction*Region.Radius;
        const FVector2D Margin=Left(A.Direction)*DoorHalf(A);
        OpenSides.Add(Corners.Num());
        Corners.Append({Door-Margin,Door+Margin});
        const double Start=A.Angle+FMath::Atan(DoorHalf(A)/Region.Radius);
        const double End=B.Angle-FMath::Atan(DoorHalf(B)/Region.Radius)+
            (I==Region.Portals.Num()-1 ? 2*PI:0.);
        const int32 Segments=FMath::CeilToInt32((End-Start)/(PI/4.));
        for(int32 J=1;J<Segments;++J)
        {
            const double Angle=FMath::Lerp(Start,End,double(J)/Segments);
            Corners.Add(Region.Center+FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*Region.Radius);
        }
    }
    for(int32 I=0;I<Corners.Num();++I)
    {
        const FVector2D A=Corners[I],B=Corners[(I+1)%Corners.Num()],C=Region.Center;
        const FVector2D Mid=(A+B+C)/3.,AB=(A+B)*.5,BC=(B+C)*.5,CA=(C+A)*.5;
        // Clockwise quads partition the sector exactly, matching BuildFlatGround.
        for(const FVector2D& V:{A,CA,Mid,AB, B,AB,Mid,BC, C,BC,Mid,CA})
            L.FlatGroundQuads.Emplace(V,Region.Z);
        if(!OpenSides.Contains(I))Wall(L,A,B,GroundBase,Region.Z+(Region.Plaza ? 245.:295.));
    }
}

void BuildStaggeredJunction(FERProceduralLayout& L,const FRegion& Hub,const FStaggeredJunction& Junction)
{
    const FVector2D Center=Hub.Center;
    const double Low=Junction.Centerline[0].Y,High=Junction.Centerline[3].Y;
    // The inside corners are at different cross-streets. Keep the end of each
    // wall short of the other spokes so they can approach the central street.
    Wall(L,{Center.X-Junction.SpineHalf,Low+Junction.MouthHalf[0]},{Center.X-Junction.SpineHalf,High+65.},Hub.Z,Hub.Z+300.);
    Wall(L,{Center.X+Junction.SpineHalf,Low-65.},{Center.X+Junction.SpineHalf,High-Junction.MouthHalf[1]},Hub.Z,Hub.Z+300.);
    L.FeatureNames.Add(TEXT("Alleys.StaggeredJunction"));
    L.CrossingRoutes.Add(Junction.Centerline);
}

bool BuildLink(FERProceduralLayout& L,const FRegion& A,const FRegion& B,const FLink& Link,TArray<FVector>& Route)
{
    const FVector2D Direction=(B.Center-A.Center).GetSafeNormal();
    const FVector2D Begin=A.Center+Direction*A.Radius, End=B.Center-Direction*B.Radius;
    const double Run=(End-Begin)|Direction;
    const double Rise=FMath::Abs(A.Z-B.Z);
    const bool RoofedSteps=Link.Covered || Link.Threshold;
    const int32 Count=RoofedSteps ? FMath::CeilToInt32(Rise/MaxRiser):0;
    const double SlopeRun=RoofedSteps ? Count*Tread : Rise>0. ? Run-2.*LandingMargin:0.;
    if(Run+.01<SlopeRun+2.*LandingMargin || (!RoofedSteps && Rise>SlopeRun*.48))return false;

    const FVector2D HalfWidth=Left(Direction)*Link.Width*.5;
    const double Landing=(Run-SlopeRun)*.5;
    const FVector2D Before=Begin+Direction*Landing, After=End-Direction*Landing;
    Route={FVector(A.Center,A.Z+100),FVector(Begin,A.Z+100)};
    // Extend landings under the courtyard seam without coplanar overlap.
    const FVector2D AtA=Begin-Direction*4.,AtB=End+Direction*4.;
    const double StartFloor=A.Z-.5, EndFloor=B.Z-.5;
    if(Rise==0.)FloorSpan(L,AtA,AtB,HalfWidth,StartFloor,StartFloor);
    else
    {
        FloorSpan(L,AtA,Before,HalfWidth,StartFloor,StartFloor);
        FloorSpan(L,After,AtB,HalfWidth,EndFloor,EndFloor);
        if(!RoofedSteps)
        {
            FloorSpan(L,Before,After,HalfWidth,StartFloor,EndFloor);
            Route.Append({FVector(Before,A.Z+100),FVector(After,B.Z+100)});
        }
        else
        {
            const bool Rises=B.Z>A.Z;
            auto& Flight=L.StairRoutes.AddDefaulted_GetRef();
            Route.Emplace(Before-Direction*100,A.Z+100);
            Flight.Add(Route.Last());
            for(int32 J=0;J<Count;++J)
            {
                const double Top=FMath::Lerp(A.Z,B.Z,double(J+(Rises ? 1:0))/Count);
                const FVector2D At=Before+Direction*((J+.5)*Tread);
                Box(L,At,GroundBase,Top,{Tread,Link.Width},EERBlockMaterial::Concrete,Direction);
                Route.Emplace(At,Top+100);
                Flight.Add(Route.Last());
            }
            Route.Emplace(After+Direction*100,B.Z+100);
            Flight.Add(Route.Last());
        }
    }
    Route.Emplace(End,B.Z+100);
    Route.Emplace(B.Center,B.Z+100);

    const double WallHeight=RoofedSteps ? Link.RoofClearance+55.:Link.Width>=800 ? 235.:275.;
    const double Top=FMath::Max(A.Z,B.Z);
    for(const double Side:{-1.,1.})
    {
        const FVector2D Offset=Left(Direction)*(Link.Width*.5+WallThickness*.5)*Side;
        Wall(L,Begin+Offset,End+Offset,GroundBase,Top+WallHeight);
    }
    if(Link.Covered || Link.Threshold)
    {
        const FVector2D RoofStart=Link.Covered ? Begin:Before-Direction*45.;
        const double Length=Link.Covered ? Run:SlopeRun+90.;
        Box(L,RoofStart+Direction*(Length*.5),Top+Link.RoofClearance,Top+Link.RoofClearance+32.,
            {Length,Link.Width+2*WallThickness},EERBlockMaterial::Concrete,Direction);
    }
    return true;
}

bool StaggeredApproach(const FStaggeredJunction& Junction,const ERLayoutQueries::FLayoutSolids& Solids,
    FVector Center,FVector Door,int32 Neighbor,TArray<FVector>& FromCenter)
{
    FromCenter={Center};
    // Keep the last metres aligned with the actual opening. Starting the turn
    // at its edge can clip the end of a corridor wall as the capsule goes by.
    const FVector Inner=Door+(Center-Door).GetSafeNormal2D()*125.;
    if(Neighbor==Junction.Neighbors[0])
        FromCenter.Append({Junction.Centerline[1],Junction.Centerline[0]});
    else if(Neighbor==Junction.Neighbors[1])
        FromCenter.Append({Junction.Centerline[2],Junction.Centerline[3]});
    else if(!Solids.PawnClear(Center,Inner))
    {
        const double Low=Junction.Centerline[0].Y-155.,High=Junction.Centerline[3].Y+155.;
        const double Side=Door.X<Center.X ? -1.:1.;
        bool Found=false;
        for(const double Y:{Door.Y<Center.Y ? Low:High,Door.Y<Center.Y ? High:Low})
        {
            const FVector Turn(Center.X,Y,Center.Z);
            const FVector Outside(Center.X+Side*(Junction.SpineHalf+110.),Y,Center.Z);
            if(!Solids.PawnClear(Center,Turn) || !Solids.PawnClear(Turn,Outside) || !Solids.PawnClear(Outside,Inner))continue;
            FromCenter.Append({Turn,Outside});
            Found=true;
            break;
        }
        if(!Found)return false;
    }
    FromCenter.Append({Inner,Door});
    for(int32 I=1;I<FromCenter.Num();++I)
        if(!Solids.PawnClear(FromCenter[I-1],FromCenter[I]))return false;
    return true;
}

void AddSpawnCourt(FERProceduralLayout& L,const FRegion& Region,int32 Team)
{
    const FVector2D Ahead=Region.Portals[0].Direction,Side=Left(Ahead);
    const FVector2D Start=Region.Center-Ahead*350.;
    auto& Bank=Team==0 ? L.AlphaSpawns:L.OmegaSpawns;
    for(int32 I=0;I<10;++I)
        Bank.Emplace(FVector(Ahead,0).Rotation(),FVector(Start+Side*((I%5-2)*100.)-Ahead*((I/5)*100.),Region.Z+100));
    const FVector2D Screen=Region.Center-Ahead*120.;
    Wall(L,Screen-Side*230.,Screen+Side*230.,Region.Z,Region.Z+310.);
    auto& Zone=L.SpawnZones.AddDefaulted_GetRef();
    Zone.Team=Team;
    Zone.StartCount=Bank.Num();
    Zone.Center=FVector(Start,Region.Z+100);
    const TArray<FVector> Exit{Zone.Center,FVector(Start+Side*350.,Region.Z+100),
        FVector(Region.Center+Side*350.,Region.Z+100),FVector(Region.Center,Region.Z+100)};
    Zone.ExitRoute=Exit;
    L.RoomAccessRoutes.Add(Exit);
    L.SpawnExitRoutes.Add(Exit);
}
}

bool ERAlleyGraphLayout::Build(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    if(!Config.TemplateAsset || Config.TemplateAsset->Archetype!=EERMapArchetype::MiddleEasternAlleys ||
        Config.ExpectedTeamSize!=4)return false;
    TArray<FRegion> Regions;
    TArray<FLink> Links;
    FStaggeredJunction Junction;
    if(!ReadGraph(Regions,Links,Junction))
    {
        UE_LOG(LogTemp,Error,TEXT("ER_ALLEY_GRAPH_INPUT_INVALID expected Config/AlleysBlockout.json"));
        return false;
    }
    FERProceduralLayout L;
    FVector2D Half(0,0);
    for(const auto& Region:Regions)
    {
        Half=FVector2D::Max(Half,Region.Center.GetAbs()+FVector2D(Region.Radius*1.2));
        BuildRegion(L,Region);
    }
    L.ArenaSize=FVector(Half*2.,1400);
    L.FeatureNames.Add(TEXT("Alleys.GraphBlockout"));
    BuildStaggeredJunction(L,Regions[Junction.Region],Junction);
    const ERLayoutQueries::FLayoutSolids JunctionSolids(L);
    TArray<TArray<FVector>> Ways;
    for(const auto& Edge:Links)
    {
        auto& Walk=Ways.AddDefaulted_GetRef();
        if(!BuildLink(L,Regions[Edge.A],Regions[Edge.B],Edge,Walk))
        {
            UE_LOG(LogTemp,Error,TEXT("ER_ALLEY_GRAPH_LINK_TOO_SHORT from=%d to=%d"), Edge.A+1,Edge.B+1);
            return false;
        }
        if(Edge.A==Junction.Region || Edge.B==Junction.Region)
        {
            const bool StartsHere=Edge.A==Junction.Region;
            TArray<FVector> Approach;
            if(!StaggeredApproach(Junction,JunctionSolids,StartsHere ? Walk[0]:Walk.Last(),
                StartsHere ? Walk[1]:Walk.Last(1),StartsHere ? Edge.B:Edge.A,Approach))
            {
                UE_LOG(LogTemp,Error,TEXT("ER_ALLEY_GRAPH_JUNCTION_BLOCKED from=%d to=%d"), Edge.A+1,Edge.B+1);
                return false;
            }
            if(StartsHere)
            {
                Walk.RemoveAt(0,2);
                Walk.Insert(Approach,0);
            }
            else
            {
                Walk.SetNum(Walk.Num()-2);
                for(int32 I=Approach.Num()-1;I>=0;--I)Walk.Add(Approach[I]);
            }
        }
        L.RoomAccessRoutes.Add(Walk);
        (Edge.Covered ? L.TownInteriorRoutes:L.TownStreetRoutes).Add(Walk);
    }
    constexpr int32 Alpha=0,Omega=14;
    AddSpawnCourt(L,Regions[Alpha],0);
    AddSpawnCourt(L,Regions[Omega],1);
    L.Spawn=L.AlphaSpawns[0].GetLocation();

    // Breakable timber sits against the wall of each large junction, off the
    // spokes of the graph. It uses the same cell world as the other Alleys maps.
    for(const int32 Hub : {1,9})
    {
        const auto& Hall=Regions[Hub];
        double Best=0,Azimuth=0;
        for(int32 I=0;I<Hall.Portals.Num();++I)
        {
            const double A=Hall.Portals[I].Angle;
            const double B=Hall.Portals[(I+1)%Hall.Portals.Num()].Angle+(I==Hall.Portals.Num()-1 ? 2*PI:0.);
            if(B-A>Best){Best=B-A;Azimuth=(A+B)*.5;}
        }
        for(const double Fraction:{.68,.78,.87})
        {
            const FVector2D At=Hall.Center+FVector2D(FMath::Cos(Azimuth),FMath::Sin(Azimuth))*Hall.Radius*Fraction;
            const auto NearWalk=[&](const TArray<FVector>& Walk)
            {
                for(int32 I=1;I<Walk.Num();++I)
                {
                    if(FMath::Abs(Walk[I-1].Z-(Hall.Z+100.))>25. && FMath::Abs(Walk[I].Z-(Hall.Z+100.))>25.)continue;
                    const FVector A(Walk[I-1].X,Walk[I-1].Y,0),B(Walk[I].X,Walk[I].Y,0);
                    if(FMath::PointDistToSegmentSquared(FVector(At,0),A,B)<FMath::Square(145.))return true;
                }
                return false;
            };
            // The compact placements bend some spokes. Reserve their final paths
            // as well as the authored crossing before furnishing the junction.
            if(L.RoomAccessRoutes.ContainsByPredicate(NearWalk) || L.CrossingRoutes.ContainsByPredicate(NearWalk))continue;
            ERProcedural::AddPieceCells(L.Panels.Num(),EERBlockMaterial::Wood,FBox(
                FVector(At-FVector2D(55),Hall.Z),FVector(At+FVector2D(55),Hall.Z+120)),true,Cells,L.Panels);
            break;
        }
    }


    // Patrol walks an exact chain of the input edges and returns by the same way.
    TArray<int32> Parents,Via,Queue{Alpha};
    Parents.Init(INDEX_NONE,Regions.Num());
    Via.Init(INDEX_NONE,Regions.Num());
    Parents[Alpha]=Alpha;
    for(int32 Q=0;Q<Queue.Num();++Q)
        for(int32 I=0;I<Links.Num();++I)
        {
            const FLink& Edge=Links[I];
            const int32 At=Queue[Q],Other=Edge.A==At ? Edge.B:Edge.B==At ? Edge.A:INDEX_NONE;
            if(Other==INDEX_NONE || Parents[Other]!=INDEX_NONE)continue;
            Parents[Other]=At;Via[Other]=I;Queue.Add(Other);
        }
    if(Queue.Num()!=Regions.Num())return false;
    TArray<FVector> Patrol;
    for(int32 At=Omega;At!=Alpha;At=Parents[At])
    {
        const int32 Edge=Via[At];
        const auto& Way=Ways[Edge];
        for(int32 J=0;J<Way.Num()-1;++J)
            Patrol.Add(Way[Links[Edge].A==At ? J:Way.Num()-1-J]);
    }
    Patrol.Emplace(Regions[Alpha].Center,Regions[Alpha].Z+100);
    const int32 Outbound=Patrol.Num();
    for(int32 J=Outbound-2;J>0;--J){const FVector Point=Patrol[J];Patrol.Add(Point);}
    L.Routes={L.SpawnExitRoutes[0],MoveTemp(Patrol),L.SpawnExitRoutes[1]};
    if(!ERPlayability::InitialSpawnsOccluded(L) || !ERProcedural::ApplyMapTheme(Config,L))return false;
    UE_LOG(LogTemp,Display,TEXT("ER_ALLEY_GRAPH regions=%d links=%d stairs=%d"),Regions.Num(),Links.Num(),L.StairRoutes.Num());
    Out=MoveTemp(L);
    return true;
}


bool ERAlleyGraphLayout::ExportObj(const FERProceduralLayout& Layout)
{
    const FString Root=FPaths::IsProjectFilePathSet() ? FPaths::GetPath(FPaths::GetProjectFilePath())/TEXT("Saved"):FPaths::ProjectSavedDir();
    FString Directory=Root/TEXT("Exports/Alleys");
    if(!IFileManager::Get().MakeDirectory(*Directory,true))return false;
    FString Obj=TEXT("# Alleys blockout, metres, Z up\nmtllib alleys-blockout.mtl\no Ground\nusemtl Ground\n");
    int32 Next=1;
    auto Vertex=[&](const FVector& Point)
    {
        Obj+=FString::Printf(TEXT("v %.5f %.5f %.5f\n"),Point.X*.01,-Point.Y*.01,Point.Z*.01);
    };
    for(int32 I=0;I<Layout.FlatGroundQuads.Num();I+=4)
    {
        for(int32 J=0;J<4;++J)Vertex(Layout.FlatGroundQuads[I+J]);
        Obj+=FString::Printf(TEXT("f %d %d %d\nf %d %d %d\n"),Next,Next+1,Next+2,Next,Next+2,Next+3);
        Next+=4;
    }
    for(int32 I=0;I<Layout.FixedPieces.Num();++I)
    {
        const auto& Piece=Layout.FixedPieces[I];
        const bool JunctionWall=Layout.CrossingRoutes.Num()==1 && Layout.CrossingRoutes[0].Num()==4 &&
            Piece.Material==EERBlockMaterial::Brick && FMath::IsNearlyEqual(Piece.Transform.GetScale3D().Z,3.) &&
            FVector::Dist2D(Piece.Transform.GetLocation(),(Layout.CrossingRoutes[0][1]+Layout.CrossingRoutes[0][2])*.5)<1300.;
        Obj+=FString::Printf(TEXT("o %s_%d\nusemtl %s\n"),JunctionWall ? TEXT("Junction_10"):TEXT("Block"),I,
            JunctionWall ? TEXT("JunctionStone"):Piece.Material==EERBlockMaterial::Brick ? TEXT("Brick"):TEXT("Concrete"));
        for(const double Z:{-50.,50.})
            for(const double Y:{-50.,50.})
                for(const double X:{-50.,50.})Vertex(Piece.Transform.TransformPosition({X,Y,Z}));
        constexpr int32 Faces[][4]={{0,1,3,2},{4,6,7,5},{0,4,5,1},{2,3,7,6},{0,2,6,4},{1,5,7,3}};
        for(const auto& Face:Faces)
            Obj+=FString::Printf(TEXT("f %d %d %d %d\n"),Next+Face[0],Next+Face[1],Next+Face[2],Next+Face[3]);
        Next+=8;
    }
    const FString Mtl=TEXT("newmtl Ground\nKd 0.63 0.56 0.44\n\nnewmtl Brick\nKd 0.74 0.68 0.56\n\nnewmtl Concrete\nKd 0.48 0.49 0.47\n\nnewmtl JunctionStone\nKd 0.76 0.45 0.25\n");
    const auto Encoding=FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
    const FString Final=Directory/TEXT("alleys-blockout.obj");
    const FString Temporary=Directory/TEXT("alleys-blockout.obj.tmp");
    return FFileHelper::SaveStringToFile(Mtl,*(Directory/TEXT("alleys-blockout.mtl")),Encoding) &&
        FFileHelper::SaveStringToFile(Obj,*Temporary,Encoding) && IFileManager::Get().Move(*Final,*Temporary,true);
}

namespace AlleysDistricts
{
// Match random.Random(integer).randrange in alleys-mutate-plans.py. Only the
// first twist is needed for the small number of choices in one district.
struct FPlanRandom
{
    uint32 State[624];
    int32 Cursor=624;
    explicit FPlanRandom(uint32 Seed)
    {
        State[0]=19650218u;
        for(uint32 I=1;I<624;++I)State[I]=1812433253u*Mix(State[I-1])+I;
        uint32 I=1;
        for(int32 Pass=0;Pass<2;++Pass)
            for(int32 J=0;J<624-Pass;++J)
            {
                State[I]=(State[I]^(Mix(State[I-1])*(Pass ? 1566083941u:1664525u)))+(Pass ? 0u-I:Seed);
                if(++I==624){State[0]=State[623];I=1;}
            }
        State[0]=0x80000000u;
    }
    static uint32 Mix(uint32 V){return V^(V>>30);}
    int32 Pick(uint32 Count)
    {
        for(;;)
        {
            if(Cursor==624)
            {
                for(int32 I=0;I<624;++I)
                {
                    const uint32 V=(State[I]&0x80000000u)|(State[(I+1)%624]&0x7fffffffu);
                    State[I]=State[(I+397)%624]^(V>>1)^((V&1u) ? 0x9908b0dfu:0u);
                }
                Cursor=0;
            }
            uint32 V=State[Cursor++];
            V^=V>>11; V^=(V<<7)&0x9d2c5680u; V^=(V<<15)&0xefc60000u; V^=V>>18;
            V>>=31-FMath::FloorLog2(Count);
            if(V<Count)return int32(V);
        }
    }
};

enum : uint16 { Low=1,High=2,Roof=4,Tunnel=8,Slot=16,Incline=32,Square=64,Pit=128 };
struct FStreet { FVector2D A,B; double Radius; uint16 Flags; };
struct FLot { FVector2D At,Half; uint16 Flags; };
// Shared topology. Each side gets its own embedding around a single square.
// Heights belong to passages: two edges at the same XY only exchange
// floors at an explicit stair hall or ramp.
struct FGalleryGraph
{
    enum ERoom { BaseEntry, NearLane, FarLane, Fork, ReturnFork, Mid, Gate,
        House, Market, Palace, Piazza, GalleryTurn, PalaceTurn, RampTop,
        RampExit, Junction, RoomCount };
    struct FEdge { ERoom From,To; uint16 Flags; double Radius; bool Opposite; };
    FVector2D Rooms[RoomCount]{};
    TArray<FEdge> Edges;
    bool Inverted=false;
    double RampSign=1.;
    void Join(ERoom A,ERoom B,uint16 Flags=Low,double Radius=3.,bool Opposite=false)
    {
        Edges.Add({A,B,Flags,Radius,Opposite});
    }
    void Generate(FPlanRandom& Random,int32 Team,double BaseY,double LaneX)
    {
        const double Wing=26.+4.*Random.Pick(Team==2 ? 2:5);
        const double Offset=4.*(Random.Pick(5)-2);
        const double North=12.+2.*Random.Pick(3);
        const double South=-12.-2.*Random.Pick(3);
        Inverted=Random.Pick(2)!=0;
        RampSign=Random.Pick(2) ? 1.:-1.;
        Rooms[BaseEntry]={0,BaseY};
        Rooms[NearLane]={LaneX,24};
        Rooms[FarLane]={-LaneX,24};
        Rooms[Fork]={LaneX,14};
        Rooms[ReturnFork]={-LaneX,14};
        Rooms[Mid]={LaneX,0};
        Rooms[Gate]={19,0};
        Rooms[House]={Wing,Offset};
        Rooms[Market]={Wing+2.*(Random.Pick(5)-2),North};
        Rooms[Palace]={Wing+2.*(Random.Pick(5)-2),South};
        Rooms[GalleryTurn]={16.+Random.Pick(7),North};
        Rooms[PalaceTurn]={16.+Random.Pick(7),South};
        Rooms[RampTop]={47,24*RampSign};
        Rooms[RampExit]={47,19*RampSign};
        Rooms[Junction]={0,8.+Random.Pick(10)};

        // Preserve both base exits and the continuous ground patrol.
        Join(BaseEntry,NearLane);Join(BaseEntry,FarLane);
        Join(NearLane,Fork);Join(FarLane,ReturnFork);
        Join(Fork,Mid);Join(Mid,ReturnFork,Low,3.,true);
        Join(Mid,Gate,Low|Tunnel,3.5);Join(Gate,House,Low|Tunnel);
        Join(Piazza,Mid,High);
        Join(RampTop,RampExit,High);
        Join(RampExit,RampSign>0 ? Market:Palace,High);

        // Swap the covered branch and its ground approach together.
        const ERoom Upper=Inverted ? Market:Palace;
        const ERoom Lower=Inverted ? Palace:Market;
        const ERoom UpperTurn=Inverted ? GalleryTurn:PalaceTurn;
        const ERoom LowerTurn=Inverted ? PalaceTurn:GalleryTurn;
        Join(House,Upper,High|Roof);Join(Upper,UpperTurn,High|Roof);
        Join(UpperTurn,Piazza,High);
        Join(House,Lower,Low);Join(Lower,LowerTurn,Low,2.5);
        Join(LowerTurn,Inverted ? ReturnFork:Fork,Low,2.5,Inverted);
        Join(House,Lower,High);Join(Lower,Piazza,High,2.5);
        if(Team>=6)Join(Market,Palace,High);
        if(Team==2)return;

        // Rewire the middle as a direct crossing, staggered fork or tunnel.
        switch(Random.Pick(3))
        {
        case 0: Join(Fork,ReturnFork,Low,2.);break;
        case 1: Join(Fork,Junction);Join(Junction,ReturnFork,Low,2.);break;
        default: Join(Fork,Junction,Low|Tunnel,2.5);
                 Join(Junction,Mid,Low|Tunnel,2.5,true);break;
        }
        if(Random.Pick(2))Join(NearLane,FarLane);
        if(Random.Pick(2))Join(UpperTurn,Mid,High,2.);
        if(Team>=4 || Random.Pick(2))
        {
            Join(House,Upper,Low|Tunnel,2.5);
            if(Inverted)Join(Upper,Fork,Low,2.5);
            else Join(Upper,ReturnFork,Low,2.5,true);
        }
    }
};

struct FPlan
{
    TArray<FStreet> Streets;
    TArray<FLot> Lots;
    TArray<FVector2D> Halls,Ramps;
    // Bases are stored in each team's local frame, facing toward negative Y.
    FVector2D Bases[2]{},SquareCenter{};
    double UpperZ=569.;
    int32 Travel[2][3]{};
    bool Asymmetric=false;
    FVector2D PlazaCover{13.,4.8};
    int32 SpawnY=0,Lane=0;
    // Classic is drawn in metres, with positive Y at the first screened base.
    FVector2D LongStart{},LongEnd{},Vestibule{},PitMouth{},ShortBend{},Court{},Market{},Elbow{};

    // The side streets of Classic. Long, Short and the tunnel are common to all of them.
    enum class ENetwork : uint8 { Direct, BackLane, UpperFork, MidSquare };

    void Draw(int32 Team,uint32 Seed,bool Galleries,ENetwork Network,bool Compact)
    {
        FPlanRandom R(Seed);
        const double Base=Team==2 ? (Galleries ? 34.:31.):38.;
        SpawnY=Team<=3 ? int32(Base):48+3*(Team-4);
        Bases[0]=Bases[1]=FVector2D(0,SpawnY);
        const auto Road=[&](FVector2D A,FVector2D B,uint16 Flags=Low,double Radius=3.)
        {
            Streets.Add({A,B,Radius,Flags});Streets.Add({-A,-B,Radius,Flags});
        };
        const auto Lot=[&](FVector2D At,FVector2D Half,uint16 Flags)
        {
            Lots.Add({At,Half,Flags});Lots.Add({-At,Half,Flags});
        };
        const auto Hall=[&](FVector2D At)
        {
            Halls.Append({At,-At});
            Lot(At,{4,5},Low|High|Roof);
            Lot(At,{2,4},Slot);
        };
        if(!Galleries)
        {
            // The central street, dogleg, underpass, stair and long ramp are
            // distinct paths. Move their junctions together as blocks grow.
            // The same area makes a long narrow district or a short wide one.
            const int32 Stretch=Compact ? 0 : R.Pick(7)-3;
            SpawnY+=Team==2 ? Stretch : FMath::RoundToInt32(Stretch*(Team==3 ? 1.4:2.));
            Bases[0].Y=Bases[1].Y=SpawnY;
            // The outer annexes must stay on the tile grid.
            const double Far=SpawnY,LongX=FMath::Min(66.,27.+6.*(Team-2)+R.Pick(4)-1.-FMath::RoundToDouble(Stretch*(Team<4 ? 1.4:2.)));
            const double Turn=Far-12.-R.Pick(Team==2 ? 5:8);
            // The rear stair of a large district lines up with the hall.
            const double HallX=FMath::Max(Team==2 ? 14.:16.,Team<6 ? LongX-9.-R.Pick(Team<4 ? 6:12):LongX-10.-2.*R.Pick(7));
            const double Landing=Far-17.+R.Pick(4);
            const double Passage=FMath::Clamp(FMath::FloorToDouble(LongX*(.44+.05*R.Pick(5))),12.,Team<6 ? LongX-11.:HallX-8.);
            const double CourtWidth=(Team<4 ? 7.:10.)+(Compact ? 0:R.Pick(4));
            const double Back=(Team<4 ? 6.:9.)+(Compact ? 0:R.Pick(4));
            LongStart={LongX,21.-Landing};
            LongEnd={LongX,-Landing};
            Vestibule={Passage,Turn};
            PitMouth={LongX,Turn+6};
            Court={LongX-CourtWidth+4.,-Landing-Back};
            PlazaCover=Court+FVector2D(-3,-3);
            ShortBend={5.,-Landing+R.Pick(4)};
            Ramps.Append({LongStart,-LongStart});
            // Long leaves directly from the outer exit. Mid turns off the market exit.
            Bases[0].X=Bases[1].X=7.;
            Lot(Bases[0],{8,7},Low);
            Road({0,Far-3.},{0,0},Low,3.5);
            // Long doors open into a covered room before the street turns.
            const FVector2D Approach(Passage-7.,Turn),Corner(LongX,Turn);
            Road({7,Far-3.},Approach);
            Road(Approach,Corner,Low,3.5);
            Lot(Vestibule,{5,4},Low|Tunnel);
            Lot(Corner,{5,6},Low);
            Road(Corner,LongStart,Low,4.);
            Lot(PitMouth+FVector2D(0,6),{3,6},Low|Pit);
            Lot(Court,{CourtWidth,Back},High|Square);

            // The short walk runs beside mid, then turns across the valley
            // above the tunnel. Keep its transfer to the stairs at the far end.
            Hall({HallX,0});
            Road({3,0},{HallX,0},Low|Tunnel,3.5);
            Lot({0,0},{4,4},Low);
            Lot({0,11},{3,7},Low);
            Road({HallX,0},{LongX,FMath::Max(LongStart.Y,2.)},Low,2.5);
            Road({HallX,0},{ShortBend.X,0},High,2.5);
            // The catwalk shares a wall with mid. Leave the street open
            // to the sky except at the actual crossing.
            Road({ShortBend.X,0},ShortBend,High,2.5);
            Lot({5,-9},{2,6},High);
            Road(ShortBend,{Court.X-3.,Court.Y+4.},High,3.);
            Lot({11,0},{5,3},High);
            // Join the two catwalks on the tunnel roof. The lower street
            // remains open below, with no transfer through the solid deck.
            Lot({0,0},{6,2},High);
            const bool Settled=Team>=6;
            Market={HallX+(Settled ? 0:R.Pick(9)-6),-Landing-(Settled ? 4:2+R.Pick(5))};
            // The covered bend clears the lip of Short beside Mid.
            Elbow={FMath::Max(9.5,HallX-(Settled ? 5:2+R.Pick(7))),-(Settled ? 12.:10.+R.Pick(6))};
            Road({0,-Far+4.},Market);
            Road(Market,Elbow,Low|Tunnel,3.);
            Road(Elbow,{HallX,0},Low|Tunnel,3.);
            if(Team>=3)
            {
                // A second entrance from mid leads into the covered bend.
                Road({0,-15.},Elbow,Low,2.5);
                Lot(Elbow,{5,4},Low|Tunnel);
            }
            const bool Rear=Network==ENetwork::BackLane,Loft=Network==ENetwork::UpperFork;
            const bool MidCourt=Network==ENetwork::MidSquare;
            if(Rear && Team<6)
            {
                // A lane behind the houses leaves the base for the last stretch before the ramp.
                Road({7,Far-2.},{LongX-10.,Far-2.},Low,2.5);
                Road({LongX-10.,Far-2.},{LongX-10.,Turn},Low,2.5);
            }
            if(Loft && Team<5)
            {
                // A second gallery leaves the stair hall and reaches the upper court from the back.
                const FVector2D Fork(FMath::Max(HallX-8.,9.),-Landing-2.);
                Road({HallX,0},Fork,High,2.5);
                Road(Fork,Court,High,2.5);
            }
            if(MidCourt)
            {
                // A square opens on one side of each half of Mid, with its own way to the long doors.
                Lot({-5.-R.Pick(3),17.+R.Pick(3)},{6.,5.},Low);
                Road({0,17.},Vestibule,Low,2.);
            }
            if(Team>=4)
            {
                if(!MidCourt)Lot(Market,{7,6},Low);
                // Recesses opposite the long doors, with a different court
                // depth and a staggered frontage on the way to the ramp.
                if(!Loft)Lot({LongX+4.,Turn-3.},{6.,7.},Low);
                if(!Rear)Lot({LongX+2.,5.-R.Pick(5)},{5.,6.},Low);
                if(!Rear || Team>=6)
                {
                    Road({0,Far-2.},{Passage,Far-2.});
                    Road({Passage,Far-2.},Vestibule,Low,2.5);
                }
                if(Team<8 && !MidCourt)Road({HallX,0},{Passage,Turn-6.},Low,2.5);
                if(Team==8 || !MidCourt)Road({Passage,Turn-6.},Vestibule,Low,2.5);
                if(Loft || (!MidCourt && R.Pick(2)))Road(Elbow,{ShortBend.X,-Landing},Low,2.);
                else if(!MidCourt)Road({0,16},Vestibule,Low,2.);
            }
            // A large back-lane district keeps its blocks whole where the others cut them with a fork.
            if(Team>=5 && !(Rear && Team>=6))
            {
                const FVector2D Fork(HallX-12.,-Landing);
                Road(Market,Fork);Road(Fork,{0,-Landing});
                Road({HallX,0},Fork,High,2.5);
                Road(Fork,Court,High);
            }
            if(Team>=6)
            {
                // Keep the entire landing south of the Short centreline.
                const FVector2D BackStair(HallX-8.,-Landing-13.);
                Road(BackStair,Market,Low|Tunnel,3.);
                Hall(BackStair);
                // Its upper exit always reaches the court, however far the hall stands from Long.
                Road(BackStair+FVector2D(3.,2.5),Court,High,2.5);
                if(Rear || Loft)
                {
                    Road({Passage,Far-2.},{LongX-10.,Far-2.});
                    Road({LongX-10.,Far-2.},{LongX-10.,Turn});
                }
            }
            if(Team>=7)
            {
                const FVector2D Annex(LongX+11.,Turn-6.);
                Road(Annex,Corner);Road(Annex,LongStart);
                Lot(Annex,{6,7},Low);
            }
            if(Team>=8)
            {
                Hall({Passage,Turn-10.});
                // Align both levels with the aisles alongside the two
                // stair slots. Neither centre is a traversable landing.
                Road({HallX-3.,0},{Passage+3.,Turn-14.},Low|High,2.5);
                Road({Passage,Turn-10.},{ShortBend.X,14},High);
                Road({ShortBend.X,14},{ShortBend.X,0},High);
            }
            return;
        }
        // Preserve the published Galleries seed stream, including the draws
        // originally shared with the old street layout.
        const bool Twin=R.Pick(2)==0;
        R.Pick(2);R.Pick(3);
        const int32 Slope=R.Pick(3)-1;
        R.Pick(3);R.Pick(2);R.Pick(2);
        if(Twin)R.Pick(2);
        R.Pick(3);R.Pick(5);
        constexpr int32 Lanes[]={7,9,11};
        Lane=Lanes[R.Pick(3)];
        R.Pick(2);
        if(Team>2)R.Pick(3);
        {
            FGalleryGraph Graph;
            Graph.Generate(R,Team,Base,Lane);
            const auto& Nodes=Graph.Rooms;
            Asymmetric=true;
            // Keep the tallest riser below 18 cm and the lowest vault above the gate.
            UpperZ=432.+32.*R.Pick(5);
            const double Shift=R.Pick(2) ? 1.:-1.;
            SquareCenter={Shift*(4.+R.Pick(4)),double(R.Pick(7)-3)};
            const double Width=Team==2 ? 10.:14.,Depth=Team==2 ? 7.:10.;
            Lots.Add({SquareCenter,{Width,Depth},High|Square});
            PlazaCover={Width-4.,Depth-3.};
            const double Drift=Team==2 ? double(R.Pick(7)-3):double(R.Pick(17)-8);
            const double Retreat=double(R.Pick(5)-2);
            for(int32 I=0;I<2;++I)
            {
                const double S=I ? -1.:1.;
                Bases[I]={Drift+R.Pick(7)-3,SpawnY+Retreat+R.Pick(5)-2};
                if(Team==2)Bases[I].Y=34.+R.Pick(2);
                Lots.Add({Bases[I]*S,{8,7},Low});
                if(Team>=4)
                    Streets.Add({FVector2D(Bases[I].X,Bases[I].Y-2)*S,FVector2D(0,Base)*S,3.,Low});
            }
            // Keep equivalent destinations on both sides, but fit the second
            // building and its approach independently. Portals follow the rooms.
            FVector2D Mate[FGalleryGraph::RoomCount];
            for(int32 I=0;I<FGalleryGraph::RoomCount;++I)Mate[I]=-Nodes[I];
            Mate[FGalleryGraph::House]={-26.-4.*R.Pick(Team==2 ? 2:5),4.*(R.Pick(5)-2)};
            Mate[FGalleryGraph::Market].X=Mate[FGalleryGraph::House].X+R.Pick(7)-3;
            Mate[FGalleryGraph::Palace].X=Mate[FGalleryGraph::House].X+R.Pick(7)-3;
            Mate[FGalleryGraph::Junction].X=R.Pick(9)-4.;
            const auto MarketRoom=Graph.Inverted ? FGalleryGraph::Palace:FGalleryGraph::Market;
            for(int32 I=0;I<2;++I)
            {
                FVector2D* Rooms=I ? Mate:Graph.Rooms;
                const double S=I ? -1.:1.;
                Rooms[FGalleryGraph::BaseEntry]=Team>=4 ? FVector2D(0,Base)*S:
                    FVector2D(Bases[I].X,Bases[I].Y-2)*S;
                Rooms[FGalleryGraph::Piazza]=FVector2D(SquareCenter.X+S*(Width-4.),SquareCenter.Y+S*3.);
                const FVector2D HouseAt=Rooms[FGalleryGraph::House];
                Halls.Add(HouseAt);
                Lots.Add({HouseAt,{4,5},Low|High|Roof});
                Lots.Add({HouseAt,{2,4},Slot});
                if(Team>2)Lots.Add({Rooms[MarketRoom],{5,4},Low|Tunnel});
            }
            const FVector2D Landing(Lane,24*Graph.RampSign);
            Ramps.Append({Landing,-Landing});
            for(const auto& Edge:Graph.Edges)
            {
                Streets.Add({Nodes[Edge.From],Edge.Opposite ? Mate[Edge.To]:Nodes[Edge.To],Edge.Radius,Edge.Flags});
                Streets.Add({Mate[Edge.From],Edge.Opposite ? Nodes[Edge.To]:Mate[Edge.To],Edge.Radius,Edge.Flags});
            }
        }
        if(Team<4)return;
        Streets.Add({Halls[0],{53,0},3.,Low});
        Streets.Add({Halls[1],{-53,0},3.,Low});
        Lot({53,41},{7,7},Low);
        for(const double S:{1.,-1.})
        {
            if(Team==4 && S<0)continue;
            Streets.Add({Bases[0],{38*S,double(SpawnY)},3.,Low});
            Streets.Add({-Bases[1],{-38*S,-double(SpawnY)},3.,Low});
            Road({38*S,double(SpawnY)},{53*S,41});Road({53*S,41},{53*S,0});
        }
        const double Side=Slope ? Slope:1.;
        if(Team>=6)
        {
            Streets.Add({Halls[0],{53,0},3.,High});
            Streets.Add({Halls[1],{-53,0},3.,High});
            Hall({53,0});Road({53,0},{53,24*Side},High);Road({53,24*Side},{44,24*Side},High);
        }
        if(Team>=7)
        {
            Road({68,-20},{68,20},Low,2);
            for(const double S:{1.,-1.})Road({53,S*20},{68,S*20},Low,2);
            if(Team<8 || Side>0)Lot({68,20},{6,6},Low);
        }
        if(Team>=8)
        {
            Hall({68,-20*Side});
            Road({53,0},{49,-14*Side},High);Road({49,-14*Side},{68,-20*Side},High);
        }
    }
};

// Rasterize the two storeys independently. A shared XY coordinate is never
// a vertical connection unless a hall explicitly reserves a stair opening.
struct FGrid
{
    static constexpr int32 Half=96,N=2*Half;
    TArray<uint16> Tiles;
    uint16& At(int32 X,int32 Y){return Tiles[(Y+Half)*N+X+Half];}
    void Rect(int32 X,int32 Y,int32 W,int32 H,uint16 Flags,bool Replace=false)
    {
        for(int32 J=Y-H;J<Y+H;++J)for(int32 I=X-W;I<X+W;++I)
        {
            auto& V=At(I,J);
            V=Replace ? Flags:V|Flags;
        }
    }
    // Flood the actual floor masks. Only the two ends of a ramp and the
    // landings of a stair can change level. Reject isolated fragments.
    bool Connected(FPlan& P)
    {
        TArray<uint16> Open;
        Open.Reserve(Tiles.Num());
        for(const uint16 V:Tiles)
            Open.Add((V&Slot) ? 0:(V&(Low|High)));
        TMultiMap<int32,int32> Transfers;
        const auto Index=[](int32 X,int32 Y){return (Y+Half)*N+X+Half;};
        const auto Join=[&](int32 A,int32 B)
        {
            Transfers.Add(A*4+Low,B*4+High);
            Transfers.Add(B*4+High,A*4+Low);
        };
        for(int32 I=0;I<P.Halls.Num();++I)
        {
            const auto A=P.Halls[I];
            const int32 S=I%2 ? -1:1;
            Join(Index(int32(A.X)-S,int32(A.Y)-(S>0 ? 5:-4)),Index(int32(A.X)+S,int32(A.Y)-(S>0 ? 5:-4)));
        }
        for(const auto& A:P.Ramps)
        {
            if(P.Asymmetric)
                Join(Index(A.X>0 ? P.Lane+2:-P.Lane-3,int32(A.Y)),Index(A.X>0 ? 46:-47,int32(A.Y)));
            else
            {
                const int32 X=int32(A.X)-(A.X<0);
                Join(Index(X,int32(A.Y)-(A.X<0)),Index(X,A.X>0 ? int32(P.LongEnd.Y)-1:-int32(P.LongEnd.Y)));
            }
        }
        if(P.Asymmetric)
        {
            // Shortest walking distances on the two floor masks, in metres.
            // Only explicit transfers cross floors. Compare the nearest stair,
            // ramp and square entrance from equivalent points past spawn screens.
            using FEntry=std::pair<int32,int32>;
            constexpr int32 Infinite=1000000;
            for(int32 Side=0;Side<2;++Side)
            {
                auto& Best=P.Travel[Side];
                Best[0]=Best[1]=Best[2]=Infinite;
                TArray<int32> Dist;
                Dist.Init(Infinite,N*N*4);
                std::priority_queue<FEntry,std::vector<FEntry>,std::greater<FEntry>> Queue;
                const auto Relax=[&](int32 Key,int32 Cost)
                {
                    if(!(Open[Key/4]&(Key%4)) || Cost>=Dist[Key])return;
                    Dist[Key]=Cost;
                    Queue.emplace(Cost,Key);
                };
                const int32 S=Side ? -1:1;
                Relax(Index(S*int32(P.Bases[Side].X)-Side,S*(int32(P.Bases[Side].Y)-2)-Side)*4+Low,0);
                int32 Count=0;
                while(!Queue.empty())
                {
                    const auto [Cost,Key]=Queue.top();
                    Queue.pop();
                    if(Cost!=Dist[Key])continue;
                    ++Count;
                    if(Key%4==High && (Tiles[Key/4]&Square))Best[2]=FMath::Min(Best[2],Cost);
                    for(const int32 Delta:{1,-1,N,-N})Relax(Key+4*Delta,Cost+1);
                    for(auto It=Transfers.CreateConstKeyIterator(Key);It;++It)
                    {
                        const int32 Span=FMath::Abs((It.Value()/4)%N-(Key/4)%N);
                        const bool Ramp=Span>4;
                        const int32 Kind=Ramp ? 1:0;
                        if(Key%4==Low && (Open[It.Value()/4]&High))Best[Kind]=FMath::Min(Best[Kind],Cost);
                        Relax(It.Value(),Cost+(Ramp ? Span+1:15));
                    }
                }
                if(!Side)
                {
                    for(const uint16 V:Open)Count-=int32((V&Low)!=0)+int32((V&High)!=0);
                    if(Count!=0)return false;
                }
            }
            for(int32 I=0;I<3;++I)
            {
                const int32 A=P.Travel[0][I],B=P.Travel[1][I];
                if(A==Infinite || B==Infinite || 100*FMath::Abs(A-B)>12*FMath::Min(A,B))return false;
            }
            return true;
        }
        TArray<int32> Todo;
        const auto Visit=[&](int32 Key)
        {
            if(!(Open[Key/4]&(Key%4)))return;
            Open[Key/4]&=~(Key%4);
            Todo.Add(Key);
        };
        Visit(Index(int32(P.Bases[0].X),P.SpawnY)*4+Low);
        while(!Todo.IsEmpty())
        {
            const int32 Key=Todo.Pop(EAllowShrinking::No);
            for(const int32 Delta:{1,-1,N,-N})Visit(Key+4*Delta);
            for(auto It=Transfers.CreateConstKeyIterator(Key);It;++It)Visit(It.Value());
        }
        return !Open.ContainsByPredicate([](uint16 V){return V!=0;});
    }

    int32 Paint(const FPlan& P,double Shoulder)
    {
        Tiles.Init(0,N*N);
        for(const auto& E:P.Streets)
        {
            const bool MainStreet=E.Flags==Low && E.Radius>=3.;
            const double Margin=MainStreet ? Shoulder+1.05:Shoulder;
            const double R=FMath::Max(MainStreet ? 2.1:1.6,E.Radius+((E.Flags==Low || E.Flags==High) ? Margin:0.));
            const FVector2D D=E.B-E.A;
            for(int32 Y=FMath::FloorToInt32(FMath::Min(E.A.Y,E.B.Y)-R);Y<FMath::Max(E.A.Y,E.B.Y)+R;++Y)
                for(int32 X=FMath::FloorToInt32(FMath::Min(E.A.X,E.B.X)-R);X<FMath::Max(E.A.X,E.B.X)+R;++X)
                {
                    const FVector2D V=FVector2D(X+.5,Y+.5)-E.A;
                    if((V-D*FMath::Clamp((V|D)/D.SizeSquared(),0.,1.)).SizeSquared()<=R*R)At(X,Y)|=E.Flags;
                }
        }
        for(const auto& A:P.Lots)
            Rect(int32(A.At.X),int32(A.At.Y),int32(A.Half.X),int32(A.Half.Y),A.Flags,(A.Flags&Pit)!=0);
        for(const auto& A:P.Ramps)
        {
            const int32 S=A.X>0 ? 1:-1;
            if(!P.Asymmetric)
            {
                const int32 X=int32(A.X),Y=int32(A.Y);
                Rect(X,Y+S*2,3,2,Low,true);
                // Fix the lip of Short against mid, independent of the
                // shoulder fit. Leave room for both doors to swing.
                for(int32 J=4;J<12;++J)
                {
                    for(int32 I=-3;I<3;++I)At(S>0 ? I:-I-1,S>0 ? J:-J-1)=Low;
                    for(int32 I=3;I<7;++I)At(S>0 ? -I-1:I,S>0 ? J:-J-1)=High;
                }
                for(int32 J=int32(P.LongEnd.Y);J<int32(P.LongStart.Y);++J)
                    for(int32 I=-3;I<3;++I)At(X+I,S>0 ? J:-J-1)=Incline;
                continue;
            }
            Rect(S*(P.Lane+1),int32(A.Y),2,3,Low,true);
            Rect(S*48,int32(A.Y),2,3,High,true);
            Rect(S*46,int32(A.Y)-(A.Y>0 ? 5:-5),4,2,High,true);
            for(int32 I=P.Lane+3;I<46;++I)for(int32 J=-3;J<3;++J)
                At(S>0 ? I:-I-1,int32(A.Y)+J)=Incline;
        }
        int32 Area=0;
        for(const uint16 V:Tiles)Area+=V!=0;
        return Area;
    }

    void DressStreets(FERProceduralLayout& L,int32 Extent,double Upper)
    {
        // Work from the street edge, not the rectangular pieces produced by
        // merging solids. A run and its rotated mate get the same bay spacing.
        for(const FIntPoint D:{FIntPoint(1,0),FIntPoint(0,1)})
        {
            const FIntPoint T(-D.Y,D.X);
            const auto Facade=[&](FIntPoint Tile)
            {
                const uint16 V=At(Tile.X,Tile.Y);
                if(!V || At(Tile.X+D.X,Tile.Y+D.Y))return -1;
                return (V&(High|Incline)) ? 1:0;
            };
            for(int32 Y=-Extent;Y<Extent;++Y)for(int32 X=-Extent;X<Extent;++X)
            {
                const FIntPoint Tile(X,Y);
                const int32 Level=Facade(Tile);
                if(Level<0 || Facade(Tile-T)==Level)continue;
                int32 Run=1;
                while(Facade(Tile+T*Run)==Level)++Run;
                if(Run<4)continue;
                const double Z=Level ? Upper:0.;
                const FVector2D Out(D.X,D.Y),Along(T.X,T.Y);
                const FVector2D Center=FVector2D(X+.5,Y+.5)*100.+(Out+Along*(Run-1))*50.;
                const auto Trim=[&](double Offset,double Width,double Depth,double Base,double Height,EERBlockMaterial M)
                {
                    for(const double S:{1.,-1.})
                    {
                        Box(L,(Center+Along*Offset-Out*(Depth*.5-1.))*S,Z+Base,Z+Base+Height,
                            {Width,Depth},M,Along*S);
                        L.FixedPieces.Last().VisualOnly=true;
                    }
                };
                Trim(0,Run*100.,8,4,43,EERBlockMaterial::Stone);
                Trim(0,Run*100.,16,47,10,EERBlockMaterial::Stone);
                Trim(0,Run*100.,24,520,26,EERBlockMaterial::Stone);
                Trim(0,Run*100.,11,501,19,EERBlockMaterial::Stone);
                const int32 Bays=FMath::Max(1,Run/5);
                const double Spacing=Run*100./Bays;
                for(int32 I=0;I<Bays;++I)
                {
                    const double U=(I+.5)*Spacing-Run*50.;
                    Trim(U,132,11,266,162,EERBlockMaterial::Stone);
                    Trim(U,104,15,277,142,EERBlockMaterial::Metal);
                    Trim(U,156,28,253,17,EERBlockMaterial::Stone);
                    Trim(U,150,24,424,15,EERBlockMaterial::Stone);
                    Trim(U,6,20,277,142,EERBlockMaterial::Metal);
                    for(double H:{301.,392.})Trim(U,104,19,H,7,EERBlockMaterial::Metal);
                }
            }
        }
    }
};

// The tunnel ribs carry the elevated path across the lower street. These
// supports remain standing independently if the brick deck is breached.
void TunnelArch(FERProceduralLayout& L,FVector2D Center,double Top)
{
    const auto Stone=[&](double Y,double W,double D,double Base,double Z)
    {
        Box(L,Center+FVector2D(0,Y),Base,Z,{D,W},EERBlockMaterial::Stone,{1,0});
    };
    for(const double S:{1.,-1.})
    {
        Stone(S*336.,48,70,0,Top);
        Stone(S*336.,70,94,0,56);
        Stone(S*336.,75,100,272,310);
        for(int32 I=0;I<12;++I)
        {
            const double T=(I+.5)/12.;
            Stone(S*312.*T,26,70,310.+174.*FMath::Sqrt(1.-T*T),Top);
        }
    }
}
}

bool ERAlleyGraphLayout::BuildDistricts(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    using namespace AlleysDistricts;
    const int32 Team=FMath::Clamp(Config.ExpectedTeamSize,2,8);
    const double Target=ERProcedural::TargetAreaM2(Team,Config.TemplateAsset->Archetype);
    FPlan Plan;
    FGrid Grid;
    int32 Area=0;
    const int32 MaxAttempts=Config.bAlleyGalleries ? 256:64;
    // Retries redraw the streets within the network of the match.
    // The last attempts use the plain network, which fits every budget.
    const auto Network=FPlan::ENetwork(ERProcedural::PlanChoice(ERProcedural::PlanSeed(Config),4,0x414c4c59u));
    int32 Attempts=0;
    for(int32 Attempt=0;Attempt<MaxAttempts;++Attempt)
    {
        ++Attempts;
        Plan=FPlan();
        // Independent retry streams prevent neighbouring seeds converging
        // on the same first acceptable plan.
        constexpr uint32 Stride=0x9e3779b9u;
        Plan.Draw(Team,uint32(Config.Seed)+uint32(Attempt)*Stride,Config.bAlleyGalleries,Attempt<48 ? Network:FPlan::ENetwork::Direct,Attempt>=48);
        double Min=Plan.Asymmetric ? -1.5:-2.5,Max=Plan.Asymmetric ? .5:3.5;
        for(int32 I=0;I<12;++I)
        {
            const double Width=I==0 ? 0.:(Min+Max)*.5;
            Area=Grid.Paint(Plan,Width);
            if(FMath::Abs(Area-Target)<Target*.04)break;
            if(Area<Target)Min=Width;else Max=Width;
        }
        if(FMath::Abs(Area-Target)<=Target*.1 && Grid.Connected(Plan))break;
        Area=0;
    }
    if(FMath::Abs(Area-Target)>Target*.1)
    {
        UE_LOG(LogTemp,Error,TEXT("ER_DISTRICT_NO_CONNECTED_PLAN seed=%d team=%d"),Config.Seed,Team);
        return false;
    }
    FERProceduralLayout L;
    const double PlazaTop=Plan.UpperZ,BrickBottom=PlazaTop-15.;
    if(Plan.Asymmetric)
        UE_LOG(LogTemp,Display,TEXT("ER_GALLERIES seed=%d height=%.0f plaza=(%.0f,%.0f) stairs=%d/%d ramp=%d/%d square=%d/%d"),
            Config.Seed,PlazaTop,Plan.SquareCenter.X,Plan.SquareCenter.Y,Plan.Travel[0][0],Plan.Travel[1][0],
            Plan.Travel[0][1],Plan.Travel[1][1],Plan.Travel[0][2],Plan.Travel[1][2]);
    L.DistrictFootprintM2=Area;
    const auto Stone=[&](FVector2D At,FVector2D Size,double Bottom,double Top)
    {
        Box(L,At,Bottom,Top,Size,EERBlockMaterial::Stone,{1,0});
    };
    const auto Brick=[&](FVector2D At,FVector2D Size,double Bottom,double Top)
    {
        Box(L,At,Bottom,Top,Size,EERBlockMaterial::Brick,{1,0});
    };
    const auto Panel=[&](FVector2D At,FVector2D Size,double Bottom,double Top,EERBlockMaterial Material,bool Anchor)
    {
        const int32 First=L.Panels.Num();
        ERProcedural::AddPieceCells(First,Material,FBox(FVector(At-Size*.5,Bottom),
            FVector(At+Size*.5,Top)),Anchor,Cells,L.Panels);
        // The shared theme uses the same module name for a brick parapet
        // and its paved slab, with a floor suffix for the walking surface.
        if(!Plan.Asymmetric && Material==EERBlockMaterial::Brick && (Bottom==PlazaTop || Bottom==BrickBottom))
            for(int32 I=First;I<L.Panels.Num();++I)
                L.Panels[I].SkinName=Bottom==PlazaTop ? TEXT("AlleyModule_Walkway"):TEXT("AlleyModule_Walkway_Floor");
    };
    int32 Extent=0;
    for(int32 Y=-Grid.Half;Y<Grid.Half;++Y)for(int32 X=-Grid.Half;X<Grid.Half;++X)
        if(Grid.At(X,Y))Extent=FMath::Max(Extent,FMath::Max(FMath::Abs(X),FMath::Abs(Y))+10);
    L.ArenaSize=FVector(Extent*200.,Extent*200.,Plan.Asymmetric ? 1400.:1900.);
    // Merge equal tiles before emitting collision.
    FGrid Remaining=Grid;
    // Group solid lots by roof elevation. Follow the adjacent street, including
    // the rising approaches, and vary the skyline in paired building-sized lots.
    constexpr uint16 SolidLot=0x8000,Exterior=0x4000;
    if(!Plan.Asymmetric)
    {
        // Trace the outside through unoccupied tiles. Keep enclosed blocks
        // intact and a four-metre-deep building frontage on the outer streets.
        TArray<int32> Outside;
        Remaining.At(-Extent,-Extent)=Exterior;
        Outside.Add((Grid.Half-Extent)*(Grid.N+1));
        while(!Outside.IsEmpty())
        {
            const int32 Cell=Outside.Pop(EAllowShrinking::No);
            const int32 X=Cell%Grid.N-Grid.Half,Y=Cell/Grid.N-Grid.Half;
            for(const int32 D:{1,-1,Grid.N,-Grid.N})
            {
                const int32 Next=Cell+D;
                if((D==1 && X==Extent-1) || (D==-1 && X==-Extent) ||
                   (D==Grid.N && Y==Extent-1) || (D==-Grid.N && Y==-Extent))continue;
                if(Remaining.Tiles[Next]!=0)continue;
                Remaining.Tiles[Next]=Exterior;
                Outside.Add(Next);
            }
        }
        for(int32 Y=-Extent;Y<Extent;++Y)for(int32 X=-Extent;X<Extent;++X)
            if(Grid.At(X,Y))
                for(int32 J=Y-4;J<=Y+4;++J)for(int32 I=X-4;I<=X+4;++I)
                    if(Remaining.At(I,J)==Exterior)Remaining.At(I,J)=0;
    }
    for(int32 Y=-Extent;Y<Extent;++Y)for(int32 X=-Extent;X<Extent;++X)
    {
        if(Remaining.At(X,Y))continue;
        const int32 LocalX=Y>=0 ? X:-X-1;
        const int32 LocalY=Y>=0 ? Y:-Y-1;
        const uint32 Block=HashCombine(uint32(LocalX+Grid.Half)/12,uint32(LocalY)/10);
        if(!Plan.Asymmetric)
        {
            // The skyline itself contains players, even beside upper courts.
            Remaining.At(X,Y)=SolidLot|uint16(1160+int32(Block%6)*120);
            continue;
        }
        const int32 Height=320+int32(Block%4)*40;
        int32 StreetZ=0;
        for(int32 J=Y-1;J<=Y+1;++J)for(int32 I=X-1;I<=X+1;++I)
        {
            const uint16 Neighbor=Grid.At(I,J);
            if(Neighbor&High)StreetZ=int32(PlazaTop);
            if(Neighbor&Incline)
            {
                const double Run=46.-Plan.Lane-3.;
                // Keep a level cornice across each half of the rising street.
                const double Progress=(FMath::Abs(X+.5)-Plan.Lane-3.)/Run<.5 ? .5:1.;
                StreetZ=FMath::Max(StreetZ,50*FMath::CeilToInt32(Progress*PlazaTop/50.));
            }
        }
        Remaining.At(X,Y)=SolidLot|uint16(Height+StreetZ);
    }
    if(!Plan.Asymmetric)Grid.DressStreets(L,Extent,PlazaTop);
    // Bridge successive raster corners with solid diagonal faces. Only bevel
    // repeated offsets, leaving ordinary right-angle street corners intact.
    for(int32 Y=2-Extent;Y<Extent-2;++Y)for(int32 X=2-Extent;X<Extent-2;++X)
    {
        const uint16 Road=Grid.At(X,Y);
        if(Road!=Low && Road!=High)continue;
        for(int32 DX:{-1,1})for(int32 DY:{-1,1})
        {
            const auto Tile=[&](int32 I,int32 J){return Remaining.At(X+DX*I,Y+DY*J);};
            if(!(Tile(-1,-1)&SolidLot))continue;
            int32 Top=Tile(-1,-1)&~SolidLot;
            const auto Run=[&](bool Horizontal)
            {
                for(int32 K=0;K<=5;++K)
                {
                    const uint16 Side=Horizontal ? Tile(K,-1):Tile(-1,K);
                    if(Side==Road)return K;
                    if(!(Side&SolidLot) || (Horizontal ? Tile(K,0):Tile(0,K))!=Road)return 0;
                    Top=FMath::Min(Top,int32(Side&~SolidLot));
                }
                return 0;
            };
            const int32 A=Run(true),B=Run(false);
            if(!A || !B || FMath::Min(A,B)!=1)continue;
            const FVector2D Origin((X+(DX<0))*100.,(Y+(DY<0))*100.);
            const FVector2D U(DX*A*100.,0),V(0,DY*B*100.);
            const double Length=(V-U).Size(),Depth=A*B*10000./Length+1.;
            const FVector2D Normal(DX*B*100./Length,DY*A*100./Length);
            Box(L,Origin+(U+V-Normal*Depth)*.5,FoundationBase,Top,
                {Length,Depth},EERBlockMaterial::Stone,(V-U)/Length);
            L.FixedPieces.Last().AlleyFacade=Plan.Asymmetric || Top%360==80;
        }
    }
    constexpr uint16 Used=0xffff;
    for(int32 Y=-Extent;Y<Extent;++Y)for(int32 X=-Extent;X<Extent;++X)
    {
        const uint16 Mask=Remaining.At(X,Y);
        // The lower bits of a solid lot encode its height, not street flags.
        if(Mask==Used || Mask==Incline || Mask==Exterior || (!(Mask&SolidLot) && (Mask&Pit)))continue;
        int32 W=1,H=1;
        while(X+W<Extent && Remaining.At(X+W,Y)==Mask)++W;
        while(Y+H<Extent)
        {
            int32 I=0;
            while(I<W && Remaining.At(X+I,Y+H)==Mask)++I;
            if(I!=W)break;
            ++H;
        }
        for(int32 J=0;J<H;++J)for(int32 I=0;I<W;++I)Remaining.At(X+I,Y+J)=Used;
        const FVector2D Size(W*100.,H*100.),At=FVector2D(X*100.,Y*100.)+Size*.5;
        if(Mask&SolidLot)
        {
            const int32 Top=Mask&~SolidLot;
            Stone(At,Size,FoundationBase,Top);
            L.FixedPieces.Last().AlleyFacade=Plan.Asymmetric || Top%360==80;
            continue;
        }
        const auto Floor=[&](double Z)
        {
            FloorSpan(L,At-FVector2D(Size.X*.5,0),At+FVector2D(Size.X*.5,0),{0,Size.Y*.5},Z,Z);
        };
        if(Mask&Low){Stone(At,Size,FoundationBase,-.5);Floor(0);}
        if((Mask&High) && !(Mask&Slot))
        {
            if(!Plan.Asymmetric)L.ElevatedDecks.Emplace(FVector(At-Size*.5,BrickBottom),FVector(At+Size*.5,PlazaTop));
            if(Mask&Low)
                Panel(At,Size,BrickBottom,PlazaTop,EERBlockMaterial::Brick,true);
            else
            {
                Stone(At,Size,FoundationBase,PlazaTop-.5);
                Floor(PlazaTop);
            }
        }
        if(Mask&Roof)Panel(At,Size,PlazaTop+360,PlazaTop+395,EERBlockMaterial::Brick,true);
        else if((Mask&Tunnel) && !(Mask&High))Panel(At,Size,BrickBottom,PlazaTop,EERBlockMaterial::Brick,true);
    }
    // Close the outer boundary even if a player reaches a lower roof.
    const double Edge=Extent*100.;
    if(Plan.Asymmetric)for(const double Sign:{-1.,1.})
    {
        Stone({Sign*(Edge-10),0},{20,2*Edge},FoundationBase,1150);
        Stone({0,Sign*(Edge-10)},{2*Edge,20},FoundationBase,1150);
    }
    for(auto& Deck:L.Panels)Deck.bVerticalFractureEdges=true;
    for(const auto& A:Plan.Ramps)
    {
        const double S=A.X>0 ? 1.:-1.;
        const FVector2D Start=Plan.Asymmetric ? FVector2D(S*(Plan.Lane+3)*100,A.Y*100):A*100.;
        const FVector2D End=Plan.Asymmetric ? FVector2D(S*4600,A.Y*100):Plan.LongEnd*(S*100.);
        const FVector2D Sideways=Left((End-Start).GetSafeNormal());
        FloorSpan(L,Start,End,Sideways*300,0,PlazaTop);
        AddRoadFoundation(L,FVector(Start,0),FVector(End,PlazaTop),600);
        for(const double Side:{-1.,1.})
        {
            // Keep the parapet at a constant height above the inclined surface.
            const FVector Run(End-Start,PlazaTop);
            const FRotator Rotation=Run.Rotation();
            const FVector Center((Start+End)*.5+Sideways*(Side*294),PlazaTop*.5+47.);
            auto& Rail=L.FixedPieces.AddDefaulted_GetRef();
            Rail.Material=EERBlockMaterial::Stone;
            Rail.Transform=FTransform(Rotation,Center,FVector(Run.Size(),12,108)/100.);
        }
        L.GroundRoutes.Add({FVector(Start,100),FVector(End,PlazaTop+100)});
    }
    if(!Plan.Asymmetric)for(const double S:{1.,-1.})
    {
        const FVector2D Mouth=Plan.PitMouth*(S*100.);
        const FVector2D In(0,S);
        const FVector2D Foot=Mouth+In*800.,End=Foot+In*400.;
        FloorSpan(L,Mouth,Foot,Left(In)*300.,0,-220.);
        AddRoadFoundation(L,FVector(Mouth,0),FVector(Foot,-220.),600.,-280.);
        FloorSpan(L,Foot,End,Left(In)*300.,-220.,-220.);
        Stone((Foot+End)*.5,{600,400},-280,-220.5);
        for(const double Side:{1.,-1.})
            Stone(Mouth+In*600.+FVector2D(Side*310.,0),{20,1200},-280,0);
        Stone(End+In*10.,{600,20},-280,0);
        L.GroundRoutes.Add({FVector(Mouth,100),FVector(Foot,-120),FVector(End-In*120.,-120)});
    }
    for(int32 Index=0;Index<Plan.Halls.Num();++Index)
    {
        const FVector2D Center=Plan.Halls[Index]*100.;
        const double S=Index%2 ? -1.:1.;
        auto& Flight=L.StairRoutes.AddDefaulted_GetRef();
        // Two opposing flights share a full-width turning landing.
        const auto Local=[&](double X,double Y){return Center+FVector2D(X,Y)*S;};
        const int32 FirstStep=L.FixedPieces.Num();
        Brick(Local(0,300),{400,200},0,PlazaTop*.5);
        // Keep the guards inside the slot. The gallery behind it is exactly 1 m deep.
        const double TurnTop=PlazaTop*.5;
        Brick(Local(0,394),{400,12},TurnTop,TurnTop+100);
        for(double Side:{-1.,1.})
        {
            Brick(Local(Side*194,294),{12,188},TurnTop,TurnTop+100);
            Panel(Local(Side*194,44),{12,688},PlazaTop,PlazaTop+100,EERBlockMaterial::Brick,true);
        }
        Panel(Local(0,394),{400,12},PlazaTop,PlazaTop+100,EERBlockMaterial::Brick,true);
        // Close only the descending void at the threshold. Leave the arriving flight open.
        Panel(Local(-97,-306),{182,12},PlazaTop,PlazaTop+100,EERBlockMaterial::Brick,true);
        Panel(Local(0,-50),{12,500},0,PlazaTop+100,EERBlockMaterial::Brick,true);
        // Complete the floor at the entrance end of the stair opening.
        const int32 FirstThreshold=L.Panels.Num();
        Panel(Local(0,-350),{400,100},BrickBottom,PlazaTop,EERBlockMaterial::Brick,true);
        for(int32 Part=FirstThreshold;Part<L.Panels.Num();++Part)
            L.Panels[Part].bVerticalFractureEdges=true;
        Flight.Emplace(Local(-100,-420),100);
        for(int32 Half=0;Half<2;++Half)
        {
            const double Direction=Half ? -1.:1.;
            for(int32 Step=0;Step<16;++Step)
            {
                const double Z=PlazaTop*(16*Half+Step+1)/32.;
                const FVector2D At=Local(-100*Direction,-50+Direction*((Step+.5)*31.25-250));
                Brick(At,{200,31.25},0,Z);
                Flight.Emplace(At,Z+100);
            }
            if(Half==0)
            {
                Flight.Emplace(Local(-100,300),PlazaTop*.5+100);
                Flight.Emplace(Local(100,300),PlazaTop*.5+100);
            }
        }
        ERProcedural::JoinPieces(L,FirstStep,false);
        Flight.Emplace(Local(100,-420),PlazaTop+100);
        L.RoomAccessRoutes.Add(Flight);
    }
    // Low rails only along exposed upper edges. Leave the mouths of ramps open.
    for(int32 Y=-Extent;Y<Extent;++Y)for(int32 X=-Extent;X<Extent;++X)
    {
        const uint16 Mask=Grid.At(X,Y);
        if(!(Mask&High) || (Mask&Slot))continue;
        for(const FIntPoint D:{FIntPoint(1,0),FIntPoint(-1,0),FIntPoint(0,1),FIntPoint(0,-1)})
        {
            const uint16 Next=Grid.At(X+D.X,Y+D.Y);
            if(!(Next&Low) || (Next&High))continue;
            const FVector2D At((X+.5)*100+D.X*40,(Y+.5)*100+D.Y*40);
            const FVector2D Size=D.X ? FVector2D(20,100):FVector2D(100,20);
            Panel(At,Size,PlazaTop,PlazaTop+85,EERBlockMaterial::Brick,(Mask&(Square|Low))==0);
        }
    }
    for(int32 Side=0;Side<2;++Side)
    {
        const double S=Side ? -1.:1.,Y=Plan.Bases[Side].Y*100.,BaseX=Plan.Bases[Side].X*100.;
        auto& Bank=Side ? L.OmegaSpawns:L.AlphaSpawns;
        Panel(FVector2D(BaseX,Y+50)*S,{780,40},0,320,EERBlockMaterial::Brick,true);
        for(int32 I=0;I<16;++I)
            Bank.Emplace(FRotator(0,-90*S,0),FVector((BaseX+((I*3)%8)*95.-332.5)*S,(Y+290+(I/8)*110)*S,100));
        auto& Zone=L.SpawnZones.AddDefaulted_GetRef();
        Zone.Team=Side;Zone.StartCount=Bank.Num();Zone.Center=FVector(S*BaseX,S*(Y+350),100);
        Zone.ExitRoute={Zone.Center,FVector(S*(BaseX+530),S*(Y+350),100),FVector(S*(BaseX+530),S*(Y-200),100),FVector(S*BaseX,S*(Y-200),100)};
        L.SpawnExitRoutes.Add(Zone.ExitRoute);
        L.RoomAccessRoutes.Add(Zone.ExitRoute);
        for(const double X:{-680.,680.})
            Panel(FVector2D(BaseX+X,Y+(Plan.Asymmetric ? -400.:520.))*S,{110,110},0,190,EERBlockMaterial::Wood,true);
        for(int32 I=0;I<Plan.Halls.Num();I+=2)
            Panel(Plan.Halls[I+Side]*100.+FVector2D(350,450)*S,{100,100},0,130,EERBlockMaterial::Wood,true);
        // Keep the central strip clear. Place paired cover inside the
        // guaranteed plaza and outer court footprints, away from stairs.
        Panel(Plan.SquareCenter*100.+Plan.PlazaCover*(100.*S),{110,110},PlazaTop,PlazaTop+195,EERBlockMaterial::Wood,true);
        Panel(Plan.SquareCenter*100.+(Plan.PlazaCover*100.+FVector2D(120,0))*S,{110,110},PlazaTop,PlazaTop+105,EERBlockMaterial::Wood,true);
        if(Plan.Asymmetric)
        {
            if(Team>=4)
            {
                Panel(FVector2D(5730,4500)*S,{110,110},0,210,EERBlockMaterial::Wood,true);
                Panel(FVector2D(5850,4500)*S,{110,110},0,130,EERBlockMaterial::Wood,true);
            }
            AddDistrictGate(L,{1550.*S,0},{S,0},BrickBottom,Cells);
            continue;
        }
        Panel(FVector2D(390,Y-545)*S,{420,45},0,275,EERBlockMaterial::Brick,true);
        AddDistrictGate(L,{0,950.*S},{0,-S},BrickBottom,Cells,66.);
        // The aisle from the far stair hall leaves the tunnel at an angle, between two ribs.
        const double Aside=Team<8 ? 0. : Plan.Halls[0].X*100.-300.-
            336.*(Plan.Halls[0].X-Plan.Halls[4].X-6.)/(Plan.Halls[4].Y-4.);
        for(double X=600.;X<=Plan.Halls[0].X*100.-500.;X+=620.)
            if(Team<8 || FMath::Abs(X-Aside)>170.)TunnelArch(L,{X*S,0},BrickBottom);
        const FVector2D Doors=Plan.Vestibule*(100.*S);
        for(const double Offset:{-460.,460.})
            AddDistrictGate(L,Doors+FVector2D(Offset*S,0),{S,0},BrickBottom,Cells,86.);
        const FVector2D Corner(Plan.LongStart.X*100.*S,Doors.Y);
        const FVector2D Bend=Plan.ShortBend*(100.*S);
        const FVector2D Upper=Plan.Court*(100.*S);
        const FVector2D Hall=Plan.Halls[Side]*100.;
        // Keep the walking line off the open side of the first flight.
        const FVector2D Aisle=Hall-FVector2D(330.*S,0);
        const FVector2D Turn(Aisle.X,L.StairRoutes[Side][0].Y);
        const double Walk=PlazaTop+100.;
        L.DistrictRoutes.Add({FVector(Doors-FVector2D(700.*S,0),100),FVector(Doors,100),FVector(Corner,100),
            FVector(Plan.LongStart*(100.*S),100),FVector(Plan.LongEnd*(100.*S),Walk),FVector(Upper,Walk)});
        L.DistrictRoutes.Add({L.StairRoutes[Side].Last(),FVector(Turn,Walk),FVector(Aisle,Walk),FVector(Bend.X,0,Walk),
            FVector(Bend,Walk),FVector(Upper+FVector2D(-300.,400.)*S,Walk),FVector(Upper,Walk)});
        L.DistrictRoutes.Add({FVector(0,0,100),FVector(Aisle,100),FVector(Turn,100),
            L.StairRoutes[Side][0]});
        // Tie each branch to the patrol and both bases at floor level.
        // A crossing above a lower street is not a change of floor.
        const FVector Market(Plan.Market*(100.*S),100);
        const FVector Elbow(Plan.Elbow*(100.*S),100);
        const FVector LongEntry=L.DistrictRoutes[Side*3][0];
        L.CrossingRoutes.Add({FVector((BaseX+530)*S,(Y-150.)*S,100),FVector(BaseX*S,(Y-300.)*S,100),LongEntry});
        L.CrossingRoutes.Add({FVector(Corner,100),FVector(Plan.PitMouth*(100.*S),100)});
        L.CrossingRoutes.Add({FVector((530.-BaseX)*S,(150.-Y)*S,100),FVector(0,(400.-Y)*S,100),Market,Elbow,L.StairRoutes[Side][0]});
        if(Team>=6)
        {
            const FVector2D Back=Plan.Halls[Side+2]*100.;
            const FVector2D Exit=Back+FVector2D(300,-420)*S;
            L.CrossingRoutes.Add({L.StairRoutes[Side+2][0],FVector(Exit,100),
                FVector(Back+FVector2D(300,0)*S,100),Market});
            L.CrossingRoutes.Add({L.StairRoutes[Side+2].Last(),FVector(Exit,Walk),
                FVector(Back+FVector2D(300,250)*S,Walk),FVector(Upper,Walk)});
        }
        if(Team>=8)
        {
            const FVector2D Exit=Plan.Halls[Side+4]*100.+FVector2D(300,-420)*S;
            L.CrossingRoutes.Add({L.StairRoutes[Side+4][0],FVector(Exit,100),FVector(Aisle,100)});
            L.CrossingRoutes.Add({L.StairRoutes[Side+4].Last(),FVector(Exit,Walk),FVector(Aisle,Walk)});
        }
        // A crate by the entrance to mid, outside the patrol.
        const FVector2D Crate=FVector2D(-181,1610)*S;
        Panel(Crate,{96,96},0,130,EERBlockMaterial::Wood,true);
        auto& Cover=L.CoverSites.AddDefaulted_GetRef();
        Cover.Frame=FTransform(FRotator(0,Side*180.,0),FVector(Crate,65));
        Cover.Size={96,96,130};
        Cover.Material=EERBlockMaterial::Wood;
        Cover.HalfHeight=62.5f;
        Cover.Entry=FVector(FVector2D(-60,1710)*S,65);
        Cover.Hide=FVector(Crate+FVector2D(0,100.*S),65);
        Cover.SightFrom=FVector(Crate-FVector2D(0,300.*S),115);
        Cover.SightTo=Cover.Hide+FVector(0,0,50);
        // Continue the mid portal up to the parapet and cap the front.
        Stone({0,950.*S},{700,62},BrickBottom,PlazaTop+84.);
        Stone({0,950.*S},{724,96},PlazaTop+84.,PlazaTop+110.);
        Panel(Corner+FVector2D(-265,335)*S,{128,128},0,175,EERBlockMaterial::Wood,true);
        // Recessed court portal on the outer wall, above the end of Long.
        const FVector2D Portal((Plan.LongStart.X+4.)*100.*S,Upper.Y-210.*S);
        const auto Detail=[&](double X,double Y,double W,double D,double Z,double H,EERBlockMaterial M)
        {
            Box(L,Portal+FVector2D(-X,Y)*S,PlazaTop+Z,PlazaTop+Z+H,{W,D},M,{1,0});
        };
        // The battens break with the leaf.
        const int32 FirstLeaf=L.FixedPieces.Num();
        Detail(32,0,16,410,0,300,EERBlockMaterial::Wood);
        Detail(42,0,5,7,0,400,EERBlockMaterial::Wood);
        for(double Z:{55.,248.})Detail(42,0,6,410,Z,13,EERBlockMaterial::Wood);
        for(double SideSign:{-1.,1.})
        {
            Detail(26,SideSign*227.,54,46,0,305,EERBlockMaterial::Stone);
            Detail(32,SideSign*227.,68,65,278,34,EERBlockMaterial::Stone);
            for(int32 J=0;J<10;++J)
            {
                const double T=(J+.5)/10.;
                const double H=152.*FMath::Sqrt(1.-T*T);
                Detail(32,SideSign*T*205.,16,20.5,300,H,EERBlockMaterial::Wood);
                Detail(26,SideSign*T*205.,54,20.5,300+H,42,EERBlockMaterial::Stone);
            }
        }
        ERProcedural::JoinPieces(L,FirstLeaf,false);
        for(int32 Tier=0;Tier<2;++Tier)
            Panel(Upper+FVector2D(420,-105)*S,{128,128},PlazaTop+Tier*120.,PlazaTop+Tier*120.+120.,
                EERBlockMaterial::Wood,Tier==0);
        Panel(Upper+FVector2D(420,-240)*S,{128,128},PlazaTop,PlazaTop+120,EERBlockMaterial::Wood,true);
    }
    if(!Plan.Asymmetric)
    {
        const double X=Plan.ShortBend.X*100.;
        L.CrossingRoutes.Add({FVector(X,0,PlazaTop+100.),FVector(-X,0,PlazaTop+100.)});
    }
    // Routes[1] is cyclic. Enter a screened base on one side and leave on the other.
    TArray<FVector> Patrol;
    for(const double S:{1.,-1.})
    {
        const int32 Side=S>0 ? 0:1;
        const FVector2D Start=Plan.Bases[Side]*100.,End=Plan.Bases[1-Side]*100.;
        const double Y=Start.Y,Base=Team==2 ? 3400.:3800.,X=Plan.Lane*100.;
        const auto Point=[&](double U,double V){Patrol.Emplace(S*U,S*V,100);};
        Point(Start.X-530,Y+350);Point(Start.X-220,Y+350);Point(Start.X+220,Y+350);Point(Start.X+530,Y+350);
        Point(Start.X+530,Y-150);Point(Start.X,Y-150);
        if(!Plan.Asymmetric)
        {
            Point(0,Y-300);Point(0,1600);Point(0,0);Point(0,-1600);Point(0,300-End.Y);
            Point(-End.X,-End.Y+150);Point(530-End.X,-End.Y+150);
            continue;
        }
        if(Team>=4)Point(0,Base);
        Point(X,2400);Point(X,1400);
        Point(X,-1400);Point(X,-2400);
        if(Team>=4)Point(0,-Base);
        Point(-End.X,-End.Y+150);Point(530-End.X,-End.Y+150);
    }
    L.Routes={L.SpawnExitRoutes[0],MoveTemp(Patrol),L.SpawnExitRoutes[1]};
    // Place half-turn pairs off the walking routes and clear of existing props.
    const auto ClearCrate=[&](FVector2D At,double Z,double Height)
    {
        const FBox Bounds(FVector(At-FVector2D(49),Z+1),FVector(At+FVector2D(49),Z+Height+205));
        const FBox2D Footprint(At-FVector2D(48),At+FVector2D(48));
        const auto Crowded=[&](const FBox& Other)
        {
            return Other.Max.Z>=Bounds.Min.Z && Other.Min.Z<=Bounds.Max.Z &&
                (Other.Intersect(Bounds) || ERLayoutQueries::NarrowGap(Footprint,FBox2D(FVector2D(Other.Min),FVector2D(Other.Max))));
        };
        for(const auto& Piece:L.FixedPieces)
            if(!Piece.VisualOnly && Crowded(FBox(FVector(-50),FVector(50)).TransformBy(Piece.Transform)))return false;
        for(const auto& Piece:L.Panels)
            if(Crowded(FBox(FVector::ZeroVector,Piece.Size).TransformBy(Piece.Transform)))return false;
        for(const auto* Routes:{&L.Routes,&L.StairRoutes,&L.GroundRoutes,&L.DistrictRoutes,&L.CrossingRoutes})
            for(const auto& Route:*Routes)
                for(int32 I=1;I<Route.Num();++I)
                    if(FMath::PointDistToSegmentSquared(FVector(At,Z+100),Route[I-1],Route[I])<FMath::Square(155.))
                        return false;
        for(const auto* Bank:{&L.AlphaSpawns,&L.OmegaSpawns})
            for(const auto& Start:*Bank)
                if(FVector::DistSquared(FVector(At,Z+100),Start.GetLocation())<FMath::Square(180.))
                    return false;
        return true;
    };
    TArray<FVector> NewCrates;
    int32 PlazaPairs=0,WallPairs=0;
    for(int32 Y=0;Y<Extent-1;++Y)for(int32 X=1-Extent;X<Extent-1;++X)
    {
        const uint16 Mask=Grid.At(X,Y);
        const bool Upper=(Mask&High)!=0;
        const bool Plaza=(Mask&Square)!=0;
        if(!Mask || (Mask&(Slot|Roof|Tunnel|Incline|Pit)))continue;
        const uint16 Opposite=Grid.At(-X-1,-Y-1);
        if(Plan.Asymmetric && (!(Opposite&(Upper ? High:Low)) || (Opposite&(Slot|Roof|Tunnel|Incline)) ||
            (!Upper && (Opposite&High))))continue;
        FVector2D WallOffset=FVector2D::ZeroVector;
        for(const FIntPoint D:{FIntPoint(1,0),FIntPoint(-1,0),FIntPoint(0,1),FIntPoint(0,-1)})
        {
            const uint16 Neighbor=Grid.At(X+D.X,Y+D.Y);
            const uint16 Behind=Grid.At(X-D.X,Y-D.Y);
            if(Upper && (Neighbor&Low) && !(Neighbor&(High|Incline)) && (Behind&High) && !(Behind&Slot))
            {
                WallOffset=FVector2D(-D.X*24.,-D.Y*24.);
                break;
            }
        }
        const bool BesideWall=!WallOffset.IsNearlyZero();
        const bool Court=Upper ? Plaza : Plan.Lots.ContainsByPredicate([&](const FLot& Lot)
        {
            const FVector2D Offset=FVector2D(X+.5,Y+.5)-Lot.At;
            return Lot.Flags==Low && Lot.At.X!=0 && FMath::Abs(Offset.X)<Lot.Half.X-1 &&
                FMath::Abs(Offset.Y)<Lot.Half.Y-1;
        });
        if(BesideWall ? WallPairs>=4 : (!Court || PlazaPairs>=Team+3))continue;
        const FVector2D At=FVector2D((X+.5)*100,(Y+.5)*100)+WallOffset;
        const double Z=Upper ? PlazaTop:0.;
        const double Height=BesideWall ? 125.:205.;
        if(NewCrates.ContainsByPredicate([&](const FVector& Other)
            {return FVector::DistSquared(Other,FVector(At,Z))<FMath::Square(250.);}))continue;
        if(!ClearCrate(At,Z,Height) || !ClearCrate(-At,Z,Height))continue;
        for(const double Sign:{1.,-1.})
        {
            Panel(At*Sign,{96,96},Z,Z+Height,EERBlockMaterial::Wood,true);
            NewCrates.Emplace(At*Sign,Z);
        }
        if(BesideWall)++WallPairs;
        else ++PlazaPairs;
    }
    FERCellWorld::ConfigureFracture(L.Panels,Cells);
    L.Spawn=L.AlphaSpawns[0].GetLocation();
    L.FeatureNames.Add(TEXT("Alleys.DistrictGraph"));
    if(Config.bAlleyGalleries)L.FeatureNames.Add(TEXT("Alleys.Galleries"));
    else
    {
        L.LayoutSymmetry=EERTemplateSymmetry::HalfTurn;
        L.FeatureNames.Add(TEXT("Alleys.LongAndShort"));
        const TCHAR* Networks[]={TEXT("Alleys.DirectStreets"),TEXT("Alleys.BackLane"),TEXT("Alleys.UpperFork"),TEXT("Alleys.MidSquare")};
        L.FeatureNames.Add(Networks[int32(Network)]);
        L.DistrictAccesses=3;
        if(ERProcedural::PlanChoice(ERProcedural::PlanSeed(Config),2,0x53494445u))ERProcedural::SwapLayoutSides(L);
    }
    if(!ERPlayability::InitialSpawnsOccluded(L) || !ERProcedural::ApplyMapTheme(Config,L))return false;
    // Districts furnish their own courts. Shared additions occupy empty
    // ranges after the authored layout, including on compact profiles.
    L.GroundPanelStart=L.InteriorPanelStart=L.Panels.Num();
    L.GroundFixedStart=L.InteriorFixedStart=L.FixedPieces.Num();
    L.GroundLadderStart=L.Ladders.Num();
    UE_LOG(LogTemp,Display,TEXT("ER_ALLEY_DISTRICTS seed=%d team=%d area=%d halls=%d ramps=%d galleries=%d network=%d attempts=%d"),Config.Seed,Team,Area,Plan.Halls.Num(),Plan.Ramps.Num(),int32(Config.bAlleyGalleries),int32(Network),Attempts);
    Out=MoveTemp(L);
    return true;
}
