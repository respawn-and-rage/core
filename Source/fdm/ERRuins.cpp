#include "ERProceduralMap.h"
#include "ERLayoutSolids.h"

namespace
{
constexpr double CanalBedZ=-170.,CanalWaterZ=-85.,ShoreRun=135.;
}

// PoolWater tiles are adjacent X slices. Only their exposed edges slope:
// a point on a joint between two wet slices is still in the canal bed.
double ERProcedural::RuinsGroundHeight(const FERProceduralLayout& L,FVector2D P)
{
    P=FVector2D(L.WaterFrame.UnrotateVector(FVector(P,0)));
    if(L.FeatureNames.Contains(TEXT("FlankCanal")) && !L.PoolWater.IsEmpty())
    {
        const auto& B=L.PoolWater[0];
        const double Side=FMath::Sign(B.GetCenter().X),Along=P.X*Side;
        const double Inner=FMath::Min(B.Min.X*Side,B.Max.X*Side),Fork=FMath::Max(B.Min.X*Side,B.Max.X*Side);
        if(Along<=Fork)
        {
            const double Bank=FMath::Max(Inner-Along,FMath::Max(B.Min.Y-P.Y,P.Y-B.Max.Y));
            return CanalWaterZ+FMath::Clamp(Bank/ShoreRun,-1.,1.)*(-CanalWaterZ);
        }
        double Bank=ShoreRun;
        for(int32 I=1;I<L.PoolWater.Num();++I)
        {
            const auto& Tile=L.PoolWater[I];
            // Adjacent slices share submerged edges. Evaluate lateral grade in
            // the containing slice, extending the inner end onto dry ground.
            if(P.X>=Tile.Min.X && P.X<=Tile.Max.X)
                Bank=FMath::Min(Bank,FMath::Max(Tile.Min.Y-P.Y,P.Y-Tile.Max.Y));
        }
        return CanalWaterZ+FMath::Clamp(Bank/ShoreRun,-1.,1.)*(-CanalWaterZ);
    }
    if(L.RuinsDryStreet.IsValid)
    {
        double End=0.;
        for(const FBox& Reach:L.PoolWater)End=FMath::Max(End,FMath::Max(FMath::Abs(Reach.Min.X),FMath::Abs(Reach.Max.X)));
        const double Bank=FMath::Max3(L.RuinsDryStreet.Max.X-FMath::Abs(P.X),
            FMath::Abs(P.X)-End,FMath::Abs(P.Y)-L.RuinsDryStreet.Max.Y);
        return CanalWaterZ+FMath::Clamp(Bank/ShoreRun,-1.,1.)*(-CanalWaterZ);
    }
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
void AddCanalFloor(FERProceduralLayout& L,double HalfX,double HalfY,double DrySide,double DryHalfY)
{
    TArray<double> Xs{-HalfX,0.,HalfX};
    for(const FBox& Reach:L.PoolWater)
        for(double Offset:{-ShoreRun,0.,ShoreRun})
            for(double X:{Reach.Min.X,Reach.Max.X})Xs.AddUnique(FMath::Clamp(X+Offset,-HalfX,HalfX));
    Xs.Sort();
    auto Vertex=[&](double X,double Y){return FVector(X,Y,ERProcedural::RuinsGroundHeight(L,{X,Y}));};
    for(int32 I=1;I<Xs.Num();++I)
    {
        const double Left=Xs[I-1],Right=Xs[I];
        const double Limit=DrySide*(Left+Right)>0 ? DryHalfY:HalfY;
        TArray<double> Ys{-Limit,Limit};
        for(const FBox& Reach:L.PoolWater)
        {
            if(Reach.Min.X>Right+ShoreRun || Reach.Max.X<Left-ShoreRun)continue;
            for(double Offset:{-ShoreRun,0.,ShoreRun})
                for(double Y:{Reach.Min.Y,Reach.Max.Y})Ys.AddUnique(FMath::Clamp(Y+Offset,-Limit,Limit));
        }
        Ys.Sort();
        for(int32 J=1;J<Ys.Num();++J)
            L.FlatGroundQuads.Append({Vertex(Left,Ys[J-1]),Vertex(Left,Ys[J]),
                                      Vertex(Right,Ys[J]),Vertex(Right,Ys[J-1])});
    }
}
}

