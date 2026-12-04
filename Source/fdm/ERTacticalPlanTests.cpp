#include "ERTacticalPlan.h"
#include "ERCellSupport.h"
#include "ERPlanArchive.h"
#include "ERLadder.h"
#include "ERCharacter.h"
#include "ERMovement.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "ERMapPlayability.h"
#include "ERProceduralMap.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
const EERTemplateSymmetry PlanSymmetries[]={EERTemplateSymmetry::HalfTurn,EERTemplateSymmetry::Mirror};
const TCHAR* SymmetryName(EERTemplateSymmetry S){return S==EERTemplateSymmetry::Mirror ? TEXT("mirror"):TEXT("half_turn");}
FString PlanDirectory(){return FPaths::ProjectSavedDir()/TEXT("Testing/TacticalPlans");}
int32 IntegerFlag(const TCHAR* Key,int32 Default){int32 Value=Default;FParse::Value(FCommandLine::Get(),Key,Value);return Value;}
TArray<int32> IntegerList(const TCHAR* Key,const TCHAR* Default)
{
    FString Text=Default;FParse::Value(FCommandLine::Get(),Key,Text,false);
    TArray<FString> Words;Text.ParseIntoArray(Words,TEXT(","));
    TArray<int32> Out;for(const auto& W:Words)Out.Add(FCString::Atoi(*W));
    return Out;
}
FString StatsCsv(const FERPlanStats& S)
{
    return FString::Printf(TEXT("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.1f,%.3f,%08x,%d"),S.Nodes,S.Edges,S.Lanes,S.Exits,S.DisjointPaths,S.Cycles,S.Upper,
        S.Breaches,S.Chokes,S.Connectors,S.Mid ? 1:0,S.DirectM,S.LateralRatio,S.Coarse(),S.Plazas);
}
const TCHAR* const StatsHeader=TEXT("nodes,edges,lanes,exits,disjoint_paths,cycles,upper,breaches,chokes,connectors,mid,direct_m,lateral_ratio,coarse,plazas");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERTacticalPlanDeterminismTest,"EclipseRecoil.Maps.TacticalPlan.Determinism",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERTacticalPlanDeterminismTest::RunTest(const FString&)
{
    for(const EERTemplateSymmetry Symmetry:PlanSymmetries)for(int32 Team:{1,3,8,16})
    {
        const auto Profile=ERTacticalPlan::ProfileFor(EERMapArchetype::UrbanTown,Team);
        TSet<uint32> Signatures;
        for(int32 Seed:{0,1,42,73,7919,-5,MAX_int32})
        {
            const FString Case=FString::Printf(TEXT("%s %s seed%d"),*Profile.Name,SymmetryName(Symmetry),Seed);
            FERTacticalPlan A,B;
            if(!TestTrue(*(Case+TEXT(" generates")),ERTacticalPlan::Generate(Seed,Profile,Symmetry,A)))continue;
            ERTacticalPlan::Generate(Seed,Profile,Symmetry,B);
            TestEqual(*(Case+TEXT(": identical bytes")),ERTacticalPlan::ToJson(B,Profile),ERTacticalPlan::ToJson(A,Profile));
            TestEqual(*(Case+TEXT(": stored signature")),A.Signature,ERTacticalPlan::Signature(A));
            Signatures.Add(A.Signature);
        }
        TestTrue(*(Profile.Name+TEXT(": seeds change the plan")),Signatures.Num()>1);
    }
    // Isomorphic plans share a signature whatever the node order.
    FERTacticalPlan Plan;const auto Profile=ERTacticalPlan::ProfileFor(EERMapArchetype::UrbanTown,4);
    if(!ERTacticalPlan::Generate(42,Profile,EERTemplateSymmetry::HalfTurn,Plan))return false;
    FERTacticalPlan Shuffled=Plan;const int32 N=Plan.Nodes.Num();
    TArray<int32> Order;for(int32 I=0;I<N;++I)Order.Add((I*7+3)%N);
    if(FMath::GreatestCommonDivisor(7,N)!=1)for(int32 I=0;I<N;++I)Order[I]=N-1-I;
    for(int32 I=0;I<N;++I)Shuffled.Nodes[Order[I]]=Plan.Nodes[I];
    for(auto& V:Shuffled.Nodes)V.Mate=Order[V.Mate];
    for(auto& E:Shuffled.Edges){E.A=Order[E.A];E.B=Order[E.B];}
    return TestEqual(TEXT("signature ignores node order"),ERTacticalPlan::Signature(Shuffled),Plan.Signature);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERTacticalPlanSymmetryTest,"EclipseRecoil.Maps.TacticalPlan.Symmetry",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERTacticalPlanSymmetryTest::RunTest(const FString&)
{
    for(const EERTemplateSymmetry Symmetry:PlanSymmetries)for(int32 Team:{1,2,4,8,16})for(int32 Seed=0;Seed<64;++Seed)
    {
        const auto Profile=ERTacticalPlan::ProfileFor(EERMapArchetype::UrbanTown,Team);
        const FString Case=FString::Printf(TEXT("%s %s seed%d"),*Profile.Name,SymmetryName(Symmetry),Seed);
        FERTacticalPlan P;if(!TestTrue(*(Case+TEXT(" generates")),ERTacticalPlan::Generate(Seed,Profile,Symmetry,P)))continue;
        const bool Turn=Symmetry==EERTemplateSymmetry::HalfTurn;
        bool Paired=true;
        for(int32 I=0;I<P.Nodes.Num();++I)
        {
            const auto& V=P.Nodes[I];const auto& M=P.Nodes[V.Mate];
            Paired&=P.Nodes[V.Mate].Mate==I && M.Role==V.Role && M.Level==V.Level && M.Row==-V.Row && M.Col==(Turn ? -V.Col:V.Col);
            Paired&=V.Row==0 ? V.Team==INDEX_NONE:(V.Team==(V.Row<0 ? 0:1));
        }
        for(const auto& E:P.Edges)
        {
            const int32 A=P.Nodes[E.A].Mate,B=P.Nodes[E.B].Mate;
            Paired&=P.Edges.ContainsByPredicate([&](const FERPlanEdge& F)
                {return F.Kind==E.Kind && F.Steps==E.Steps && ((F.A==A && F.B==B) || (F.A==B && F.B==A));});
        }
        TestTrue(*(Case+TEXT(": nodes and edges pair with their mates")),Paired);
        TestEqual(*(Case+TEXT(": one base each")),int32(P.Base(0)!=INDEX_NONE)+int32(P.Base(1)!=INDEX_NONE),2);
    }
    return true;
}

// Every seed and size: the grammar always finds a plan that meets the rules, the shared
// playability metrics agree on the abstract graph, and the seed changes the topology.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERTacticalPlanConstraintsTest,"EclipseRecoil.Maps.TacticalPlan.Constraints",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERTacticalPlanConstraintsTest::RunTest(const FString&)
{
    const int32 Seeds=IntegerFlag(TEXT("ERTacticalPlanSeeds="),516);
    const int32 MinDistinct=IntegerFlag(TEXT("ERTacticalPlanMinDistinct="),24);
    const FString Directory=PlanDirectory();IFileManager::Get().MakeDirectory(*Directory,true);
    bool bSaved=true;
    // Grammar 1 writes plans.csv, grammar 2 plans-g2.csv: scripts/map-lab.py parity reads both.
    for(const int32 Grammar:{1,ERTacticalPlan::PlannedGrammar})
    {
        const FString Suffix=Grammar>1 ? FString::Printf(TEXT("-g%d"),Grammar):FString();
        FString Csv=FString(TEXT("symmetry,team,seed,attempt,signature,rules,"))+StatsHeader+TEXT("\n");
        FString Summary=TEXT("symmetry,team,plans,distinct_signatures,distinct_coarse,attempts_max,disjoint_min,disjoint_max,lateral_max\n");
        for(const EERTemplateSymmetry Symmetry:PlanSymmetries)for(int32 Team=1;Team<=16;++Team)
        {
            const auto Profile=ERTacticalPlan::ProfileFor(EERMapArchetype::UrbanTown,Team,Grammar);
            const FString Name=FString::Printf(TEXT("%s%s %s"),*Profile.Name,*Suffix,SymmetryName(Symmetry));
            TSet<uint32> Signatures,Coarse;int32 Built=0,AttemptsMax=0,DisjointMin=99,DisjointMax=0;float LateralMax=0;
            for(int32 Seed=0;Seed<Seeds;++Seed)
            {
                FERTacticalPlan P;
                if(!ERTacticalPlan::Generate(Seed,Profile,Symmetry,P)){AddError(FString::Printf(TEXT("%s seed%d: no plan"),*Name,Seed));continue;}
                ++Built;
                const FString Broken=ERTacticalPlan::Validate(P,Profile);
                if(!Broken.IsEmpty())AddError(FString::Printf(TEXT("%s seed%d breaks %s"),*Name,Seed,*Broken));
                const auto S=ERTacticalPlan::Stats(P,Profile);
                // The shared metrics read the abstract graph exactly: it is the only way to move.
                FERPlayabilityReport R;R.Graph=ERTacticalPlan::ToGraph(P,Profile);
                for(const TCHAR* Code:{TEXT("CONNECTED_ZONES"),TEXT("BASE_EXIT_PATHS"),TEXT("ROUTE_DIVERSITY"),TEXT("INITIAL_SPAWN_LOS")})R.Metrics.AddDefaulted_GetRef().Code=Code;
                ERPlayability::EvaluateGraph(R,FERPlayabilityPolicy());
                for(const TCHAR* Code:{TEXT("CONNECTED_ZONES"),TEXT("BASE_EXIT_PATHS"),TEXT("ROUTE_DIVERSITY")})
                    if(R.Find(Code)->Status!=EERPlayabilityStatus::Pass)
                        AddError(FString::Printf(TEXT("%s seed%d: %s is %s"),*Name,Seed,Code,ERPlayability::StatusName(R.Find(Code)->Status)));
                Signatures.Add(P.Signature);Coarse.Add(S.Coarse());
                AttemptsMax=FMath::Max(AttemptsMax,P.Attempt);
                DisjointMin=FMath::Min(DisjointMin,S.DisjointPaths);DisjointMax=FMath::Max(DisjointMax,S.DisjointPaths);LateralMax=FMath::Max(LateralMax,S.LateralRatio);
                FString Rules;for(const FName& Rule:P.Rules)Rules+=(Rules.IsEmpty() ? TEXT(""):TEXT("+"))+Rule.ToString();
                Csv+=FString::Printf(TEXT("%s,%d,%d,%d,%08x,%s,%s\n"),SymmetryName(Symmetry),Team,Seed,P.Attempt,P.Signature,*Rules,*StatsCsv(S));
                if(Seed<4)FFileHelper::SaveStringToFile(ERTacticalPlan::ToJson(P,Profile),
                    *(Directory/FString::Printf(TEXT("%s%s-%s-seed%d.json"),*Profile.Name,*Suffix,SymmetryName(Symmetry),Seed)),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            }
            Summary+=FString::Printf(TEXT("%s,%d,%d,%d,%d,%d,%d,%d,%.3f\n"),SymmetryName(Symmetry),Team,Built,Signatures.Num(),Coarse.Num(),AttemptsMax,DisjointMin,DisjointMax,LateralMax);
            UE_LOG(LogTemp,Display,TEXT("ER_TACTICAL_PLAN_VARIETY %s plans=%d distinct=%d coarse=%d attempts_max=%d disjoint=%d..%d lateral_max=%.2f"),
                *Name,Built,Signatures.Num(),Coarse.Num(),AttemptsMax,DisjointMin,DisjointMax,LateralMax);
            TestTrue(*FString::Printf(TEXT("%s: at least %d distinct plans in %d seeds"),*Name,FMath::Min(MinDistinct,Seeds),Seeds),Signatures.Num()>=FMath::Min(MinDistinct,Seeds));
        }
        const auto Options=FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
        bSaved&=FFileHelper::SaveStringToFile(Csv,*(Directory/(TEXT("plans")+Suffix+TEXT(".csv"))),Options) &&
            FFileHelper::SaveStringToFile(Summary,*(Directory/(TEXT("plan-variety")+Suffix+TEXT(".csv"))),Options);
    }
    return TestTrue(TEXT("plan tables saved"),bSaved);
}

// Report only: how many distinct topologies Town realizes today, beside the plans for the same
// seeds. A realized graph carries route noise, so its signature count is an upper bound.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERTacticalPlanTownBaselineTest,"EclipseRecoil.Maps.TacticalPlan.TownBaseline",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERTacticalPlanTownBaselineTest::RunTest(const FString&)
{
    auto* T=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_Town"));
    if(!TestNotNull(TEXT("DA_Town"),T))return false;
    const int32 Seeds=IntegerFlag(TEXT("ERTacticalPlanTownSeeds="),64);
    const auto Teams=IntegerList(TEXT("ERTacticalPlanTownTeams="),TEXT("2,3,4,8"));
    const FString Directory=PlanDirectory();IFileManager::Get().MakeDirectory(*Directory,true);
    FString Csv=FString(TEXT("source,family,team,seed,signature,"))+StatsHeader+TEXT("\n");
    FString Summary=TEXT("source,team,layouts,distinct_signatures,distinct_coarse,disjoint_min,disjoint_max,cycles_min,cycles_max\n");
    for(int32 Team:Teams)
    {
        const auto Profile=ERTacticalPlan::ProfileFor(T->Archetype,Team);
        const auto Policy=ERPlayability::PolicyFor(T->Archetype,Team);
        struct FTally{TSet<uint32> Signatures,Coarse;int32 Count=0,DisjointMin=99,DisjointMax=0,CyclesMin=MAX_int32,CyclesMax=0;
            void Add(uint32 Signature,const FERPlanStats& S)
            {
                Signatures.Add(Signature);Coarse.Add(S.Coarse());++Count;
                DisjointMin=FMath::Min(DisjointMin,S.DisjointPaths);DisjointMax=FMath::Max(DisjointMax,S.DisjointPaths);
                CyclesMin=FMath::Min(CyclesMin,S.Cycles);CyclesMax=FMath::Max(CyclesMax,S.Cycles);
            }} Town,Planned;
        for(int32 Seed=0;Seed<Seeds;++Seed)
        {
            FERProceduralConfig C;C.TemplateAsset=T;C.ExpectedTeamSize=Team;C.Seed=Seed;FERBlockRoomConfig B;FERProceduralLayout L;
            if(!ERProcedural::Build(C,B,L)){AddWarning(FString::Printf(TEXT("Town %dv%d seed%d did not build"),Team,Team,Seed));continue;}
            const auto G=ERPlayability::BuildGraph(L,T->Archetype,Policy);
            const auto S=ERTacticalPlan::GraphStats(G);const uint32 Signature=ERTacticalPlan::GraphSignature(G);
            const TCHAR* Family=L.FeatureNames.Contains(TEXT("Chinatown")) ? TEXT("chinatown"):TEXT("inferno");
            Town.Add(Signature,S);
            Csv+=FString::Printf(TEXT("town,%s,%d,%d,%08x,%s\n"),Family,Team,Seed,Signature,*StatsCsv(S));
            FERTacticalPlan P;
            if(!TestTrue(TEXT("plan generates"),ERTacticalPlan::Generate(Seed,Profile,T->Symmetry,P)))continue;
            const auto PS=ERTacticalPlan::Stats(P,Profile);
            Planned.Add(P.Signature,PS);
            Csv+=FString::Printf(TEXT("plan,planned,%d,%d,%08x,%s\n"),Team,Seed,P.Signature,*StatsCsv(PS));
        }
        for(const auto* Pair:{&Town,&Planned})
        {
            const TCHAR* Source=Pair==&Town ? TEXT("town"):TEXT("plan");
            Summary+=FString::Printf(TEXT("%s,%d,%d,%d,%d,%d,%d,%d,%d\n"),Source,Team,Pair->Count,Pair->Signatures.Num(),Pair->Coarse.Num(),
                Pair->DisjointMin,Pair->DisjointMax,Pair->CyclesMin,Pair->CyclesMax);
            UE_LOG(LogTemp,Display,TEXT("ER_TACTICAL_PLAN_BASELINE source=%s team=%d layouts=%d distinct=%d coarse=%d disjoint=%d..%d cycles=%d..%d"),
                Source,Team,Pair->Count,Pair->Signatures.Num(),Pair->Coarse.Num(),Pair->DisjointMin,Pair->DisjointMax,Pair->CyclesMin,Pair->CyclesMax);
        }
    }
    const auto Options=FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
    return TestTrue(TEXT("baseline tables saved"),FFileHelper::SaveStringToFile(Csv,*(Directory/TEXT("town-baseline.csv")),Options) &&
        FFileHelper::SaveStringToFile(Summary,*(Directory/TEXT("town-baseline-summary.csv")),Options));
}
// Conformance on a hand-made square plan: two bases, two lanes, four ways. The realized graph
// walks each way through a waypoint; a dead end off a way changes nothing, a blocked way is
// missing, a walk between the lanes is unplanned, and a plan node off every route is unmatched.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERTacticalPlanConformanceTest,"EclipseRecoil.Maps.TacticalPlan.Conformance",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERTacticalPlanConformanceTest::RunTest(const FString&)
{
    FERTacticalPlan Plan;
    auto Node=[&](EERPlanRole PlanRole,int32 Col,int32 Row,int32 Team,int32 Mate){auto& N=Plan.Nodes.AddDefaulted_GetRef();N.Role=PlanRole;N.Col=Col;N.Row=Row;N.Team=Team;N.Mate=Mate;};
    Node(EERPlanRole::Base,0,-1,0,3);Node(EERPlanRole::Lane,-1,0,INDEX_NONE,2);Node(EERPlanRole::Lane,1,0,INDEX_NONE,1);Node(EERPlanRole::Base,0,1,1,0);
    for(const FIntPoint& Pair:{FIntPoint(0,1),FIntPoint(0,2),FIntPoint(1,3),FIntPoint(2,3)}){auto& E=Plan.Edges.AddDefaulted_GetRef();E.A=Pair.X;E.B=Pair.Y;}
    const TArray<FVector> Positions{{0,-1000,100},{-1000,0,100},{1000,0,100},{0,1000,100}};
    auto Realized=[&]()
    {
        FERTacticalGraph G;
        for(const auto& P:Positions)G.Nodes.AddDefaulted_GetRef().Position=P+FVector(20,-15,0);
        for(const auto& E:Plan.Edges)
        {
            const int32 Mid=G.Nodes.Num();G.Nodes.AddDefaulted_GetRef().Position=(Positions[E.A]+Positions[E.B])*.5;
            G.AddEdge(E.A,Mid,EERTacticalMove::Walk,TEXT("way"),true);G.AddEdge(Mid,E.B,EERTacticalMove::Walk,TEXT("way"),true);
        }
        return G;
    };
    {
        auto G=Realized();
        const int32 Shop=G.Nodes.Num();G.Nodes.AddDefaulted_GetRef().Position={-500,-800,100};G.AddEdge(4,Shop,EERTacticalMove::Walk,TEXT("shop"),true);
        const auto Fit=ERTacticalPlan::Conformance(Plan,Positions,{},G,120);
        TestTrue(TEXT("the realized square conforms, a dead end included"),Fit.Conforms());
        TestEqual(TEXT("two planned ways"),Fit.PlannedWays,2);TestEqual(TEXT("two realized ways"),Fit.RealizedWays,2);
        TestEqual(TEXT("bases matched within the radius"),Fit.GraphNodes[0],0);
    }
    {
        auto G=Realized();G.Edges[0].bBlocked=true;
        const auto Fit=ERTacticalPlan::Conformance(Plan,Positions,{},G,120);
        TestTrue(TEXT("a blocked way is missing"),Fit.Missing.Num()==1 && Fit.Missing[0]==FIntPoint(0,1) && Fit.Extra.IsEmpty());
        TestEqual(TEXT("a blocked way costs an independent way"),Fit.RealizedWays,1);
        TestFalse(TEXT("a blocked way does not conform"),Fit.Conforms());
    }
    {
        auto G=Realized();G.AddEdge(1,2,EERTacticalMove::Walk,TEXT("link"),false);
        const auto Fit=ERTacticalPlan::Conformance(Plan,Positions,{},G,120);
        TestTrue(TEXT("a walk between the lanes is an unplanned join"),Fit.Extra.Num()==1 && Fit.Extra[0]==FIntPoint(1,2) && Fit.Missing.IsEmpty());
        TestFalse(TEXT("an unplanned join does not conform"),Fit.Conforms());
        TestTrue(TEXT("an unplanned join across open fields conforms"),Fit.Conforms(true));
    }
    {
        // A court walk between the two exits that skips the base's own point: the base owns its court.
        auto G=Realized();const int32 Court=G.Nodes.Num();G.Nodes.AddDefaulted_GetRef().Position={0,-1300,100};
        G.AddEdge(Court,4,EERTacticalMove::Walk,TEXT("court"),true);G.AddEdge(Court,5,EERTacticalMove::Walk,TEXT("court"),true);
        TestTrue(TEXT("without its area the court joins the lanes"),ERTacticalPlan::Conformance(Plan,Positions,{},G,120).Extra==TArray<FIntPoint>{FIntPoint(1,2)});
        TArray<FBox> Areas;Areas.Init(FBox(ForceInit),4);Areas[0]=FBox(FVector(-400,-1500,0),FVector(400,-800,250));
        TestTrue(TEXT("a base that owns its court conforms"),ERTacticalPlan::Conformance(Plan,Positions,Areas,G,120).Conforms());
    }
    {
        // One long edge from the lanes' ways straight across the base's court, with no node inside it.
        auto G=Realized();G.AddEdge(4,5,EERTacticalMove::Walk,TEXT("link"),false);
        TestTrue(TEXT("without its area a straight link joins the lanes"),ERTacticalPlan::Conformance(Plan,Positions,{},G,120).Extra==TArray<FIntPoint>{FIntPoint(1,2)});
        TArray<FBox> Areas;Areas.Init(FBox(ForceInit),4);Areas[0]=FBox(FVector(-200,-700,0),FVector(200,-300,250));
        TestTrue(TEXT("a link across a node's area walks through that node"),ERTacticalPlan::Conformance(Plan,Positions,Areas,G,120).Conforms());
    }
    {
        auto Moved=Positions;Moved[2]=FVector(1000,0,600);
        const auto Fit=ERTacticalPlan::Conformance(Plan,Moved,{},Realized(),120);
        TestTrue(TEXT("a plan node off every route is unmatched, and its ways missing"),Fit.Unmatched==TArray<int32>{2} && Fit.Missing.Num()==2);
    }
    return true;
}

// Top-down drawing data for one built layout: boxes, walls, interiors, routes, starts and the plan.
static FString PlannedTownDrawing(const FERProceduralLayout& L,const FERPlanProfile& Profile)
{
    auto V=[](FVector P){return FString::Printf(TEXT("[%.0f,%.0f,%.0f]"),P.X,P.Y,P.Z);};
    auto List=[](const TArray<FString>& Items){return TEXT("[")+FString::Join(Items,TEXT(","))+TEXT("]");};
    TArray<FString> Fixed,Panels,Interiors,Routes,Streets,Starts,Ladders,Features;
    for(const auto& P:L.FixedPieces)
        Fixed.Add(FString::Printf(TEXT("{\"c\":%s,\"s\":%s,\"yaw\":%.0f,\"m\":%d,\"town\":%d}"),*V(P.Transform.GetLocation()),*V(P.Transform.GetScale3D()*100),
            P.Transform.Rotator().Yaw,int32(P.Material),P.TownConstruction ? 1:0));
    for(const auto& P:L.Panels)
        Panels.Add(FString::Printf(TEXT("{\"o\":%s,\"yaw\":%.0f,\"s\":%s,\"m\":%d,\"holes\":%d}"),*V(P.Transform.GetLocation()),P.Transform.Rotator().Yaw,*V(P.Size),int32(P.Material),P.Holes.Num()));
    for(const auto& I:L.Interiors)
        Interiors.Add(FString::Printf(TEXT("{\"c\":%s,\"yaw\":%.0f,\"half\":[%.0f,%.0f],\"kind\":%d}"),*V(I.Frame.GetLocation()),I.Frame.Rotator().Yaw,I.Half.X,I.Half.Y,int32(I.Kind)));
    auto Paths=[&](const TArray<TArray<FVector>>& From,TArray<FString>& To){for(const auto& Path:From){TArray<FString> Pts;for(const auto& P:Path)Pts.Add(V(P));To.Add(List(Pts));}};
    Paths(L.RoomAccessRoutes,Routes);Paths(L.TownStreetRoutes,Streets);
    for(const auto* Set:{&L.AlphaSpawns,&L.OmegaSpawns})for(const auto& S:*Set)Starts.Add(V(S.GetLocation()));
    for(const auto& Ladder:L.Ladders)Ladders.Add(FString::Printf(TEXT("{\"c\":%s,\"yaw\":%.0f}"),*V(Ladder.Frame.GetLocation()),Ladder.Frame.Rotator().Yaw));
    for(const FName& F:L.FeatureNames)Features.Add(FString::Printf(TEXT("\"%s\""),*F.ToString()));
    return FString::Printf(TEXT("{\"arena\":%s,\"area_m2\":%.0f,\"features\":%s,\"fixed\":%s,\"panels\":%s,\"interiors\":%s,\"routes\":%s,\"streets\":%s,\"starts\":%s,\"ladders\":%s,\"plan\":%s}"),
        *V(L.ArenaSize),ERProcedural::PlayableAreaM2(L),*List(Features),*List(Fixed),*List(Panels),*List(Interiors),*List(Routes),*List(Streets),*List(Starts),*List(Ladders),
        *ERTacticalPlan::ToJson(L.TacticalPlan,Profile));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEROfflineAlleysArchiveTest,"EclipseRecoil.Maps.TacticalPlan.OfflineAlleys",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FEROfflineAlleysArchiveTest::RunTest(const FString&)
{
    auto* Template=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),Template))return false;
    const auto Profile=ERTacticalPlan::ProfileFor(Template->Archetype,ERPlanArchive::OfflineAlleyTeamSize,ERTacticalPlan::PlannedGrammar);
    const FString Directory=FPaths::ProjectSavedDir()/TEXT("Testing/MapLab/OfflineAlleys");
    IFileManager::Get().MakeDirectory(*Directory,true);
    const uint32 Signatures[]={0x3cf253a6u,0x7ca7c44bu,0x853cf40au,0xbe514f97u,0x1af369ccu};
    static_assert(UE_ARRAY_COUNT(Signatures)==UE_ARRAY_COUNT(ERPlanArchive::OfflineAlleys));
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("collision world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    auto* Map=World->SpawnActor<AERProceduralMap>();
    for(int32 I=0;I<UE_ARRAY_COUNT(Signatures);++I)
    {
        FERProceduralConfig Config;
        Config.TemplateAsset=Template;
        Config.ExpectedTeamSize=ERPlanArchive::OfflineAlleyTeamSize;
        Config.AlleysArchive=I+1;
        Config.Seed=ERPlanArchive::OfflineAlleys[I].Seed;
        Map->LayoutConfig=Config;
        const FString Name=FString::Printf(TEXT("Archive %d"),I+1);
        if(!TestTrue(*(Name+TEXT(" builds")),Map->Regenerate()))continue;
        const auto& Layout=Map->GetLayout();
        // A changed centreline alone would still leave rectangular blocks in the playable world.
        TestTrue(*(Name+TEXT(" has bevelled block footprints")),Layout.InaccessibleGroundPolygons.ContainsByPredicate(
            [](const TArray<FVector>& Lot){return Lot.Num()==5;}));
        int32 ObliqueBuildings=0;
        for(const auto& Piece:Layout.FixedPieces)
        {
            const FVector Axis=Piece.Transform.GetRotation().GetForwardVector();
            if(Piece.Transform.GetScale3D().Z>=3 && FMath::Min(FMath::Abs(Axis.X),FMath::Abs(Axis.Y))>.08)++ObliqueBuildings;
        }
        TestTrue(*(Name+TEXT(" builds diagonal facades")),ObliqueBuildings>=4);
        double ObliqueWalk=0;
        for(const auto& Path:Layout.TownStreetRoutes)for(int32 J=1;J<Path.Num();++J)
        {
            const FVector2D Delta(Path[J]-Path[J-1]);
            if(FMath::Min(FMath::Abs(Delta.X),FMath::Abs(Delta.Y))>Delta.Size()*.087)
                ObliqueWalk+=Delta.Size();
        }
        TestTrue(*(Name+TEXT(" has at least ten metres of angled approaches")),ObliqueWalk>=1000);
        double Highest=0, Lowest=0;
        FVector LowestPoint=FVector::ZeroVector;
        for(const auto& Path:Layout.TownStreetRoutes)for(const auto& Point:Path)
        {
            const double Height=ERProcedural::GroundHeight(Layout,FVector2D(Point));
            if (Height < Lowest)
            {
                Lowest=Height;
                LowestPoint=FVector(Point.X,Point.Y,Height);
            }
            if(Height<=Highest)continue;
            Highest=Height;
            FHitResult FloorHit;
            const FVector Floor(Point.X,Point.Y,Height);
            TestTrue(*(Name+TEXT(" graded route has physical support")),World->LineTraceSingleByChannel(FloorHit,
                Floor+FVector(0,0,10),Floor-FVector(0,0,10),ECC_Visibility) && FMath::Abs(FloorHit.ImpactPoint.Z-Height)<2);
        }
        TestTrue(*(Name+TEXT(" street rises at least 60 cm")),Highest>=60);
        if (Config.AlleysArchive == ERPlanArchive::OfflineAlleyPreview)
        {
            TestTrue(TEXT("Preview district is asymmetric"),Layout.LayoutSymmetry==EERTemplateSymmetry::None);
            int32 ShiftedJunctions=0;
            for(int32 Node=0;Node<Layout.TacticalPlan.Nodes.Num();++Node)
            {
                const auto& Junction=Layout.TacticalPlan.Nodes[Node];
                if(Junction.Role==EERPlanRole::Base || Junction.Mate<=Node)continue;
                const FVector2D Offset(Layout.PlanNodePositions[Node]+Layout.PlanNodePositions[Junction.Mate]);
                if(Offset.Size()>100)++ShiftedJunctions;
            }
            TestTrue(TEXT("More than one junction is off its half-turn position"),ShiftedJunctions>=2);
            const auto Stats=ERTacticalPlan::Stats(Layout.TacticalPlan,Profile);
            TestEqual(TEXT("Preview has three independent routes between bases"),Stats.DisjointPaths,3);
            TestEqual(TEXT("Preview has two plaza junctions"),Stats.Plazas,2);
            TestTrue(TEXT("Preview includes covered connectors"),Layout.FeatureNames.Contains(TEXT("Planned.Covered")));
            TestTrue(TEXT("Raised and recessed routes span at least 2.5 m"), Highest - Lowest >= 250);
            TestTrue(TEXT("Preview includes a recessed street at least 1 m below grade"), Lowest <= -100);
            FHitResult FloorHit;
            TestTrue(TEXT("Recessed road has physical support"), World->LineTraceSingleByChannel(FloorHit,
                LowestPoint+FVector(0,0,10),LowestPoint-FVector(0,0,10),ECC_Visibility));
            TestEqual(TEXT("Offline preview builds a stair in each half"), Layout.StairRoutes.Num(), 2);
            for (const auto& Flight : Layout.StairRoutes)
            {
                const FVector Direction = (Flight.Last() - Flight[0]).GetSafeNormal2D();
                for (const bool Up : {true, false})
                {
                    const FVector Start = Up ? Flight[0] : Flight.Last();
                    const FVector End = Up ? Flight.Last() : Flight[0];
                    const FVector Walk = Up ? Direction : -Direction;
                    auto* Walker = World->SpawnActor<AERCharacter>(Start, Walk.Rotation());
                    if (!TestNotNull(TEXT("Stair test character"), Walker)) continue;
                    auto* Move = CastChecked<UERMovement>(Walker->GetCharacterMovement());
                    Move->bRunPhysicsWithNoController = true;
                    Move->SetMovementMode(MOVE_Walking);
                    bool Reached = false;
                    bool Traversed = false;
                    for (int32 Tick=0; Tick<160 && !Reached && !Traversed; ++Tick)
                    {
                        Move->MoveAutonomous(0, 1.f/60, 0, Walk * Move->GetMaxAcceleration());
                        Traversed = Move->MovementMode == MOVE_Custom;
                        const FVector Remaining = End - Walker->GetActorLocation();
                        Reached = Move->IsMovingOnGround() && FMath::Abs(Remaining.Z) < 20 &&
                            FVector::DotProduct(Remaining, Walk) < 20;
                    }
                    TestTrue(Up ? TEXT("Stair ascends on foot") : TEXT("Stair descends on foot"), Reached && !Traversed);
                    Walker->Destroy();
                }
            }
        }
        int32 LadderCount=0;
        for(TActorIterator<AERLadder> It(World);It;++It)
        {
            ++LadderCount;
            const FVector Foot=It->ClimbPosition(2,92.5),Top=It->ClimbPosition(It->Height,92.5),Landing=It->Landing(92.5);
            const FCollisionShape Pawn=FCollisionShape::MakeCapsule(34,92.5);
            FHitResult Hit;
            TestFalse(*(Name+TEXT(" clear ladder shaft")),World->SweepSingleByChannel(Hit,Foot,Top,FQuat::Identity,ECC_Pawn,Pawn));
            TestFalse(*(Name+TEXT(" clear ladder doorway")),World->SweepSingleByChannel(Hit,Top,Landing,FQuat::Identity,ECC_Pawn,Pawn));
            TestTrue(*(Name+TEXT(" landing supports standing pawn")),World->LineTraceSingleByChannel(Hit,Landing,Landing-FVector(0,0,105),ECC_Visibility) &&
                FMath::Abs(Hit.ImpactPoint.Z-(Landing.Z-95.5))<2);
            for(float Feet=0;Feet<It->Height;Feet+=15)TestTrue(*(Name+TEXT(" climb detects intact rungs")),It->HasRung(Feet));
            const FVector Inward=-It->GetActorForwardVector();
            auto* Climber=World->SpawnActor<AERCharacter>(Foot,Inward.Rotation());
            if(!TestNotNull(TEXT("standing climber"),Climber))continue;
            auto* Move=CastChecked<UERMovement>(Climber->GetCharacterMovement());
            Move->bRunPhysicsWithNoController=true;
            Move->SetMovementMode(MOVE_Walking);
            bool Reached=false;
            for(int32 Tick=0;Tick<420 && !Reached;++Tick)
            {
                Move->MoveAutonomous(0,1.f/60,0,Inward*Move->GetMaxAcceleration());
                Reached=Move->IsMovingOnGround() && FVector::Dist(Climber->GetActorLocation(),Landing)<40;
            }
            TestTrue(*(Name+TEXT(" player climbs onto the room floor")),Reached);
            Climber->Destroy();
        }
        TestEqual(*(Name+TEXT(" built ladder count")),LadderCount,Layout.Ladders.Num());
        if(I==3)TestEqual(TEXT("Archive 4 retains four climbs"),LadderCount,4);
        TestEqual(*(Name+TEXT(" matches lab signature")),Layout.TacticalPlan.Signature,Signatures[I]);
        TestTrue(*(Name+TEXT(" screens initial starts")),ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),Layout));
        TestTrue(*(Name+TEXT(" conforms")),ERProcedural::PlannedConforms(Layout,Template->Archetype,Config.ExpectedTeamSize));
        // Regenerate transfers the destructible panels to the cell world. Export the complete logical layout.
        FERProceduralLayout Drawing;
        if(!TestTrue(*(Name+TEXT(" exports building panels")),ERProcedural::Build(Config,Map->Config,Drawing,Map->CellSettings) && !Drawing.Panels.IsEmpty()))continue;
        const auto Policy=ERPlayability::PolicyFor(Template->Archetype,Config.ExpectedTeamSize);
        auto Report=ERPlayability::Analyze(Drawing,Config,Policy);
        ERPlayability::ConfirmInWorld(Report,World,Map->GetActorTransform(),Layout,Policy);
        TestTrue(*(Name+TEXT(" all route zones connected on collision")),
            Report.Find(TEXT("CONNECTED_ZONES"))->Status==EERPlayabilityStatus::Pass);
        FFileHelper::SaveStringToFile(PlannedTownDrawing(Drawing,Profile),*(Directory/FString::Printf(TEXT("archive-%d.json"),I+1)));
    }
    World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERAlleyStreetLayoutTest,"EclipseRecoil.Maps.TacticalPlan.AlleyStreetLayout",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERAlleyStreetLayoutTest::RunTest(const FString&)
{
    auto* Recipe=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),Recipe))return false;
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("Street layout collision world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    auto* Map=World->SpawnActor<AERProceduralMap>();
    Map->LayoutConfig.TemplateAsset=Recipe;
    Map->LayoutConfig.ExpectedTeamSize=4;
    Map->LayoutConfig.Seed=308;
    Map->LayoutConfig.bAlleyStreetLayout=true;
    if(TestTrue(TEXT("Street layout builds in the world"),Map->Regenerate()))
    {
        const auto& L=Map->GetLayout();
        TestTrue(TEXT("Starts have physical screening"),ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L));
        TestTrue(TEXT("Spawn pockets and exits have clearance"),ERProcedural::SpawnZonesClearInWorld(World,Map->GetActorTransform(),L));
        TestEqual(TEXT("Two stairs connect the overpass"),L.StairRoutes.Num(),2);
        const double Area=ERProcedural::PlayableAreaM2(L);
        TestTrue(FString::Printf(TEXT("Street layout area within 4v4 budget (%.0f m²)"),Area),FMath::Abs(Area-8000)<=800);
        double Below=0,Above=0;
        for(const auto& Road:L.TownStreetRoutes)
        {
            for(int32 I=0;I<Road.Num();++I)
            {
                const FVector P=Road[I];
                const double Z=ERProcedural::GroundHeight(L,FVector2D(P));
                Below=FMath::Min(Z,Below);
                Above=FMath::Max(Z,Above);
                FHitResult Hit;
                const FVector Ground(P.X,P.Y,Z);
                TestTrue(TEXT("Street sample has support"),World->LineTraceSingleByChannel(Hit,
                    Ground+FVector(0,0,45),Ground-FVector(0,0,8),ECC_Visibility));
                if(I==0)continue;
                const bool Blocked=World->SweepSingleByChannel(Hit,Road[I-1],P,FQuat::Identity,ECC_Pawn,
                    FCollisionShape::MakeCapsule(34,92.5));
                TestTrue(FString::Printf(TEXT("Street segment is clear at %s"),*P.ToCompactString()),
                    !Blocked || Hit.ImpactNormal.Z>.72);
            }
        }
        TestTrue(TEXT("Roads reach the raised and lower terraces"),Above>=150 && Below<=-95);
        if(L.StairRoutes.Num()==2)
        {
            for(const auto& Flight:L.StairRoutes)
            {
                const FVector Inward=(Flight.Last()-Flight[0]).GetSafeNormal2D();
                for(const bool Up:{true,false})
                {
                    const FVector Start=Up ? Flight[0]:Flight.Last();
                    const FVector End=Up ? Flight.Last():Flight[0];
                    const FVector Direction=Up ? Inward:-Inward;
                    auto* Walker=World->SpawnActor<AERCharacter>(Start,Direction.Rotation());
                    if(!TestNotNull(TEXT("Character for the stair test"),Walker))continue;
                    auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
                    Move->bRunPhysicsWithNoController=true;
                    Move->SetMovementMode(MOVE_Walking);
                    bool Reached=false,Climbed=false;
                    for(int32 I=0;I<210 && !Reached && !Climbed;++I)
                    {
                        Move->MoveAutonomous(0,1.f/60,0,Direction*Move->GetMaxAcceleration());
                        Climbed=Move->MovementMode==MOVE_Custom;
                        const FVector Error=End-Walker->GetActorLocation();
                        Reached=Move->IsMovingOnGround() && FMath::Abs(Error.Z)<22 && (Error|Direction)<25;
                    }
                    TestTrue(Up ? TEXT("Stair ascends at walking speed"):TEXT("Stair descends at walking speed"),Reached && !Climbed);
                    Walker->Destroy();
                }
            }
        }
        FHitResult Hit;
        const FVector Upper(1110,0,320),Lower(1110,0,0);
        const auto FloorAt=[&](FVector Point)
        {
            return World->LineTraceSingleByChannel(Hit,Point+FVector(0,0,25),Point-FVector(0,0,25),ECC_Visibility) &&
                FMath::Abs(Hit.ImpactPoint.Z-Point.Z)<2;
        };
        TestTrue(TEXT("Deck and street have separate floors at the crossing"),FloorAt(Upper) && FloorAt(Lower));
        const FString Directory=FPaths::ProjectSavedDir()/TEXT("Testing/MapLab/OfflineAlleys");
        IFileManager::Get().MakeDirectory(*Directory,true);
        const auto Profile=ERTacticalPlan::ProfileFor(Recipe->Archetype,4,ERTacticalPlan::PlannedGrammar);
        FFileHelper::SaveStringToFile(PlannedTownDrawing(L,Profile),*(Directory/TEXT("street-layout.json")));
    }
    World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERAlleyGalleriaTest,"EclipseRecoil.Maps.TacticalPlan.AlleyGalleria",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERAlleyGalleriaTest::RunTest(const FString&)
{
    auto* Recipe=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),Recipe))return false;
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("Galleria layout world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    auto* Map=World->SpawnActor<AERProceduralMap>();
    Map->LayoutConfig.TemplateAsset=Recipe;
    Map->LayoutConfig.ExpectedTeamSize=3;
    Map->LayoutConfig.bAlleyGalleria=true;
    if(TestTrue(TEXT("Galleria builds with accepted spawn collision"),Map->Regenerate()))
    {
        const auto& L=Map->GetLayout();
        TestTrue(TEXT("Galleria is the active layout"),L.FeatureNames.Contains(TEXT("Alleys.SurfaceGalleria")));
        for(const double Height : {0.,569.})
        {
            FHitResult Hit;
            TestTrue(TEXT("Separate supported crossing floor"),
                World->LineTraceSingleByChannel(Hit,FVector(0,0,Height+15),FVector(0,0,Height-15),ECC_Visibility)
                && FMath::Abs(Hit.ImpactPoint.Z-Height)<3);
        }
        for(const double Sign : {-1.,1.})
        {
            FHitResult Hit;
            TestTrue(TEXT("Standing pawn is blocked at the outside edge of each terminal court"),
                World->SweepSingleByChannel(Hit,FVector(1000*Sign,5160*Sign,459),
                    FVector(1000*Sign,5500*Sign,459),FQuat::Identity,ECC_Pawn,
                    FCollisionShape::MakeCapsule(34,92.5)));
            // The outside walls must still block a pawn well above the
            // tallest crate in the court.
            for(const auto& End : {FVector(1000,5400,850),FVector(2100,4800,850),FVector(-100,4800,850)})
            {
                const FVector Start(1000,4800,850);
                TestTrue(TEXT("Terminal court blocks elevated escape"),World->SweepSingleByChannel(
                    Hit,Start*FVector(Sign,Sign,1),End*FVector(Sign,Sign,1),FQuat::Identity,ECC_Pawn,
                    FCollisionShape::MakeCapsule(34,92.5)));
            }
            const FVector PlazaEye(425*Sign,0,729),StreetEye(1600*Sign,0,340);
            TestFalse(TEXT("The low parapet allows a view down to the street"),
                World->LineTraceSingleByChannel(Hit,PlazaEye,StreetEye,ECC_Visibility));
            TestFalse(TEXT("The street has a view back to the plaza edge"),
                World->LineTraceSingleByChannel(Hit,StreetEye,PlazaEye,ECC_Visibility));
            TestTrue(TEXT("Standing pawn is blocked before walking off the plaza"),
                World->SweepSingleByChannel(Hit,FVector(440*Sign,0,669),
                    FVector(650*Sign,0,669),FQuat::Identity,ECC_Pawn,
                    FCollisionShape::MakeCapsule(34,92.5)));
        }
        TestEqual(TEXT("Both market galleries have interior routes"),L.TownInteriorRoutes.Num(),2);
        TArray<TArray<FVector>> Walks=L.TownInteriorRoutes;
        int32 Terraces=0,Markets=0;
        for(const auto& Route:L.TownStreetRoutes)
            if(Route.Num()>1 && FMath::IsNearlyEqual(Route[0].Z,669.,.1))
            {
                Walks.Add(Route);
                ++Terraces;
            }
            else if(Route.Num()==4 && FMath::IsNearlyEqual(Route[0].Z,320.,.1))
            {
                Walks.Add(Route);
                ++Markets;
            }
        TestEqual(TEXT("Both mirrored pairs of market routes are registered"),Markets,4);
        TestEqual(TEXT("Both terrace access routes are registered"),Terraces,2);
        TestFalse(TEXT("No permanent timber collision remains"),L.FixedPieces.ContainsByPredicate(
            [](const FERLayoutFixedPiece& Piece){return Piece.Material==EERBlockMaterial::Wood;}));
        for(const double Sign:{-1.,1.})
        {
            FHitResult Cover;
            FERCellId CoverCell;
            TestTrue(TEXT("Tall wooden cover blocks standing eye height"),
                World->LineTraceSingleByChannel(Cover,{300*Sign,4600*Sign,549},
                    {300*Sign,4810*Sign,549},ECC_Visibility) &&
                Map->ResolveCell(Cover,CoverCell) &&
                Map->GetCellWorld().GetPanels()[CoverCell.Panel].Material==EERBlockMaterial::Wood);
            Walks.Add({FVector(-660*Sign,1190*Sign,765),FVector(-660*Sign,1880*Sign,870)});
            Walks.Add({FVector(-300*Sign,335*Sign,669),FVector(-300*Sign,1150*Sign,765)});
        }
        Walks.Add({FVector(0,2350,459),FVector(0,-2350,459)});
        Walks.Add({FVector(-2200,0,320),FVector(-515,90,100),FVector(-245,-90,100),
            FVector(245,90,100),FVector(515,-90,100),FVector(2200,0,320)});
        const auto CheckWalk=[&](const TArray<FVector>& Walk,bool BothDirections=true)
        {
            for(const bool Forward:{true,false})
            {
                if(!Forward && !BothDirections)continue;
                const FVector Start=Forward ? Walk[0]:Walk.Last();
                const FVector End=Forward ? Walk.Last():Walk[0];
                const FVector Direction=(End-Start).GetSafeNormal2D();
                auto* Walker=World->SpawnActor<AERCharacter>(Start,Direction.Rotation());
                if(!TestNotNull(TEXT("Character for Galleria traversal"),Walker))continue;
                auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
                Move->bRunPhysicsWithNoController=true;
                Move->SetMovementMode(MOVE_Walking);
                int32 Target=Forward ? 1:Walk.Num()-2;
                bool Reached=false;
                for(int32 Tick=0;Tick<1250 && !Reached;++Tick)
                {
                    const FVector Delta=Walk[Target]-Walker->GetActorLocation();
                    Move->MoveAutonomous(0,1.f/60,0,Delta.GetSafeNormal2D()*Move->GetMaxAcceleration());
                    if(Move->MovementMode==MOVE_Custom)
                    {
                        if(Walk[0].Z!=669. && Walk[0].Z!=765.)break;
                        continue;
                    }
                    if(FVector::Dist2D(Walk[Target],Walker->GetActorLocation())<20.)
                    {
                        Target+=Forward ? 1:-1;
                        Reached=!Walk.IsValidIndex(Target);
                        if(Reached)break;
                    }
                }
                Reached=Reached && Move->IsMovingOnGround() && FMath::Abs(Walker->GetActorLocation().Z-End.Z)<22.;
                TestTrue(FString::Printf(TEXT("Walk between %s and %s"),*Start.ToCompactString(),*End.ToCompactString()),Reached);
                Walker->Destroy();
            }
        };
        for(const auto& Walk:Walks)CheckWalk(Walk,Walk[0].Z!=765.);
        FHitResult GapHit;
        TestTrue(TEXT("The void beside the central balcony has a solid cap"),
            World->LineTraceSingleByChannel(GapHit,{650,600,800},{650,600,500},ECC_Visibility));
        for(const double Sign:{1.,-1.})
        {
            TestTrue(TEXT("Stone closes the upper road end just below the surface"),
                L.FixedPieces.ContainsByPredicate([&](const FERLayoutFixedPiece& Piece)
                {
                    if(Piece.Material!=EERBlockMaterial::Stone)return false;
                    return Piece.Transform.InverseTransformPosition({150*Sign,951*Sign,560}).GetAbsMax()<50.;
                }));
            TestTrue(TEXT("Permanent stone supports the side of the deck"),
                L.FixedPieces.ContainsByPredicate([&](const FERLayoutFixedPiece& Piece)
                {
                    if(Piece.Material!=EERBlockMaterial::Stone)return false;
                    const FVector Local=Piece.Transform.InverseTransformPosition({0,650*Sign,553});
                    return Local.GetAbsMax()<50.;
                }));
        }
        const auto& Panels=Map->GetCellWorld().GetPanels();
        const int32 Deck=Panels.IndexOfByPredicate([](const FERCellPanel& Panel)
        {
            return Panel.Material==EERBlockMaterial::Brick && Panel.Bounds.IsInside(FVector(12,12,555));
        });
        if(TestTrue(TEXT("A brick panel spans the street"),Deck!=INDEX_NONE))
        {
            TestEqual(TEXT("Deck layer count"),Panels[Deck].Dims.Z,Panels[Deck].bIrregularFracture ? 2:3);
            auto* Mode=IConsoleManager::Get().FindConsoleVariable(TEXT("rr.AlleysIrregular"));
            const int32 Original=Mode->GetInt();
            for(int32 Variant=0;Variant<=2;++Variant)
            {
                Mode->Set(Variant,ECVF_SetByCode);
                for(int32 Trial=0;Trial<6;++Trial)
                {
                    const double Start=FPlatformTime::Seconds();
                    if(!TestTrue(TEXT("Comparison layout builds"),Map->Regenerate()))break;
                    const double BuildMs=(FPlatformTime::Seconds()-Start)*1000.;
                    const auto& Cells=Map->GetCellWorld();
                    const auto& Panel=Cells.GetPanels()[Deck];
                    TestEqual(TEXT("Requested fracture mode"),Panel.bIrregularFracture,Variant!=0);
                    TestEqual(TEXT("Voronoi selection"),Panel.bVoronoi,Variant==2);
                    for(const auto& Part:Cells.GetPanels())
                        if(!Part.bIndestructible)
                            TestEqual(TEXT("Every breakable panel uses the selected grid"),Part.bIrregularFracture,Variant!=0);
                    int64 BrickCount=0;
                    for(const auto& Part:Cells.GetPanels())
                        if(Part.Material==EERBlockMaterial::Brick && Part.Bounds.Max.Z<=569.01)BrickCount+=int64(Part.Dims.X)*Part.Dims.Y*Part.Dims.Z;
                    TMap<FERCellId,float> Damage;
                    for(int32 X=0;X<Panel.Dims.X;++X)
                        for(int32 Y=0;Y<Panel.Dims.Y;++Y)
                            for(int32 Z=0;Z<Panel.Dims.Z;++Z)
                            {
                                const FERCellId Id{Deck,X,Y,Z};
                                if(Cells.GetCellCenter(Id).Size2D()<30.)Damage.Add(Id,TNumericLimits<float>::Max());
                            }
                    Map->ApplyCellBatch(Damage);
                    TestTrue(TEXT("Fracture mesh and collision agree"),Map->ValidateCells());
                    UE_LOG(LogTemp,Display,TEXT("ER_FRACTURE_SAMPLE mode=%d trial=%d bricks=%lld build_ms=%.3f update_ms=%.3f mesh_ms=%.3f collision_ms=%.3f"),
                        Variant,Trial,static_cast<long long>(BrickCount),BuildMs,Map->LastUpdateMs,
                        Map->UpdateProfile.MeshMs,Map->UpdateProfile.CollisionMs);
                    bool OffGrid=false;
                    for(const double Height:{556.,561.,566.})
                    {
                        FHitResult Edge;
                        if(!TestTrue(TEXT("Fracture edge has collision"),World->LineTraceSingleByChannel(
                            Edge,{0,2,Height},{100,2,Height},ECC_Visibility)))continue;
                        if(Panel.bVoronoi)
                        {
                            FERCellId Contact;
                            if(TestTrue(TEXT("Resolve Voronoi collision"),Map->ResolveCell(Edge,Contact)))
                            {
                                const FVector Surface=Map->GetActorTransform().InverseTransformPosition(Edge.ImpactPoint);
                                const double SolidDistance=FVector::Dist(Surface,Cells.GetCellCenter(Contact));
                                double EmptyDistance=TNumericLimits<double>::Max();
                                for(const auto& Pair:Damage)
                                    EmptyDistance=FMath::Min(EmptyDistance,FVector::Dist(Surface,Cells.GetCellCenter(Pair.Key)));
                                TestTrue(TEXT("Collision lies on the bisector of the surviving and removed sites"),
                                    FMath::Abs(SolidDistance-EmptyDistance)<.01);
                            }
                        }
                        const double GridX=Panel.Transform.InverseTransformPosition(Edge.ImpactPoint).X/Panel.Cell.X;
                        OffGrid|=FMath::Abs(GridX-FMath::RoundToDouble(GridX))>.005;
                    }
                    TestEqual(TEXT("Only irregular collision departs from the grid"),OffGrid,Variant!=0);
                    TestFalse(TEXT("All modes open the requested hole"),
                        World->LineTraceTestByChannel({12,12,600},{12,12,420},ECC_Visibility));
                    if(Variant==1 && Trial==5)
                    {
                        // A missing 15 cm patch over the stone abutment must be
                        // walkable in both directions, including the exposed lip.
                        TMap<FERCellId,float> Patch;
                        for(int32 I=0;I<Cells.GetPanels().Num();++I)
                        {
                            const auto& Part=Cells.GetPanels()[I];
                            if(Part.Material!=EERBlockMaterial::Brick || Part.Bounds.Max.Z>570.)continue;
                            for(int32 X=0;X<Part.Dims.X;++X)
                                for(int32 Y=0;Y<Part.Dims.Y;++Y)
                                    for(int32 Z=0;Z<Part.Dims.Z;++Z)
                                    {
                                        const FERCellId Id{I,X,Y,Z};
                                        if((Cells.GetCellCenter(Id)-FVector(150,620,0)).Size2D()<105.)
                                            Patch.Add(Id,TNumericLimits<float>::Max());
                                    }
                        }
                        Map->ApplyCellBatch(Patch);
                        FHitResult LipFloor;
                        TestTrue(TEXT("Step test starts on exposed stone"),World->LineTraceSingleByChannel(
                            LipFloor,{150,620,690},{150,620,500},ECC_Visibility) &&
                            FMath::Abs(LipFloor.ImpactPoint.Z-554.)<.1);
                        for(int32 Angle=0;Angle<16;++Angle)
                        {
                            const FVector Offset=FVector(190,0,0).RotateAngleAxis(22.5*Angle,FVector::UpVector);
                            CheckWalk({FVector(150,620,654),FVector(150,620,669)+Offset});
                        }
                        FERCellSupport Support;
                        Support.Build(Cells);
                        TArray<TArray<FERCellId>> Loose;
                        Support.Evaluate(Cells,Loose);
                        TestTrue(TEXT("Intact boards and straps are supported"),Loose.IsEmpty());
                        TMap<FERCellId,float> RemoveLeaves;
                        TArray<FVector> Centers,Normals;
                        int32 StrapCells=0;
                        for(int32 I=0;I<Cells.GetPanels().Num();++I)
                        {
                            const auto& Part=Cells.GetPanels()[I];
                            if(Part.Material==EERBlockMaterial::Metal)
                                StrapCells+=Part.Dims.X*Part.Dims.Y*Part.Dims.Z;
                            if(Part.Material!=EERBlockMaterial::Wood || Part.Size.Y<5.)continue;
                            TestTrue(TEXT("Door is breakable and held at the jamb"),!Part.bIndestructible &&
                                Part.bIrregularFracture && Part.bAnchorBottom);
                            Centers.Add(Part.Transform.TransformPosition(Part.Size*.5));
                            Normals.Add(Part.Transform.GetRotation().GetAxisY());
                            for(int32 X=0;X<Part.Dims.X;++X)
                                for(int32 Z=0;Z<Part.Dims.Z;++Z)
                                    RemoveLeaves.Add({I,X,0,Z},TNumericLimits<float>::Max());
                        }
                        TestEqual(TEXT("Four wooden leaves"),Centers.Num(),4);
                        Map->ApplyCellBatch(RemoveLeaves);
                        Support.Evaluate(Cells,Loose);
                        int32 LooseMetal=0;
                        for(const auto& Group:Loose)
                            for(const auto& Id:Group)
                                if(Cells.GetPanels()[Id.Panel].Material==EERBlockMaterial::Metal)++LooseMetal;
                        TestTrue(TEXT("Straps lose support with the leaf"),StrapCells>0 && LooseMetal==StrapCells);
                        for(int32 I=0;I<Centers.Num();++I)
                            TestFalse(TEXT("No invisible door after removal"),World->LineTraceTestByChannel(
                                Centers[I]-Normals[I]*20.,Centers[I]+Normals[I]*20.,ECC_Pawn));
                        const int32 Board=Cells.GetPanels().IndexOfByPredicate([](const FERCellPanel& Part)
                            {return Part.Material==EERBlockMaterial::Wood && Part.Size.Y<5.;});
                        if(!TestTrue(TEXT("Galleria has breakable boards"),Board!=INDEX_NONE))continue;
                        const auto& Wood=Cells.GetPanels()[Board];
                        TestEqual(TEXT("Board keeps physical thickness"),Wood.Dims.Y,1);
                        TestTrue(TEXT("Board pitch near 10 cm"),FMath::Abs(Wood.Cell.X-10.)<1.);
                        const FERCellId Cut{Board,Wood.Dims.X/2,0,Wood.Dims.Z/2};
                        const FVector StartPoint=Map->GetActorTransform().TransformPosition(Cells.GetCellCenter(Cut));
                        const FVector Along=Map->GetActorTransform().TransformVectorNoScale(
                            Wood.Transform.TransformVectorNoScale(FVector::ForwardVector));
                        TMap<FERCellId,float> CutBoard;
                        CutBoard.Add(Cut,TNumericLimits<float>::Max());
                        Map->ApplyCellBatch(CutBoard);
                        FHitResult Side;
                        if(TestTrue(TEXT("Broken board has an exposed edge"),World->LineTraceSingleByChannel(
                            Side,StartPoint,StartPoint+Along*Wood.Cell.X,ECC_Visibility)))
                        {
                            FERCellId Contact;
                            TestTrue(TEXT("Board fracture leaves the regular grid"),FMath::Abs(Side.Distance-Wood.Cell.X*.5)>.001);
                            TestTrue(TEXT("Board edge resolves to adjacent wood"),Map->ResolveCell(Side,Contact) &&
                                Contact==FERCellId{Board,Cut.X+1,0,Cut.Z});
                        }
                        TestTrue(TEXT("Board collision matches rebuilt geometry"),Map->ValidateCells());
                        // Cut through both street-facing parapets and the deck at an
                        // abutment. A fixed duplicate would still block the opening.
                        for(const double Sign:{-1.,1.})
                        {
                            const FVector Top(500*Sign,640*Sign,720);
                            const FVector Bottom(Top.X,Top.Y,500);
                            FHitResult WallHit;
                            FERCellId WallCell;
                            if(!TestTrue(TEXT("Parapet resolves to breakable cells"),
                                World->LineTraceSingleByChannel(WallHit,Top,Bottom,ECC_Visibility) &&
                                Map->ResolveCell(WallHit,WallCell)))continue;
                            const auto& Wall=Cells.GetPanels()[WallCell.Panel];
                            TestTrue(TEXT("Low parapet is displaced brick supported by the deck"),
                                Wall.Material==EERBlockMaterial::Brick && Wall.bIrregularFracture && !Wall.bVoronoi &&
                                !Wall.bAnchorBottom && FMath::Abs(WallHit.ImpactPoint.Z-654.)<.1);
                            TMap<FERCellId,float> Opening;
                            for(int32 I=0;I<Cells.GetPanels().Num();++I)
                            {
                                const auto& Part=Cells.GetPanels()[I];
                                if(Part.Material!=EERBlockMaterial::Brick)continue;
                                for(int32 X=0;X<Part.Dims.X;++X)
                                    for(int32 Y=0;Y<Part.Dims.Y;++Y)
                                        for(int32 Z=0;Z<Part.Dims.Z;++Z)
                                        {
                                            const FERCellId Id{I,X,Y,Z};
                                            if((Cells.GetCellCenter(Id)-Top).Size2D()<55.)
                                                Opening.Add(Id,TNumericLimits<float>::Max());
                                        }
                            }
                            Map->ApplyCellBatch(Opening);
                            FHitResult BaseHit;
                            FERCellId BaseCell;
                            TestTrue(TEXT("Opening exposes fixed stone below the deck"),
                                World->LineTraceSingleByChannel(BaseHit,Top,Bottom,ECC_Visibility) &&
                                FMath::Abs(BaseHit.ImpactPoint.Z-554.)<.1 && !Map->ResolveCell(BaseHit,BaseCell));
                        }
                    }
                }
            }
            Mode->Set(Original,ECVF_SetByCode);
            if(TestTrue(TEXT("Rebuild deck for directional explosion"),Map->Regenerate()))
            {
                FERBlockExplosionProfile Blast;
                Blast.SectorForward=FVector::ForwardVector;
                Blast.SectorMinDot=.57;
                const FVector Origin(0,0,579);
                const auto& Cells=Map->GetCellWorld();
                int32 Front=0,Rear=0;
                AERBlockRoom::ApplyWorldExplosion(World,Origin,Blast);
                const auto& Slab=Cells.GetPanels()[Deck];
                for(int32 X=0;X<Slab.Dims.X;++X)
                    for(int32 Y=0;Y<Slab.Dims.Y;++Y)
                    {
                        const FERCellId Id{Deck,X,Y,Slab.Dims.Z-1};
                        const FVector Offset=Cells.GetCellCenter(Id)-Origin;
                        if(Offset.Size2D()>100. || Cells.IsAlive(Id))continue;
                        if(Offset.X>0)++Front;
                        if(Offset.X<0)++Rear;
                    }
                TestTrue(TEXT("Directional HE profile breaks floor in front"),Front>0);
                TestEqual(TEXT("Directional HE profile leaves rear floor intact"),Rear,0);
            }
        }
    }
    World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERAlleyGraphLayoutTest,"EclipseRecoil.Maps.TacticalPlan.AlleyGraphLayout",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERAlleyGraphLayoutTest::RunTest(const FString&)
{
    auto* Recipe=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),Recipe))return false;
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("Graph layout world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    auto* Map=World->SpawnActor<AERProceduralMap>();
    Map->LayoutConfig.TemplateAsset=Recipe;
    Map->LayoutConfig.ExpectedTeamSize=4;
    Map->LayoutConfig.Seed=308;
    Map->LayoutConfig.bAlleyGraphLayout=true;
    if(TestTrue(TEXT("Graph layout builds in the world"),Map->Regenerate()))
    {
        const auto& L=Map->GetLayout();
        TestTrue(TEXT("Starts and exits validate against collision"),ERProcedural::SpawnZonesClearInWorld(World,Map->GetActorTransform(),L));
        TestTrue(TEXT("Opposing starts are screened"),ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L));
        FBox2D Footprint(ForceInit);
        for(const auto& P:L.FlatGroundQuads)Footprint+=FVector2D(P);
        for(const auto& Piece:L.FixedPieces)
            for(const double X:{-50.,50.})for(const double Y:{-50.,50.})
                Footprint+=FVector2D(Piece.Transform.TransformPosition({X,Y,0}));
        const FVector2D Size=Footprint.GetSize()/100.;
        TestTrue(FString::Printf(TEXT("Compact footprint is near 114 by 135 m (%.1f by %.1f)"),Size.X,Size.Y),
            FMath::Abs(Size.X-114.)<=11.4 && FMath::Abs(Size.Y-135.)<=13.5);
        TestEqual(TEXT("All characterized links become passages"),L.TownStreetRoutes.Num()+L.TownInteriorRoutes.Num(),27);
        TestEqual(TEXT("The covered passage is retained"),L.TownInteriorRoutes.Num(),1);
        TestEqual(TEXT("The staggered junction contributes one crossing"),L.CrossingRoutes.Num(),1);
        for(const auto& Crossing:L.CrossingRoutes)
        {
            TestEqual(TEXT("The staggered junction has two internal turns"),Crossing.Num(),4);
            for(int32 I=1;I<Crossing.Num();++I)
            {
                FHitResult Hit;
                TestFalse(TEXT("Standing capsule clears the junction"),
                    World->SweepSingleByChannel(Hit,Crossing[I-1],Crossing[I],FQuat::Identity,ECC_Pawn,
                        FCollisionShape::MakeCapsule(34,92.5)));
            }
        }

        for(int32 I=0;I<L.RoomAccessRoutes.Num();++I)
        {
            const auto& Way=L.RoomAccessRoutes[I];
            for(int32 J=0;J<Way.Num();++J)
            {
                const FVector P=Way[J];
                FHitResult Hit;
                if(J>0 && FMath::IsNearlyEqual(P.Z,Way[J-1].Z))
                    TestFalse(FString::Printf(TEXT("Level segment on route %d is clear at %s"),I,*P.ToCompactString()),
                        World->SweepSingleByChannel(Hit,Way[J-1],P,FQuat::Identity,ECC_Pawn,
                            FCollisionShape::MakeCapsule(34,92.5)));
                const FVector Floor=P-FVector(0,0,100);
                const bool Supported=World->LineTraceSingleByChannel(Hit,Floor+FVector(0,0,5),Floor-FVector(0,0,5),ECC_Visibility);
                TestTrue(FString::Printf(TEXT("Route %d has physical support at %s"),I,*P.ToCompactString()),Supported);
            }
        }
        TestEqual(TEXT("Only roofed passages retain stairs"),L.StairRoutes.Num(),2);
        TArray<TArray<FVector>> Traversals=L.StairRoutes;
        for(const auto& Way : L.TownStreetRoutes)
            for(int32 I=1;I<Way.Num();++I)
            {
                const FVector Delta=Way[I]-Way[I-1];
                if(FMath::Abs(Delta.Z)<1. || Delta.Size2D()<200.)continue;
                const FVector Along=Delta.GetSafeNormal2D()*95.;
                Traversals.Add({Way[I-1]-Along,Way[I]+Along});
            }
        TestEqual(TEXT("Each of the 25 remaining links has a road ramp"),Traversals.Num()-L.StairRoutes.Num(),25);
        for(int32 I=0;I<Traversals.Num();++I)
        {
            const auto& Flight=Traversals[I];
            const FVector Along=(Flight.Last()-Flight[0]).GetSafeNormal2D();
            for(const bool Forward:{true,false})
            {
                const FVector Direction=Forward ? Along:-Along;
                const FVector End=Forward ? Flight.Last():Flight[0];
                const FVector Start=Forward ? Flight[0]:Flight.Last();
                auto* Walker=World->SpawnActor<AERCharacter>(Start,Direction.Rotation());
                if(!TestNotNull(TEXT("Character for flight test"),Walker))continue;
                auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
                Move->bRunPhysicsWithNoController=true;
                Move->SetMovementMode(MOVE_Walking);
                bool Reached=false,Climbed=false;
                for(int32 Tick=0;Tick<600 && !Reached && !Climbed;++Tick)
                {
                    Move->MoveAutonomous(0,1.f/60,0,Direction*Move->GetMaxAcceleration());
                    Climbed=Move->MovementMode==MOVE_Custom;
                    const FVector Remaining=End-Walker->GetActorLocation();
                    Reached=Move->IsMovingOnGround() && FMath::Abs(Remaining.Z)<22 && (Remaining|Direction)<25;
                }
                TestTrue(FString::Printf(TEXT("Grade change %d is walkable %s"),I,Forward ? TEXT("forward"):TEXT("backward")),Reached && !Climbed);
                Walker->Destroy();
            }
        }
        const FString Directory=FPaths::ProjectSavedDir()/TEXT("Testing/AlleysGraph");
        IFileManager::Get().MakeDirectory(*Directory,true);
        const auto Profile=ERTacticalPlan::ProfileFor(Recipe->Archetype,4,ERTacticalPlan::PlannedGrammar);
        FFileHelper::SaveStringToFile(PlannedTownDrawing(L,Profile),*(Directory/TEXT("blockout-world.json")));
    }
    World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    return true;
}

