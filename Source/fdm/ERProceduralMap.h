#pragma once
#include "CoreMinimal.h"
#include "ERBlockRoom.h"
#include "ERMapTemplate.h"
#include "ERProceduralMap.generated.h"

struct FERLayoutRect { FVector2D Min, Max; int32 Room = INDEX_NONE; float Z=0; int32 Level=0; };
struct FERLayoutWall { FVector Start; FVector Direction; float Length = 0; EERBlockMaterial Material; };
struct FERLayoutOpening { int32 Wall = INDEX_NONE; float Along = 0, Width = 0, Sill = 0, Height = 0; bool bWindow = false; };
struct FERLayoutFixedPiece { FTransform Transform; EERBlockMaterial Material; class UStaticMesh* Mesh=nullptr; FRotator MeshRotation=FRotator::ZeroRotator; bool Roof=false; bool VisualOnly=false; class UMaterialInterface* Surface=nullptr; bool PawnBarrier=false; bool MeshCollision=false; bool CollisionOnly=false; bool ReflectedGeometry=false; bool TownConstruction=false,TownClosedShell=false; bool WetMasonry=false,AlleyFacade=false;
    // Pieces with one assembly number break as one panel. A log is a round post.
    int32 Assembly=0; bool Log=false; };
struct FERLayoutHouse
{
    FTransform Frame; class UStaticMesh* Mesh=nullptr; bool RoofAccess=false;
    FName StructureName;
    TArray<TArray<FVector>> Entrances;
    TArray<int32> EntranceFaces;
    TArray<double> EntranceOffsets;
    TArray<FVector> RoofMouths;
    float RimHeight=0;
};
struct FERMonasteryPortico
{
    FVector View,Crossing; // Standing capsule centres.
    TArray<FVector> Covered,CourtExit,FlankExit,Ascent,RearExit,RoofSamples;
    template<typename T> void TransformPoints(T Transform)
    {
        View=Transform(View);Crossing=Transform(Crossing);
        for(auto* Path:{&Covered,&CourtExit,&FlankExit,&Ascent,&RearExit,&RoofSamples})for(auto& P:*Path)P=Transform(P);
    }
};
struct FERMirageWindow
{
    FVector Window,Mid; // Capsule centers, including the raised floor.
    TArray<FVector> Approach,Connector,Flank;
    template<typename T> void TransformPoints(T Transform)
    {
        Window=Transform(Window);Mid=Transform(Mid);
        for(auto* Path:{&Approach,&Connector,&Flank})for(auto& P:*Path)P=Transform(P);
    }
};
enum class EERDustDoor : uint8 { Mid, LongEntry, LongExit };
struct FERDustDoor
{
    EERDustDoor Kind=EERDustDoor::Mid;
    FVector Center,Junction=FVector::ZeroVector;
    FVector Hinges[2],Tips[2];
    TArray<FVector> Passage;
    template<typename T> void TransformPoints(T Transform)
    {
        Center=Transform(Center);Junction=Transform(Junction);
        for(auto& P:Hinges)P=Transform(P);
        for(auto& P:Tips)P=Transform(P);
        for(auto& P:Passage)P=Transform(P);
    }
};
struct FERLayoutTownGate { FTransform Frame; float Gap=110,Width=300,Angle=25; TArray<FVector> Passage; };
struct FERLayoutLadder { FTransform Frame; float Height=430,DeckHeight=320; };
// A rock rising out of the ground: a faceted ellipsoid around Center with a flat top at
// Center.Z + Radii.Z*BoulderTop. Shape seeds its facets.
struct FERLayoutBoulder { FVector Center=FVector::ZeroVector,Radii=FVector(100); float Yaw=0; uint32 Shape=0; bool Reflected=false; };
// Faceted rock with a conservative inner box for sight and outer box for pawn clearance.
// Half defines the nominal shape, with Skin adding room for the silhouette.
struct FERLayoutCrag
{
    FVector Center=FVector::ZeroVector,Half=FVector(100);
    float Yaw=0,Skin=30;
    uint32 Shape=0;
    bool Reflected=false,Arch=false,Perimeter=false;
};
// A structure in its own frame, as boxes. Mode 0: destructible cells from the box. 1: one
// horizontal board. 2: fixed instanced box. 3: destructible cells that hold on a fixed base.
struct FERKitPart { FBox Box; EERBlockMaterial Material; uint8 Mode; TArray<FBox> Holes; };
enum class EERAlleyProfile : uint8 { Classic, Dust, Mirage, Monastery };
struct FERAlleyRamp { FBox Bounds; FVector Entry,Exit; };
// Convex interior polygons and graph edges, in map-local centimetres.
struct FERRoomsNode
{
    FVector Center;
    FVector2D Size;
    TArray<FVector2D> Polygon;
    float Height=340;
    bool Base=false,Junction=false,Upper=false;
};
struct FERRoomsLink { int32 A=0,B=0; FVector Start,End; float Width=360,Height=340,Cut=55; };
struct FERRoomsScreen { FTransform Frame; FVector Size; int32 Link=INDEX_NONE,Room=INDEX_NONE; };
// Solid prism behind a visible quad. Front normal points into the room.
struct FERReferenceFace { FVector2f UV[3]; int32 Material=0; };
struct FERRoomsFace { FVector A,B,C,D; class UMaterialInterface* Surface=nullptr; bool Roof=false; bool CorridorFloor=false; };
struct FERLayoutCover
{
    FTransform Frame;
    FVector Size,Hide,Entry,SightFrom,SightTo;
    EERBlockMaterial Material=EERBlockMaterial::Brick;
    float HalfHeight=92.5f;
    int32 FiringStair=INDEX_NONE;
    FVector FiringPosition=FVector::ZeroVector;
};
struct FERLayoutContainer { FTransform Frame; FVector Size; };
struct FERLayoutSecondary { FTransform Frame; FVector Size; int32 Floors=1; EERBlockMaterial Material=EERBlockMaterial::Brick; bool Tower=false; bool LadderAccess=false; };
struct FERTemplateBase
{
    FTransform Frame;
    FVector Size;
    float StairX=0,StairStartY=0,RoofZ=0;
    int32 StepCount=0;
    FVector Point(FVector Local) const { return Frame.TransformPosition(Local); }
};
struct FERVillageStream
{
    TArray<FVector2D> LowerBank,UpperBank;
    double Surface=0,Depth=0;
};
struct FERVillageBlock
{
    FTransform Frame;
    FVector2D Size;
    int32 Storeys=1;
    bool SelfSymmetric=false;
};
// A furnishable space: Frame sits at the floor centre with local X/Y along its walls.
// Mates are consecutive entries; a reflected mate furnishes with local Y negated.
enum class EERInteriorKind : uint8 { Shop, BackRoom, Home, Hall, Court, Street };
struct FERLayoutInterior
{
    FTransform Frame;
    FVector2D Half=FVector2D::ZeroVector;
    float Height=300;
    EERInteriorKind Kind=EERInteriorKind::Shop;
    // Local walls that can back furniture: 1 at -Y, 2 at +X, 4 at +Y, 8 at -X.
    uint8 Walls=15;
    bool Reflected=false,Paired=false;
    TArray<FVector> Doors; // Map-local door centres: nothing stands within reach of them.
    TArray<FVector2D> Outline; // Optional convex floor outline around the frame origin.
};
// Contiguous ranges refer to the existing per-team start arrays.
struct FERLayoutSpawnZone
{
    int32 Team=0,FirstStart=0,StartCount=0;
    FVector Center=FVector::ZeroVector;
    TArray<FVector> ExitRoute;
};
struct FERSugarcaneApproach
{
    FBox Yard, Press;
    FVector Entry, Fork, Gap;
    TArray<FVector> Conveyor, LowReturn;
};

