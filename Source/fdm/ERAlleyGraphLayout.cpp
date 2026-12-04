#include "ERAlleyGraphLayout.h"
#include "ERMapPlayability.h"
#include "ERLayoutSolids.h"
#include "ERProceduralMap.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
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

int32 PreviewVariant()
{
    int32 Variant=0;
    FParse::Value(FCommandLine::Get(),TEXT("ERAlleyGraphVariant="),Variant);
    return FMath::Clamp(Variant,0,3);
}

bool ReadGraph(TArray<FRegion>& Regions,TArray<FLink>& Links,FStaggeredJunction& Junction)
{
    FString Text;
    const FString Path=FPaths::ProjectConfigDir()/TEXT("AlleysBlockout.json");
    TSharedPtr<FJsonObject> Root;
    if(!FFileHelper::LoadFileToString(Text,*Path) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root) || !Root)return false;
    const TArray<TSharedPtr<FJsonValue>> *Nodes=nullptr,*Edges=nullptr,*Positions=nullptr;
    TSharedPtr<FJsonObject> VariantData;
    if(const int32 Variant=PreviewVariant();Variant>0)
    {
        const FString VariantPath=FPaths::ProjectConfigDir()/TEXT("AlleysVariants")/
            FString::Printf(TEXT("Variant%d.json"),Variant);
        if(!FFileHelper::LoadFileToString(Text,*VariantPath) ||
           !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),VariantData) || !VariantData)return false;
    }
    const FJsonObject& Placement=VariantData ? *VariantData:*Root;
    double WidthScale=1.;
    if(Root->HasField(TEXT("corridor_width_scale")) &&
       (!Root->TryGetNumberField(TEXT("corridor_width_scale"),WidthScale) ||
        !FMath::IsFinite(WidthScale) || WidthScale<.6 || WidthScale>1.))return false;

    if(!Root->TryGetArrayField(TEXT("nodes"),Nodes) || !Root->TryGetArrayField(TEXT("edges"),Edges) ||
        !Placement.TryGetArrayField(TEXT("original_embedding_m"),Positions) ||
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
        double RoofClearance=2.85;
        if(const TSharedPtr<FJsonObject>* Clearances=nullptr;VariantData && VariantData->TryGetObjectField(TEXT("roof_clearance_m"),Clearances))
        {
            const FString Key=FString::Printf(TEXT("%d-%d"),A+1,B+1);
            if((*Clearances)->HasField(Key) && (!(*Clearances)->TryGetNumberField(Key,RoofClearance) ||
                !FMath::IsFinite(RoofClearance) || RoofClearance<2.2 || RoofClearance>5.))return false;
        }
        Links.Add({A,B,Width*100.,Kind==TEXT("covered_passage"),Kind==TEXT("covered_transition"),RoofClearance*100.});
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

TAutoConsoleVariable<int32> GAlleysFracture(TEXT("rr.AlleysIrregular"),1,
    TEXT("Galleria on next generation: 0 = original, 1 = displaced grid, 2 = Voronoi deck and displaced boards."));
constexpr double PlazaTop=569.;
constexpr double BrickBottom=PlazaTop-15.;
constexpr double FoundationBase=-60.;
constexpr double TerraceTop=PlazaTop+96.;
constexpr double TerraceStart=950.,TerraceEnd=2150.;
constexpr double EntryLeft=-365.,EntryRight=-235.;


void AddRoadFoundation(FERProceduralLayout& Layout,const FVector& A,const FVector& B,
    double Width)
{
    // The ground mesh supplies the road finish. A buried slab follows the grade
    // and a level footing closes the low end down to the common foundation.
    const FVector Low=A.Z<B.Z ? A:B;
    const FVector High=A.Z<B.Z ? B:A;
    const FVector Run=High-Low;
    const FRotator Rotation=Run.Rotation();
    const FVector Normal=Rotation.RotateVector(FVector::UpVector);
    const double Depth=(High.Z-FoundationBase)/Normal.Z;
    const FVector Center=(Low+High)*.5-FVector(0,0,.5)-Normal*(Depth*.5);
    FERLayoutFixedPiece& Slab=Layout.FixedPieces.AddDefaulted_GetRef();
    Slab.Material=EERBlockMaterial::Stone;
    Slab.Transform=FTransform(Rotation,Center,FVector(Run.Size(),Width,Depth)/100.);
    Box(Layout,FVector2D((Low+High)*.5),FoundationBase,Low.Z-.5,
        {Run.Size2D(),Width},EERBlockMaterial::Stone,FVector2D(Run).GetSafeNormal());
}

void ConfigureDistrictFracture(FERProceduralLayout& L,const FERCellSettings& Cells,int32 DeckCount,bool Preview)
{
    // Configure the completed layout so crate boards participate too.
    const int32 Fracture=Preview ? GAlleysFracture.GetValueOnAnyThread():1;
    if(Fracture!=0)
        for(int32 Index=0;Index<L.Panels.Num();++Index)
        {
            auto& Panel=L.Panels[Index];
            if(Panel.bIndestructible)continue;
            Panel.bIrregularFracture=true;
            Panel.bVoronoi=Fracture==2 && Index<DeckCount;
            if(Index<DeckCount || Panel.bVerticalFractureEdges)
            {
                // Two layers across the slab, about one litre per cell.
                Panel.bVerticalFractureEdges=true;
                const double Layer=Panel.Size.Z/2.;
                const double Pitch=FMath::Sqrt(1000./Layer);
                Panel.Cell={FERCellWorld::FitCell(Panel.Size.X,Pitch),FERCellWorld::FitCell(Panel.Size.Y,Pitch),Layer};
                Panel.Strength=static_cast<float>(Layer/Cells.CellSize);
            }
            else
            {
                // Fit wall cells to 10 cm and retain the original thin board depth.
                // Scale masonry resistance with depth through the wall.
                for(int32 Axis=0;Axis<3;++Axis)
                    if(Panel.Cell[Axis]<Panel.Size[Axis])
                        Panel.Cell[Axis]=FERCellWorld::FitCell(Panel.Size[Axis],10.);
                if(Panel.Material==EERBlockMaterial::Brick)
                    Panel.Strength=static_cast<float>(Panel.Cell.Y/Cells.CellSize);
            }
        }
}

void AddDistrictGate(FERProceduralLayout& Layout,double Sign,double GateX,const FERCellSettings& Cells)
{
    const auto Masonry=[&](double X,double Y,double Width,double Depth,double Bottom,double Top)
    {
        Box(Layout,FVector2D(X,Y)*Sign,Bottom,Top,{Width,Depth},EERBlockMaterial::Stone,{1,0});
    };

    // The gate sits inside the level part of the underpass. Leave a full standing
    // opening below the spring line and follow the semicircle up to the vault.
    constexpr double Radius=175.,Spring=235.,GateTop=BrickBottom;
    for(const double Side:{-1.,1.})
    {
        Masonry(GateX,Side*262.5,62,175,0,GateTop);
        Masonry(GateX,Side*198,79,46,Spring-16,Spring);
        constexpr int32 Bands=24;
        constexpr double Width=Radius/Bands;
        for(int32 I=0;I<Bands;++I)
        {
            const double Offset=(I+.5)*Width;
            const double Soffit=Spring+FMath::Sqrt(Radius*Radius-Offset*Offset);
            Masonry(GateX,Side*Offset,62,Width,Soffit,GateTop);
        }

        const FVector2D Hinge(GateX,Side*Radius);
        const FVector2D Tip(GateX+Side*135.,Side*14.);
        const FVector2D Along=(Tip-Hinge).GetSafeNormal()*Sign;
        const double Length=(Tip-Hinge).Size();
        // Local Z runs from hinge to tip, so the support system anchors only
        // the jamb edge. Local X is vertical and local Y spans the thickness.
        const FVector Span(Along,0),Up=FVector::UpVector,Across=Span^Up;
        const auto LeafPart=[&](EERBlockMaterial Material,double Bottom,double Height,
                                double Offset,double Thickness,double Inset,bool HingeSupport)
        {
            const FVector Origin=FVector(Hinge*Sign,Bottom)+Across*Offset+Span*Inset;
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
        LeafPart(EERBlockMaterial::Wood,2.,223.,-5.,10.,0.,true);
        // Two separate skins touch the timber. Neither bridges an empty leaf
        // as a permanent collider when its supporting boards disappear.
        for(const double Z:{38.,175.})
            for(const double Offset:{-7.,5.})
                LeafPart(EERBlockMaterial::Metal,Z,9.,Offset,2.,4.,false);
    }

}

void AddGalleriaArchitecture(FERProceduralLayout& Layout,double Sign,double MarketInset,const FERCellSettings& Cells)
{
    AddDistrictGate(Layout,Sign,380.,Cells);
    const auto Masonry=[&](double X,double Y,double Width,double Depth,double Bottom,double Top)
    {
        Box(Layout,FVector2D(X,Y)*Sign,Bottom,Top,{Width,Depth},EERBlockMaterial::Stone,{1,0});
    };
    // Each covered market passage rises to an interior landing, then descends.
    constexpr double LandingZ=328.,StreetZ=220.,TreadDepth=36.;
    const double West=-4200.+MarketInset,East=-2878.57,Run=6*TreadDepth;
    for(int32 I=0;I<6;++I)
    {
        const double Offset=(I+.5)*TreadDepth;
        const double Top=StreetZ+(I+1)*18.;
        Masonry(West+Offset,1500,TreadDepth,400,StreetZ,Top);
        Masonry(East-Offset,1500,TreadDepth,400,StreetZ,Top);
    }
    Masonry((West+East)*.5,1500,East-West-2*Run,400,StreetZ,LandingZ);
    // Record the complete market loops, including the approaches that used
    // to continue past their last connection. Both are walked by automation.
    const double OpenX=(4700.-MarketInset)*Sign,GalleryX=(-4600.+MarketInset)*Sign;
    Layout.TownStreetRoutes.Add({{OpenX,350*Sign,320},{OpenX,2550*Sign,320},
        {2320*Sign,2550*Sign,320},{2320*Sign,350*Sign,320}});
    Layout.TownStreetRoutes.Add({{GalleryX,350*Sign,320},{GalleryX,1500*Sign,320},
        {-2320*Sign,1500*Sign,320},{-2320*Sign,350*Sign,320}});
    Layout.TownInteriorRoutes.Add({FVector((West-90)*Sign,1500*Sign,StreetZ+100),
        FVector((West+Run)*Sign,1500*Sign,LandingZ+100),
        FVector((East-Run)*Sign,1500*Sign,LandingZ+100),
        FVector((East+90)*Sign,1500*Sign,StreetZ+100)});

    // Extend the solid infill up to an open terrace beside the plaza ramp.
    // The entrance sill meets the last crate. Low perimeter walls leave the
    // entrance clear and keep the route separate from the ramp below.
    const auto Rect=[&](double X0,double X1,double Y0,double Y1,double Bottom,double Top)
    {
        Masonry((X0+X1)*.5,(Y0+Y1)*.5,X1-X0,Y1-Y0,Bottom,Top);
    };
    Rect(-760,-78,TerraceStart,TerraceEnd,PlazaTop,TerraceTop);
    Rect(-760,-732,TerraceStart,TerraceEnd,TerraceTop,TerraceTop+105.);
    // The last crate meets a roof platform flush with the wall cap.
    Rect(-732,-600,1721,1970,TerraceTop,TerraceTop+105.);
    Rect(-760,-732,1611,1970,TerraceTop+105.,TerraceTop+210.);

    Rect(-106,-78,TerraceStart,TerraceEnd,TerraceTop,TerraceTop+85.);
    Rect(-732,EntryLeft,TerraceStart,TerraceStart+28,TerraceTop,TerraceTop+85.);
    Rect(EntryRight,-106,TerraceStart,TerraceStart+28,TerraceTop,TerraceTop+85.);
    Rect(-732,-106,TerraceEnd-28,TerraceEnd,TerraceTop,TerraceTop+105.);
    const auto Point=[&](double X,double Y,double Floor){return FVector(Sign*X,Sign*Y,Floor+100.);};
    Layout.TownStreetRoutes.Add({Point(-300,335,PlazaTop),Point(-300,1040,TerraceTop),
        Point(-165,1920,TerraceTop)});
}

// Partition the gaps along the actual floor edges. Coalesce empty runs so a
// courtyard gets a solid masonry roof without placing collision over a road.
void FillGalleriaGaps(FERProceduralLayout& Layout,FVector2D Half)
{
    TArray<FBox2D> Footprints;
    TArray<double> Xs{-Half.X,Half.X},Ys{-Half.Y,Half.Y};
    for(int32 I=0;I<Layout.FlatGroundQuads.Num();I+=4)
    {
        FBox2D Bounds(ForceInit);
        for(int32 J=0;J<4;++J)Bounds+=FVector2D(Layout.FlatGroundQuads[I+J]);
        Footprints.Add(Bounds);
        Xs.AddUnique(Bounds.Min.X);
        Xs.AddUnique(Bounds.Max.X);
        Ys.AddUnique(Bounds.Min.Y);
        Ys.AddUnique(Bounds.Max.Y);
    }
    Xs.Sort();
    Ys.Sort();
    for(int32 Row=1;Row<Ys.Num();++Row)
    {
        const double Y=(Ys[Row-1]+Ys[Row])*.5;
        int32 First=INDEX_NONE;
        for(int32 Col=1;Col<=Xs.Num();++Col)
        {
            const bool Empty=Col<Xs.Num() && !Footprints.ContainsByPredicate([&](const FBox2D& Bounds)
            {
                return Bounds.IsInside(FVector2D((Xs[Col-1]+Xs[Col])*.5,Y));
            });
            if(Empty && First==INDEX_NONE)First=Col-1;
            if(!Empty && First!=INDEX_NONE)
            {
                const double End=Xs[Col-1];
                Box(Layout,{(Xs[First]+End)*.5,Y},-60.,569.,
                    {End-Xs[First],Ys[Row]-Ys[Row-1]},EERBlockMaterial::Stone,{1,0});
                First=INDEX_NONE;
            }
        }
    }
    for(const double Sign:{-1.,1.})
    {
        Box(Layout,{Sign*(Half.X+14.),0},-60.,1100.,{28.,2*Half.Y},EERBlockMaterial::Stone,{1,0});
        Box(Layout,{0,Sign*(Half.Y+14.)},-60.,1100.,{2*Half.X+56.,28.},EERBlockMaterial::Stone,{1,0});
    }
}

void AddGalleriaBoundaries(FERProceduralLayout& Layout,double CourtInset)
{
    struct FFloorPatch
    {
        FVector Origin, Along, Across;
        FBox2D Bounds;
        double HeightAt(const FVector2D& Point) const
        {
            const FVector2D Delta=Point-FVector2D(Origin);
            return Origin.Z+(Delta|FVector2D(Along))*Along.Z/Along.SizeSquared2D()
                +(Delta|FVector2D(Across))*Across.Z/Across.SizeSquared2D();
        }
    };
    TArray<FFloorPatch> Floors;
    const auto& Quads=Layout.FlatGroundQuads;
    for(int32 I=0;I<Quads.Num();I+=4)
    {
        FBox2D Bounds(ForceInit);
        for(int32 J=0;J<4;++J)Bounds+=FVector2D(Quads[I+J]);
        Floors.Add({Quads[I],Quads[I+1]-Quads[I],Quads[I+3]-Quads[I],Bounds});
    }

    // Subdivide each edge at the footprints of its neighbors. An edge at
    // the same XY on a different storey does not continue this floor.
    for(int32 I=0;I<Quads.Num();I+=4)
        for(int32 J=0;J<4;++J)
        {
            const FVector A=Quads[I+J],B=Quads[I+(J+1)%4];
            const FVector2D Start(A),Span=FVector2D(B-A);
            const double Length=Span.Size();
            const FVector2D Along=Span/Length,Outward=Left(Along);
            // The two street-facing edges already have low masonry parapets.
            if(FMath::IsNearlyEqual(A.Z,569.,.1) && FMath::IsNearlyEqual(B.Z,569.,.1) &&
                FMath::IsNearlyEqual(FMath::Abs(A.X),528.57,.1) && FMath::IsNearlyEqual(A.X,B.X,.1))continue;
            TArray<double> Cuts{0.,Length};
            TArray<const FFloorPatch*> Neighbors;
            const FVector2D Outside=Start+Outward*.5;
            const bool AlongX=FMath::Abs(Along.X)>.5;
            // Split the perimeter at the entrance to the terrace.
            // The adjoining surfaces deliberately differ in elevation here.
            const double HalfSign=A.Y<0 ? -1.:1.;
            const bool Entry=FMath::IsNearlyEqual(FMath::Abs(A.Y),TerraceStart,.01);
            const bool Portal=AlongX && Entry;
            const double LeftEdge=EntryLeft,RightEdge=EntryRight;
            if(Portal)
                for(const double X:{LeftEdge,RightEdge})
                    Cuts.Add(FMath::Clamp((HalfSign*X-A.X)*Along.X,0.,Length));
            for(const auto& Floor:Floors)
            {
                const double Cross=AlongX ? Outside.Y:Outside.X;
                const double MinCross=AlongX ? Floor.Bounds.Min.Y:Floor.Bounds.Min.X;
                const double MaxCross=AlongX ? Floor.Bounds.Max.Y:Floor.Bounds.Max.X;
                if(Cross<MinCross || Cross>MaxCross)continue;
                double T0=(Floor.Bounds.Min-Outside)|Along,T1=(Floor.Bounds.Max-Outside)|Along;
                if(T0>T1)Swap(T0,T1);
                if(T1<=0 || T0>=Length)continue;
                Cuts.Add(FMath::Clamp(T0,0.,Length));
                Cuts.Add(FMath::Clamp(T1,0.,Length));
                Neighbors.Add(&Floor);
            }
            Cuts.Sort();
            double ExposedStart=-1.;
            for(int32 K=1;K<Cuts.Num();++K)
            {
                const double From=Cuts[K-1],To=Cuts[K];
                if(To-From<=.01)continue;
                const double Mid=(From+To)*.5;
                const FVector2D Sample=Outside+Along*Mid;
                const double Z=FMath::Lerp(A.Z,B.Z,Mid/Length);
                const double LocalX=Sample.X*HalfSign;
                const bool Continued=(Portal && LocalX>LeftEdge && LocalX<RightEdge) || Neighbors.ContainsByPredicate([&](const FFloorPatch* Floor)
                {
                    return Floor->Bounds.IsInsideOrOn(Sample) &&
                        FMath::Abs(Floor->HeightAt(Sample)-Z)<=3.;
                });
                if(!Continued && ExposedStart<0.)ExposedStart=From;
                if(ExposedStart<0. || (!Continued && To<Length-.01))continue;
                const double End=Continued ? From:To;
                const double Z0=FMath::Lerp(A.Z,B.Z,ExposedStart/Length);
                const double Z1=FMath::Lerp(A.Z,B.Z,End/Length);
                const FVector2D Center=Start+Along*((ExposedStart+End)*.5)+Outward*(WallThickness*.5);
                // Keep the terminal courts separated from the exterior infill,
                // even from the top of a tall cover crate.
                const bool TerminalEdge=FMath::Abs(Center.Y)>=5400.-CourtInset && FMath::IsNearlyEqual(Z0,359.,.1);
                const double GuardHeight=TerminalEdge ? 550.:240.;
                Box(Layout,Center,FMath::Min(Z0,Z1)-10.,FMath::Max(Z0,Z1)+GuardHeight,
                    {End-ExposedStart+1.,WallThickness},EERBlockMaterial::Stone,Along);
                ExposedStart=-1.;
            }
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
    if(PreviewVariant()>0)
    {
        // Return each inside corner towards its own branch. The street-side
        // face now frames the mouth rather than ending as a detached screen.
        const double WestInside=Low+Junction.MouthHalf[0],EastInside=High-Junction.MouthHalf[1];
        Wall(L,{Junction.Centerline[0].X+90.,WestInside},{Center.X-Junction.SpineHalf,WestInside},Hub.Z,Hub.Z+300.);
        Wall(L,{Center.X+Junction.SpineHalf,EastInside},{Junction.Centerline[3].X-90.,EastInside},Hub.Z,Hub.Z+300.);
    }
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

bool ERAlleyGraphLayout::BuildGalleria(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    if(!Config.TemplateAsset || Config.TemplateAsset->Archetype!=EERMapArchetype::MiddleEasternAlleys ||
        (Config.ExpectedTeamSize!=3 && Config.ExpectedTeamSize!=4))return false;

    // Remove straight runs between districts while keeping the crossing and entrances full size.
    const double MarketInset=Config.ExpectedTeamSize==3 ? 450.:0.;
    const double CourtInset=Config.ExpectedTeamSize==3 ? 1200.:0.;

    FString Text;
    TSharedPtr<FJsonObject> Root;
    const FString Path=FPaths::ProjectConfigDir()/TEXT("AlleysGalleria.json");
    if(!FFileHelper::LoadFileToString(Text,*Path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root) || !Root.IsValid())return false;
    const TArray<TSharedPtr<FJsonValue>>* Records=nullptr;
    if(!Root->TryGetArrayField(TEXT("half_pieces"),Records) || Records->IsEmpty())return false;

    FERProceduralLayout L;
    FVector2D Half=FVector2D::ZeroVector;
    int32 DeckStart=INDEX_NONE;
    TArray<FBox> Parapets;
    double ReturnStart=TNumericLimits<double>::Max();
    for(const auto& Record:*Records)
    {
        const TArray<TSharedPtr<FJsonValue>>* Fields=nullptr;
        if(!Record->TryGetArray(Fields) || Fields->Num()!=11)return false;
        const FString Name=(*Fields)[0]->AsString(),Material=(*Fields)[1]->AsString();
        double V[9];
        for(int32 I=0;I<9;++I)
        {
            if(!(*Fields)[I+2]->TryGetNumber(V[I]) || !FMath::IsFinite(V[I]))return false;
            V[I]*=100.;
        }
        for(int32 I=0;I<2;++I)
        {
            if(FMath::Abs(V[I])>=4100.)V[I]-=FMath::Sign(V[I])*MarketInset;
            if(V[I+2]>=4600.)V[I+2]-=CourtInset;
        }
        const bool StreetParapet=Name==TEXT("Plaza_West_parapet") || Name==TEXT("Plaza_East_parapet");
        if(Name.StartsWith(TEXT("Plaza_North_parapet")))ReturnStart=FMath::Min(ReturnStart,V[2]);
        if(StreetParapet)
        {
            for(int32 I=4;I<8;++I)V[I]-=20.;
            V[8]-=20.;
        }
        const double X0=V[0],X1=V[1],Y0=V[2],Y1=V[3],Depth=V[8];
        if(X0>=X1 || Y0<0 || Y0>=Y1 || Depth<=0)return false;
        Half=FVector2D::Max(Half,FVector2D(FMath::Max(FMath::Abs(X0),FMath::Abs(X1)),Y1));
        if(StreetParapet)
        {
            Parapets.Add(FBox(FVector(X0,Y0,PlazaTop),FVector(X1,Y1,V[4])));
            continue;
        }
        const FVector Corners[]={{X0,Y0,V[4]},{X0,Y1,V[7]},{X1,Y1,V[6]},{X1,Y0,V[5]}};
        const bool Deck=Name==TEXT("Plaza_walkable_deck");
        if(Deck)DeckStart=L.FlatGroundQuads.Num();
        const bool Sloped=Material==TEXT("Ramp");
        const bool Walkable=Material==TEXT("Road") || Material==TEXT("Plaza");
        for(const double Sign:{1.,-1.})
        {
            if(Sloped || Walkable)
                for(const FVector& P:Corners)L.FlatGroundQuads.Emplace(P.X*Sign,P.Y*Sign,P.Z);
            if(Sloped)
            {
                const bool AlongX=V[4]!=V[5];
                const FVector Start=AlongX ? (Corners[0]+Corners[1])*.5:(Corners[0]+Corners[3])*.5;
                const FVector End=AlongX ? (Corners[2]+Corners[3])*.5:(Corners[1]+Corners[2])*.5;
                AddRoadFoundation(L,{Start.X*Sign,Start.Y*Sign,Start.Z},
                    {End.X*Sign,End.Y*Sign,End.Z},AlongX ? Y1-Y0:X1-X0);
            }
            else if(Name==TEXT("Plaza_North_parapet_1"))
            {
                const auto Return=[&](double LeftX,double RightX,double Top)
                {
                    Box(L,FVector2D((LeftX+RightX)*.5,(Y0+Y1)*.5)*Sign,PlazaTop,Top,
                        {RightX-LeftX,Y1-Y0},EERBlockMaterial::Stone,{1,0});
                };
                Return(X0,EntryLeft,V[4]);
                Return(EntryLeft,EntryRight,TerraceTop);
                Return(EntryRight,X1,V[4]);
            }
            else if(!Deck)
            {
                const bool Abutment=Name.EndsWith(TEXT("_solid_terrain"));
                // The walkable quad owns the upper collision contact. Recess solid slabs slightly.
                const double Z=Abutment ? BrickBottom:V[4]-(Walkable ? .5:0.);
                const double SolidDepth=Name.EndsWith(TEXT("_gallery_ceiling")) ? Depth-108.:Depth;
                const double Bottom=Walkable || Abutment ? FoundationBase:Z-SolidDepth;
                Box(L,FVector2D(X0+X1,Y0+Y1)*(.5*Sign),Bottom,Z,{X1-X0,Y1-Y0},EERBlockMaterial::Stone,{1,0});
            }
        }
    }

    if(DeckStart==INDEX_NONE || Parapets.Num()!=2 || ReturnStart==TNumericLimits<double>::Max())return false;
    AddGalleriaBoundaries(L,CourtInset);
    FillGalleriaGaps(L,Half);
    // Only the brick cells provide the plaza floor. The outer strips rest on
    // the fixed terrain and support the suspended span across the street.
    L.FlatGroundQuads.RemoveAt(DeckStart,8);
    for(const double Sign:{-1.,1.})
    {
        const double Y=650.*Sign;
        ERProcedural::AddPieceCells(L.Panels.Num(),EERBlockMaterial::Brick,FBox(
            FVector(-528.57,Y-300.,BrickBottom),FVector(528.57,Y+300.,PlazaTop)),true,Cells,L.Panels);
    }
    ERProcedural::AddPieceCells(L.Panels.Num(),EERBlockMaterial::Brick,FBox(
        FVector(-528.57,-350.,BrickBottom),FVector(528.57,350.,PlazaTop)),false,Cells,L.Panels);
    const int32 DeckCount=L.Panels.Num();
    // Stop at the stone returns. Support comes from the deck, so detached
    // brickwork can fall when the floor below it disappears.
    for(FBox& Wall:Parapets)
    {
        Wall.Max.Y=FMath::Min(Wall.Max.Y,ReturnStart);
        if(Wall.Max.Y<=Wall.Min.Y)return false;
        const FBox Opposite(FVector(-Wall.Max.X,-Wall.Max.Y,Wall.Min.Z),
                            FVector(-Wall.Min.X,-Wall.Min.Y,Wall.Max.Z));
        for(const FBox& Bounds:{Wall,Opposite})
            ERProcedural::AddPieceCells(L.Panels.Num(),EERBlockMaterial::Brick,Bounds,false,Cells,L.Panels);
    }
    for(const double Sign:{1.,-1.})AddGalleriaArchitecture(L,Sign,MarketInset,Cells);

    TArray<FVector> NorthExit{{1000,6200,459},{1580,6200,459},{1580,5460,459},
        {1000,5460,459},{1000,5250,459}};
    TArray<FVector> NorthRoute{{1000,5250,459},{1000,4780,459},{1000,4660,459},
        {200,4660,459},{200,3050,459},{200,2150,459},{200,950,669},{200,500,669},{0,0,669}};
    for(FVector& Point:NorthExit)Point.Y-=CourtInset;
    for(FVector& Point:NorthRoute)if(Point.Y>=4600.)Point.Y-=CourtInset;
    const auto Rotate=[](const FVector& P){return FVector(-P.X,-P.Y,P.Z);};
    for(int32 Team=0;Team<2;++Team)
    {
        auto& Bank=Team==0 ? L.AlphaSpawns:L.OmegaSpawns;
        for(int32 I=0;I<10;++I)
        {
            const FVector North(800+(I%5)*100,6100+(I/5)*100-CourtInset,459);
            Bank.Emplace(FRotator(0,Team==0 ? -90:90,0),Team==0 ? North:Rotate(North));
        }
        auto& Zone=L.SpawnZones.AddDefaulted_GetRef();
        Zone.Team=Team;
        Zone.StartCount=Bank.Num();
        Zone.Center=Bank[7].GetLocation();
        for(const FVector& P:NorthExit)Zone.ExitRoute.Add(Team==0 ? P:Rotate(P));
        L.SpawnExitRoutes.Add(Zone.ExitRoute);
        L.RoomAccessRoutes.Add(Zone.ExitRoute);
    }
    TArray<FVector> Through=NorthRoute;
    for(int32 I=NorthRoute.Num()-2;I>=0;--I)Through.Add(Rotate(NorthRoute[I]));
    L.TownStreetRoutes.Add(Through);
    L.RoomAccessRoutes.Add(Through);
    L.Routes={L.SpawnExitRoutes[0],Through,L.SpawnExitRoutes[1]};
    L.ArenaSize=FVector(Half*2.,1400);
    L.Spawn=L.AlphaSpawns[0].GetLocation();
    for(const double Sign:{1.,-1.})
    {
        const auto Crate=[&](double X,double Y,double Z,double Height,bool FixedBase=true)
        {
            const FVector Center(X*Sign,Y*Sign,Z);
            ERProcedural::AddPieceCells(L.Panels.Num(),EERBlockMaterial::Wood,FBox(
                Center-FVector(55,55,0),Center+FVector(55,55,Height)),FixedBase,Cells,L.Panels);
        };
        Crate(-3800+MarketInset,400,220,120);
        Crate(-3920+MarketInset,400,220,85);
        Crate(-2530,2550,220,115);
        Crate(2460,480,220,95);
        Crate(2580,480,220,140);
        Crate(-300,ReturnStart-167.,PlazaTop,28.,false);
        Crate(-300,ReturnStart-55.,PlazaTop,55.,false);
        Crate(-660,1554,TerraceTop,28);
        Crate(-660,1666,TerraceTop,55);
        Crate(320,6250-CourtInset,359,135);
        Crate(440,6250-CourtInset,359,90);

        Crate(2150,1374,220,68);
        Crate(2135,1486,220,138);
        Crate(4943-MarketInset,2060,220,142);
        Crate(4928-MarketInset,2172,220,75);
        Crate(-4843+MarketInset,1000,220,125);
        Crate(-4843+MarketInset,1112,220,62);
        Crate(593,2680,359,130);
        Crate(481,2694,359,67);
        Crate(-2140,2788,220,118);
        Crate(-2252,2788,220,68);
        Crate(1890,5600-CourtInset,359,104);
        Crate(1778,5600-CourtInset,359,48);
        // Paired tall crates leave standing cover away from the through routes.
        Crate(300,5910-CourtInset,359,210);
        Crate(412,5910-CourtInset,359,210);
        Crate(-3220,590,220,210);
        Crate(-3108,590,220,210);
        Crate(3100,590,220,210);
        Crate(3212,590,220,210);

    }
    ConfigureDistrictFracture(L,Cells,DeckCount,true);
    L.FeatureNames.Add(TEXT("Alleys.SurfaceGalleria"));
    if(!ERPlayability::InitialSpawnsOccluded(L) || !ERProcedural::ApplyMapTheme(Config,L))return false;
    UE_LOG(LogTemp,Display,TEXT("ER_ALLEY_GALLERIA half_pieces=%d arena_m=%.2fx%.2f"),Records->Num(),Half.X/50.,Half.Y/50.);
    Out=MoveTemp(L);
    return true;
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
    if(const int32 Variant=PreviewVariant();Variant>0)
        Directory/=FString::Printf(TEXT("variant-%d"),Variant);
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

enum : uint16 { Low=1,High=2,Roof=4,Tunnel=8,Slot=16,Incline=32,Square=64 };
struct FStreet { FVector2D A,B; double Radius; uint16 Flags; };
struct FLot { FVector2D At,Half; uint16 Flags; };
struct FPlan
{
    TArray<FStreet> Streets;
    TArray<FLot> Lots;
    TArray<FVector2D> Halls,Ramps;
    int32 SpawnY=0,Lane=0;
    bool Twin=false,Valid=true,Detour=false;
    void Draw(int32 Team,uint32 Seed)
    {
        FPlanRandom R(Seed);
        Twin=R.Pick(2)==0;
        const int32 Cross=R.Pick(2),Outer=R.Pick(3),Slope=R.Pick(3)-1,Gallery=R.Pick(3)-1;
        const int32 Court=R.Pick(2),Split=R.Pick(2),Link=Twin ? R.Pick(2):0;
        const int32 Positions[]={29,34,38},Lanes[]={7,9,11};
        const double X=Positions[R.Pick(3)],Y=3.*(R.Pick(5)-2);
        Lane=Lanes[R.Pick(3)];
        const bool Merged=R.Pick(2)==0;
        const int32 Annex=Team>2 ? R.Pick(3)-1:0;
        // Each upper hall exit needs a gallery, ramp or courtyard. Keep the
        // optional ground annex clear of the stair hall footprint.
        Valid=(!Slope || Slope!=Gallery || (Team>2 && Court)) &&
            (!Annex || Annex*Y<=3.);
        Detour=Team>2 && Outer==2;
        const double Base=Team==2 ? 34.:38.;
        SpawnY=Team<=3 ? int32(Base):48+3*(Team-4);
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
        Hall({X,Y});
        Lot({0,double(SpawnY)},{8,7},Low);
        Lot({Merged ? 0.:13.,0},{Merged ? 21.:7.,Merged ? 9.:7.},High|Square);
        Road({-18,0},{18,0},High|Square);
        const double Hub=Twin ? Lane:0.;
        Road({Hub,0},{20,0},Low|Tunnel,3.5);
        Road({20,0},{X,Y},Low|Tunnel,3.5);
        if(Team>2 && Link)Road({-Hub,0},{Hub,0});
        if(Team>2 && Cross)Road({-double(Lane),14},{double(Lane),14},Low,2);
        if(Team>2 && Split)Road({-double(Lane),24},{double(Lane),24});
        if(Team>2 && Outer)
        {
            Road({0,Base},{19,38});Road({19,38},{19,32});// Turn before the ramp side wall instead of cutting diagonally through it.
            Road({19,32},{double(Lane),30});Road({double(Lane),30},{double(Lane),24});
        }
        if(Annex)
        {
            const double D=Annex;
            Lot({31,16*D},{7,4},Low|Tunnel);
            Road({double(Lane),14*D},{24,16*D},Low,2);
            Road({31,12*D},{20,11*D},Low,2);Road({20,11*D},{20,0},Low,2);
        }
        for(const double S:{-1.,1.})
        {
            const double U=Lane*S,V=14*S+FMath::FloorToDouble(Y*.5);
            if(Team==2 || Outer!=2 || S<0)Road({0,Base},{U,24});
            Road({U,24},{U,14});Road({U,14},{Hub*S,Twin ? 0.:8.});
            if(!Twin)Road({0,8},{0,0});
            Road({X,Y},{X,V},High);
            if(!Slope || S==Slope)
            {
                Ramps.Append({FVector2D(Lane,S*24),FVector2D(-Lane,-S*24)});
                // Join the side of the landing beyond the end of the ramp
                // wall, even when the street margins are at their minimum.
                Road({47,S*24},{47,S*19},High);
                Road({47,S*19},{X,V},High);
            }
            if(!Gallery || S==Gallery)
            {
                Road({18,0},{18,14*S},High);Road({18,14*S},{X,V},High);
            }
            if(Team>2 && Court)Road({X,V},{42,12*S},High);
        }
        if(Team>2 && Court)Road({42,-12},{42,12},High);
        if(Team<4)return;
        Road({0,double(SpawnY)},{0,Base});
        Road({X,Y},{53,0});
        Lot({53,41},{7,7},Low);
        for(const double S:{1.,-1.})
        {
            if(Team==4 && S<0)continue;
            Road({0,double(SpawnY)},{38*S,double(SpawnY)});
            Road({38*S,double(SpawnY)},{53*S,41});Road({53*S,41},{53*S,0});
        }
        const double Side=Slope ? Slope:1.;
        if(Team>=6)
        {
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
    bool Connected(const FPlan& P)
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
            Join(Index(A.X>0 ? P.Lane+2:-P.Lane-3,int32(A.Y)),Index(A.X>0 ? 46:-47,int32(A.Y)));
        TArray<int32> Todo;
        const auto Visit=[&](int32 Key)
        {
            if(!(Open[Key/4]&(Key%4)))return;
            Open[Key/4]&=~(Key%4);
            Todo.Add(Key);
        };
        Visit(Index(0,P.SpawnY)*4+Low);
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
        for(const auto& A:P.Lots)Rect(int32(A.At.X),int32(A.At.Y),int32(A.Half.X),int32(A.Half.Y),A.Flags);
        for(const auto& A:P.Ramps)
        {
            const int32 S=A.X>0 ? 1:-1;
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
};
}

bool ERAlleyGraphLayout::BuildDistricts(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    using namespace AlleysDistricts;
    const int32 Team=FMath::Clamp(Config.ExpectedTeamSize,2,8);
    const double Target=ERProcedural::TargetAreaM2(Team,Config.TemplateAsset->Archetype);
    FPlan Plan;
    FGrid Grid;
    int32 Area=0;
    for(int32 Attempt=0;Attempt<64;++Attempt)
    {
        Plan=FPlan();
        Plan.Draw(Team,uint32(Config.Seed)+uint32(Attempt));
        if(!Plan.Valid)continue;
        double Min=-1.5,Max=.5;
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
        ERProcedural::AddPieceCells(L.Panels.Num(),Material,FBox(FVector(At-Size*.5,Bottom),
            FVector(At+Size*.5,Top)),Anchor,Cells,L.Panels);
    };
    int32 Extent=0;
    for(int32 Y=-Grid.Half;Y<Grid.Half;++Y)for(int32 X=-Grid.Half;X<Grid.Half;++X)
        if(Grid.At(X,Y))Extent=FMath::Max(Extent,FMath::Max(FMath::Abs(X),FMath::Abs(Y))+10);
    L.ArenaSize=FVector(Extent*200.,Extent*200.,1400.);
    // Merge equal tiles before emitting collision. Solid lots seal every void.
    FGrid Remaining=Grid;
    // Group solid lots by roof elevation. Follow the adjacent street, including
    // the rising approaches, and vary the skyline in paired building-sized lots.
    constexpr uint16 SolidLot=0x8000;
    for(int32 Y=-Extent;Y<Extent;++Y)for(int32 X=-Extent;X<Extent;++X)
    {
        if(Grid.At(X,Y))continue;
        const int32 LocalX=Y>=0 ? X:-X-1;
        const int32 LocalY=Y>=0 ? Y:-Y-1;
        const uint32 Block=HashCombine(uint32(LocalX+Grid.Half)/12,uint32(LocalY)/10);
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
            L.FixedPieces.Last().AlleyFacade=true;
        }
    }
    constexpr uint16 Used=0xffff;
    for(int32 Y=-Extent;Y<Extent;++Y)for(int32 X=-Extent;X<Extent;++X)
    {
        const uint16 Mask=Remaining.At(X,Y);
        if(Mask==Used || Mask==Incline)continue;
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
            Stone(At,Size,FoundationBase,Mask&~SolidLot);
            L.FixedPieces.Last().AlleyFacade=true;
            continue;
        }
        const auto Floor=[&](double Z)
        {
            FloorSpan(L,At-FVector2D(Size.X*.5,0),At+FVector2D(Size.X*.5,0),{0,Size.Y*.5},Z,Z);
        };
        if(Mask&Low){Stone(At,Size,FoundationBase,-.5);Floor(0);}
        if((Mask&High) && !(Mask&Slot))
        {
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
    for(const double Sign:{-1.,1.})
    {
        Stone({Sign*(Edge-10),0},{20,2*Edge},FoundationBase,1150);
        Stone({0,Sign*(Edge-10)},{2*Edge,20},FoundationBase,1150);
    }
    const int32 DeckCount=L.Panels.Num();
    for(const auto& A:Plan.Ramps)
    {
        const double S=A.X>0 ? 1.:-1.;
        const FVector2D Start(S*(Plan.Lane+3)*100,A.Y*100),End(S*4600,A.Y*100);
        FloorSpan(L,Start,End,{0,S*300},0,PlazaTop);
        AddRoadFoundation(L,FVector(Start,0),FVector(End,PlazaTop),600);
        for(const double Side:{-1.,1.})
        {
            // Keep the parapet at a constant height above the inclined surface.
            const FVector Run(End-Start,PlazaTop);
            const FRotator Rotation=Run.Rotation();
            const FVector Center((Start+End)*.5+FVector2D(0,Side*294),PlazaTop*.5+47.);
            auto& Rail=L.FixedPieces.AddDefaulted_GetRef();
            Rail.Material=EERBlockMaterial::Stone;
            Rail.Transform=FTransform(Rotation,Center,FVector(Run.Size(),12,108)/100.);
        }
        L.GroundRoutes.Add({FVector(Start,100),FVector(End,PlazaTop+100)});
    }
    for(int32 Index=0;Index<Plan.Halls.Num();++Index)
    {
        const FVector2D Center=Plan.Halls[Index]*100.;
        const double S=Index%2 ? -1.:1.;
        auto& Flight=L.StairRoutes.AddDefaulted_GetRef();
        // Two opposing flights share a full-width turning landing.
        const auto Local=[&](double X,double Y){return Center+FVector2D(X,Y)*S;};
        Brick(Local(0,300),{400,200},0,PlazaTop*.5);
        Panel(Local(0,-100),{12,600},0,PlazaTop+90,EERBlockMaterial::Brick,true);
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
        const double S=Side ? -1.:1.,Y=Plan.SpawnY*100.;
        auto& Bank=Side ? L.OmegaSpawns:L.AlphaSpawns;
        Panel(FVector2D(0,Y+50)*S,{780,40},0,320,EERBlockMaterial::Brick,true);
        for(int32 I=0;I<16;++I)
            Bank.Emplace(FRotator(0,-90*S,0),FVector((((I*3)%8)*95.-332.5)*S,(Y+290+(I/8)*110)*S,100));
        auto& Zone=L.SpawnZones.AddDefaulted_GetRef();
        Zone.Team=Side;Zone.StartCount=Bank.Num();Zone.Center=FVector(0,S*(Y+350),100);
        Zone.ExitRoute={Zone.Center,FVector(S*530,S*(Y+350),100),FVector(S*530,S*(Y-200),100),FVector(0,S*(Y-200),100)};
        L.SpawnExitRoutes.Add(Zone.ExitRoute);
        L.RoomAccessRoutes.Add(Zone.ExitRoute);
        for(const double X:{-680.,680.})
            Panel(FVector2D(X,Y-400)*S,{110,110},0,190,EERBlockMaterial::Wood,true);
        for(int32 I=0;I<Plan.Halls.Num();I+=2)
            Panel((Plan.Halls[I]*100.+FVector2D(325,410))*S,{110,110},0,130,EERBlockMaterial::Wood,true);
        // Keep the central strip clear. Place paired cover inside the
        // guaranteed plaza and outer court footprints, away from stairs.
        Panel(FVector2D(1300,480)*S,{110,110},PlazaTop,PlazaTop+195,EERBlockMaterial::Wood,true);
        Panel(FVector2D(1420,480)*S,{110,110},PlazaTop,PlazaTop+105,EERBlockMaterial::Wood,true);
        if(Team>=4)
        {
            Panel(FVector2D(5730,4500)*S,{110,110},0,210,EERBlockMaterial::Wood,true);
            Panel(FVector2D(5850,4500)*S,{110,110},0,130,EERBlockMaterial::Wood,true);
        }
        AddDistrictGate(L,S,Plan.Twin ? 1550.:500.,Cells);
    }
    // ConfigureTemplateFloors publishes Routes[1] as a cyclic patrol. Follow
    // both real approaches, including the outer detour when the direct road
    // was removed. Enter each screened base on one side and leave on the other.
    TArray<FVector> Patrol;
    for(const double S:{1.,-1.})
    {
        const double Y=Plan.SpawnY*100.,Base=Team==2 ? 3400.:3800.,X=Plan.Lane*100.;
        const auto Point=[&](double U,double V){Patrol.Emplace(S*U,S*V,100);};
        Point(-530,Y+350);Point(-220,Y+350);Point(220,Y+350);Point(530,Y+350);
        Point(530,Y-150);Point(0,Y-150);
        if(Team>=4)Point(0,Base);
        if(Plan.Detour){Point(1900,Team==3 ? 3700.:3800.);Point(1900,3200);Point(X,3000);}
        Point(X,2400);Point(X,1400);
        if(!Plan.Twin){Point(80,800);Point(80,-800);}
        Point(X,-1400);Point(X,-2400);
        if(Team>=4)Point(0,-Base);
        Point(0,-Y+150);Point(530,-Y+150);
    }
    L.Routes={L.SpawnExitRoutes[0],MoveTemp(Patrol),L.SpawnExitRoutes[1]};
    // Place half-turn pairs off the walking routes and clear of existing props.
    const auto ClearCrate=[&](FVector2D At,double Z,double Height)
    {
        const FBox Bounds(FVector(At-FVector2D(49),Z+1),FVector(At+FVector2D(49),Z+Height+205));
        for(const auto& Piece:L.FixedPieces)
            if(FBox(FVector(-50),FVector(50)).TransformBy(Piece.Transform).Intersect(Bounds))return false;
        for(const auto& Piece:L.Panels)
            if(FBox(FVector::ZeroVector,Piece.Size).TransformBy(Piece.Transform).Intersect(Bounds))return false;
        for(const auto* Routes:{&L.Routes,&L.StairRoutes,&L.GroundRoutes})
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
        if(!Mask || (Mask&(Slot|Roof|Tunnel|Incline)))continue;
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
    ConfigureDistrictFracture(L,Cells,DeckCount,false);
    L.Spawn=L.AlphaSpawns[0].GetLocation();
    L.FeatureNames.Add(TEXT("Alleys.DistrictGraph"));
    if(!ERPlayability::InitialSpawnsOccluded(L) || !ERProcedural::ApplyMapTheme(Config,L))return false;
    UE_LOG(LogTemp,Display,TEXT("ER_ALLEY_DISTRICTS seed=%d team=%d area=%d halls=%d ramps=%d"),Config.Seed,Team,Area,Plan.Halls.Num(),Plan.Ramps.Num());
    Out=MoveTemp(L);
    return true;
}
