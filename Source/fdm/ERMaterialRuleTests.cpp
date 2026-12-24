#include "ERMapTestTemplates.h"
#include "ERProceduralMap.h"
#include "ERScopedTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
// What looks like brick or timber breaks, on every map, and stands until something hits it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERMaterialRuleTest,"EclipseRecoil.Destruction.MaterialRule",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERMaterialRuleTest::RunTest(const FString&)
{
    FERScopedTestWorld Fixture;
    auto* World=Fixture.Get();if(!World)return false;
    int32 OnlyTeam=0;FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanTeamSize="),OnlyTeam);
    // The flag widens the seed bank for a sweep.
    TArray<int32> Seeds{42,73,7919};int32 Extra=0;
    FParse::Value(FCommandLine::Get(),TEXT("ERMaterialRuleSeeds="),Extra);
    for(int32 I=0;I<Extra;++I)Seeds.AddUnique(1+I*977);
    for(const auto& Id:ERMapTestTemplates())
    {
        auto* T=LoadObject<UERMapTemplate>(nullptr,*(TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_")+Id));
        if(!TestNotNull(*Id,T))return false;
        for(int32 Team:{2,4,8})for(const int32 Seed:Seeds)
        {
            if(OnlyTeam>0 && Team!=OnlyTeam)continue;
            const FString Label=FString::Printf(TEXT("%s %dv%d seed %d: "),*Id,Team,Team,Seed);
            auto* Map=World->SpawnActor<AERProceduralMap>();
            Map->LayoutConfig.TemplateAsset=T;Map->LayoutConfig.ExpectedTeamSize=Team;Map->LayoutConfig.Seed=Seed;
            const double Start=FPlatformTime::Seconds();
            if(!TestTrue(Label+TEXT("generation"),Map->Regenerate())){Map->Destroy();continue;}
            const double Built=FPlatformTime::Seconds();
            const auto& Cells=Map->GetCellWorld();
            int32 Fixed=0;
            for(const auto& Piece:Map->GetLayout().FixedPieces)
            {
                if((Piece.Material!=EERBlockMaterial::Brick && Piece.Material!=EERBlockMaterial::Wood) || Piece.CollisionOnly || Piece.PawnBarrier)continue;
                if(++Fixed<=3)AddError(FString::Printf(TEXT("%sfixed %s of %s at %s"),*Label,Piece.Material==EERBlockMaterial::Brick ? TEXT("brick"):TEXT("timber"),
                    *(Piece.Transform.GetScale3D()*100).ToCompactString(),*Piece.Transform.GetLocation().ToCompactString()));
            }
            // Anything without support would drop at the first shot fired on the map.
            FERCellSupport Graph;TArray<TArray<FERCellId>> Loose;
            if(TestTrue(Label+TEXT("support graph"),Graph.Build(Cells,Map->Collapse.GroundAnchors,Map->Collapse.GroundZ)))Graph.Evaluate(Cells,Loose);
            for(int32 I=0;I<FMath::Min(8,Loose.Num());++I)
            {
                const auto& Part=Cells.GetPanels()[Loose[I][0].Panel];
                AddError(FString::Printf(TEXT("%sunsupported on the intact map: %d cells, material %d %s, size %s at %s"),*Label,Loose[I].Num(),int32(Part.Material),
                    *Part.SkinName.ToString(),*Part.Size.ToCompactString(),*Cells.GetCellCenter(Loose[I][0]).ToCompactString()));
            }
            // The converted pieces close the panel list: joined members and whole boxes both break.
            int32 Joined=0,Whole=0;
            for(int32 P=Cells.GetPanels().Num()-1;P>=0 && (Joined<4 || Whole<4);--P)
            {
                const auto& Panel=Cells.GetPanels()[P];
                if(Panel.Material!=EERBlockMaterial::Brick && Panel.Material!=EERBlockMaterial::Wood)continue;
                int32& Count=Panel.SkinName==TEXT("ReleasedMembers") ? Joined:Whole;
                if(Count>=4)continue;
                FERCellId Cell{P,Panel.Dims.X/2,0,Panel.Dims.Z-1};
                while(Cell.X<Panel.Dims.X && !Cells.IsAlive(Cell))++Cell.X;
                if(!Cells.IsAlive(Cell))continue;
                ++Count;
                TMap<FERCellId,float> Damage;Damage.Add(Cell,100000);Map->ApplyCellBatch(Damage);
                TestFalse(Label+TEXT("brick and timber break"),Cells.IsAlive(Cell));
            }
            UE_LOG(LogTemp,Display,TEXT("ER_MATERIAL_RULE %s fixed=%d loose=%d panels=%d cells=%lld build_s=%.1f support_ms=%.0f"),*Label,Fixed,Loose.Num(),
                Cells.GetPanels().Num(),int64(Cells.GetCellCount()),Built-Start,Graph.BuildMs);
            Map->Destroy();
        }
    }
    return !HasAnyErrors();
}
#endif
