#include "ERProceduralMap.h"
#include "ERLayoutSolids.h"

namespace
{
constexpr double CanalBedZ=-48.,CanalWaterZ=-24.,ShoreRun=48.;
}

// PoolWater tiles are adjacent X slices. Only their exposed edges slope:
// a point on a joint between two wet slices is still in the canal bed.
double ERProcedural::RuinsGroundHeight(const FERProceduralLayout& L,FVector2D P)
{
    double ToWet=ShoreRun,ToDry=ShoreRun;
    for(const FBox& Reach:L.PoolWater)
    {
        const double Across=FMath::Max3(Reach.Min.X-P.X,P.X-Reach.Max.X,0.);
        const double BeyondBank=FMath::Max(Reach.Min.Y-P.Y,P.Y-Reach.Max.Y);
        ToWet=FMath::Min(ToWet,FMath::Max(Across,BeyondBank));
        ToDry=FMath::Min(ToDry,FMath::Max(Across,-BeyondBank));
    }
    if(ToWet>0.)return FMath::Lerp(CanalWaterZ,0.,ToWet/ShoreRun);
    return FMath::Lerp(CanalWaterZ,CanalBedZ,ToDry/ShoreRun);
}

namespace
{
void AddCanalFloor(FERProceduralLayout& L,double HalfX,double HalfY)
{
    TArray<double> Xs{-HalfX,HalfX},Ys{-HalfY,HalfY};
    for(const FBox& Reach:L.PoolWater)
        for(double Offset:{-ShoreRun,0.,ShoreRun})
        {
            for(double X:{Reach.Min.X,Reach.Max.X})Xs.AddUnique(FMath::Clamp(X+Offset,-HalfX,HalfX));
            for(double Y:{Reach.Min.Y,Reach.Max.Y})Ys.AddUnique(FMath::Clamp(Y+Offset,-HalfY,HalfY));
        }
    Xs.Sort();Ys.Sort();
    auto Vertex=[&](double X,double Y){return FVector(X,Y,ERProcedural::RuinsGroundHeight(L,{X,Y}));};
    for(int32 I=1;I<Xs.Num();++I)for(int32 J=1;J<Ys.Num();++J)
    {
        L.FlatGroundQuads.Append({Vertex(Xs[I-1],Ys[J-1]),Vertex(Xs[I-1],Ys[J]),
                                  Vertex(Xs[I],Ys[J]),Vertex(Xs[I],Ys[J-1])});
    }
}
}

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
            Block({BX,Side*(Span*.5-25),(230+CanalBedZ)*.5},{Width,50,230-CanalBedZ},EERBlockMaterial::Stone);
        }
        // The broken gatehouse screens the foot of the stairs. Both shoulders
        // open onto the landing, avoiding a straight run from mid onto the deck.
        Pair({BX,-Approach-260,115},{Width+85,75,230});
        Pair({BX,-Approach-260,245},{Width+115,95,30});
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
    // The bridge throats stay dry above a straight central reach. Beyond them
    // the water turns twice around masonry at each end. Tiled rectangles
    // describe precisely the same surface for water queries, visual mesh and radar.
    const double BankStart=Offset+Width*.5+75,BankEnd=Flank-250;
    const double Elbow=(BankStart+BankEnd)*.5;
    const double TurnHalf=FMath::Clamp((BankEnd-BankStart)*.16,85.,285.);
    const double WetHalf=Span*.5-50;
    const double BridgeShoulder=Width*.5+165;
    constexpr double DrainDepth=150,DrainSoffit=CanalBedZ+145;
    const double MouthWall=FMath::Min(Flank+365,X-DrainDepth-35);
    const double DrainBack=MouthWall+DrainDepth;
    // Tight envelopes put the canal elbow beside the approach to the stairs.
    // Keep the water and its coping beyond that landing's standing clearance.
    const double ClearOfLanding=Elbow-TurnHalf-50-(Offset+BridgeShoulder);
    const double MaxShift=ClearOfLanding<115 ? 410.:650.;
    const double CanalShift=Mirror ? 0.:FMath::Clamp((Flank-BankStart)*.64,250.,MaxShift)*
        ((uint32(Config.Seed)&2u)!=0 ? 1.:-1.);
    auto Water=[&](double X0,double X1,double Y0,double Y1)
    {
        L.PoolWater.Emplace(FVector(FMath::Min(X0,X1),Y0,CanalBedZ),FVector(FMath::Max(X0,X1),Y1,CanalWaterZ));
    };
    Water(-Elbow+TurnHalf,Elbow-TurnHalf,-WetHalf,WetHalf);
    constexpr double WadingCentre=CanalBedZ+100;
    TArray<FVector> Channel{{-Flank,-CanalShift,WadingCentre},{-Elbow,-CanalShift,WadingCentre}};
    if(CanalShift!=0.)Channel.Add({-Elbow,0,WadingCentre});
    Channel.Add({Elbow,0,WadingCentre});
    if(CanalShift!=0.)Channel.Add({Elbow,CanalShift,WadingCentre});
    Channel.Add({Flank,CanalShift,WadingCentre});
    L.CrossingRoutes.Add(Channel);

    auto BankCourse=[&](const FVector& A,const FVector& B)
    {
        const FVector Delta=B-A;
        if(Delta.IsNearlyZero())return;
        const FQuat Rotation=Delta.Rotation().Quaternion();
        const FVector Mid=(A+B)*.5;
        for(bool Cap:{false,true})
        {
            const FVector SizeCm(Delta.Size()+30,Cap ? 110.:95.,Cap ? 30.:100.-CanalBedZ);
            L.FixedPieces.Add({FTransform(Rotation,Mid+FVector(0,0,Cap ? 115.:(100.+CanalBedZ)*.5),SizeCm/100.),EERBlockMaterial::Stone});
            L.FixedPieces.Last().WetMasonry=true;
        }
    };
    for(double Side:{-1.,1.})
    {
        const double Shift=Side*CanalShift;
        Water(Side*(Elbow-TurnHalf),Side*(Elbow+TurnHalf),FMath::Min(0.,Shift)-WetHalf,FMath::Max(0.,Shift)+WetHalf);
        Water(Side*(Elbow+TurnHalf),Side*DrainBack,Shift-WetHalf,Shift+WetHalf);
        // A roof, stone bed, returns and blind back enclose the wet recess.
        // Water ends inside the back stone, even at the corners of the opening.
        const double DrainX=Side*(MouthWall+DrainDepth*.5);
        Block({DrainX,Shift,CanalBedZ-15},{DrainDepth+55,WetHalf*2+70,30},EERBlockMaterial::Stone);
        Block({DrainX,Shift,(510+DrainSoffit)*.5},{DrainDepth+55,WetHalf*2+70,510-DrainSoffit},EERBlockMaterial::Stone);
        Block({Side*DrainBack,Shift,(DrainSoffit+CanalBedZ)*.5},{55,WetHalf*2+70,DrainSoffit-CanalBedZ},EERBlockMaterial::Stone);
        L.FixedPieces.Last().WetMasonry=true;
        for(double Edge:{-1.,1.})
        {
            const double ReturnY=Shift+Edge*(WetHalf+17.5);
            Block({DrainX,ReturnY,(DrainSoffit+CanalBedZ)*.5},{DrainDepth+55,35,DrainSoffit-CanalBedZ},EERBlockMaterial::Stone);
            L.FixedPieces.Last().WetMasonry=true;
        }
        // Projecting lintel and stepped springers frame the dark mouth.
        Block({Side*(MouthWall-24),Shift,DrainSoffit+17},{45,WetHalf*2+95,34},EERBlockMaterial::Stone);
        for(double Edge:{-1.,1.})
            Block({Side*MouthWall,Shift+Edge*(WetHalf-12),DrainSoffit-12},{75,48,24},EERBlockMaterial::Stone);
        for(double Edge:{-1.,1.})
        {
            const double OuterY=Edge*Span*.5;
            const double CornerX=Side*(Elbow-FMath::Sign(Shift)*Edge*(TurnHalf+50));
            const FVector Inside(CornerX,OuterY,0),Outside(CornerX,OuterY+Shift,0);
            const FVector End(Side*BankEnd,OuterY+Shift,0);
            BankCourse({Side*BankStart,OuterY,0},Inside);
            BankCourse(Inside,Outside);
            BankCourse(Outside,End);
            Block(End+FVector(0,0,(250+CanalBedZ)*.5),{130,170,250-CanalBedZ},EERBlockMaterial::Stone);
            Block(End+FVector(0,0,270),{165,205,40},EERBlockMaterial::Stone);
        }
    }
    const uint32 Shape=Random.GetUnsignedInt();
    const double RockX=Twin ? 0.:Elbow*.55,RockY=-Span*.5+40;
    const FVector Rock(RockX,RockY,RuinsGroundHeight(L,{RockX,RockY})+15);
    L.Boulders.Add({Rock,{110,65,65},0,Shape});
    L.Boulders.Add({Mate(Rock),{110,65,65},Mirror ? 0.f:180.f,Shape,Mirror});

    // Each row is a cross-section through the same three routes. First build
    // the accessible strips, then wall their exterior and the enclosed courts.
    // Positions are sampled on one half; rotation supplies the opposite half.
    const double Rear=-Y+1020,Fore=-Approach-350;
    if(Fore-Rear<850)return false;
    const double Bend=FMath::Clamp((Fore-Rear)/FMath::Max(3300.,X*.70),.25,1.);
    const double Drift=Bend*X*Random.FRandRange(.17f,.235f)*(Random.RandRange(0,1)==0 ? -1.:1.);
    const double SpawnHalf=FMath::Clamp(X*.33,1050.,1800.);
    const double MaxSide=X-65;
    const bool ArcadeLeft=Random.RandRange(0,1)==0;
    auto Wall=[&](FVector A,FVector B,double Height,double Base=0.)
    {
        const FVector Delta=B-A;
        if(Delta.Size2D()<1)return;
        FTransform Placement(Delta.Rotation(),(A+B)*.5+FVector(0,0,(Height+Base)*.5),
                             FVector(Delta.Size2D()+28,55,Height-Base)/100.);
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
    const double T[]={0.,.16,.26,.37,.54,.64,.75,.84,1.};
    const double MidBend[]={0.,-.62,.12,1.,.68,-.58,-1.,.04,0.};
    const double Cloister[]={.41,.63,.82,.64,.47,.67,.82,.61,.72};
    const double Aqueduct[]={.41,.54,.76,.82,.61,.47,.67,.82,.72};
    // The same junction meets mid and each outside lane at different depths.
    // Fade the stagger at spawn and canal so those entrances stay connected.
    const double Stagger[]={0.,.30,.62,.88,.82,.52,.14,-.12,0.};
    const double WallStartY=-FMath::Abs(CanalShift)-WetHalf-80;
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
            const double OutsideWidth=FMath::Max(Aisle*(I==3 || I==6 ? 1.6:1.),FMath::Clamp(X*.165,300.,1400.));
            const double Edge=Side*FMath::Min(MaxSide,FMath::Abs(Lane)+OutsideWidth);
            const double LaneY=At+(Arcade ? 1.:-1.)*Stagger[I]*(Fore-Rear)*.10;
            Rows.Add({{Mid,At,0},{Mid+Side*MiddleWidth,At,0},{Lane-Side*Aisle,LaneY,0},{Lane,LaneY,0},{Edge,LaneY,0}});
        }
        const FVector Up(0,0,100);
        // The inner two lots split at a lateral doorway on one side. The
        // other side wraps a single deep court; which side splits is seeded.
        TArray<FVector> Rim{{Side*SpawnHalf,-Y,0},{Side*SpawnHalf,Rear-235,0}};
        for(const auto& R:Rows)Rim.Add(R.Edge);
        // Both mirrored halves meet on the same wall plane across the whole
        // water width. Split its foot exactly where the drain roof takes over.
        Rim.Append({{Side*MouthWall,WallStartY,0},{Side*MouthWall,0,0}});
        TArray<FVector> Outside=Rim;
        Outside.Append({{Side*X,0,0},{Side*X,-Y,0}});
        Exclude(Outside);
        for(int32 I=1;I<Rim.Num();++I)
        {
            if(I==Rim.Num()-1)
            {
                const double MouthY=Side*CanalShift;
                const double Lower=FMath::Clamp(MouthY-WetHalf,WallStartY,0.);
                const double Upper=FMath::Clamp(MouthY+WetHalf,WallStartY,0.);
                Wall(Rim[I-1],{Side*MouthWall,Lower,0},510,CanalBedZ);
                Wall({Side*MouthWall,Upper,0},Rim[I],510,CanalBedZ);
                continue; // The recessed canal mesh covers this band.
            }
            else Wall(Rim[I-1],Rim[I],I%3==1 ? 620:510);
            if(I>=3 && I<=10)continue; // These rows contain the inner islands.
            Floor({0,Rim[I-1].Y,0},Rim[I-1],Rim[I],{0,Rim[I].Y,0});
        }

        for(int32 I=1;I<Rows.Num();++I)
        {
            const auto& A=Rows[I-1];const auto& B=Rows[I];
            Floor(A.Mid,A.Inner,B.Inner,B.Mid);
            Floor(A.Outer,A.Edge,B.Edge,B.Outer);
            if(I==1 || I==8 || (Arcade && I==4))
                Floor(A.Inner,A.Outer,B.Outer,B.Inner);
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
        const double ShoreY=Side*CanalShift-WetHalf;
        LanePath.Append({{Side*Flank,ShoreY-ShoreRun,100},{Side*Flank,ShoreY,CanalWaterZ+100},
                         {Side*Flank,ShoreY+ShoreRun,WadingCentre},{Side*Flank,Side*CanalShift,WadingCentre}});
        L.RoomAccessRoutes.Add(LanePath);L.RoomAccessRoutes.Add(MatePath(LanePath));
        if(Side<0){L.RoomAccessRoutes.Add(MidPath);L.RoomAccessRoutes.Add(MatePath(MidPath));}
        for(int32 I:{0,3,7})
        {
            if(I==3 && !Arcade)continue;
            const FVector Middle=(Rows[I].Mid+Rows[I+1].Mid)*.5+Up;
            const FVector Lane=(Rows[I].Lane+Rows[I+1].Lane)*.5+Up;
            // Follow the centre of each strip through the offset doorway.
            // A direct chord from lane to mid can cut across the inner pier.
            const FVector Outer=(Rows[I].Outer+Rows[I+1].Outer)*.5+Up;
            const FVector Inner=(Rows[I].Inner+Rows[I+1].Inner)*.5+Up;
            TArray<FVector> Link{Rows[I].Lane+Up,Lane,Outer,Inner,Middle,Rows[I+1].Mid+Up};
            L.RoomAccessRoutes.Add(Link);L.RoomAccessRoutes.Add(MatePath(Link));
        }
        for(const auto& Flight:L.StairRoutes)
        {
            const double Shoulder=Flight[0].X+Side*BridgeShoulder;
            TArray<FVector> Join{Rows.Last().Lane+Up,{Shoulder,Fore,100},{Shoulder,Flight[0].Y,100},Flight[0]};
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
        const double PanelY=FMath::Min(GateY+205,Side*CanalShift-WetHalf-250);
        const FVector Center(Side*(Flank+290),PanelY,95),Half(25,170,95);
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
    AddCanalFloor(L,MouthWall,-WallStartY);
    L.DistrictRoutes=L.GroundRoutes;
    L.Routes={L.SpawnExitRoutes[0],L.CrossingRoutes[0],L.SpawnExitRoutes[1]};
    const ERLayoutQueries::FLayoutSolids Solids(L);
    for(const auto& Route:L.RoomAccessRoutes)for(int32 I=1;I<Route.Num();++I)
        if(!Solids.PawnClearWorld(Route[I-1],Route[I]))
        {
            UE_LOG(LogTemp,Verbose,TEXT("ER_RUINS_TURN_REJECT seed=%d from=%s to=%s"),Config.Seed,*Route[I-1].ToString(),*Route[I].ToString());
            return false;
        }
    Out=MoveTemp(L);
    return true;
}