bool ERProcedural::BuildRuins(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    const UERMapTemplate& Recipe=*Config.TemplateAsset;
    const FVector2D Size=Recipe.SizingTeamSize>0 ? Recipe.SizingArena:FVector2D(Recipe.ArenaSize);
    const uint32 LayoutSeed=uint32(Recipe.SizingTeamSize ? Recipe.CompositionSeed:Config.Seed);
    const bool SingleBank=Recipe.SizingTeamSize>=3 && (LayoutSeed&3u)==1u;
    const double WetSide=(LayoutSeed&4u) ? -1.:1.;
    const bool Mirror=SingleBank || Recipe.Symmetry==EERTemplateSymmetry::Mirror;
    if((!Mirror && Recipe.Symmetry!=EERTemplateSymmetry::HalfTurn) || Config.Floors!=1 || Size.ContainsNaN() ||
        Size.X<(Recipe.SizingTeamSize>0 && Recipe.SizingTeamSize<=2 ? 2700.:3800.) || Size.Y<4600 || Size.GetMax()>30000)return false;

    FERProceduralLayout L;
    L.LayoutSymmetry=Mirror ? EERTemplateSymmetry::Mirror:Recipe.Symmetry;
    if(SingleBank)L.FeatureNames.Add(TEXT("FlankCanal"));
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
    const bool Compact=Recipe.SizingTeamSize>0 && Recipe.SizingTeamSize<3;
    // In small arenas a geometry retry can also resample the canal inclination.
    const uint32 AngleSeed=Compact ? uint32(Config.Seed):LayoutSeed;
    const double Angle=FRandomStream(int32(HashCombineFast(AngleSeed,0x31a472bu))).FRandRange(-45.f,45.f);
    const uint32 CourtPlan=Compact ? 0u:(LayoutSeed/2+LayoutSeed/10)%3;
    const bool Twin=!SingleBank && (LayoutSeed&1u)!=0;
    const double BridgeSpacing[]={.22,.32,.42};
    const bool DryCenter=Twin && !Compact && !Mirror;
    // In a duel, bring the twin decks closer together and set the end
    // piers farther out so the channel can turn past them at full depth.
    const bool TightBend=Twin && Recipe.SizingTeamSize==1;
    const double Spacing=DryCenter ? .38+CourtPlan*.035:(Compact ? (TightBend ? .25:.32):BridgeSpacing[CourtPlan]);
    const double Offset=SingleBank ? FMath::GridSnap(Flank-FMath::Min(Flank*.63,940.),50.):
        Twin ? FMath::GridSnap(X*Spacing,50.):0;
    const double Span=Random.RandRange(6,9)*100.,Width=Twin ? 290.:390.;
    constexpr double Top=60,Thickness=20;
    const double Approach=Span*.5+480;
    const double WetHalf=Span*.5-50,DeckEnd=WetHalf+ShoreRun;
    int32 PanelId=0;
    for(int32 Bridge=0;Bridge<(Twin ? 2:1);++Bridge)
    {
        const double BX=SingleBank ? WetSide*Offset:(Bridge ? -Offset:Offset);
        // The planks rest on the shore piers. Cut free of both, the span falls into the canal.
        auto& Deck=AddSolidPanel(PanelId++,EERBlockMaterial::Wood,FTransform(FVector(BX,0,Top-Thickness*.5)),
            {Width,2*DeckEnd,Thickness},Cells,L.Panels);
        Deck.bSpan=true;Deck.EndBearing=FVector2D(ShoreRun);
        for(double Side:{-1.,1.})
        {
            AddSolidPanel(PanelId++,EERBlockMaterial::Brick,FTransform(FVector(BX+Side*(Width*.5-12),0,Top+50)),
                {24,2*DeckEnd,100},Cells,L.Panels);
            const double Soffit=Top-Thickness;
            Block({BX,Side*(WetHalf+ShoreRun*.5),(Soffit+CanalBedZ)*.5},{Width,ShoreRun,Soffit-CanalBedZ},EERBlockMaterial::Stone);
            // Align the top face, including its collision, with both thresholds.
            const FVector Foot(BX,Side*Approach,0),Head(BX,Side*DeckEnd,Top);
            const FQuat Pitch=(Head-Foot).Rotation().Quaternion();
            const FVector Center=(Foot+Head)*.5-Pitch.GetAxisZ()*(Top*.5);
            L.FixedPieces.Add({FTransform(Pitch,Center,FVector((Head-Foot).Size(),Width,Top)/100.),EERBlockMaterial::Stone});
        }
        // Both shoulders of the broken gatehouse open onto the ramp.
        Pair({BX,-Approach-260,115},{Width+85,75,230});
        Pair({BX,-Approach-260,245},{Width+115,95,30});
        L.RooftopRoutes.Add({{BX,-Approach-70,100},{BX,-Approach,100},{BX,-DeckEnd,Top+100},
                             {BX,DeckEnd,Top+100},{BX,Approach,100},{BX,Approach+70,100}});
    }
    L.FeatureNames.Add(Twin ? TEXT("TwinCauseway"):TEXT("TempleCauseway"));
    // The bridge throats stay dry above a straight central reach. Beyond them
    // the water turns twice around masonry at each end. Tiled rectangles
    // describe precisely the same surface for water queries, visual mesh and radar.
    const double BankStart=Offset+Width*.5+75,BankEnd=Flank-(TightBend ? 190.:250.);
    const double Elbow=(BankStart+BankEnd)*.5;
    const double TurnHalf=FMath::Clamp((BankEnd-BankStart)*.16,ShoreRun,285.);
    const double BridgeShoulder=Width*.5+165;
    constexpr double DrainDepth=150,DrainSoffit=CanalBedZ+145;
    const double MouthWall=FMath::Min(Flank+(SingleBank ? 150.:365.),X-DrainDepth-35);
    const double DrainBack=MouthWall+DrainDepth;
    // Tight envelopes put the canal elbow beside the bridge approach.
    // Keep the water and its coping beyond that landing's standing clearance.
    const double ClearOfLanding=Elbow-TurnHalf-50-(Offset+BridgeShoulder);
    const double MaxShift=ClearOfLanding<115 ? 410.:650.;
    const bool Diagonal=!Compact && !Mirror;
    const double CanalShift=(Mirror || Diagonal) ? 0.:FMath::Clamp((Flank-BankStart)*.64,250.,MaxShift)*
        ((uint32(Config.Seed)&2u)!=0 ? 1.:-1.);
    auto Water=[&](double X0,double X1,double Y0,double Y1)
    {
        L.PoolWater.Emplace(FVector(FMath::Min(X0,X1),Y0,CanalBedZ),FVector(FMath::Max(X0,X1),Y1,CanalWaterZ));
    };
    // Finish the submerged grade before it passes beneath the low span.
    const double Inset=ShoreRun+50;
    const double H=Offset-Width*.5-Inset;
    const double Fork=Offset+Width*.5;
    const double ArmRun=Flank-80.-Fork;
    const double Slope=FMath::Tan(FMath::DegreesToRadians(Angle));
    constexpr double OutletHalf=185.;
    const double OutletShift=WetSide*ArmRun*Slope;
    const bool SplitOutlet=FMath::Abs(OutletShift)>OutletHalf+ShoreRun;
    const double MouthHalf=SingleBank ? (SplitOutlet ? OutletHalf:OutletHalf+FMath::Abs(OutletShift)):WetHalf;
    if(SingleBank)
    {
        Water(WetSide*(Offset-Width*.5-Inset),WetSide*Fork,-WetHalf,WetHalf);
        const int32 Slices=FMath::CeilToInt32(ArmRun/35.);
        for(int32 I=0;I<Slices;++I)
        {
            const double A=ArmRun*I/Slices,B=ArmRun*(I+1)/Slices;
            const double Mid=(A+B)*.5,Delta=FMath::Abs(Slope)*Mid;
            const double Half=FMath::Lerp(WetHalf,OutletHalf,Mid/ArmRun);
            const double Low=FMath::Max(0.,Delta-Half);
            if(Low<=0.)Water(WetSide*(Fork+A),WetSide*(Fork+B),-Delta-Half,Delta+Half);
            else for(double Sign:{-1.,1.})
                Water(WetSide*(Fork+A),WetSide*(Fork+B),Sign<0 ? -Delta-Half:Low,Sign<0 ? -Low:Delta+Half);
        }
        if(SplitOutlet)
            for(double Sign:{-1.,1.})
                Water(WetSide*(Fork+ArmRun),WetSide*DrainBack,Sign*OutletShift-MouthHalf,Sign*OutletShift+MouthHalf);
        else Water(WetSide*(Fork+ArmRun),WetSide*DrainBack,-MouthHalf,MouthHalf);
    }
    else if(DryCenter)
    {
        L.RuinsDryStreet=FBox(FVector(-H,-WetHalf,0),FVector(H,WetHalf,0));
        Water(-Elbow+TurnHalf,-H,-WetHalf,WetHalf);
        Water(H,Elbow-TurnHalf,-WetHalf,WetHalf);
    }
    else Water(-Elbow+TurnHalf,Elbow-TurnHalf,-WetHalf,WetHalf);
    constexpr double WadingCentre=CanalBedZ+100;
    TArray<FVector> Channel{{-Flank,-CanalShift,WadingCentre},{-Elbow,-CanalShift,WadingCentre}};
    if(CanalShift!=0.)Channel.Add({-Elbow,0,WadingCentre});
    if(DryCenter)
    {
        for(double XPos:{-H-ShoreRun,-H,-H+ShoreRun,H-ShoreRun,H,H+ShoreRun})
            Channel.Emplace(XPos,0,RuinsGroundHeight(L,{XPos,0})+100);
    }
    Channel.Add({Elbow,0,WadingCentre});
    if(CanalShift!=0.)Channel.Add({Elbow,CanalShift,WadingCentre});
    Channel.Add({Flank,CanalShift,WadingCentre});
    if(SingleBank)
        Channel={{WetSide*Offset,0,WadingCentre},{WetSide*Fork,0,WadingCentre},
                 {WetSide*(Fork+ArmRun),OutletShift,WadingCentre},{WetSide*Flank,OutletShift,WadingCentre}};
    L.CrossingRoutes.Add(Channel);

    if(DryCenter)
    {
        // The terrain mesh fills the former bed at bank height. A roofed
        // east-west passage has an open street on each side linking the courts.
        L.RuinsPassageRoof=FBox(FVector(-H*.36,-155,245),FVector(H*.36,155,275));
        Block(L.RuinsPassageRoof.GetCenter(),L.RuinsPassageRoof.GetSize(),EERBlockMaterial::Stone);
        for(double Side:{-1.,1.})
        {
            Block({0,Side*137.5,122.5},{H*.72,35,245},EERBlockMaterial::Stone);
            Block({Side*H*.84,Side*WetHalf*.58,110},{40,WetHalf*.63,220},EERBlockMaterial::Stone);
        }
        L.CrossingRoutes.Add({{-H*.62,-WetHalf-150,100},{-H*.62,0,100},
            {H*.62,0,100},{H*.62,WetHalf+150,100}});
        for(double Side:{-1.,1.})
            L.CrossingRoutes.Add({{Side*H*.62,-WetHalf-150,100},{Side*H*.62,WetHalf+150,100}});
    }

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
        if(SingleBank && Side!=WetSide)continue;
        const double Shift=Side*CanalShift;
        if(!SingleBank)Water(Side*(Elbow-TurnHalf),Side*(Elbow+TurnHalf),FMath::Min(0.,Shift)-WetHalf,FMath::Max(0.,Shift)+WetHalf);
        if(!SingleBank)Water(Side*(Elbow+TurnHalf),Side*DrainBack,Shift-WetHalf,Shift+WetHalf);
        // A roof, stone bed, returns and blind back enclose the wet recess.
        // Water ends inside the back stone, even at the corners of the opening.
        const int32 MouthCount=SingleBank && SplitOutlet ? 2:1;
        for(int32 Mouth=0;Mouth<MouthCount;++Mouth)
        {
            const double DrainY=MouthCount==2 ? (Mouth==0 ? -OutletShift:OutletShift):Shift;
            const double DrainX=Side*(MouthWall+DrainDepth*.5);
            Block({DrainX,DrainY,CanalBedZ-15},{DrainDepth+55,MouthHalf*2+70,30},EERBlockMaterial::Stone);
            Block({DrainX,DrainY,(510+DrainSoffit)*.5},{DrainDepth+55,MouthHalf*2+70,510-DrainSoffit},EERBlockMaterial::Stone);
            Block({Side*DrainBack,DrainY,(DrainSoffit+CanalBedZ)*.5},{55,MouthHalf*2+70,DrainSoffit-CanalBedZ},EERBlockMaterial::Stone);
            L.FixedPieces.Last().WetMasonry=true;
            for(double Edge:{-1.,1.})
            {
                const double ReturnY=DrainY+Edge*(MouthHalf+17.5);
                Block({DrainX,ReturnY,(DrainSoffit+CanalBedZ)*.5},{DrainDepth+55,35,DrainSoffit-CanalBedZ},EERBlockMaterial::Stone);
                L.FixedPieces.Last().WetMasonry=true;
            }
            // Projecting lintel and stepped springers frame the dark mouth.
            Block({Side*(MouthWall-24),DrainY,DrainSoffit+17},{45,MouthHalf*2+95,34},EERBlockMaterial::Stone);
            for(double Edge:{-1.,1.})
                Block({Side*MouthWall,DrainY+Edge*(MouthHalf-12),DrainSoffit-12},{75,48,24},EERBlockMaterial::Stone);
        }
        if(SingleBank)
        {
            for(double Edge:{-1.,1.})
            {
                const double Start=Fork+85,End=Flank-245;
                auto Bank=[&](double At)
                {
                    const double D=At-Fork,Half=FMath::Lerp(WetHalf,OutletHalf,D/ArmRun);
                    return FVector(Side*At,Edge*(D*FMath::Abs(Slope)+Half+50),0);
                };
                BankCourse(Bank(Start),Bank(End));
            }
            continue;
        }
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
    const double RockX=DryCenter ? H*.40:(Twin ? 0.:Elbow*.55),RockY=-Span*.5+40;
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
    // Keep the spawn axis fixed. Rotate the canal as a rigid assembly and
    // progressively turn the court cross-sections between spawn and shore.
    const double Yaw=Mirror ? 0.:Angle;
    const FQuat CanalFrame=FRotator(0,Yaw,0).Quaternion();
    auto FrameAt=[&](FVector P)
    {
        const double T=FMath::Clamp((FMath::Abs(Rear)-FMath::Abs(P.Y))/(Fore-Rear),0.,1.);
        return FRotator(0,Yaw*T,0).Quaternion();
    };
    auto Place=[&](FVector P)
    {
        return FrameAt(P).RotateVector(P);
    };
    auto TurnPiece=[&](FTransform& Transform)
    {
        const FQuat R=FrameAt(Transform.GetLocation());
        Transform.SetLocation(Place(Transform.GetLocation()));
        Transform.SetRotation(R*Transform.GetRotation());
    };
    for(auto& Piece:L.FixedPieces)TurnPiece(Piece.Transform);
    for(auto& Panel:L.Panels)TurnPiece(Panel.Transform);
    for(auto& Boulder:L.Boulders){Boulder.Center=Place(Boulder.Center);Boulder.Yaw+=Yaw;}
    auto Wall=[&](FVector A,FVector B,double Height,double Base=0.,double Thickness=55.,double Overlap=28.)
    {
        A=Place(A);B=Place(B);
        const FVector Delta=B-A;
        if(Delta.Size2D()<1)return;
        FTransform Placement(Delta.Rotation(),(A+B)*.5+FVector(0,0,(Height+Base)*.5),
                             FVector(Delta.Size2D()+Overlap,Thickness,Height-Base)/100.);
        L.FixedPieces.Add({Placement,EERBlockMaterial::Stone});
        Placement.SetRotation((Mate(B)-Mate(A)).Rotation().Quaternion());
        Placement.SetLocation(Mate(Placement.GetLocation()));
        L.FixedPieces.Add({Placement,EERBlockMaterial::Stone});
    };
    auto Floor=[&](FVector A,FVector B,FVector C,FVector D)
    {
        A=Place(A);B=Place(B);C=Place(C);D=Place(D);
        if(FVector::CrossProduct(B-A,D-A).Z>0)Swap(B,D);
        L.FlatGroundQuads.Append({A,B,C,D});
        if(Mirror)Swap(B,D);
        L.FlatGroundQuads.Append({Mate(A),Mate(B),Mate(C),Mate(D)});
    };
    auto Exclude=[&](const TArray<FVector>& Outline)
    {
        TArray<FVector> Boundary=Outline;
        for(auto& P:Boundary)if(FMath::Abs(P.X)<X-1.)P=Place(P);
        L.InaccessibleGroundPolygons.Add(Boundary);
        L.InaccessibleGroundPolygons.Add(MatePath(Boundary));
    };
    Wall({-SpawnHalf,-Y,0},{SpawnHalf,-Y,0},650);
    const double T[]={0.,.16,.26,.37,.54,.64,.75,.84,1.};
    const double MidBend[]={0.,-.62,.12,1.,.68,-.58,-1.,.04,0.};
    const double Cloister[]={.41,.63,.82,.64,.47,.67,.82,.61,.72};
    const double Aqueduct[]={.41,.54,.76,.82,.61,.47,.67,.82,.72};
    // The same junction meets mid and each outside lane at different depths.
    // Fade the stagger at spawn and canal so those entrances stay connected.
    const double Stagger[]={0.,.30,.62,.88,.82,.52,.14,-.12,0.};
    // Separate the crest from the joint with the court apron. A capsule or
    // floor trace at the change of grade must land inside the canal mesh.
    constexpr double Apron=ShoreRun+32;
    const double WetWallStartY=-(SingleBank ? FMath::Max(WetHalf,FMath::Abs(OutletShift)+OutletHalf):FMath::Abs(CanalShift)+WetHalf)-Apron;
    TArray<int32> PerimeterPolygons;
    for(double Side:{-1.,1.})
    {
        const double WallStartY=SingleBank && Side!=WetSide ? -WetHalf-Apron:WetWallStartY;
        const bool Arcade=(Side<0)==ArcadeLeft;
        const double Fan[]={.41,.48,.55,.69,.84,.84,.74,.59,.72};
        const double Pinch[]={.41,.70,.84,.77,.52,.43,.61,.77,.72};
        const double* Branch=CourtPlan==0 ? (Arcade ? Cloister:Aqueduct)
            : ((CourtPlan==1)==Arcade ? Fan:Pinch);
        // A cross-passage divides the island between successive rows.
        const int32 Passage=CourtPlan==0 ? (Arcade ? 3:-1)
            : CourtPlan==1 ? (Arcade ? 2:5) : -1;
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
        const double BankPathY=Fore-(!Mirror ? 35.:0.);
        Rows.Last().Lane.Y=BankPathY;
        const FVector Up(0,0,100);
        TArray<FVector> Rim{{Side*SpawnHalf,-Y,0},{Side*SpawnHalf,Rear-235,0}};
        for(const auto& R:Rows)Rim.Add(R.Edge);
        // Both mirrored halves meet on the same wall plane across the whole
        // water width. Split its foot exactly where the drain roof takes over.
        Rim.Append({{Side*MouthWall,WallStartY,0},{Side*MouthWall,0,0}});
        TArray<FVector> Outside=Rim;
        Outside.Append({{Side*X,0,0},{Side*X,-Y,0}});
        PerimeterPolygons.Add(L.InaccessibleGroundPolygons.Num());
        PerimeterPolygons.Add(L.InaccessibleGroundPolygons.Num()+1);
        Exclude(Outside);
        for(int32 I=1;I<Rim.Num();++I)
        {
            if(I==Rim.Num()-1)
            {
                if(SingleBank && Side!=WetSide)
                {
                    Wall(Rim[I-1],Rim[I],510);
                    continue;
                }
                const double MouthY=SingleBank && SplitOutlet ? -FMath::Abs(OutletShift):Side*CanalShift;
                const double Lower=FMath::Clamp(MouthY-MouthHalf,WallStartY,0.);
                const double Upper=FMath::Clamp(MouthY+MouthHalf,WallStartY,0.);
                Wall(Rim[I-1],{Side*MouthWall,Lower,0},510,CanalBedZ,55,0);
                Wall({Side*MouthWall,Upper,0},Rim[I],510,CanalBedZ,55,0);
                continue; // The recessed canal mesh covers this band.
            }
            else Wall(Rim[I-1],Rim[I],I%3==1 ? 620:510);
            if(I>=3 && I<=10)continue; // These rows contain the inner islands.
            if(SingleBank && Side!=WetSide && I==Rows.Num()+2)
            {
                // Two paved cross-passages join mid and the alley, around the
                // same kind of walled, unpaved court as in the outer lanes.
                const double Depth=WallStartY-Fore;

                FVector LastInner(Side*Flank*.09,Fore,0),LastOuter(Side*Flank*.47,Fore,0),LastEdge=Rim[I-1];
                TArray<FVector> Inner,Outer;
                for(int32 J=0;J<4;++J)
                {
                    const double Fraction=J==0 ? .14:J==1 ? .48:J==2 ? .82:1.;
                    const FVector Edge=FMath::Lerp(Rim[I-1],Rim[I],Fraction);
                    const double InnerX=Side*Flank*(J==1 ? .16:.09);
                    const double OuterX=Side*Flank*(J==1 ? .62:.47);
                    const FVector A(InnerX,Fore+Depth*Fraction,0),B(OuterX,A.Y,0);
                    Floor({0,LastEdge.Y,0},LastInner,A,{0,A.Y,0});
                    Floor(LastOuter,LastEdge,Edge,B);
                    if(J==0 || J==3)Floor(LastInner,LastOuter,B,A);
                    if(J<3){Inner.Add(A);Outer.Add(B);}
                    LastInner=A;LastOuter=B;LastEdge=Edge;
                }
                for(int32 J=Outer.Num()-1;J>=0;--J)Inner.Add(Outer[J]);
                Exclude(Inner);
                for(int32 J=0;J<Inner.Num();++J)Wall(Inner[J],Inner[(J+1)%Inner.Num()],430);
            }
            else if(!Mirror && I==Rows.Num()+2)
            {
                // Match the three court strips vertex-for-vertex across the
                // apron. A single long edge creates cracks in cooked collision.
                const auto& R=Rows.Last();
                const FVector Front[]={R.Mid,R.Inner,R.Outer,R.Edge};
                auto Back=[&](FVector P){return FVector(P.X/R.Edge.X*Rim[I].X,WallStartY,0);};
                for(int32 J=1;J<UE_ARRAY_COUNT(Front);++J)
                    Floor(Front[J-1],Front[J],Back(Front[J]),Back(Front[J-1]));
            }
            else Floor({0,Rim[I-1].Y,0},Rim[I-1],Rim[I],{0,Rim[I].Y,0});
        }

        for(int32 I=1;I<Rows.Num();++I)
        {
            const auto& A=Rows[I-1];const auto& B=Rows[I];
            Floor(A.Mid,A.Inner,B.Inner,B.Mid);
            Floor(A.Outer,A.Edge,B.Edge,B.Outer);
            if(I==1 || I==8 || I==Passage+1)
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
        if(Passage>=0){Island(1,Passage);Island(Passage+1,7);}
        else Island(1,7);

        TArray<FVector> Exit{L.Spawn,{Side*760,SpawnY,100},{Side*760,Rear,100},Rows[0].Lane+Up};
        L.SpawnExitRoutes.Add(Exit);L.SpawnExitRoutes.Add(MatePath(Exit));
        L.RoomAccessRoutes.Add(Exit);L.RoomAccessRoutes.Add(MatePath(Exit));
        TArray<FVector> LanePath,MidPath;
        for(const auto& R:Rows){LanePath.Add(R.Lane+Up);MidPath.Add(R.Mid+Up);}
        const double MouthCenter=SingleBank && SplitOutlet ? -FMath::Abs(OutletShift):Side*CanalShift;
        const double ShoreY=MouthCenter-MouthHalf;
        if(SingleBank && Side!=WetSide)
        {
            // Continue directly from the court lane. Each bend is bounded by
            // continuous stone walls; reflection joins the far team's court.
            const double Swing=FMath::Min(Flank*.34,390.+CourtPlan*65);
            const double Inner=Side*(Flank-Swing);
            const TArray<FVector> Bends{{Side*Flank,Fore+130,100},
                {Side*Flank,Fore*.78,100},{Inner,Fore*.55,100},
                {Side*(Flank-Swing*.24),Fore*.31,100},{Inner,Fore*.15,100},{Inner,0,100}};
            TArray<FVector> Alley{Rows[6].Lane+Up,Rows[7].Lane+Up,Rows.Last().Lane+Up};
            Alley.Append(Bends);
            auto Far=MatePath(Alley);
            for(int32 I=Far.Num()-2;I>=0;--I)Alley.Add(Far[I]);
            L.CrossingRoutes.Add(Alley);
            constexpr double HalfWidth=205;
            for(double Edge:{-1.,1.})
                for(int32 I=1;I<Bends.Num();++I)
                {
                    const FVector Bias(Edge*HalfWidth,0,-100);
                    Wall(Bends[I-1]+Bias,Bends[I]+Bias,300);
                }
            const int32 CoveredBend=2+int32((LayoutSeed>>3)&1u);
            Wall(Bends[CoveredBend-1]-Up,Bends[CoveredBend]-Up,280,245,2*HalfWidth+40);
            const double RoofHalfY=-Bends.Last(1).Y;
            L.RuinsPassageRoof=FBox(FVector(Inner-HalfWidth-25,-RoofHalfY,245),
                                    FVector(Inner+HalfWidth+25,RoofHalfY,280));
            Block(L.RuinsPassageRoof.GetCenter(),L.RuinsPassageRoof.GetSize(),EERBlockMaterial::Stone);
            LanePath.Append(Bends);
        }
        else LanePath.Append({{Side*Flank,ShoreY-ShoreRun,100},{Side*Flank,ShoreY,CanalWaterZ+100},
                         {Side*Flank,ShoreY+ShoreRun,WadingCentre},{Side*Flank,MouthCenter,WadingCentre}});
        L.RoomAccessRoutes.Add(LanePath);L.RoomAccessRoutes.Add(MatePath(LanePath));
        if(Side<0){L.RoomAccessRoutes.Add(MidPath);L.RoomAccessRoutes.Add(MatePath(MidPath));}
        for(int32 I:{0,Passage,7})
        {
            if(I<0)continue;
            const FVector Middle=(Rows[I].Mid+Rows[I+1].Mid)*.5+Up;
            const FVector Lane=(Rows[I].Lane+Rows[I+1].Lane)*.5+Up;
            // Follow the centre of each strip through the offset doorway.
            // A direct chord from lane to mid can cut across the inner pier.
            const FVector Outer=(Rows[I].Outer+Rows[I+1].Outer)*.5+Up;
            const FVector Inner=(Rows[I].Inner+Rows[I+1].Inner)*.5+Up;
            TArray<FVector> Link{Rows[I].Lane+Up,Lane,Outer,Inner,Middle,Rows[I+1].Mid+Up};
            L.RoomAccessRoutes.Add(Link);L.RoomAccessRoutes.Add(MatePath(Link));
        }
        for(const auto& Crossing:L.RooftopRoutes)
        {
            const double Shoulder=Crossing[0].X+Side*BridgeShoulder;
            TArray<FVector> Join{Rows.Last().Lane+Up,{Shoulder,BankPathY,100},{Shoulder,Crossing[0].Y,100},Crossing[0]};
            L.RoomAccessRoutes.Add(Join);L.RoomAccessRoutes.Add(MatePath(Join));
        }

        // One stone portal marks the open court at the end of the colonnade.
        const int32 FirstPortalPiece=L.FixedPieces.Num();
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
        for(int32 I=FirstPortalPiece;I<L.FixedPieces.Num();++I)TurnPiece(L.FixedPieces[I].Transform);
        for(int32 I=L.Panels.Num()-2;I<L.Panels.Num();++I)TurnPiece(L.Panels[I].Transform);
        L.GroundRoutes.Add(LanePath);L.GroundRoutes.Add(MatePath(LanePath));
        if(Passage>=0)
        {
            FERLayoutInterior Court;
            const FVector CourtCenter=(Rows[Passage].Lane+Rows[Passage+1].Lane)*.5;
            Court.Frame=FTransform(FrameAt(CourtCenter),Place(CourtCenter));
            Court.Half={190,155};Court.Kind=EERInteriorKind::Court;Court.Walls=0;
            Court.Doors={Place(Rows[Passage].Lane),Place(Rows[Passage+1].Lane)};
            AddInteriorPair(L,Court,Mirror);
        }
    }
    if(!Mirror)
    {
        // The turned outer lanes can extend beyond the sizing rectangle.
        // Close both perimeter polygons at the same height as the shared
        // drain, using the actual width for gameplay bounds and the radar.
        double HalfWidth=X;
        for(int32 Index:PerimeterPolygons)
        {
            const auto& Boundary=L.InaccessibleGroundPolygons[Index];
            for(int32 I=0;I<Boundary.Num()-2;++I)
                HalfWidth=FMath::Max(HalfWidth,FMath::Abs(Boundary[I].X)+65.);
        }
        L.ArenaSize.X=2*HalfWidth;
        L.Corridors[0].Min.X=-HalfWidth;L.Corridors[0].Max.X=HalfWidth;
        for(int32 Index:PerimeterPolygons)
        {
            auto& Boundary=L.InaccessibleGroundPolygons[Index];
            const double Edge=FMath::Sign(Boundary.Last().X)*HalfWidth;
            Boundary.Last().X=Edge;
            Boundary.Last(1)={Edge,Boundary.Last(2).Y,0};
        }
    }
    const int32 CanalFloorStart=L.FlatGroundQuads.Num();
    AddCanalFloor(L,MouthWall,-WetWallStartY,SingleBank ? -WetSide:0.,WetHalf+Apron);
    for(int32 I=CanalFloorStart;I<L.FlatGroundQuads.Num();++I)
        L.FlatGroundQuads[I]=CanalFrame.RotateVector(L.FlatGroundQuads[I]);
    L.WaterFrame=CanalFrame;
    for(auto* Routes:{&L.RooftopRoutes,&L.GroundRoutes,&L.CrossingRoutes,&L.RoomAccessRoutes,&L.SpawnExitRoutes})
        for(auto& Route:*Routes)for(auto& P:Route)P=Place(P);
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