struct FERKillhouseApproach
{
    FVector Entry, Fork, OuterDoor, InnerDoor, WallStand, Mid, Cargo;
};

struct FERProceduralLayout
{
    TArray<FERLayoutSpawnZone> SpawnZones;
    TArray<FERLayoutInterior> Interiors;
    // Secondary spawn pockets: boxes they must stay out of, and how far towards the opponents
    // they may stand and join a route, as shares of the distance between the two banks of starts.
    TArray<FBox> SpawnPocketExcluded;
    TArray<FBox> OpenGroundExcluded; // Authored courts kept clear of generated features.
    double SpawnPocketReach=.35,SpawnPocketJoinReach=.40;
    // Furniture is appended last: everything from these indices on belongs to the interior kit.
    int32 InteriorPieces=0,InteriorPanelStart=INDEX_NONE,InteriorFixedStart=INDEX_NONE;
    // Structures the open-ground pass built, in pairs, between its start indices and the furniture.
    int32 GroundFeatures=0,GroundPanelStart=INDEX_NONE,GroundFixedStart=INDEX_NONE,GroundLadderStart=INDEX_NONE;
    // Clockwise quads forming the primary floor of an irregular outdoor plan.
    TArray<FVector> FlatGroundQuads;
    TArray<FERLayoutRect> Rooms, Corridors;
    TArray<FERLayoutWall> Walls;
    TArray<FERLayoutOpening> Openings;
    TArray<TArray<FVector>> Routes; // Room centre -> branch -> common hall centre.
    // Destructible 5cm-cell panels (wall constructions, openings as holes).
    TArray<FERCellPanelDesc> Panels;
    TArray<FTransform> Steps,StairSupports;
    TArray<TArray<FVector>> StairRoutes;
    TArray<FERLayoutFixedPiece> FixedPieces;
    TArray<FTransform> AlphaSpawns, OmegaSpawns;
    FVector ArenaSize=FVector::ZeroVector;
    class UMaterialInterface* GroundSurface=nullptr;
    TArray<FERTemplateBase> Bases;
    TArray<EERTemplateModule> ModuleKinds;
    TArray<TArray<FVector>> RoomAccessRoutes;
    TArray<TArray<FVector>> SpawnExitRoutes; // Optional screened-base doglegs, alpha then omega.
    TArray<FBox> TownBuildings,TownCourts;
    // Initial inaccessible footprints, including closed lots and perimeter
    // recesses. Their clipped XY union is excluded from primary playable area.
    double DistrictFootprintM2=0; // Union of both levels, including breakable decks.
    TArray<FBox> InaccessibleGround;
    TArray<TArray<FVector>> InaccessibleGroundPolygons,TownFootprints;
    TArray<TArray<FVector>> TownStreetRoutes,TownInteriorRoutes;
    TArray<FName> TownStreetNames;
    TArray<FERLayoutTownGate> TownGates;
    TArray<FERDustDoor> DustDoors;
    TArray<FERMirageWindow> MirageWindows;
    TArray<FERMonasteryPortico> MonasteryPorticos;
    TArray<FVector> UpperRoute,LowerRoute;
    TArray<FERLayoutHouse> Houses;
    TArray<TArray<FVector>> RooftopRoutes,GroundRoutes;
    TArray<TArray<FVector>> RockScrambles; // Rocky's walkable bedrock shelves and their approaches.
    TArray<TArray<FVector>> RoofTransfers;
    TArray<FBox> TerrainPads;
    TArray<FBox> PoolWater;
    FBox RuinsDryStreet{ForceInit},RuinsPassageRoof{ForceInit}; // Canal-local bounds.
    FQuat WaterFrame=FQuat::Identity; // Water volumes are expressed in this frame.

