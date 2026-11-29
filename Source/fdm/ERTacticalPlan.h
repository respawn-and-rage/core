#pragma once
#include "CoreMinimal.h"
#include "ERMapTemplate.h"
#include "ERMapPlayability.h"

// Abstract tactical plan of a map, drawn before any geometry. A seeded graph grammar rewrites
// the alpha half on a coarse grid, the template symmetry gives the omega half, and hard
// graph rules accept or reject each rewrite. A builder then realizes the plan with its kit.
// Integer grid: Col across the arena, Row from the alpha base (negative) to the axis (0).
// See docs/TACTICAL_PLAN.md.
// Plaza: an open court on a junction halfway to the axis, where a site is fought for (grammar 2).
enum class EERPlanRole : uint8 { Base, Exit, Lane, Mid, Choke, Vantage, Connector, Plaza };
enum class EERPlanLevel : uint8 { Low, Ground, Upper };
// Breach: boarded, closed on the intact map. Overlook: sight only, never walked.
enum class EERPlanEdgeKind : uint8 { Street, Covered, Alley, Climb, Breach, Overlook };
enum class EERPlanBand : uint8 { Close, Mid, Long };

struct FERPlanNode
{
    EERPlanRole Role=EERPlanRole::Lane;
    EERPlanLevel Level=EERPlanLevel::Ground;
    int32 Col=0,Row=0;
    int32 Team=INDEX_NONE; // 0 alpha half, 1 omega half, INDEX_NONE on the axis.
    int32 Mate=INDEX_NONE; // Symmetric twin; an axis node may be its own.
};
struct FERPlanEdge
{
    int32 A=INDEX_NONE,B=INDEX_NONE;
    EERPlanEdgeKind Kind=EERPlanEdgeKind::Street;
    EERPlanBand Band=EERPlanBand::Mid;
    int32 Steps=1; // Nominal walk in 5m units.
};
struct FERPlanProfile
{
    FString Name;
    int32 Rows=3;          // Grid rows from the base to the axis.
    int32 Columns=2;       // Columns either side of the centre line.
    // Walk from a base to the axis and from the centre line to a side, in 5m steps.
    int32 HalfDepthSteps=6,HalfWidthSteps=5;
    int32 MaxExits=3,MaxVantages=1,MaxBreaches=2;
    int32 MinRewrites=2,MaxRewrites=6;
    int32 MinDisjointPaths=2;
    float MaxLateralRatio=1.35f;
    bool bRequireLong=false; // A 30m line exists only on arenas deep enough to hold one.
    bool bRequireEmbedding=true; // Every plan must route on the grid (see ERTacticalPlan::Embed).
    int32 Attempts=64;
    // 1: the original grammar. 2: half the column pitch, plazas and straight lanes; its rules are
    // appended, so grammar 1 keeps its stream. scripts/maplab/plan.py mirrors both.
    int32 Grammar=1;
    int32 MaxPlazas=0;
    int32 Steps(int32 Rows,int32 Cols) const;
};
struct FERTacticalPlan
{
    TArray<FERPlanNode> Nodes;
    TArray<FERPlanEdge> Edges;
    EERTemplateSymmetry Symmetry=EERTemplateSymmetry::HalfTurn;
    int32 Seed=0,Attempt=0;
    int32 Elite=INDEX_NONE; // Index in its ERPlanArchive family and size, when the archive gave it.
    uint32 Signature=0;
    TArray<FName> Rules; // Rewrites applied, in order.
    int32 Find(int32 Col,int32 Row,EERPlanLevel Level=EERPlanLevel::Ground) const;
    int32 Base(int32 Team) const;
    bool Walkable(const FERPlanEdge& Edge) const { return Edge.Kind!=EERPlanEdgeKind::Breach && Edge.Kind!=EERPlanEdgeKind::Overlook; }
    // Laid on the ground plan: streets, covered passages, alleys and breaches between ground nodes.
    bool OnGround(const FERPlanEdge& Edge) const;
    // The symmetric twin of an edge: same kind between the mates of its ends.
    int32 MateEdge(int32 Edge) const;
};
// A plan as the map lab's MAP-Elites archive keeps it (scripts/maplab/elites.py, ERPlanArchive):
// the alpha half Generate makes for GameSeed, or the axiom drawn from Axiom when GameSeed is
// negative, then each gene's rule applied with a stream of its own seed under the same rules.
struct FERPlanGenome
{
    int32 GameSeed=INDEX_NONE;
    uint32 Axiom=0;
    TArray<TPair<FName,uint32>> Genes;
};
// Ground edges routed along grid lines: a straight run or one bend, no two sharing a point or a
// unit segment except their own end nodes, mates routed as mates. Cells of raised nodes stay solid.
struct FERPlanEmbedding
{
    TArray<TArray<FIntPoint>> Routes; // Per plan edge, Col/Row points from A to B; empty off the ground.
};
struct FERPlanStats
{
    int32 Nodes=0,Edges=0,Lanes=0,Exits=0,DisjointPaths=0,Cycles=0,Upper=0,Breaches=0,Overlooks=0,Chokes=0,Connectors=0,Plazas=0;
    bool Mid=false;
    float DirectM=0,LateralRatio=-1;
    int32 Bands[3]={0,0,0};
    // Coarse topology class, comparable with a realized graph's.
    uint32 Coarse() const;
};

