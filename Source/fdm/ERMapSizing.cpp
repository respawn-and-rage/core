#include "ERProceduralMap.h"

ERProcedural::ECentralFamily ERProcedural::CentralFamily(const UERMapTemplate& T,int32 TeamSize,int32 MatchSeed,int32 CrossingOverride)
{
    if(T.Archetype!=EERMapArchetype::CentralBuilding || !T.CentralBuilding.CircularTerrain ||
       CrossingOverride!=0 || (TeamSize!=3 && TeamSize!=4))return ECentralFamily::None;
    // Each aligned triplet contains all three families. Permute their order per triplet.
    const uint32 Key=uint32(MatchSeed),Order=HashCombine(Key/3u,0x46414d49u);
    const uint32 Index=((Key%3u)*(1u+(Order&1u))+(Order>>1)%3u)%3u;
    return static_cast<ECentralFamily>(1u+Index);
}

float ERProcedural::TargetAreaM2(int32 TeamSize,const UERMapTemplate& T,int32 MatchSeed,int32 CrossingOverride)
{
    switch(CentralFamily(T,TeamSize,MatchSeed,CrossingOverride))
    {
    case ECentralFamily::Lake:return 9000.f*TeamSize/3.f;
    case ECentralFamily::Bank:return 5000.f*TeamSize/3.f;
    case ECentralFamily::Safehouse:return 4000.f*TeamSize/3.f;
    default:
        // Alleys has authored profiles from 2v2 through 8v8. Other sizes use the nearest one.
        if(T.Archetype==EERMapArchetype::MiddleEasternAlleys)TeamSize=FMath::Clamp(TeamSize,2,8);
        return TargetAreaM2(TeamSize,T.Archetype);
    }
}