    int32 VillageGeography=0;
    double VillageWaterHalfLength=0;
    TArray<TArray<FVector>> VillageWaterCrossings;
    TArray<FVector> VillageFord;
    TArray<FVector2D> VillageRingInner,VillageRingOuter;
    TArray<FERVillageStream> VillageStreams;
    TArray<FVector> VillageWaterwayTerrainVertices;
    TArray<FIntVector> VillageWaterwayTerrainFaces;
    bool GradedTerrain=false;
    EERTemplateSymmetry LayoutSymmetry=EERTemplateSymmetry::None;
    bool CircularArena=false;
    bool CentralHill=false;
    FVector HillCenter=FVector::ZeroVector;
    float HillHeight=0,HillPlateau=0,HillFalloff=0;
    bool SeededDistrict=false;
    FBox AlleyCloister=FBox(ForceInit); // Centred, invariant under either district symmetry.
    EERAlleyProfile AlleyProfile=EERAlleyProfile::Classic;
    int32 DistrictAccesses=0,DistrictBends=0;
    int32 DistrictWallCount=0;
    float DistrictWallOffset=0,DistrictOpenHalfDepth=0;
    int32 UnderpassAxis=0,CentralLowCovers=0; // 1 base-to-base; 2 west-to-east.
    TArray<FERAlleyRamp> UnderpassRamps;
    TArray<FBox> UnderpassBreaches,LowCovers;
    TArray<FVector> UnderpassRoute,UnderpassApproach;
    TArray<FTransform> DistrictTowers;
    TArray<float> DistrictTowerHeights;
    TArray<TArray<FVector>> DistrictRoutes;
    FVector TownCrossing=FVector::ZeroVector;
    EERCrossingRule CrossingRule=EERCrossingRule::OpenYard;
    int32 BuildingFloors=0;
    int32 CentralShape=0;
    TArray<FBox> CentralFootprints;
    TArray<FVector> CentralCeilingMounts;
    TArray<FTransform> CentralEntrances;
    FVector CentralBuildingSize=FVector::ZeroVector;
    FVector CentralBuildingCenter=FVector::ZeroVector;
    bool TerracedBuilding=false;
    TArray<TArray<FVector>> CrossingRoutes;
    TArray<FVector> ClimbPoints;
    TArray<FERLayoutContainer> Containers;
    TArray<FERLayoutCover> CoverSites;
    TArray<FERLayoutLadder> Ladders;
    TArray<FERLayoutBoulder> Boulders;
    TArray<FERLayoutCrag> Crags;
    class UMaterialInterface* BoulderSurface=nullptr;
    // Graded ground of any shape: heights in centimetres on a square grid, TerrainColumns to a
    // row, starting at TerrainOrigin. Empty on templates that describe their ground another way.
    TArray<int16> TerrainHeights;
    TArray<int16> TerrainRockBase; // Buried height under the exposed Rocky formation.
    int32 TerrainColumns=0;
    FVector2D TerrainOrigin=FVector2D::ZeroVector;
    float TerrainCell=100;
    // Favor natural cover when enriching an arena that has its own buildings.
    bool RockyCoverOnly=false;
    TArray<FERLayoutSecondary> SecondaryStructures;
    TArray<int32> WallAccessFlights;
    TArray<float> CoverAngles;
    TArray<FVector> WallBridges;
    // Fire Training warehouse: narrow connected walkways, protected base courts.
    int32 WarehouseBays=0,WarehouseBands=0,WarehouseNaves=0,LayoutAttempt=0;
    float WarehouseWidth=0,WarehouseLength=0,WarehouseNaveWidth=0,IndoorCeiling=0;
    int32 WarehouseCatwalkVariant=0; // Procedural footprint and flat roof underside.
    float ElevatedRatio=0,OverheadRatio=0,OpenRegionRatio=0,SpawnCoverRatio=0;
    TArray<FBox> ElevatedDecks;      // Walkable surfaces above the ground (both halves).
    TArray<FBox> OverheadClosures;   // Every horizontal closure above the ground.
    TArray<FBox> Plazas;             // Reserved empty squares (both halves).
    TArray<int32> ElevatedAccesses;  // Independent ladders/stairs per elevated deck.
    TArray<FName> FeatureNames;
    // Village ground floor: paired enclosed bay outlines and the only initial
    // standing routes through every central block. Upper huts stay separate.
    TArray<TArray<FVector2D>> VillageClosedGround;
    TArray<TArray<FVector>> VillagePassages;
    TArray<FERVillageBlock> VillageBlocks;
    TArray<FBox> VillageSideWalls;
    TArray<TArray<FVector>> VillageSideBypasses;
    TArray<FBox> VillageFloorHoles;
    TArray<FERLayoutLadder> VillageUpperLadders;
    TArray<int32> VillageAccessFlights;
    int32 VillageBaseVariant=0;
    TArray<FVector2D> VillageTerrainProfile; // Y/elevation knots; constant across X.
    TArray<FBox> WarehouseBaseCourts,WarehouseCatwalks;
    TArray<FERKillhouseApproach> KillhouseApproaches;
    TArray<FERSugarcaneApproach> SugarcaneApproaches;
    FBox SugarcaneBridge=FBox(ForceInit);
    int32 ThemeIndex=INDEX_NONE,ThemeRevision=0;
    FName ThemeName;
    TArray<class UMaterialInterface*> ThemeMaterials;
    class UMaterialInterface* ThemeCeiling=nullptr;
    class UMaterialInterface* ThemeMetalDetails=nullptr;
    TArray<FERRoomsNode> RoomNodes;
    TArray<FERRoomsLink> RoomLinks;
    TArray<FERRoomsScreen> RoomScreens;
    TArray<FERRoomsFace> RoomShell;
    TArray<FERReferenceFace> ReferenceFinish;
    TArray<FVector> RoomLightPoints;
    FVector Spawn = FVector::ZeroVector;
};
namespace ERProcedural
{
    bool SpawnZonesClearInWorld(class UWorld* World,const FTransform& Frame,const FERProceduralLayout& Layout);
    bool BuildSpawnZones(int32 Seed,FERProceduralLayout& Layout,const FERCellSettings& Cells);
    // Ground under a point on any template: the one height every shared pass builds on.
    float GroundHeight(const FERProceduralLayout& Layout,FVector2D Position);
    // The height grid, read through the same triangles as its collision mesh.
    float TerrainFieldHeight(const FERProceduralLayout& Layout,FVector2D Position);
    void BuildTerrainField(class UDynamicMeshComponent* Component,const FERProceduralLayout& Layout,bool RockSurface=false);
    // Lays a path on the ground, Height above it, with a point wherever the slope changes.
    void DrapeRoute(const FERProceduralLayout& Layout,TArray<FVector>& Path,float Height=100);
    // Adds the parts of a structure under Frame; Flip mirrors its local Y for a reflected mate.
    void AddKitParts(FERProceduralLayout& Layout,const TArray<FERKitPart>& Parts,const FTransform& Frame,bool Flip,int32& NextId,const FERCellSettings& Cells);
    // Where a player can go on foot from the first start: walking, stepping and jumping up to
    // JumpRise, dropping any height, climbing ladders. Trapped counts the standing places that
    // can be reached and not left again; Ledges are flat rock tops and raised decks.
    struct FTraversalAudit
    {
        int32 Reached=0,Trapped=0,Ledges=0,LedgesMissed=0,BrokenLadders=0;
        TArray<FVector> TrapSamples,MissedSamples;
        bool Passed() const { return Reached>0 && Trapped==0 && LedgesMissed==0 && BrokenLadders==0; }
    };
    constexpr float JumpRise=50;
    FTraversalAudit AuditTraversal(const FERProceduralLayout& Layout);
    enum class ECentralFamily : uint8 { None, Lake, Bank, Safehouse };
    ECentralFamily CentralFamily(const UERMapTemplate& Template,int32 TeamSize,int32 MatchSeed,int32 CrossingOverride=0);
    float TargetAreaM2(int32 TeamSize,const UERMapTemplate& Template,int32 MatchSeed,int32 CrossingOverride=0);
    bool ConfigureTeamSize(class UERMapTemplate& Template,int32 ExpectedTeamSize,int32 Seed=42,TOptional<int32> MatchSeed={},int32 CrossingOverride=0);
    // Lookouts, compounds and cover groups on the widest uncovered floor of any unsealed layout.
    void EnrichOpenGround(int32 Seed,FERProceduralLayout& Layout,const FERCellSettings& Cells);
    // Recognisable rooms from the shared furniture kit; never moves walls, routes or starts.
    // Small members (steps, rails, posts) from First on become one assembly, or two when the
    // builder laid them in half-turn pairs.
    void JoinPieces(FERProceduralLayout& Layout,int32 First,bool Paired);
    // Turns all fixed brick and timber into destructible panels, held where they touch fixed solids.
    void ReleaseMasonry(FERProceduralLayout& Layout,const FERCellSettings& Cells);
    void FurnishInteriors(int32 Seed,FERProceduralLayout& Layout,const FERCellSettings& Cells);
    // Adds the room and its mate: half-turn about the origin, or reflection across Y=0.
    void AddInteriorPair(FERProceduralLayout& Layout,FERLayoutInterior Interior,bool Mirror=false);
    // Cells of one panel's box, and how many more the shared passes may still add to a layout.
    int64 PanelCellCount(const FERCellPanelDesc& Panel);
    int64 SharedCellRoom(const FERProceduralLayout& Layout);
    // Share of the open-ground budget of 2000m² per team-size unit. Streets and sealed rooms
    // bend every walk, so they shrink until bases sit a comparable walk apart, not a comparable area.
    inline float AreaDensity(EERMapArchetype Archetype)
    {
        if(Archetype==EERMapArchetype::LittleTown)return .55f;
        if(Archetype==EERMapArchetype::City || Archetype==EERMapArchetype::Turnpike)return .65f;
        if(Archetype==EERMapArchetype::Ramelle)return .7f;
        if(Archetype==EERMapArchetype::Wall)return .5f;
        if(Archetype==EERMapArchetype::Twbb)return .65f;
        if(Archetype==EERMapArchetype::MiddleEasternAlleys)return .65f;
        return (Archetype==EERMapArchetype::UrbanTown || Archetype==EERMapArchetype::Ruins) ? .7f:1.f;
    }
    // Never below the 1v1 budget: every template keeps its smallest valid plan.
    inline float TargetAreaM2(int32 ExpectedTeamSize,EERMapArchetype Archetype) { return FMath::Max(2000.f,ExpectedTeamSize*2000.f*AreaDensity(Archetype)); }
    inline bool ValidTeamArea(FVector Size,int32 ExpectedTeamSize,EERMapArchetype Archetype)
    { const double Area=Size.X*Size.Y/10000.,Target=TargetAreaM2(ExpectedTeamSize,Archetype);return FMath::IsFinite(Area) && Area>=Target*.9-.01 && Area<=Target*1.1+.01; }
    bool FoldLayoutToMirror(FERProceduralLayout& Layout,const FERCellSettings& Cells);
    // Exchanges left and right on a finished box-built layout. Each team keeps its end. False
    // when a part cannot be mirrored: the layout is then unchanged.
    bool SwapLayoutSides(FERProceduralLayout& Layout);
    // One of Count plans for this match. Each aligned group of Count seeds holds every plan once
    // in a seeded order, so consecutive rounds change plan. Salt separates independent choices.
    int32 PlanChoice(int32 MatchSeed,int32 Count,uint32 Salt);
    // The seed that picks the plan: retries and area fitting keep it while details are redrawn.
    int32 PlanSeed(const FERProceduralConfig& Config);
    double PlayableAreaM2(const FERProceduralLayout& Layout);
    bool BuildCircularCentralBuilding(const UERMapTemplate& Template,int32 Seed,TArray<FERMapTemplatePiece>& Pieces,FERProceduralLayout& Layout,TArray<FVector>& Patrol,int32 CrossingOverride=0);
    float CentralGroundHeight(const FERProceduralLayout& Layout,FVector2D Position);
    void BuildWaterfrontSurface(class UDynamicMeshComponent* Component,const FERProceduralLayout& Layout);
    void BuildCentralTerrain(class UDynamicMeshComponent* Component,const FERProceduralLayout& Layout);
    bool ApplyMapTheme(const FERProceduralConfig& Config,FERProceduralLayout& Layout);
    bool Build(const FERProceduralConfig& Config, const FERBlockRoomConfig& Blocks, FERProceduralLayout& Out, const FERCellSettings& Cells = FERCellSettings());
    // Axis-aligned destructible box as cell panels: massive slabs, boards in thin
    // slots, 2cm shells (four sides and a top) for volumetric thin-material pieces.
    void AddPieceCells(int32 Id, EERBlockMaterial Material, const FBox& Box, bool bAnchoredBase, const FERCellSettings& Cells, TArray<FERCellPanelDesc>& Out);
    // One solid piece of any material, centred on Frame. Local X follows its longer horizontal
    // side; thin slabs break with vertical lips. The caller says what holds it up.
    FERCellPanelDesc& AddSolidPanel(int32 Id, EERBlockMaterial Material, const FTransform& Frame, FVector Size, const FERCellSettings& Cells, TArray<FERCellPanelDesc>& Out);
    bool BuildTemplateVariants(const class UERMapTemplate& Template,int32 Seed,TArray<struct FERMapTemplatePiece>& Pieces,FERProceduralLayout& Layout,TArray<FVector>& Patrol);
    bool BuildDustTown(const class UERMapTemplate& Template,int32 Seed,TArray<struct FERMapTemplatePiece>& Pieces,FERProceduralLayout& Layout,TArray<FVector>& Patrol);
    bool BuildAlleyDistrict(const class UERMapTemplate& Template,int32 Seed,TArray<struct FERMapTemplatePiece>& Pieces,FERProceduralLayout& Layout,TArray<FVector>& Patrol);
    inline constexpr float AlleyHouseRoofThickness=20.f;
    void AddAlleyHouseModule(const UERMapTemplate& Template,const FTransform& Frame,FVector Size,bool RoofAccess,const TArray<int32>& StreetFaces,FERProceduralLayout& Layout);
    void FinishAlleyHouseModules(const UERMapTemplate& Template,TArray<FERMapTemplatePiece>& Pieces,FERProceduralLayout& Layout);
    bool PlanAlleyUnderpass(const UERMapTemplate& Template,int32 Seed,FVector Base,TArray<FERMapTemplatePiece>& Pieces,FERProceduralLayout& Layout);
    bool BuildAlleyLowCover(const UERMapTemplate& Template,int32 Seed,TArray<FERMapTemplatePiece>& Pieces,FERProceduralLayout& Layout);
    inline constexpr float AlleyUnderpassRoofTop=-5.f;
    float AlleyRampHeight(const FERAlleyRamp& Ramp,FVector2D Position);
    float VillageGroundHeight(const FERProceduralLayout& Layout,FVector2D Position);
    void PlanVillageTerrain(FERProceduralLayout& Layout,int32 Seed,float Envelope,const TArray<float>& WallYs,bool LongCanal);
    void ApplyVillageTerrain(FERProceduralLayout& Layout);
    inline int32 VillageProfile(int32 Seed){return (int32(uint32(Seed)%5)+2)%5;}
    void PlanVillageGeography(FERProceduralLayout& Layout,int32 Seed,int32 ForcedProfile=0);
    double VillageGeographyWaterDepth(const FERProceduralLayout& Layout,FVector2D Position);
    void PlanVillageWatercourses(FERProceduralLayout& Layout,int32 Seed,bool Mirror);
    bool TriangulateVillageWaterways(FERProceduralLayout& Layout,double BedHeight);
    const FERVillageStream* VillageStreamAt(const FERProceduralLayout& Layout,FVector2D Point);
    bool VillageRingContains(const FERProceduralLayout& Layout,FVector2D Point,bool IncludeDryInterior=false);
    void BuildVillageWaterwayTerrain(class UDynamicMeshComponent* Component,const FERProceduralLayout& Layout);
    void BuildWaterSurface(class UDynamicMeshComponent* Component,const FERProceduralLayout& Layout);
    void BuildVillageTerrain(class UDynamicMeshComponent* Component,const FERProceduralLayout& Layout);
    float AlleyGroundHeight(const FERProceduralLayout& Layout,FVector2D Position);
    float AlleyDistrictBaseHeight(const FERProceduralLayout& L,FVector2D P);
    float AlleyBaseHeight(FVector Arena,FVector2D Position,bool Balanced=false);
    double RuinsGroundHeight(const FERProceduralLayout& Layout,FVector2D Point);
    bool OnFlatGround(const FERProceduralLayout& Layout,FVector2D Point);
    void BuildFlatGround(class UDynamicMeshComponent* Component,const FERProceduralLayout& Layout);
    void BuildAlleyTerrain(class UDynamicMeshComponent* Component,const FERProceduralLayout& Layout);
    constexpr float BoulderTop=.78f;
    // Flat-shaded triangles of one boulder in map space, three vertices each, identical on every machine.
    void BoulderTriangles(const FERLayoutBoulder& Boulder,TArray<FVector>& Out);
    constexpr float CragPeak=70;
    inline float CragReach(const FERLayoutCrag& Crag) { return Crag.Skin*1.6f; }
    inline FVector CragSightHalf(const FERLayoutCrag& Crag) { return Crag.Half*FVector(.52,.52,1); }
    inline double CragArchDrop(const FERLayoutCrag& Crag) { return Crag.Arch ? 85.:0.; }
    // Flat-shaded triangles of one crag in map space, wound like a boulder's.
    void CragTriangles(const FERLayoutCrag& Crag,TArray<FVector>& Out);
    void BuildRockDamagePanels(FERProceduralLayout& Layout, float CellSize);
    void BuildBoulders(class UDynamicMeshComponent* Component,const FERProceduralLayout& Layout);
    bool FindAlleyInteriorRoute(class UWorld* World,const FERProceduralLayout& Layout,TArray<FVector>& Route);
    bool FindAlleyRoofRimRoute(class UWorld* World,const FERProceduralLayout& Layout,TArray<FVector>& Route);
    bool IsValidCrossingRoute(TConstArrayView<FVector> Route);
    bool BuildCentralBuilding(const class UERMapTemplate& Template,int32 Seed,TArray<struct FERMapTemplatePiece>& Pieces,FERProceduralLayout& Layout,TArray<FVector>& Patrol,int32 CrossingOverride=0);
    bool BuildVillage(const FERProceduralConfig& Config,const FERBlockRoomConfig& Blocks,FERProceduralLayout& Out,const FERCellSettings& Cells);
    bool BuildUrbanTown(const FERProceduralConfig& Config,const FERBlockRoomConfig& Blocks,FERProceduralLayout& Out,const FERCellSettings& Cells);
    constexpr double RockyTunnelMouth=570;
    bool BuildUrbanDistrict(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells);
    bool BuildTwbb(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells);
    bool BuildWall(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells);
    bool BuildRuins(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells);
    bool BuildRocky(const FERProceduralConfig& Config,const FERBlockRoomConfig& Blocks,FERProceduralLayout& Out,const FERCellSettings& Cells);
    // Attempts 0..FireTrainingAttempts-1 sample the seed; the last is the verified reference layout.
    constexpr int32 FireTrainingAttempts=8;
    bool BuildFireTraining(const class UERMapTemplate& Template,int32 Seed,int32 Attempt,TArray<struct FERMapTemplatePiece>& Pieces,FERProceduralLayout& Layout,TArray<FVector>& Patrol);

}

