#include "ERProceduralMap.h"
#include "ERLayoutSolids.h"

bool ERProcedural::BuildRuins(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    const UERMapTemplate& Recipe=*Config.TemplateAsset;
    const FVector2D Size=Recipe.SizingTeamSize>0 ? Recipe.SizingArena:FVector2D(Recipe.ArenaSize);
    const bool Mirror=Recipe.Symmetry==EERTemplateSymmetry::Mirror;
    if((!Mirror && Recipe.Symmetry!=EERTemplateSymmetry::HalfTurn) || Config.Floors!=1 || Size.ContainsNaN() ||
        Size.X<3800 || Size.Y<4600 || Size.GetMax()>30000)return false;

    FERProceduralLayout L;
    L.LayoutSymmetry=Recipe.Symmetry;
    L.ArenaSize=FVector(Size,1300);
    const double X=Size.X*.5,Y=Size.Y*.5;
    L.Corridors.Add({-Size*.5,Size*.5});
    FRandomStream Random(Config.Seed);
    auto Mate=[Mirror](FVector P){return FVector(Mirror ? P.X:-P.X,-P.Y,P.Z);};
    auto Block=[&](FVector Center,FVector Dimensions,EERBlockMaterial Material)
    {
        L.FixedPieces.Add({FTransform(FQuat::Identity,Center,Dimensions/100.),Material});
    };
    auto Pair=[&](FVector Center,FVector Dimensions,EERBlockMaterial Material=EERBlockMaterial::Stone)
    {
        Block(Center,Dimensions,Material);
        Block(Mate(Center),Dimensions,Material);
    };
    auto MatePath=[&](TArray<FVector> Path)
    {
        for(auto& Point:Path)Point=Mate(Point);
        return Path;
    };
    // Beyond each spawn, the stepped sanctuary makes the home end recognizable
    // above the boundary wall, including from the opposite bridge landing.
    auto Sanctuary=[&](FVector Center,FVector Dimensions)
    {
        Pair(Center,Dimensions);
        L.FixedPieces.Last().VisualOnly=true;
        L.FixedPieces.Last(1).VisualOnly=true;
    };
    const double TempleY=-Y-1350;
    for(int32 Tier=0;Tier<5;++Tier)
        Sanctuary({0,TempleY,130.+Tier*260},{2650.-Tier*360,2200.-Tier*330,260});
    for(double Side:{-1.,1.})
        Sanctuary({Side*270,TempleY,1480},{155,440,360});
    Sanctuary({0,TempleY,1710},{820,590,100});
    // The two exits around the stepped sanctuary lead to opposite cloisters.
    const double SpawnY=-Y+280,ScreenY=SpawnY+440;
    Pair({0,ScreenY,160},{1160,230,320});
    Pair({0,ScreenY,350},{1000,180,60});
    Pair({0,ScreenY,410},{820,130,60});
    for(int32 I=0;I<10;++I)
    {
        const FVector Start((I%5-2)*115,SpawnY-(I/5)*110,100);
        L.AlphaSpawns.Emplace(FRotator(0,90,0),Start);
        L.OmegaSpawns.Emplace(FRotator(0,-90,0),Mate(Start));
    }
    L.Spawn=L.AlphaSpawns[0].GetLocation();
    const double Flank=FMath::GridSnap(X*.72,50.);
    // One broad axial causeway or two smaller parallel crossings around a water court.
    const bool Twin=(uint32(Recipe.SizingTeamSize ? Recipe.CompositionSeed:Config.Seed)&1u)!=0;
    const double Offset=Twin ? FMath::GridSnap(X*.32,50.):0;
    const double Span=Random.RandRange(6,9)*100.,Width=Twin ? 290.:390.;
    constexpr double Rise=20,Run=40,Top=260;
    constexpr int32 Treads=12;
    const double Approach=Span*.5+Treads*Run;
    for(int32 Bridge=0;Bridge<(Twin ? 2:1);++Bridge)
    {
        const double BX=Bridge ? -Offset:Offset;
        Block({BX,0,Top-15},{Width,Span,30},EERBlockMaterial::Wood);
        for(double Side:{-1.,1.})
        {
            Block({BX+Side*(Width*.5-12),0,Top+40},{24,Span*.72,80},EERBlockMaterial::Stone);
            Block({BX,Side*(Span*.5-25),115},{Width,50,230},EERBlockMaterial::Stone);
        }
        TArray<FVector> Flight{{BX,-Approach-70,100}};
        for(int32 I=0;I<Treads;++I)
        {
            const double Height=(I+1)*Rise,At=-Approach+(I+.5)*Run;
            for(double Side:{-1.,1.})Block({BX,At*Side,Height*.5},{Width,Run,Height},EERBlockMaterial::Stone);
            Flight.Emplace(BX,At,Height+100);
        }
        Flight.Emplace(BX,-Span*.5+25,Top+100);
        Flight.Emplace(BX,Span*.5-25,Top+100);
        for(int32 I=Treads;I>=0;--I){const FVector P=Flight[I];Flight.Emplace(P.X,-P.Y,P.Z);}
        L.StairRoutes.Add(Flight);
        L.RooftopRoutes.Add({Flight[Treads+1],Flight[Treads+2]});
    }
    L.FeatureNames.Add(Twin ? TEXT("TwinCauseway"):TEXT("TempleCauseway"));
    L.PoolWater.Emplace(FVector(-Flank-125,-Span*.5+50,24),FVector(Flank+125,Span*.5-50,24));
    L.CrossingRoutes.Add({{-Flank,0,100},{Flank,0,100}});
    const double RockX=Twin ? 0.:Flank*.5;
    const uint32 Shape=Random.GetUnsignedInt();
    const FVector Rock(RockX,-Span*.5+40,15);
    L.Boulders.Add({Rock,{110,65,65},0,Shape});
    L.Boulders.Add({Mate(Rock),{110,65,65},Mirror ? 0.f:180.f,Shape,Mirror});

    // Retaining courses enclose the shallow water, leaving both ends open.
    // Piers and backward-stepping cornices give the canal its own silhouette.
    const double BankStart=Offset+Width*.5+75,BankEnd=Flank-250;
    for(double Side:{-1.,1.})
    {
        const double Length=BankEnd-BankStart;
        const FVector Bank(Side*(BankStart+Length*.5),-Span*.5,50);
        Pair(Bank,{Length,95,100});
        Pair({Bank.X,Bank.Y-12,115},{Length-35,110,30});
        Pair({Side*BankEnd,Bank.Y-20,125},{130,170,250});
        Pair({Side*BankEnd,Bank.Y-20,270},{165,205,40});
    }

    // Each row is a cross-section through the same three routes. First build
    // the accessible strips, then wall their exterior and the enclosed courts.
    // Positions are sampled on one half; rotation supplies the opposite half.
    const double Rear=-Y+1020,Fore=-Approach-350;
    if(Fore-Rear<850)return false;
    const double Bend=FMath::Clamp((Fore-Rear)/2400.,.25,1.);
    const double Drift=Bend*X*Random.FRandRange(.075f,.15f)*(Random.RandRange(0,1)==0 ? -1.:1.);
    const double SpawnHalf=FMath::Clamp(X*.33,1050.,1800.);
    const double MaxSide=X-65;
    const bool ArcadeLeft=Random.RandRange(0,1)==0;
    auto Wall=[&](FVector A,FVector B,double Height)
    {
        const FVector Delta=B-A;
        if(Delta.Size2D()<1)return;
        FTransform Placement(Delta.Rotation(),(A+B)*.5+FVector(0,0,Height*.5),
                             FVector(Delta.Size2D()+28,55,Height)/100.);
        L.FixedPieces.Add({Placement,EERBlockMaterial::Stone});
        Placement.SetRotation((Mate(B)-Mate(A)).Rotation().Quaternion());
        Placement.SetLocation(Mate(Placement.GetLocation()));
        L.FixedPieces.Add({Placement,EERBlockMaterial::Stone});
    };
    auto Floor=[&](FVector A,FVector B,FVector C,FVector D)
    {
        if(FVector::CrossProduct(B-A,D-A).Z>0)Swap(B,D);
        L.FlatGroundQuads.Append({A,B,C,D});
        if(Mirror)Swap(B,D);
        L.FlatGroundQuads.Append({Mate(A),Mate(B),Mate(C),Mate(D)});
    };
    auto Exclude=[&](const TArray<FVector>& Outline)
    {
        L.InaccessibleGroundPolygons.Add(Outline);
        L.InaccessibleGroundPolygons.Add(MatePath(Outline));
    };
    Wall({-SpawnHalf,-Y,0},{SpawnHalf,-Y,0},650);
    const double T[]={0.,.10,.24,.40,.52,.64,.79,.91,1.};
    const double MidBend[]={0.,.25,.90,1.,.10,-.72,-1.,-.48,0.};
    const double Cloister[]={.39,.49,.71,.82,.81,.63,.56,.67,.72};
    const double Aqueduct[]={.39,.58,.62,.53,.51,.72,.85,.83,.72};
    int32 PanelId=0;
    for(double Side:{-1.,1.})
    {
        const bool Arcade=(Side<0)==ArcadeLeft;
        const double* Branch=Arcade ? Cloister:Aqueduct;
        struct FRow {FVector Mid,Inner,Outer,Lane,Edge;};
        TArray<FRow> Rows;
        for(int32 I=0;I<UE_ARRAY_COUNT(T);++I)
        {
            const double At=FMath::Lerp(Rear,Fore,T[I]);
            const double Mid=Drift*MidBend[I];
            const double Lane=Side*(I==8 ? Flank:FMath::Lerp(.64,Branch[I],Bend)*X);
            const double Aisle=FMath::Clamp(X*(I==2 || I==6 ? .15:.095),210.,950.);
            const double MiddleWidth=FMath::Clamp(X*(I==3 || I==5 ? .15:.083),230.,800.);
            const double Edge=Side*FMath::Min(MaxSide,FMath::Abs(Lane)+Aisle*(I==3 || I==6 ? 1.6:1.));
            Rows.Add({{Mid,At,0},{Mid+Side*MiddleWidth,At,0},{Lane-Side*Aisle,At,0},{Lane,At,0},{Edge,At,0}});
        }
        const FVector Up(0,0,100);
        // The inner two lots split at a lateral doorway on one side. The
        // other side wraps a single deep court; which side splits is seeded.
        TArray<FVector> Rim{{Side*SpawnHalf,-Y,0},{Side*SpawnHalf,Rear-235,0}};
        for(const auto& R:Rows)Rim.Add(R.Edge);
        Rim.Append({{Side*FMath::Min(MaxSide,Flank+380),-Approach+40,0},
                    {Side*FMath::Min(MaxSide,Flank+710),-Span*.5,0},
                    {Side*FMath::Min(MaxSide,Flank+440),0,0}});
        TArray<FVector> Outside=Rim;
        Outside.Append({{Side*X,0,0},{Side*X,-Y,0}});
        Exclude(Outside);
        for(int32 I=1;I<Rim.Num();++I)
        {
            Wall(Rim[I-1],Rim[I],I%3==1 ? 620:510);
            if(I>=3 && I<=10)continue; // These rows contain the inner islands.
            Floor({0,Rim[I-1].Y,0},Rim[I-1],Rim[I],{0,Rim[I].Y,0});
        }

        for(int32 I=1;I<Rows.Num();++I)
        {
            const auto& A=Rows[I-1];const auto& B=Rows[I];
            if(I==1 || I==8 || (Arcade && I==4))
                Floor(A.Mid,A.Edge,B.Edge,B.Mid);
            else
            {
                Floor(A.Mid,A.Inner,B.Inner,B.Mid);
                Floor(A.Outer,A.Edge,B.Edge,B.Outer);
            }
        }
        auto Island=[&](int32 First,int32 Last)
        {
            TArray<FVector> Outline;
            for(int32 I=First;I<=Last;++I)Outline.Add(Rows[I].Inner);
            for(int32 I=Last;I>=First;--I)Outline.Add(Rows[I].Outer);
            Exclude(Outline);
            for(int32 I=0;I<Outline.Num();++I)
                Wall(Outline[I],Outline[(I+1)%Outline.Num()],I%3==0 ? 560:430);
        };
        if(Arcade){Island(1,3);Island(4,7);}
        else Island(1,7);

        TArray<FVector> Exit{L.Spawn,{Side*760,SpawnY,100},{Side*760,Rear,100},Rows[0].Lane+Up};
        L.SpawnExitRoutes.Add(Exit);L.SpawnExitRoutes.Add(MatePath(Exit));
        L.RoomAccessRoutes.Add(Exit);L.RoomAccessRoutes.Add(MatePath(Exit));
        TArray<FVector> LanePath,MidPath;
        for(const auto& R:Rows){LanePath.Add(R.Lane+Up);MidPath.Add(R.Mid+Up);}
        LanePath.Add({Side*Flank,0,100});
        L.RoomAccessRoutes.Add(LanePath);L.RoomAccessRoutes.Add(MatePath(LanePath));
        if(Side<0){L.RoomAccessRoutes.Add(MidPath);L.RoomAccessRoutes.Add(MatePath(MidPath));}
        for(int32 I:{0,3,7})
        {
            if(I==3 && !Arcade)continue;
            const FVector Middle=(Rows[I].Mid+Rows[I+1].Mid)*.5+Up;
            const FVector Lane=(Rows[I].Lane+Rows[I+1].Lane)*.5+Up;
            // Keep the cross-link on the actual lane centreline in graph and collision.
            TArray<FVector> Link{Rows[I].Lane+Up,Lane,Middle,Rows[I+1].Mid+Up};
            L.RoomAccessRoutes.Add(Link);L.RoomAccessRoutes.Add(MatePath(Link));
        }
        for(const auto& Flight:L.StairRoutes)
        {
            TArray<FVector> Join{Rows.Last().Lane+Up,{Flight[0].X,Fore,100},Flight[0]};
            L.RoomAccessRoutes.Add(Join);L.RoomAccessRoutes.Add(MatePath(Join));
        }

        // One stone portal marks the open court at the end of the colonnade.
        const double GateY=Fore+115;
        for(double Edge:{-1.,1.})
        {
            Pair({Side*Flank+Edge*190,GateY,175},{110,125,350});
            Pair({Side*Flank+Edge*190,GateY,370},{145,155,40});
        }
        Pair({Side*Flank,GateY,415},{525,150,50});
        const FVector Center(Side*(Flank+290),GateY+205,95),Half(25,170,95);
        for(const FVector& P:{Center,Mate(Center)})
            AddPieceCells(PanelId++,EERBlockMaterial::Brick,FBox(P-Half,P+Half),true,Cells,L.Panels);
        L.GroundRoutes.Add(LanePath);L.GroundRoutes.Add(MatePath(LanePath));
        if(Arcade)
        {
            FERLayoutInterior Court;
            const FVector CourtCenter=(Rows[3].Lane+Rows[4].Lane)*.5;
            Court.Frame=FTransform(CourtCenter);
            Court.Half={190,155};Court.Kind=EERInteriorKind::Court;Court.Walls=0;
            Court.Doors={Rows[3].Lane,Rows[4].Lane};
            AddInteriorPair(L,Court,Mirror);
        }
    }
    L.DistrictRoutes=L.GroundRoutes;
    L.Routes={L.SpawnExitRoutes[0],L.CrossingRoutes[0],L.SpawnExitRoutes[1]};
    const ERLayoutQueries::FLayoutSolids Solids(L);
    for(const auto& Route:L.RoomAccessRoutes)for(int32 I=1;I<Route.Num();++I)
        if(!Solids.PawnClearWorld(Route[I-1],Route[I]))return false;
    Out=MoveTemp(L);
    return true;
}
