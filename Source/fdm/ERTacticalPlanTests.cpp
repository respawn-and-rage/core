#include "ERTacticalPlan.h"
#include "ERPlanArchive.h"
#include "ERMapPlayability.h"
#include "ERProceduralMap.h"
#include "HAL/FileManager.h"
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