// Reuses the lab's 5cm cells, hitscan, explosion, support and replication.
UCLASS(Blueprintable)
class FDM_API AERProceduralMap : public AERBlockRoom
{
    GENERATED_BODY()
public:
    AERProceduralMap();
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Procedural") FERProceduralConfig LayoutConfig;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Procedural") TObjectPtr<class UMaterialInterface> WoodFloorSurface;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Procedural") TObjectPtr<class UMaterialInterface> CeilingSurface;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Procedural") TObjectPtr<class UMaterialInterface> ExteriorFloorSurface;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Procedural") bool bCeilings = true;
    // Authority only, off by default. Clients follow LayoutConfig.MapCandidate.
    bool bSelectMapCandidates=false;
    void ResolveMapCandidate();
    uint32 GetTemplateGeometryDigest() const;
    const FERProceduralLayout& GetLayout() const { return Layout; }
    // Also advances offline, where the replication epoch stays zero.
    uint32 GetLayoutRevision() const { return LayoutRevision; }
    bool IsClimbableRock(const UPrimitiveComponent* Surface,const FVector& WorldPoint) const;
    float WaterDepthAt(const FVector& WorldFeet) const;
    bool PlayWaterImpactAt(const FVector& WorldPosition) const;
    bool WaterSurfaceAt(const FVector& WorldPosition,FVector& OutSurface) const;
    UPROPERTY() TObjectPtr<class USoundWave> WaterExplosionSound;
    UPROPERTY() TObjectPtr<class USoundWave> WaterImpactSound;
    UPROPERTY() TObjectPtr<class USoundAttenuation> WaterImpactAttenuation;
    UPROPERTY() TObjectPtr<class UNiagaraSystem> WaterSplashSystem;
    UPROPERTY() TObjectPtr<class UNiagaraSystem> WaterExplosionSystem;
    virtual FVector GetSpawnLocation() const override { return GetActorTransform().TransformPosition(Layout.Spawn); }
