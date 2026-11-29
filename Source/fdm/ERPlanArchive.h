#pragma once
#include "CoreMinimal.h"
#include "ERMapTemplate.h"
#include "ERTacticalPlan.h"

// The map lab's elite plans, compiled into the game: per builder family and team size, the plans
// MAP-Elites kept (scripts/map-lab.py evolve) that every template of the family builds (the
// TacticalPlan.Archive test), written by `map-lab.py export` to ERPlanArchiveData.inl.
// A Planned match seed picks one of them; see docs/TACTICAL_PLAN.md#archive.

// The Planned builder's district styles (ERPlannedTown.cpp StyleFor), one reference family each.
enum class EERPlanFamily : uint8 { Corridors, Yards, Open };

struct FERPlanElite
{
    EERPlanFamily Family=EERPlanFamily::Corridors;
    int32 Team=0;
    uint32 Signature=0;     // Of the decoded plan: the game and the lab decode alike.
    int32 GameSeed=INDEX_NONE;
    uint32 Axiom=0;
    int32 FirstGene=0,Genes=0;
};

namespace ERPlanArchive
{
    EERPlanFamily FamilyFor(EERMapArchetype Archetype);
    const TCHAR* FamilyName(EERPlanFamily Family);
    // The family's elites at one team size, in archive order; empty when the lab kept none.
    TConstArrayView<FERPlanElite> Elites(EERPlanFamily Family,int32 Team);
    FERPlanGenome Genome(const FERPlanElite& Elite);
    // The elite a match seed plays at its PlanTry-th try (ERProcedural::BuildPlanned): seeds spread
    // over the whole archive and each further try takes the next elite.
    int32 Pick(int32 Count,int32 Seed,int32 PlanTry);
}
