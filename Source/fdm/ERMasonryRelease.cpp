// Brick and timber always break. Builders lay them as plain boxes; this pass turns every box
// that is still fixed into damage cells and works out what carries it.
#include "ERProceduralMap.h"

namespace
{
struct FBlock
{
    FTransform Frame; // centre, unit scale
    FVector Half=FVector::ZeroVector;
    FBox Bounds=FBox(ForceInit);
    explicit FBlock(const FERLayoutFixedPiece& Piece)
        : Frame(Piece.Transform.GetRotation(),Piece.Transform.GetLocation()),Half(Piece.Transform.GetScale3D().GetAbs()*50),
          Bounds(FBox(-Half,Half).TransformBy(Frame)) {}
    bool Contains(FVector P,double Slack=0) const
    {
        const FVector Local=Frame.InverseTransformPositionNoScale(P).GetAbs();
        return Local.X<=Half.X+Slack && Local.Y<=Half.Y+Slack && Local.Z<=Half.Z+Slack;
    }
};
bool Holds(const TArray<const FBlock*>& Near,FVector P,double Slack=0)
{
    return Near.ContainsByPredicate([&](const FBlock* Block){return Block->Contains(P,Slack);});
}
TArray<const FBlock*> Around(const TArray<FBlock>& Blocks,const FBox& Bounds)
{
    TArray<const FBlock*> Near;
    for(const auto& Block:Blocks)if(Block.Bounds.Intersect(Bounds))Near.Add(&Block);
    return Near;
}
bool Breaks(const FERLayoutFixedPiece& Piece)
{
    return (Piece.Material==EERBlockMaterial::Brick || Piece.Material==EERBlockMaterial::Wood) && !Piece.VisualOnly &&
        !Piece.CollisionOnly && !Piece.PawnBarrier && !Piece.TownConstruction && (!Piece.Mesh || Piece.Log);
}
void AddFace(FERCellPanelDesc& Panel,const TArray<FVector>& Corners,FVector Normal)
{
    const FVector Size=Normal.GetAbs();
    const int32 Axis=Size.X>Size.Y && Size.X>Size.Z ? 0:Size.Y>Size.Z ? 1:2,U=(Axis+1)%3,V=(Axis+2)%3;
    const double Mirror=Normal[Axis]<0 ? -1.:1.;
    const bool Flip=FVector::DotProduct(FVector::CrossProduct(Corners[1]-Corners[0],Corners[2]-Corners[0]),Normal)>0;
    const auto Corner=[&](int32 I)
    {
        const FVector& P=Corners[Flip ? Corners.Num()-1-I:I];
        Panel.Skin.Add({P,Normal,{Mirror*P[U]/100,P[V]/100}});
    };
    for(int32 I=1;I+1<Corners.Num();++I){Corner(0);Corner(I);Corner(I+1);}
}
void AddBox(FERCellPanelDesc& Panel,const FTransform& Frame,FVector Half)
{
    for(int32 Axis=0;Axis<3;++Axis)for(const double Sign:{-1.,1.})
    {
        TArray<FVector> Corners;
        for(const FVector2D& Side:{FVector2D(-1,-1),FVector2D(1,-1),FVector2D(1,1),FVector2D(-1,1)})
        {
            FVector P;P[Axis]=Sign*Half[Axis];P[(Axis+1)%3]=Side.X*Half[(Axis+1)%3];P[(Axis+2)%3]=Side.Y*Half[(Axis+2)%3];
            Corners.Add(Frame.TransformPositionNoScale(P));
        }
        FVector Normal=FVector::ZeroVector;Normal[Axis]=Sign;
        AddFace(Panel,Corners,Frame.TransformVectorNoScale(Normal));
    }
    Panel.SkinVolumes.Add(FBox(-Half,Half).TransformBy(Frame));
}
// A round post with a pointed top.
void AddLog(FERCellPanelDesc& Panel,const FTransform& Frame,FVector Half)
{
    constexpr int32 Sides=10;
    const double Heights[]={-Half.Z,Half.Z-22,Half.Z},Radii[]={1,1,.35};
    const auto Ring=[&](int32 Level,int32 Side)
    {
        const double Angle=2*UE_DOUBLE_PI*Side/Sides;
        return Frame.TransformPositionNoScale({FMath::Cos(Angle)*Half.X*Radii[Level],FMath::Sin(Angle)*Half.Y*Radii[Level],Heights[Level]});
    };
    for(int32 Level=0;Level<2;++Level)for(int32 Side=0;Side<Sides;++Side)
    {
        const TArray<FVector> Corners{Ring(Level,Side),Ring(Level,Side+1),Ring(Level+1,Side+1),Ring(Level+1,Side)};
        const FVector Out=(Corners[0]+Corners[1])*.5-Frame.TransformPositionNoScale({0,0,Heights[Level]});
        FVector Normal=FVector::CrossProduct(Corners[1]-Corners[0],Corners[2]-Corners[0]).GetSafeNormal();
        if(FVector::DotProduct(Normal,Out)<0)Normal=-Normal;
        AddFace(Panel,Corners,Normal);
    }
    for(const int32 Level:{0,2})
    {
        TArray<FVector> Corners;for(int32 Side=0;Side<Sides;++Side)Corners.Add(Ring(Level,Side));
        AddFace(Panel,Corners,Frame.TransformVectorNoScale({0,0,Level ? 1.:-1.}));
    }
    // Slices keep the cells of a leaning post close to its shape.
    constexpr int32 Slices=6;
    for(int32 I=0;I<Slices;++I)
    {
        const double A=-Half.Z+2*Half.Z*I/Slices,B=A+2*Half.Z/Slices;
        Panel.SkinVolumes.Add(FBox(FVector(-Half.X,-Half.Y,A),FVector(Half.X,Half.Y,B)).TransformBy(Frame));
    }
}
FERCellPanelDesc Join(const TArray<const FERLayoutFixedPiece*>& Pieces,const FERCellSettings& Cells)
{
    FTransform Frame(Pieces[0]->Log ? FQuat::Identity:Pieces[0]->Transform.GetRotation(),FVector::ZeroVector);
    const auto Extent=[&]
    {
        FBox Bounds(ForceInit);
        for(const auto* Piece:Pieces)
        {
            const FBlock Block(*Piece);
            Bounds+=FBox(-Block.Half,Block.Half).TransformBy(Block.Frame*Frame.Inverse());
        }
        return Bounds;
    };
    FBox Bounds=Extent();
    if(Bounds.GetSize().Y>Bounds.GetSize().X){Frame=FTransform(FRotator(0,90,0))*Frame;Bounds=Extent();}
    FERCellPanelDesc Panel;Panel.Material=Pieces[0]->Material;Panel.Size=Bounds.GetSize();
    Panel.Transform=FTransform(Frame.GetRotation(),Frame.TransformPositionNoScale(Bounds.Min));
    Panel.Cell=FVector(FERCellWorld::FitCell(Panel.Size.X,Cells.CellSize),FERCellWorld::FitCell(Panel.Size.Y,Cells.CellSize),
                       FERCellWorld::FitCell(Panel.Size.Z,Cells.CellSize));
    for(const auto* Piece:Pieces)
    {
        const FBlock Block(*Piece);
        const FTransform Local=Block.Frame*Panel.Transform.Inverse();
        if(Piece->Log)AddLog(Panel,Local,Block.Half);
        else AddBox(Panel,Local,Block.Half);
    }
    uint32 Shape=1;
    for(const auto& Corner:Panel.Skin)
        for(int32 Axis=0;Axis<3;++Axis)Shape=HashCombineFast(Shape,::GetTypeHash(FMath::RoundToInt64(Corner.Position[Axis]*100)));
    Panel.SkinCRC=Shape ? Shape:1;Panel.SkinName=TEXT("ReleasedMembers");
    return Panel;
}
// The support graph holds panels only, so contact with a fixed solid becomes an anchor.
void Anchor(FERCellPanelDesc& Panel,const TArray<FBlock>& Fixed,const FERProceduralLayout& L)
{
    constexpr double Reach=1; // how far beyond a face another solid still counts as touching
    const FVector Size=Panel.Size;
    const auto Near=Around(Fixed,FBox(FVector::ZeroVector,Size).TransformBy(Panel.Transform).ExpandBy(Reach+1));
    const auto Solid=[&](FVector Local)
    {
        const FVector P=Panel.Transform.TransformPositionNoScale(Local);
        return P.Z<=ERProcedural::GroundHeight(L,FVector2D(P))+.01 || Holds(Near,P);
    };
    TArray<FBox> Parts=Panel.SkinVolumes;
    if(Parts.IsEmpty())Parts.Emplace(FVector::ZeroVector,Size);
    int32 Laid=0,Samples=0;double First=DBL_MAX,Last=-DBL_MAX;
    bool Ends[2]={false,false},Sides[2]={false,false},Touches=false;
    FVector2D Bearing=FVector2D::ZeroVector;
    for(const FBox& Part:Parts)
    {
        const FVector Span=Part.GetSize();
        const FIntVector Count(FMath::Clamp(FMath::CeilToInt32(Span.X/20),2,60),FMath::Clamp(FMath::CeilToInt32(Span.Y/40),2,12),FMath::Clamp(FMath::CeilToInt32(Span.Z/40),2,12));
        const auto At=[&](int32 Axis,int32 I){return Part.Min[Axis]+Span[Axis]*(I+.5)/Count[Axis];};
        for(int32 X=0;X<Count.X;++X)for(int32 Y=0;Y<Count.Y;++Y)
        {
            if(Part.Min.Z<=.5)
            {
                ++Samples;
                if(Solid({At(0,X),At(1,Y),-Reach})){++Laid;First=FMath::Min(First,At(0,X));Last=FMath::Max(Last,At(0,X));}
            }
            for(int32 Z=-1;Z<=Count.Z && !Touches;++Z)
                Touches=Solid({At(0,X),At(1,Y),Z<0 ? Part.Min.Z-Reach:Z<Count.Z ? At(2,Z):Part.Max.Z+Reach});
        }
        for(int32 End=0;End<2;++End)
        {
            // Members can wrap a wall, so every part looks for its own contacts.
            bool Head=false,Flank=false;
            for(int32 Z=0;Z<Count.Z;++Z)
            {
                for(int32 Y=0;Y<Count.Y && !Head;++Y)Head=Solid({End ? Part.Max.X+Reach:Part.Min.X-Reach,At(1,Y),At(2,Z)});
                for(int32 X=0;X<Count.X && !Flank;++X)Flank=Solid({At(0,X),End ? Part.Max.Y+Reach:Part.Min.Y-Reach,At(2,Z)});
            }
            Ends[End]|=Head && (End ? Part.Max.X>=Size.X-.5:Part.Min.X<=.5);
            Sides[End]|=Flank && (End ? Part.Max.Y>=Size.Y-.5:Part.Min.Y<=.5);
            Touches|=Head || Flank;
        }
    }
    const auto EndLength=[&](double Length){return FMath::Min(Length*.5,12.);};
    if(Samples && Laid*2>=Samples){Panel.bAnchorBottom=true;return;}
    // Whatever lies below, the street does not carry the middle of a span.
    Panel.bSpan=true;
    TArray<int32> Linked{0};
    for(int32 I=0;I<Linked.Num();++I)for(int32 J=1;J<Parts.Num();++J)
        if(Parts[Linked[I]].ExpandBy(.5).Intersect(Parts[J]))Linked.AddUnique(J);
    // Separate members of one assembly each need their own hold.
    if(Linked.Num()<Parts.Num()){Panel.bAnchored=Touches;return;}
    if(Ends[0])Bearing.X=EndLength(Size.X);
    if(Ends[1])Bearing.Y=EndLength(Size.X);
    if(Laid)
    {
        // Bearings close to an end are measured. A support in mid span holds the bottom row.
        const double Edge=FMath::Min(60.,Size.X*.25);
        const bool Low=First<=Edge,High=Last>=Size.X-Edge;
        if(!Low && !High){Panel.bAnchorBottom=true;return;}
        if(Low)Bearing.X=FMath::Max(Bearing.X,EndLength(Size.X));
        if(High)Bearing.Y=FMath::Max(Bearing.Y,EndLength(Size.X));
    }
    if(!Bearing.IsZero()){Panel.EndBearing=Bearing;return;}
    if((Sides[0] || Sides[1]) && Panel.Skin.IsEmpty() && Size.Z<Size.Y)
    {
        // A slab held along its long sides: its grid runs from bearing to bearing.
        Panel.Transform=FTransform(FRotator(0,90,0),FVector(Size.X,0,0))*Panel.Transform;
        Swap(Panel.Size.X,Panel.Size.Y);Swap(Panel.Cell.X,Panel.Cell.Y);
        Panel.EndBearing={Sides[0] ? EndLength(Size.Y):0.,Sides[1] ? EndLength(Size.Y):0.};
        return;
    }
    Panel.bAnchored=Touches;
}
}

