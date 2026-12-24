#include "ERMapTestTemplates.h"
#include "ERProceduralMap.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
constexpr int32 PlanGrid=96,PlanReach=2;

// One plan as two bitmaps, walls and routes, each stretched to the same square:
// a wider arena or a longer street alone does not make two plans different.
struct FPlanImage
{
    TBitArray<> Marks,Near;
    int32 Count=0;
    FPlanImage():Marks(false,PlanGrid*PlanGrid),Near(false,PlanGrid*PlanGrid){}
    void Mark(int32 X,int32 Y)
    {
        if(X<0 || Y<0 || X>=PlanGrid || Y>=PlanGrid || Marks[Y*PlanGrid+X])return;
        Marks[Y*PlanGrid+X]=true;++Count;
        for(int32 DY=-PlanReach;DY<=PlanReach;++DY)for(int32 DX=-PlanReach;DX<=PlanReach;++DX)
        {
            const int32 NX=X+DX,NY=Y+DY;
            if(NX>=0 && NY>=0 && NX<PlanGrid && NY<PlanGrid)Near[NY*PlanGrid+NX]=true;
        }
    }
};
struct FPlanPair
{
    FPlanImage Walls,Routes;
};

FPlanPair DrawPlan(const FERProceduralLayout& L)
{
    FPlanPair Plan;
    const FVector2D Arena(L.ArenaSize.X,L.ArenaSize.Y),Cell=Arena/PlanGrid;
    auto CellX=[&](double X){return FMath::FloorToInt32((X+Arena.X*.5)/Cell.X);};
    auto CellY=[&](double Y){return FMath::FloorToInt32((Y+Arena.Y*.5)/Cell.Y);};
    auto At=[&](int32 X,int32 Y){return FVector2D((X+.5)*Cell.X,(Y+.5)*Cell.Y)-Arena*.5;};
    auto Ground=[&](FVector2D P)
    {
        if(L.TerrainHeights.IsEmpty() || L.TerrainColumns<1)return 0.;
        const int32 Column=FMath::Clamp(FMath::RoundToInt32((P.X-L.TerrainOrigin.X)/L.TerrainCell),0,L.TerrainColumns-1);
        const int32 Index=FMath::RoundToInt32((P.Y-L.TerrainOrigin.Y)/L.TerrainCell)*L.TerrainColumns+Column;
        return L.TerrainHeights.IsValidIndex(Index) ? double(L.TerrainHeights[Index]):0.;
    };
    auto Solid=[&](const FBox& Local,const FTransform& Frame)
    {
        const FBox Bounds=Local.TransformBy(Frame);
        const double Floor=Ground(FVector2D(Bounds.GetCenter()));
        if(Bounds.Max.Z<Floor+90 || Bounds.Min.Z>Floor+200)return;
        const FBox Wide=Local.ExpandBy(FVector(Cell.GetMax()*.5,Cell.GetMax()*.5,100000));
        for(int32 Y=CellY(Bounds.Min.Y);Y<=CellY(Bounds.Max.Y);++Y)for(int32 X=CellX(Bounds.Min.X);X<=CellX(Bounds.Max.X);++X)
            if(Wide.IsInsideOrOn(Frame.InverseTransformPositionNoScale(FVector(At(X,Y),Bounds.GetCenter().Z))))Plan.Walls.Mark(X,Y);
    };
    for(const auto& Panel:L.Panels)Solid(FBox(FVector::ZeroVector,Panel.Size),Panel.Transform);
    for(const auto& Piece:L.FixedPieces)
    {
        const FVector Half=Piece.Transform.GetScale3D().GetAbs()*50;
        Solid(FBox(-Half,Half),FTransform(Piece.Transform.GetRotation(),Piece.Transform.GetLocation()));
    }
    // Raised or sunken ground shapes a plan as much as a wall does.
    if(!L.TerrainHeights.IsEmpty())for(int32 Y=0;Y<PlanGrid;++Y)for(int32 X=0;X<PlanGrid;++X)
        if(FMath::Abs(Ground(At(X,Y)))>200)Plan.Walls.Mark(X,Y);
    for(const auto* Set:{&L.Routes,&L.SpawnExitRoutes,&L.RoomAccessRoutes,&L.CrossingRoutes,&L.GroundRoutes,&L.RooftopRoutes,
        &L.StairRoutes,&L.DistrictRoutes,&L.TownStreetRoutes,&L.TownInteriorRoutes,&L.VillagePassages})
        for(const auto& Path:*Set)for(int32 I=1;I<Path.Num();++I)
        {
            const int32 Steps=FMath::Max(1,FMath::CeilToInt32(FVector::Dist2D(Path[I-1],Path[I])/(Cell.GetMin()*.5)));
            for(int32 Step=0;Step<=Steps;++Step)
            {
                const FVector P=FMath::Lerp(Path[I-1],Path[I],double(Step)/Steps);
                Plan.Routes.Mark(CellX(P.X),CellY(P.Y));
            }
        }
    return Plan;
}