protected:
    virtual bool GenerateLogicalWorld() override;
    virtual void ConfigureFloors() override;
    void ConfigureInteriorLighting();
    virtual bool ValidateGeneratedCollision() const override;
    virtual void OnGenerationFinished() override;
    virtual FString GetLayoutStatistics() const override;
    virtual SIZE_T GetLayoutBytes() const override;
private:
    FERProceduralLayout Layout;
    uint32 LayoutRevision = 0;
    // Opt-in diagnostics: the layout stage needs Panels, which the map then drops.
    TSharedPtr<struct FERPlayabilityReport> PlayabilityDraft;
    TOptional<FIntPoint> SelectedFor; // Seed and team size: the early start preparation shares one selection.
    UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> TileFloors;
    UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> WoodFloors;
    UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> Ceilings;
    UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> Stairs;
    UPROPERTY() TArray<TObjectPtr<class UInstancedStaticMeshComponent>> FixedMeshes;
    UPROPERTY() TObjectPtr<class UMaterialInterface> PoolWaterSurface;
    UPROPERTY(Transient) TArray<TObjectPtr<class UMeshComponent>> PoolSurfaces;
    UPROPERTY(Transient) TArray<TObjectPtr<class AERLadder>> LadderActors;
    UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> FixedCollision;
    UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> FenceCollision;
    UPROPERTY() TArray<TObjectPtr<class UDynamicMeshComponent>> FenceMetal;
    UPROPERTY() TObjectPtr<class UDynamicMeshComponent> AlleyTerrain;
    UPROPERTY() TObjectPtr<class UDynamicMeshComponent> RockField;
    UPROPERTY() TObjectPtr<class UDynamicMeshComponent> RidgeBedrock;
    // Cosmetic warehouse lighting under the roof lamps; never on a dedicated server.
    UPROPERTY(Transient) TArray<TObjectPtr<class ULightComponent>> WarehouseLights;
    void ConfigureTemplateFloors();
};