// How a realized graph follows its plan. Each plan node is matched to the graph node at its
// position and owns every graph node in its area; two plan nodes are joined when a walk links
// them without meeting another plan node.
struct FERPlanConformance
{
    TArray<int32> GraphNodes;        // Per plan node; INDEX_NONE when nothing stands there.
    TArray<int32> Unmatched;         // Plan nodes with no graph node.
    TArray<FIntPoint> Missing,Extra; // Plan node pairs: planned but not walked, walked but not planned.
    TArray<TArray<int32>> ExtraWalks;   // Per Extra pair, the graph edges of one walk that joins it.
    int32 PlannedWays=0,RealizedWays=0; // Independent ways between the two bases.
    // OpenGround: a layout whose plan is lanes over open fields (the Planned Open style), where the
    // fields join what the plan keeps apart by design; every planned way must still be walkable.
    bool Conforms(bool OpenGround=false) const { return Unmatched.IsEmpty() && Missing.IsEmpty() && (OpenGround || Extra.IsEmpty()) && RealizedWays>=PlannedWays; }
};

namespace ERTacticalPlan
{
    // The grammar Planned Town realizes.
    constexpr int32 PlannedGrammar=2;
    FERPlanProfile ProfileFor(EERMapArchetype Archetype,int32 ExpectedTeamSize,int32 Grammar=1);
    // Deterministic from the seed; false when every bounded attempt failed the rules.
    bool Generate(int32 Seed,const FERPlanProfile& Profile,EERTemplateSymmetry Symmetry,FERTacticalPlan& Out);
    // The plan a genome stands for; false when it breaks a hard rule or names an unknown rule.
    bool Decode(const FERPlanGenome& Genome,const FERPlanProfile& Profile,EERTemplateSymmetry Symmetry,FERTacticalPlan& Out);
    // Empty when the plan meets every hard rule, else the first broken rule.
    FString Validate(const FERTacticalPlan& Plan,const FERPlanProfile& Profile);
    bool Embed(const FERTacticalPlan& Plan,FERPlanEmbedding& Out);
    // Walkable edges of the intact map; Breach and Overlook are left out.
    FERTacticalGraph ToGraph(const FERTacticalPlan& Plan,const FERPlanProfile& Profile);
    FERPlanStats Stats(const FERTacticalPlan& Plan,const FERPlanProfile& Profile);
    // Weisfeiler-Lehman hash of role, level and edge kind: equal for isomorphic plans.
    uint32 Signature(const FERTacticalPlan& Plan);
    // The same hash on a realized graph, with chains of plain waypoints contracted.
    uint32 GraphSignature(const FERTacticalGraph& Graph);
    // Topology counts of a realized graph, for comparison with Stats().
    FERPlanStats GraphStats(const FERTacticalGraph& Graph);
    const TCHAR* RoleName(EERPlanRole Role);
    const TCHAR* KindName(EERPlanEdgeKind Kind);
    FString ToJson(const FERTacticalPlan& Plan,const FERPlanProfile& Profile);
    // Blocked edges do not exist. Radius bounds the match between a plan node and a graph node.
    FERPlanConformance Conformance(const FERTacticalPlan& Plan,const TArray<FVector>& Positions,const TArray<FBox>& Areas,const FERTacticalGraph& Graph,float Radius);
}