// Share of marks without a counterpart within a couple of cells, in both directions.
double Difference(const FPlanImage& A,const FPlanImage& B,bool FlipX,bool FlipY)
{
    if(A.Count==0 || B.Count==0)return A.Count==B.Count ? 0.:1.;
    int32 InA=0,InB=0;
    for(int32 Y=0;Y<PlanGrid;++Y)for(int32 X=0;X<PlanGrid;++X)
    {
        const int32 One=Y*PlanGrid+X,Two=(FlipY ? PlanGrid-1-Y:Y)*PlanGrid+(FlipX ? PlanGrid-1-X:X);
        InB+=A.Marks[One] && B.Near[Two];
        InA+=B.Marks[Two] && A.Near[One];
    }
    const double P=double(InB)/A.Count,R=double(InA)/B.Count;
    return P+R>0 ? 1-2*P*R/(P+R):1.;
}
// The best match over both mirrors and the half turn: showing the same plan from another side is not variety.
double Difference(const FPlanPair& A,const FPlanPair& B)
{
    double Best=1;
    for(const bool FlipX:{false,true})for(const bool FlipY:{false,true})
        Best=FMath::Min(Best,(Difference(A.Walls,B.Walls,FlipX,FlipY)+Difference(A.Routes,B.Routes,FlipX,FlipY))*.5);
    return Best;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERMapVarietyTest,"EclipseRecoil.Maps.Variety",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERMapVarietyTest::RunTest(const FString&)
{
    // Consecutive seeds, as in a normal session. A median under the floor means that most
    // matches replay one plan; the groups count plans that are clearly not each other.
    constexpr int32 Seeds=8;
    constexpr double MedianFloor=.06,Distinct=.09;
    for(const FString& Id:ERMapTestTemplates())
    {
        auto* Recipe=LoadObject<UERMapTemplate>(nullptr,*(TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_")+Id));
        if(!TestNotNull(*Id,Recipe))return false;
        for(int32 Team:{2,3,8})
        {
            TArray<FPlanPair> Plans;
            for(int32 Seed=0;Seed<Seeds;++Seed)
            {
                FERProceduralConfig C;C.TemplateAsset=Recipe;C.ExpectedTeamSize=Team;C.Seed=Seed;
                FERProceduralLayout L;
                if(!TestTrue(*FString::Printf(TEXT("%s %dv%d seed %d builds"),*Id,Team,Team,Seed),ERProcedural::Build(C,FERBlockRoomConfig(),L)))return false;
                Plans.Add(DrawPlan(L));
            }
            TArray<double> Distances;TArray<int32> Groups;
            for(int32 I=0;I<Seeds;++I)
            {
                bool New=true;
                for(int32 J=0;J<I;++J)
                {
                    const double D=Difference(Plans[I],Plans[J]);Distances.Add(D);
                    if(D<Distinct && Groups.Contains(J))New=false;
                }
                if(New)Groups.Add(I);
            }
            Distances.Sort();const double Median=Distances[Distances.Num()/2];
            UE_LOG(LogTemp,Display,TEXT("ER_MAP_VARIETY map=%s team=%d median=%.3f min=%.3f max=%.3f plans=%d/%d"),
                *Id,Team,Median,Distances[0],Distances.Last(),Groups.Num(),Seeds);
            TestTrue(*FString::Printf(TEXT("%s %dv%d changes its plan with the seed: median distance %.3f"),*Id,Team,Team,Median),Median>=MedianFloor);
            TestTrue(*FString::Printf(TEXT("%s %dv%d offers at least three plans in %d seeds: %d"),*Id,Team,Team,Seeds,Groups.Num()),Groups.Num()>=3);
        }
    }
    return true;
}
#endif