void ERProcedural::JoinPieces(FERProceduralLayout& L,int32 First,bool Paired)
{
    for(int32 I=First;I<L.FixedPieces.Num();++I)L.FixedPieces[I].Assembly=First+1+(Paired ? (I-First)%2:0);
}

void ERProcedural::ReleaseMasonry(FERProceduralLayout& L,const FERCellSettings& Cells)
{
    TArray<TArray<const FERLayoutFixedPiece*>> Groups;
    TMap<TPair<int32,uint8>,int32> Assemblies;
    TArray<FBlock> Fixed,Released;
    int32 BeforeGround=0,BeforeInteriors=0;
    for(int32 Index=0;Index<L.FixedPieces.Num();++Index)
    {
        const auto& Piece=L.FixedPieces[Index];
        if(!Breaks(Piece))
        {
            if(!Piece.VisualOnly && !Piece.CollisionOnly && !Piece.PawnBarrier)Fixed.Emplace(Piece);
            continue;
        }
        BeforeGround+=Index<L.GroundFixedStart;BeforeInteriors+=Index<L.InteriorFixedStart;
        Released.Emplace(Piece);
        if(!Piece.Assembly){Groups.AddDefaulted_GetRef().Add(&Piece);continue;}
        int32& Group=Assemblies.FindOrAdd({Piece.Assembly,uint8(Piece.Material)},INDEX_NONE);
        if(Group==INDEX_NONE)Group=Groups.AddDefaulted();
        Groups[Group].Add(&Piece);
    }
    if(Groups.IsEmpty())return;
    int32 NextId=0;for(const auto& Panel:L.Panels)NextId=FMath::Max(NextId,Panel.Id+1);
    // Panels laid on a box that breaks lose their fixed base and rest on the new cells.
    for(auto& Panel:L.Panels)
    {
        if(!Panel.bAnchorBottom || Panel.bSpan || Panel.bIndestructible || Panel.Transform.GetRotation().GetAxisZ().Z<.99)continue;
        const FBox Bounds=FBox(FVector::ZeroVector,Panel.Size).TransformBy(Panel.Transform).ExpandBy(1);
        const auto Below=Around(Released,Bounds);
        if(Below.IsEmpty())continue;
        const auto Near=Around(Fixed,Bounds);
        bool Rests=false,Held=false;
        const int32 Count=FMath::Clamp(FMath::CeilToInt32(Panel.Size.X/20),2,60);
        for(int32 X=0;X<Count && !Held;++X)for(int32 Y=0;Y<3;++Y)
        {
            const FVector P=Panel.Transform.TransformPositionNoScale({Panel.Size.X*(X+.5)/Count,Panel.Size.Y*(Y+.5)/3,-.02});
            Held|=P.Z<=GroundHeight(L,FVector2D(P))+.05 || Holds(Near,P,.5);
            Rests|=Holds(Below,P);
        }
        if(Rests && !Held)Panel.bAnchorBottom=false;
    }
    for(const auto& Group:Groups)
    {
        const auto& Piece=*Group[0];
        FERCellPanelDesc Panel;
        if(Group.Num()>1 || Piece.Log)Panel=Join(Group,Cells);
        else
        {
            TArray<FERCellPanelDesc> One;
            Panel=AddSolidPanel(0,Piece.Material,Piece.Transform,Piece.Transform.GetScale3D().GetAbs()*100,Cells,One);
            // A plank is one course, never two half-sheets.
            Panel.bVerticalFractureEdges&=Panel.Size.Z>8;
        }
        Panel.Id=NextId++;
        Panel.Surface=Piece.Roof && L.ThemeMaterials.IsValidIndex(int32(Piece.Material)) ? L.ThemeMaterials[int32(Piece.Material)]:Piece.Surface;
        Panel.InteriorSurface=Panel.Surface;
        Anchor(Panel,Fixed,L);
        if(Piece.Log)
        {
            // Every post of a run stands in the ground, also on a slope.
            Panel.bAnchorBottom=true;Panel.bSpan=Panel.bAnchored=false;Panel.EndBearing=FVector2D::ZeroVector;
            for(const auto* Post:Group)
            {
                const FBlock Block(*Post);
                Panel.AnchorHeight=FMath::Max(Panel.AnchorHeight,float(Block.Bounds.Min.Z-Panel.Transform.GetLocation().Z+30));
            }
        }
        L.Panels.Add(MoveTemp(Panel));
    }
    L.GroundFixedStart-=BeforeGround;L.InteriorFixedStart-=BeforeInteriors;
    L.FixedPieces.RemoveAll(Breaks);
}