// Every generated template, each tested on a transient copy with the Planned family on.
struct FPlannedCase{const TCHAR* Id;const TCHAR* Asset;};
const FPlannedCase PlannedCases[]={{TEXT("town"),TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_Town")},
    {TEXT("alleys"),TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys")},
    {TEXT("ruins"),TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_Ruins")},
    {TEXT("central_building"),TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_CentralBuilding")},
    {TEXT("village"),TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_Village")},
    {TEXT("fire_training"),TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_FireTraining")},
    {TEXT("rocky"),TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_Rocky")}};

// Each generated template with the Planned family on: every match seed builds at every size from
// the elite its seed picks, within the area budget and the mandatory spawn screening that
// ERProcedural::Build enforces, the same twice, and the realized ground still has the plan's
// independent ways. -ERPlannedTemplates=town,alleys,ruins,central_building,village,fire_training,rocky,
// -ERPlannedSeeds=, -ERPlannedTeams=.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERTacticalPlanPlannedTest,"EclipseRecoil.Maps.TacticalPlan.Planned",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERTacticalPlanPlannedTest::RunTest(const FString&)
{
    FString Only;FParse::Value(FCommandLine::Get(),TEXT("ERPlannedTemplates="),Only,false);
    const int32 Seeds=IntegerFlag(TEXT("ERPlannedSeeds="),96);
    const auto Teams=IntegerList(TEXT("ERPlannedTeams="),TEXT("1,2,3,4,8,16"));
    auto Fingerprint=[](const FERProceduralLayout& L)
    {
        uint32 H=GetTypeHash(L.Panels.Num());H=HashCombine(H,GetTypeHash(L.FixedPieces.Num()));
        auto Mix=[&](FVector P){for(int32 I=0;I<3;++I)H=HashCombine(H,GetTypeHash(FMath::RoundToInt32(P[I]*10)));};
        Mix(L.ArenaSize);for(const auto& S:L.AlphaSpawns)Mix(S.GetLocation());for(const auto& P:L.Panels)Mix(P.Transform.GetLocation());for(const auto& P:L.FixedPieces)Mix(P.Transform.GetLocation());
        return H;
    };
    const FString Directory=PlanDirectory();IFileManager::Get().MakeDirectory(*Directory,true);
    bool bSaved=true;
    for(const FPlannedCase& Case:PlannedCases)
    {
        if(!Only.IsEmpty() && !Only.Contains(Case.Id))continue;
        auto* Plain=LoadObject<UERMapTemplate>(nullptr,Case.Asset);
        if(!TestNotNull(Case.Asset,Plain))continue;
        TestTrue(FString::Printf(TEXT("%s: planned archetype"),Case.Id),ERProcedural::PlannedArchetype(Plain->Archetype));
        TStrongObjectPtr<UERMapTemplate> Planned(DuplicateObject<UERMapTemplate>(Plain,GetTransientPackage()));
        Planned->PlannedFamily=true;
        const EERMapArchetype Archetype=Plain->Archetype;
        FString Csv=FString(TEXT("team,seed,built,arena_x_m,arena_y_m,area_m2,target_m2,fixed,panels,ladders,plan_signature,plan_disjoint,realized_disjoint,realized_upper,plan_ways,realized_plan_ways,rules\n"));
        for(int32 Team:Teams)
        {
            int32 Built=0,Tried=0;TSet<uint32> Signatures;
            for(int32 Seed=0;Seed<Seeds;++Seed)
            {
                FERProceduralConfig C;C.TemplateAsset=Planned.Get();C.ExpectedTeamSize=Team;C.Seed=Seed;FERBlockRoomConfig B;
                const FString Name=FString::Printf(TEXT("Planned %s %dv%d seed%d"),Case.Id,Team,Team,Seed);
                ++Tried;
                FERProceduralLayout L;
                if(!ERProcedural::Build(C,B,L)){AddError(Name+TEXT(" did not build"));Csv+=FString::Printf(TEXT("%d,%d,0\n"),Team,Seed);continue;}
                ++Built;
                TestTrue(*(Name+TEXT(": is planned")),L.FeatureNames.Contains(TEXT("Planned")));
                FERProceduralLayout Again;ERProcedural::Build(C,B,Again);
                TestEqual(*(Name+TEXT(": deterministic")),Fingerprint(Again),Fingerprint(L));
                const auto Profile=ERTacticalPlan::ProfileFor(Archetype,Team,ERTacticalPlan::PlannedGrammar);
                const auto PlanStats=ERTacticalPlan::Stats(L.TacticalPlan,Profile);
                const auto Policy=ERPlayability::PolicyFor(EERMapArchetype::UrbanTown,Team);
                const auto Graph=ERPlayability::BuildGraph(L,EERMapArchetype::UrbanTown,Policy);
                const auto Real=ERTacticalPlan::GraphStats(Graph);
                const auto Fit=ERTacticalPlan::Conformance(L.TacticalPlan,L.PlanNodePositions,L.PlanNodeAreas,Graph,Policy.MergeRadius*2);
                if(!TestTrue(*(Name+TEXT(": realized ground is the plan")),Fit.Conforms(L.FeatureNames.Contains(TEXT("Planned.Fields")))))
                    for(int32 I=0;I<Fit.Extra.Num();++I)
                    {
                        FString Walk;for(int32 E:Fit.ExtraWalks[I])Walk+=FString::Printf(TEXT(" %s[%s>%s]"),*Graph.Edges[E].Source,*Graph.Nodes[Graph.Edges[E].A].Position.ToCompactString(),*Graph.Nodes[Graph.Edges[E].B].Position.ToCompactString());
                        AddInfo(FString::Printf(TEXT("ER_PLANNED_EXTRA %s nodes %d-%d via%s"),*Name,Fit.Extra[I].X,Fit.Extra[I].Y,*Walk));
                    }
                if(Seed<6)
                {
                    // The report carries the same reading as a metric of its own.
                    const auto Report=ERPlayability::Analyze(L,C,ERPlayability::PolicyFor(Archetype,Team));const auto* Metric=Report.Find(TEXT("PLAN_CONFORMANCE"));
                    TestTrue(*(Name+TEXT(": PLAN_CONFORMANCE passes in the layout report")),Metric && Metric->Status==EERPlayabilityStatus::Pass);
                }
                Signatures.Add(L.TacticalPlan.Signature);
                if(Seed<12)FFileHelper::SaveStringToFile(PlannedTownDrawing(L,Profile),*(Directory/FString::Printf(TEXT("planned-%s-%dv%d-seed%d.json"),Case.Id,Team,Team,Seed)),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                FString Rules;for(const FName& Rule:L.TacticalPlan.Rules)Rules+=(Rules.IsEmpty() ? TEXT(""):TEXT("+"))+Rule.ToString();
                Csv+=FString::Printf(TEXT("%d,%d,1,%.1f,%.1f,%.0f,%.0f,%d,%d,%d,%08x,%d,%d,%d,%d,%d,%s\n"),Team,Seed,L.ArenaSize.X/100,L.ArenaSize.Y/100,
                    ERProcedural::PlayableAreaM2(L),ERProcedural::PlannedAreaM2(Team),L.FixedPieces.Num(),L.Panels.Num(),L.Ladders.Num(),
                    L.TacticalPlan.Signature,PlanStats.DisjointPaths,Real.DisjointPaths,Real.Upper,Fit.PlannedWays,Fit.RealizedWays,*Rules);
            }
            UE_LOG(LogTemp,Display,TEXT("ER_PLANNED template=%s team=%d built=%d/%d distinct_plans=%d archive=%d"),Case.Id,Team,Built,Tried,Signatures.Num(),
                ERPlanArchive::Elites(ERPlanArchive::FamilyFor(Archetype),Team).Num());
        }
        bSaved&=FFileHelper::SaveStringToFile(Csv,*(Directory/FString::Printf(TEXT("planned-%s.csv"),Case.Id)),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }
    return TestTrue(TEXT("planned tables saved"),bSaved);
}
// Every elite of the compiled archive (ERPlanArchive): it decodes to the plan the lab kept, and
// every template of its family builds it at its team size through ERProcedural::Build, as a match
// does, with the realized ground the plan's. Writes Saved/Testing/MapLab/archive-built.csv (with
// the template filter in its name when there is one), which `map-lab.py export` reads to leave out
// what did not build. -ERArchiveTemplates= (file ids, as
// -ERPlannedTemplates), -ERArchiveTeams=, -ERArchiveDrawings (one drawing per build, for the lab).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERTacticalPlanArchiveTest,"EclipseRecoil.Maps.TacticalPlan.Archive",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERTacticalPlanArchiveTest::RunTest(const FString&)
{
    FString Only;FParse::Value(FCommandLine::Get(),TEXT("ERArchiveTemplates="),Only,false);
    const auto Teams=IntegerList(TEXT("ERArchiveTeams="),TEXT("1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16"));
    const bool Drawings=FParse::Param(FCommandLine::Get(),TEXT("ERArchiveDrawings"));
    const FString Directory=FPaths::ProjectSavedDir()/TEXT("Testing/MapLab");
    IFileManager::Get().MakeDirectory(*(Directory/TEXT("archive")),true);
    FString Csv=TEXT("family,team,elite,signature,template,built,conforms\n");
    int32 Total=0;
    for(const FPlannedCase& Case:PlannedCases)
    {
        if(!Only.IsEmpty() && !Only.Contains(Case.Id))continue;
        auto* Plain=LoadObject<UERMapTemplate>(nullptr,Case.Asset);
        if(!TestNotNull(Case.Asset,Plain))continue;
        TStrongObjectPtr<UERMapTemplate> Planned(DuplicateObject<UERMapTemplate>(Plain,GetTransientPackage()));
        Planned->PlannedFamily=true;
        const EERMapArchetype Archetype=Plain->Archetype;const EERPlanFamily Family=ERPlanArchive::FamilyFor(Archetype);
        for(const int32 Team:Teams)
        {
            const auto Elites=ERPlanArchive::Elites(Family,Team);
            const auto Profile=ERTacticalPlan::ProfileFor(Archetype,Team,ERTacticalPlan::PlannedGrammar);
            int32 Built=0;
            for(int32 Index=0;Index<Elites.Num();++Index)
            {
                const FString Name=FString::Printf(TEXT("Archive %s %dv%d elite%d"),Case.Id,Team,Team,Index);
                FERTacticalPlan Plan;
                if(!TestTrue(*(Name+TEXT(": decodes")),ERTacticalPlan::Decode(ERPlanArchive::Genome(Elites[Index]),Profile,EERTemplateSymmetry::HalfTurn,Plan)))continue;
                TestEqual(*(Name+TEXT(": the lab's plan")),Plan.Signature,Elites[Index].Signature);
                Planned->PlannedElite=Index;
                // The seed follows the plan, not its index, so a re-export that moves the elite builds it alike.
                FERProceduralConfig C;C.TemplateAsset=Planned.Get();C.ExpectedTeamSize=Team;C.Seed=int32(Elites[Index].Signature&0x7fffffffu);FERBlockRoomConfig B;
                FERProceduralLayout L;
                const bool Ok=ERProcedural::Build(C,B,L) && L.FeatureNames.Contains(TEXT("Planned")) && L.TacticalPlan.Signature==Elites[Index].Signature;
                const bool Conforms=Ok && ERProcedural::PlannedConforms(L,Archetype,Team);
                TestTrue(*(Name+TEXT(": builds")),Ok);
                if(Ok)TestTrue(*(Name+TEXT(": realized ground is the plan")),Conforms);
                Built+=Ok && Conforms;++Total;
                Csv+=FString::Printf(TEXT("%s,%d,%d,%08x,%s,%d,%d\n"),ERPlanArchive::FamilyName(Family),Team,Index,Elites[Index].Signature,Case.Id,Ok ? 1:0,Conforms ? 1:0);
                if(Ok && Drawings)FFileHelper::SaveStringToFile(PlannedTownDrawing(L,Profile),*(Directory/TEXT("archive")/FString::Printf(TEXT("planned-%s-%dv%d-seed%d.json"),Case.Id,Team,Team,Index)),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            }
            UE_LOG(LogTemp,Display,TEXT("ER_ARCHIVE template=%s team=%d built=%d/%d"),Case.Id,Team,Built,Elites.Num());
        }
    }
    TestTrue(TEXT("archive holds elites"),Total>0);
    // One table per template filter, so runs over different templates can go side by side.
    const FString Table=Only.IsEmpty() ? FString(TEXT("archive-built.csv")):FString::Printf(TEXT("archive-built-%s.csv"),*Only.Replace(TEXT(","),TEXT("-")));
    return TestTrue(TEXT("archive table saved"),FFileHelper::SaveStringToFile(Csv,*(Directory/Table),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERDistrictRuntimeTest,"EclipseRecoil.Maps.TacticalPlan.DistrictRuntime",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERDistrictRuntimeTest::RunTest(const FString&)
{
    auto* Recipe=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),Recipe))return false;
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    auto* Map=World->SpawnActor<AERProceduralMap>();
    Map->LayoutConfig.TemplateAsset=Recipe;
    for(int32 Team=2;Team<=8;++Team)
    {
        Map->LayoutConfig.ExpectedTeamSize=Team;
        TSet<int32> Areas;
        for(int32 Sample=0;Sample<24;++Sample)
        {
            FERProceduralConfig Study=Map->LayoutConfig;
            Study.Seed=Sample%2 ? -Sample:Sample;
            FERProceduralLayout Candidate;
            if(!TestTrue(FString::Printf(TEXT("District team %d seed %d"),Team,Study.Seed),
                ERProcedural::Build(Study,FERBlockRoomConfig(),Candidate)))continue;
            const double Area=ERProcedural::PlayableAreaM2(Candidate);
            Areas.Add(FMath::RoundToInt32(Area));
            TestTrue(TEXT("Seed respects area budget"),FMath::Abs(Area-Team*1300.)<=Team*130.);
            TestTrue(TEXT("Both spawn banks"),Candidate.AlphaSpawns.Num()>=Team && Candidate.OmegaSpawns.Num()>=Team);
        }
        TestTrue(TEXT("Different seeds change the footprint"),Areas.Num()>1);
        Map->LayoutConfig.Seed=616;
        if(!TestTrue(FString::Printf(TEXT("Regenerate %dv%d"),Team,Team),Map->Regenerate()))continue;
        const auto& L=Map->GetLayout();
        TestTrue(TEXT("Default district generator"),L.FeatureNames.Contains(TEXT("Alleys.DistrictGraph")));
        TestEqual(TEXT("Paired stair halls"),L.StairRoutes.Num(),Team<6 ? 2:Team<8 ? 4:6);
        const double Target=ERProcedural::TargetAreaM2(Team,Recipe->Archetype);
        TestTrue(TEXT("District area"),FMath::Abs(ERProcedural::PlayableAreaM2(L)-Target)<=Target*.1);
        for(const double Z:{0.,569.})
        {
            FHitResult Hit;
            TestTrue(TEXT("Seed 616 stacked floors"),World->LineTraceSingleByChannel(Hit,{1105,5,Z+20},{1105,5,Z-20},ECC_Visibility));
        }
        const auto& Patrol=L.Routes[1];
        for(int32 I=0;I<Patrol.Num();++I)
        {
            FHitResult Hit;
            const FVector A=Patrol[I],B=Patrol[(I+1)%Patrol.Num()];
            const bool Blocked=World->SweepSingleByChannel(Hit,A,B,FQuat::Identity,ECC_Pawn,FCollisionShape::MakeCapsule(34,92.5));
            TestFalse(FString::Printf(TEXT("Patrol %s to %s"),*A.ToString(),*B.ToString()),Blocked);
        }
        for(const auto* Paths:{&L.StairRoutes,&L.GroundRoutes})
        {
            if(Paths->IsEmpty())continue;
            const auto& Route=(*Paths)[0];
            const FVector Start=Route[0],End=Route.Last(),Direction=(End-Start).GetSafeNormal2D();
            auto* Walker=World->SpawnActor<AERCharacter>(Start,Direction.Rotation());
            if(!TestNotNull(TEXT("District walker"),Walker))continue;
            auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
            Move->bRunPhysicsWithNoController=true;
            Move->SetMovementMode(MOVE_Walking);
            int32 TargetIndex=1;
            for(int32 Tick=0;Tick<1000 && Route.IsValidIndex(TargetIndex);++Tick)
            {
                const FVector Delta=Route[TargetIndex]-Walker->GetActorLocation();
                if(Delta.Size2D()<25.){++TargetIndex;continue;}
                Move->MoveAutonomous(0,1.f/60,0,Delta.GetSafeNormal2D()*Move->GetMaxAcceleration());
                if(Move->MovementMode==MOVE_Custom)break;
            }
            TestTrue(FString::Printf(TEXT("Walk from %s to %s, ended at %s"),*Start.ToString(),*End.ToString(),*Walker->GetActorLocation().ToString()),
                FVector::Dist(End,Walker->GetActorLocation())<45. && Move->IsMovingOnGround());
            Walker->Destroy();
        }
    }
    World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    return !HasAnyErrors();
}
#endif