//1000m² per expected player on open ground, both teams included, scaled by AreaDensity for
//streets and sealed rooms. Dimensions are physical plan dimensions; upper floors never add
//to the area and player admission is separate.
bool ERProcedural::ConfigureTeamSize(UERMapTemplate& T,int32 TeamSize,int32 Seed,TOptional<int32> MatchSeed,int32 CrossingOverride)
{
    if(TeamSize<1 || TeamSize>16)return false;
    T.SizingTeamSize=TeamSize;T.CompositionSeed=MatchSeed.Get(Seed);
    FRandomStream Composition(int32(HashCombine(uint32(Seed),0x56415259u)));
    const float Area=TargetAreaM2(TeamSize,T,T.CompositionSeed,CrossingOverride);
    const float Growth=FMath::Clamp((TeamSize-2)/14.f,0.f,1.f);
    auto Grid=[&](float Small,float Large){return FMath::GridSnap(FMath::Lerp(Small,Large,Growth),100.f);};
    auto Envelope=[&](float Aspect,float MinWidth,float MinLength)
    {
        FRandomStream Shape(int32(HashCombine(uint32(Seed),0x41524541u)));
        const float Ratio=Aspect*Shape.FRandRange(.96f,1.04f);
        float Width=FMath::GridSnap(FMath::Sqrt(Area*10000/Ratio),100.f);
        Width=FMath::Clamp(Width,MinWidth,Area*11000/MinLength);
        Width=FMath::GridSnap(Width,100.f);
        const float Length=FMath::Max(MinLength,FMath::GridSnap(Area*10000/Width,100.f));
        T.SizingArena={Width,Length};
    };
    switch(T.Archetype)
    {
    case EERMapArchetype::UrbanTown:
    {
        FRandomStream Shape(int32(HashCombine(uint32(Seed),0x544f574eu)));
        const double Gross=Area/.72,Ratio=Shape.FRandRange(1.06f,1.42f);
        const double Width=FMath::Max(4000.,FMath::GridSnap(FMath::Sqrt(Gross*10000/Ratio),50.));
        T.SizingArena={Width,FMath::Max(5000.,FMath::GridSnap(Gross*10000/Width,50.))};
    }
        break;
    case EERMapArchetype::City:
    case EERMapArchetype::LittleTown:
    case EERMapArchetype::Ramelle:
    case EERMapArchetype::Turnpike:
    {
        // Start near the net playable area, then fit the actual street outline.
        const auto District=[&](double Fraction,double Least,double Most,double MinWidth,double MinLength)
        {
            const double Gross=Area*10000./Fraction;
            const double Aspect=Composition.FRandRange(float(Least),float(Most));
            const double Width=FMath::Max(MinWidth,FMath::GridSnap(FMath::Sqrt(Gross/Aspect),50.));
            T.SizingArena={Width,FMath::Max(MinLength,FMath::GridSnap(Gross/Width,50.))};
        };
        if (T.Archetype==EERMapArchetype::City) District(.66,1.33,1.62,4800,6400);
        else if (T.Archetype==EERMapArchetype::LittleTown) District(.81,.92,1.2,4300,4500);
        else if (T.Archetype==EERMapArchetype::Ramelle) District(.77,1.16,1.4,4400,5400);
        else District(.815,1.02,1.3,4600,4750);
        return true;
    }
    case EERMapArchetype::Twbb:
    {
        // Allow for the chamfered ends and the narrower span between courts.
        // Build validates the exact area from the resulting floor strips.
        const double Gross = Area / .72;
        const double Aspect = Composition.FRandRange(2.04f, 2.19f);
        const double Width = FMath::Max(3750., FMath::GridSnap(FMath::Sqrt(Gross * 10000 / Aspect), 50.));
        T.SizingArena = {Width, FMath::GridSnap(Gross * 10000 / Width, 50.)};
        return true;
    }
    case EERMapArchetype::Wall:
    {
        // Fit the court area after excluding the gallery plinths
        // and the divider. The corridor width stays fixed.
        const double Aspect=Composition.FRandRange(.78f,.95f);
        constexpr double Plinth=680., Divider=260.;
        const double Edge=Aspect*Plinth+Divider;
        const double Width=(Edge+FMath::Sqrt(FMath::Square(Edge)-4*Aspect*(Plinth*Divider-Area*10000.)))/(2*Aspect);
        T.SizingArena={FMath::GridSnap(Width,50.),FMath::GridSnap(Width*Aspect,50.)};
        return true;
    }
    case EERMapArchetype::Ruins:
    {
        const double Gross=Area/.48;
        // Leave enough length between the canal approach and spawn exit for
        // full-size turning clearances in the smallest courts.
        const double Aspect=TeamSize==1 ? Composition.FRandRange(2.85f,3.00f):
            TeamSize==2 ? Composition.FRandRange(2.65f,2.80f):
            FMath::Min(double(Composition.FRandRange(2.10f,2.25f)),FMath::Square(290.)/Gross);
        const double Width=FMath::GridSnap(FMath::Sqrt(Gross*10000/Aspect),50.);
        T.SizingArena={Width,FMath::GridSnap(Width*Aspect,50.)};
    }
        break;
    case EERMapArchetype::Rocky:
    {
        // Budget for solid ridges and spawn screens within the disk.
        const double Diameter=FMath::Max(4800.,FMath::GridSnap(FMath::Sqrt(Area*40000/(PI*.85)),200.));
        T.SizingArena={Diameter,Diameter};
    }
        break;
    case EERMapArchetype::CentralBuilding:
        if(T.CentralBuilding.CircularTerrain)
        {
            const float Diameter=FMath::GridSnap(FMath::Sqrt(Area*40000/PI),50.f);
            T.SizingArena={Diameter,Diameter};
        }
        else Envelope(1.f,3000,3400);
        T.CentralBuilding.ArenaMin=T.CentralBuilding.ArenaMax=T.SizingArena;
        if(T.CentralBuilding.CircularTerrain)
        {
            T.CentralBuilding.BuildingWidth={1100,1500};
            T.CentralBuilding.BuildingDepth={1900,2200};
            const auto Family=CentralFamily(T,TeamSize,T.CompositionSeed,CrossingOverride);
            const int32 ClassicFloors=TeamSize==1 ? 2 : TeamSize>=4 ? 4 : 3;
            T.CentralBuilding.MinFloors=T.CentralBuilding.MaxFloors=Family==ECentralFamily::None ? ClassicFloors:
                Family==ECentralFamily::Lake ? 3:2;
        }
        else
        {
            T.CentralBuilding.BuildingWidth={1800,Grid(1800,2400)};
            T.CentralBuilding.BuildingDepth={2200,Grid(2200,3000)};
            T.CentralBuilding.MinFloors=1;
            T.CentralBuilding.MaxFloors=TeamSize<=2 ? 1 : TeamSize<=4 ? 2 : 3;
        }
        break;
    case EERMapArchetype::MiddleEasternAlleys:
        Envelope(TeamSize==1 ? 1.f:1.25f,3200,3200);
        T.Town.ArenaMin=T.Town.ArenaMax=T.SizingArena;
        T.Town.MinAccesses=2;T.Town.MaxAccesses=TeamSize<=2 ? 2:TeamSize<=4 ? 3:4;
        T.Town.MinCentralWalls=0;T.Town.MaxCentralWalls=TeamSize<=4 ? 1:2;
        T.Town.BuildingHeight={400,Grid(500,800)};
        if(TeamSize==1)T.Town.LowCoverAndUnderpass=false;
        break;
    case EERMapArchetype::FireTraining:
        T.FireTraining.FloorArea={Area*.9f,Area*1.1f};
        T.FireTraining.MaxAspect=1.5f;
        T.FireTraining.MinCeilingHeight=800;T.FireTraining.MaxCeilingHeight=TeamSize<=2 ? 1000:1400;
        T.FireTraining.MaxPlazas=0;
        break;
    case EERMapArchetype::Village:
    {
        if(TeamSize==1)
        {
            if(T.Village.Watercourses && VillageProfile(T.CompositionSeed)==1)
                T.SizingArena={FMath::GridSnap(Area*10000/5400.f,100.f),5400};
            else Envelope(1.3f,2800,3600);
            T.Village.ArenaMin=T.Village.ArenaMax=T.SizingArena;
        }
        else
        {
            // The builder fits the area rectangle AFTER sampling actual block
            // footprints. This admits a short wide single block and a longer
            // pair at the same density instead of rejecting one in advance.
            T.Village.ArenaMin={3000,4400};T.Village.ArenaMax={20000,24000};
        }
        const int32 MinBlocks=TeamSize<=2 ? 1:FMath::Clamp((TeamSize+1)/2,2,5);
        const int32 MaxBlocks=TeamSize==1 ? 1:FMath::Min(5,MinBlocks+1);
        const int32 Count=Composition.RandRange(MinBlocks,MaxBlocks);
        T.Village.MinCentralBlocks=T.Village.MaxCentralBlocks=Count;
        T.Village.BlockWidth={2000,TeamSize==1 || (TeamSize==2 && Count==2) ? 2200.f:3000.f};T.Village.BlockDepth={600,TeamSize==1 ? 700.f:800.f};
        T.Village.MinStoreys=1;T.Village.MaxStoreys=TeamSize==1 ? 1:TeamSize<=4 ? 2:3;
        T.Village.StoreyBudget=TeamSize==1 ? 1:TeamSize<=4 ? 6:10;
        break;
    }
    default:break;
    }
    return T.Archetype==EERMapArchetype::Ruins || T.Archetype==EERMapArchetype::UrbanTown || T.Archetype==EERMapArchetype::Rocky || T.Archetype==EERMapArchetype::Village || T.Archetype==EERMapArchetype::FireTraining || T.Archetype==EERMapArchetype::LegacyAssembly || (T.Archetype==EERMapArchetype::CentralBuilding && T.CentralBuilding.CircularTerrain ? FMath::Abs(PI*FMath::Square(T.SizingArena.X*.5)/10000-Area)<=Area*.1:ValidTeamArea(FVector(T.SizingArena,0),TeamSize,T.Archetype));
}
