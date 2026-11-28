# Tactical plan

**Code:** `ERTacticalPlan.h/.cpp`, `ERPlannedTown.cpp`, `ERTacticalPlanTests.cpp`,
`ERProcedural::BuildPlannedTown` and the plan fields of `FERProceduralLayout` in `ERProceduralMap.h`.

A tactical plan is the graph of a map drawn before any geometry: bases, exits, lanes, the middle,
chokes, raised rooms, lateral links and breaches. A seeded grammar rewrites one half, the template
symmetry gives the other, and hard graph rules accept or reject each rewrite. A builder then
realizes the plan with its kit, and [`PLAN_CONFORMANCE`](PROCEDURAL_MAP_PLAYABILITY.md#metrics)
checks that the walkable ground is the plan. The seed changes the plan, not only dimensions.

Town's [Planned family](maps/town.md#planned-family) is the only builder that realizes a plan.
`FERUrbanTownRecipe::PlannedFamily` defaults to `false` and `DA_Town` leaves it off, so shipped maps
do not use it; only the tests turn it on, on a transient copy of the recipe.

## Plan

Integer grid: `Col` across the arena, `Row` from the alpha base (negative) to the axis (0). A step
is 5 m of nominal walk.

- **Nodes** carry a role (`Base`, `Exit`, `Lane`, `Mid`, `Choke`, `Vantage`, `Connector`), a level
  (`Ground`, `Upper`), a team half and a `Mate`, the symmetric twin. Under a half-turn the mate of
  an axis node at `Col` sits at `-Col`; under a reflection an axis node is its own mate.
- **Edges** carry a kind and an engagement band. `Street`, `Covered` (through a building) and
  `Alley` are walked on the ground, `Climb` reaches a raised room, `Breach` is boarded shut on the
  intact map, and `Overlook` is sight only. `Walkable()` excludes the last two. Streets of 6 steps
  or more are long lines and 3 or more mid range; alleys of 4 or more are mid range; covered
  passages and climbs are close.

`ERTacticalPlan::ProfileFor` sizes the grid from `ERProcedural::TargetAreaM2`, deeper than wide,
with at most 8 rows and 4 columns. Larger teams get more rewrites, more exits, raised rooms and
breaches, and a long line once the half is 40 m deep.

## Grammar

The axiom is a base, two exits either side of the centre line and two lanes to the axis. Each
attempt draws a rewrite count from the profile and picks weighted rules on the alpha half:

| Rule | Effect |
| --- | --- |
| `SplitLane` | A new exit and lane: to a new crossing of the axis, or to the nearest one |
| `ForkLane` | A lane branches sideways and rejoins through an alley and a passage: a flank loop |
| `InsertChoke` | A narrow point on a lane |
| `AddConnector` | A covered passage or alley between two neighbouring lanes at one row |
| `AttachVantage` | A raised room in the block between two lane nodes of one row, a ladder up from each |
| `AddBreach` | A boarded link between lanes, away from the bases |
| `ExpandMid` | The centre line becomes a held court with lateral entrances |
| `RetypeEdge` | A lane edge changes kind among street, covered passage and alley |

Every rewrite is mirrored and checked on the whole plan; a failing rewrite is dropped. Randomness is
an integer stream from `HashCombine(Seed,'PLAN')` and the attempt, separate from cosmetic RNG.

## Hard rules

`ERTacticalPlan::Validate` returns the first broken rule, or nothing:

- mates are an involution and every edge has its mirrored twin; no two nodes share a cell;
- ground edges never cross, and the plan routes on its grid (`Embed`);
- every node has at least two walkable ways, the base included;
- no overlook or breach touches a base or its exits, no breach within one row of a base, no raised
  room at a base exit;
- the bases are connected by at least `MinDisjointPaths` (2) vertex-disjoint paths, and the second
  cheapest walk is at most `MaxLateralRatio` (1.35) times the direct one;
- the final plan has a close engagement and, when the profile asks for it, a long line.

`Embed` routes every ground edge as a straight run or one bend along grid lines. No two routes share
a point or a unit segment except their own end nodes, mates are routed as mates, and the cells of
raised rooms stay solid.

`Signature` is a Weisfeiler–Lehman hash of roles, levels and edge kinds: equal for isomorphic plans.
`GraphSignature` and `GraphStats` read a realized graph the same way, with chains of plain waypoints
contracted, for comparison with the maps the families draw by hand.

## Conformance

`ERTacticalPlan::Conformance` reads a realized `FERTacticalGraph` against the plan. Each plan node is
matched to the graph node at its position in `FERProceduralLayout::PlanNodePositions` and owns every
graph node inside its area in `PlanNodeAreas` (a base court, a junction square). A walk out of a plan
node stops at the first other plan node it meets, including one whose area a long edge crosses with
no graph node inside it. The result lists plan nodes with no graph node, planned ways that cannot be
walked, unplanned joins with one walk each, and the independent ways between the bases.
`BuildPlannedTown` rejects a layout that does not conform; the report carries the same reading.

## Not covered

The grammar has no `Overlook` rule, and the plan's bands and steps are nominal: the realized walk
lengths follow the builder's pitch. Conformance reads the recorded routes, not free movement over
open ground beside them. Neither stage measures balance.

## Verify

`EclipseRecoil.Maps.TacticalPlan.*`:

- `Determinism` and `Symmetry`: same bytes for the same seed; mates and edges mirrored.
- `Constraints`: 516 seeds at every size and both symmetries meet every rule; writes
  `Saved/Testing/TacticalPlans/plans.csv`, `plan-variety.csv` and JSON plans.
- `TownBaseline`: signatures of the hand-drawn Town families, `town-baseline*.csv`.
- `Conformance`: a hand-made plan against conforming, blocked, short-cut and unmatched graphs.
- `PlannedTown`: Town with the flag on a transient recipe. Seeds outside the Planned family must keep
  the geometry built without the flag; Planned seeds must build, be deterministic, conform, and pass
  `PLAN_CONFORMANCE` in the layout report. `-ERTacticalPlanTownSeeds=` (96) and
  `-ERTacticalPlanTownTeams=` (`1,2,3,4,8,16`) set the sample; it writes `planned-town.csv` and, for
  the first Planned seeds, `planned-town-<size>-seed<n>.json` drawing data.

These are graph and geometry checks on Mac, not playtests.
