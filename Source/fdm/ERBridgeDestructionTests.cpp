#include "ERAlleyDestruction.h"
#include "ERProceduralMap.h"
#include "ERScopedTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
int32 CutBox(AERProceduralMap* Map,const FBox& Box)
{
    int32 Count=0;
    for(int32 P=0;P<Map->GetCellWorld().GetPanels().Num();++P)
        if(Map->GetCellWorld().GetPanels()[P].Bounds.Intersect(Box))Count+=ERAlleyDestruction::Cut(Map,P,Box);
    return Count;
}
void SettleSupport(AERProceduralMap* Map)
{
    Map->RequestSupportCheck();
    for(int32 I=0;I<2000 && Map->IsSupportPending();++I)Map->StepSupport();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERBridgeDestructionTest,"EclipseRecoil.Destruction.Bridges",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERBridgeDestructionTest::RunTest(const FString&)
{
    FERScopedTestWorld Fixture;
    auto* World=Fixture.Get();if(!World)return false;
    const FCollisionQueryParams Q(SCENE_QUERY_STAT(ERBridgeDestruction),false);
    // The sizing flags narrow the run, so separate processes can share the cases.
    FString Only;int32 OnlyTeam=0;
    FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanTemplates="),Only,false);
    FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanTeamSize="),OnlyTeam);
    for(const TCHAR* Id:{TEXT("Ramelle"),TEXT("Ruins")})
    {
        if(!Only.IsEmpty() && !Only.Contains(Id))continue;
        auto* T=LoadObject<UERMapTemplate>(nullptr,*(FString(TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_"))+Id));
        if(!TestNotNull(Id,T))return false;
        const bool Covered=T->Archetype==EERMapArchetype::Ramelle;
        for(int32 Team:{1,2,3,4})for(int32 Seed:{42,73,7919})
        {
            if(OnlyTeam>0 && Team!=OnlyTeam)continue;
            const FString Label=FString::Printf(TEXT("%s %dv%d seed %d: "),Id,Team,Team,Seed);
            auto* Map=World->SpawnActor<AERProceduralMap>();
            Map->LayoutConfig.TemplateAsset=T;Map->LayoutConfig.ExpectedTeamSize=Team;Map->LayoutConfig.Seed=Seed;Map->bCeilings=false;
            if(!TestTrue(Label+TEXT("generation"),Map->Regenerate())){Map->Destroy();continue;}
            const auto& Cells=Map->GetCellWorld();
            const uint32 Digest=Map->GetStateDigest();
            // Anything without support would drop at the first shot fired on the map.
            FERCellSupport Graph;
            if(TestTrue(Label+TEXT("support graph"),Graph.Build(Cells,Map->Collapse.GroundAnchors,Map->Collapse.GroundZ)))
            {
                auto Reference=Graph;
                TArray<TArray<FERCellId>> Expected,Actual;
                Reference.EvaluateReference(Cells,Expected);Graph.Evaluate(Cells,Actual);
                TestTrue(Label+TEXT("both evaluators agree"),Actual==Expected);
                for(const auto& Group:Actual)
                {
                    const auto& Part=Cells.GetPanels()[Group[0].Panel];
                    AddError(FString::Printf(TEXT("%sunsupported on the intact map: %d cells, material %d, size %s at %s"),*Label,
                        Group.Num(),int32(Part.Material),*Part.Size.ToString(),*Cells.GetCellCenter(Group[0]).ToString()));
                }
            }
            const auto& L=Map->GetLayout();
            const auto& Bridges=Covered ? L.CrossingRoutes:L.RooftopRoutes;
            if(!TestFalse(Label+TEXT("has bridges"),Bridges.IsEmpty())){Map->Destroy();continue;}
            for(const auto& Route:Bridges)
            {
                const FVector From=Covered ? Route[0]:Route[2],To=Covered ? Route.Last():Route[3];
                const FVector Mid=(From+To)*.5-FVector(0,0,100),Along=(To-From).GetSafeNormal(),Side(-Along.Y,Along.X,0);
                const auto Resolves=[&](FVector A,FVector B,EERBlockMaterial Material)
                {
                    FHitResult Hit;FERCellId Cell;
                    return World->LineTraceSingleByChannel(Hit,A,B,ECC_Visibility,Q) && Map->ResolveCell(Hit,Cell) &&
                        Cells.GetPanels()[Cell.Panel].Material==Material;
                };
                TestTrue(Label+TEXT("the deck is made of damage cells"),Resolves(Mid+FVector(3,3,60),Mid+FVector(3,3,-15),
                    Covered ? EERBlockMaterial::Brick:EERBlockMaterial::Wood));
                for(double Edge:{-1.,1.})
                    TestTrue(Label+TEXT("both parapets are damage cells"),Resolves(Mid+Along*3+FVector(0,0,45),
                        Mid+Along*3+Side*(Edge*260)+FVector(0,0,45),EERBlockMaterial::Brick));
                if(Covered)for(double Edge:{-1.,1.})
                    TestTrue(Label+TEXT("both roof slopes are damage cells"),Resolves(Mid+Along*3+Side*(Edge*90)+FVector(0,0,200),
                        Mid+Along*3+Side*(Edge*90)+FVector(0,0,420),EERBlockMaterial::Wood));
            }
            const auto& Route=Bridges[0];
            const FVector From=Covered ? Route[0]:Route[2],To=Covered ? Route.Last():Route[3];
            const FVector Mid=(From+To)*.5-FVector(0,0,100),Along=(To-From).GetSafeNormal(),Side(-Along.Y,Along.X,0);
            const auto CellAt=[&](FVector A,FVector B)
            {
                FHitResult Hit;FERCellId Cell;
                if(World->LineTraceSingleByChannel(Hit,A,B,ECC_Visibility,Q))Map->ResolveCell(Hit,Cell);
                return Cell;
            };
            const FERCellId Floor=CellAt(Mid+FVector(3,3,60),Mid+FVector(3,3,-15));
            if(Covered)
            {
                const FERCellId Roof=CellAt(Mid+Side*90+Along*3+FVector(0,0,200),Mid+Side*90+Along*3+FVector(0,0,420));
                TestTrue(Label+TEXT("posts can be cut"),CutBox(Map,FBox(Mid+FVector(-200,-450,110),Mid+FVector(200,450,240)))>0);
                TestTrue(Label+TEXT("the roof outlives the cut itself"),Cells.IsAlive(Roof));
                // One eave also lies on the balcony of the house beside the approach.
                for(int32 P=0;P<Cells.GetPanels().Num();++P)
                    if(Cells.GetPanels()[P].bSpan && Cells.GetPanels()[P].Material==EERBlockMaterial::Wood)
                        ERAlleyDestruction::Cut(Map,P,Cells.GetPanels()[P].Bounds);
                SettleSupport(Map);
                TestFalse(Label+TEXT("the roof falls without its posts and the balcony"),Cells.IsAlive(Roof));
                TestTrue(Label+TEXT("the deck does not depend on the posts"),Cells.IsAlive(Floor));
            }
            for(int32 Blast=0;Blast<12 && Cells.IsAlive(Floor);++Blast)
                AERBlockRoom::ApplyWorldExplosion(World,Mid+FVector(3,3,25),100,200);
            TestFalse(Label+TEXT("explosives open the deck"),Cells.IsAlive(Floor));
            // Sever deck and parapets near both banks. The middle has nothing left to hold it.
            TestTrue(Label+TEXT("regeneration"),Map->Regenerate());
            TestEqual(Label+TEXT("regeneration restores the bridges"),Map->GetStateDigest(),Digest);
            const auto Slice=[&](double At)
            {
                TMap<FERCellId,float> Damage;
                for(int32 P=0;P<Cells.GetPanels().Num();++P)
                {
                    const auto& Panel=Cells.GetPanels()[P];
                    if(FVector::Dist2D(Panel.Bounds.GetCenter(),Mid)>300 || Panel.Bounds.Max.Z>Mid.Z+120)continue;
                    for(int32 Z=0;Z<Panel.Dims.Z;++Z)for(int32 Y=0;Y<Panel.Dims.Y;++Y)for(int32 X=0;X<Panel.Dims.X;++X)
                    {
                        const FERCellId Cell{P,X,Y,Z};
                        if(Cells.IsAlive(Cell) && FMath::Abs(FVector::DotProduct(Cells.GetCellCenter(Cell)-Mid,Along)-At)<12)
                            Damage.Add(Cell,Cells.GetHealth(Cell)+1);
                    }
                }
                Map->ApplyCellBatch(Damage);
                return Damage.Num();
            };
            TestTrue(Label+TEXT("first cut across the span"),Slice(-170)>0);
            SettleSupport(Map);
            TestTrue(Label+TEXT("one bank still holds the span"),Cells.IsAlive(Floor));
            TestTrue(Label+TEXT("second cut across the span"),Slice(170)>0);
            if(!Covered)
            {
                SettleSupport(Map);
                TestFalse(Label+TEXT("the severed span falls into the canal"),Cells.IsAlive(Floor));
            }
            else
            {
                // The roof ties the middle to the banks until its posts go too.
                CutBox(Map,FBox(Mid+FVector(-200,-450,110),Mid+FVector(200,450,240)));
                SettleSupport(Map);
                TestFalse(Label+TEXT("the severed span falls into the river"),Cells.IsAlive(Floor));
            }
            TestTrue(Label+TEXT("valid cells after the collapse"),Map->ValidateCells());
            Map->Destroy();
        }
    }
    return true;
}
#endif
