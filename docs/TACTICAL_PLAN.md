# Tactical plan

**Code:** `ERTacticalPlan.h/.cpp`, `ERPlanArchive.h/.cpp`, `ERPlanArchiveData.inl` (generated),
`ERPlannedTown.cpp`, `ERTacticalPlanTests.cpp`,
`ERProcedural::BuildPlanned` and the plan fields of `FERProceduralLayout` in `ERProceduralMap.h`.
[Map lab](#map-lab): `scripts/map-lab.py`, `scripts/maplab/`.

A tactical plan is the graph of a map drawn before any geometry: bases, exits, lanes, the middle,
chokes, raised rooms, lateral links and breaches. A seeded grammar rewrites one half, the template
symmetry gives the other, and hard graph rules accept or reject each rewrite. A builder then
realizes the plan with its kit, and [`PLAN_CONFORMANCE`](PROCEDURAL_MAP_PLAYABILITY.md#metrics)
checks that the walkable ground is the plan. The seed changes the plan, not only dimensions.

The [Planned family](maps/town.md#planned-family) builder realizes a plan for every generated
template (`ERProcedural::PlannedArchetype`: all but the legacy assembly), with the template's theme
and the [district style](maps/town.md#district-styles) of its reference radar family: corridors,
yards or open fields. With the family on, every seed (`ERProcedural::PlannedSeed`) plays an elite of
the [archive](#archive) for its template's style and team size, takes the street area budget
(`ERProcedural::PlannedAreaM2`, Town's density) in every template, and grammar 2 sizes its grid from
it.
`ERProcedural::PlannedKit` gives Town's street, alley and door
widths and storey height, and the shared defaults elsewhere. `UERMapTemplate::PlannedFamily`
defaults to `false` and is off in all seven shipped templates (`scripts/setup_planned_family_off.py`);
`scripts/setup_planned_family.py` turns it on in all of them.
Tests of a template's own families take the recipe with it off (`ERFamilyRecipe`), and the Planned
tests a transient copy with it on.

## Plan

Integer grid: `Col` across the arena, `Row` from the alpha base (negative) to the axis (0). A step
is 5 m of nominal walk.

- **Nodes** carry a role (`Base`, `Exit`, `Lane`, `Mid`, `Choke`, `Vantage`, `Connector`, `Plaza`), a level
  (`Ground`, `Upper`), a team half and a `Mate`, the symmetric twin. Under a half-turn the mate of
  an axis node at `Col` sits at `-Col`; under a reflection an axis node is its own mate.
- **Edges** carry a kind and an engagement band. `Street`, `Covered` (through a building) and
  `Alley` are walked on the ground, `Climb` reaches a raised room, `Breach` is boarded shut on the
  intact map, and `Overlook` is sight only. `Walkable()` excludes the last two. Streets of 6 steps
  or more are long lines and 3 or more mid range; alleys of 4 or more are mid range; covered
  passages and climbs are close.

`ERTacticalPlan::ProfileFor` sizes the grid from `ERProcedural::TargetAreaM2` (grammar 2 from
`PlannedAreaM2`), deeper than wide,
with at most 8 rows and 4 columns. Larger teams get more rewrites, more exits, raised rooms and
breaches, and a long line once the half is 40 m deep.

`FERPlanProfile::Grammar` selects the grammar. Grammar 1 is the one above. Grammar 2
(`ERTacticalPlan::PlannedGrammar`, which Planned Town realizes) halves the column pitch, up to 8
columns, up to 12v12 (beyond it Planned Town cannot hold the open-ground budget inside 240 m on
narrow blocks), allows one more exit and `1 + Team/6` plazas, and appends `AddPlaza` and `StraightLane` to
the rules, so grammar 1 keeps its weights and its random stream. The [map lab](#map-lab) measures
both grammars against the reference radars.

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
| `AddPlaza` | Grammar 2: a junction of three or more ways halfway to the axis becomes a plaza, an open court |
| `StraightLane` | Grammar 2: an exit straight ahead of the base and a street or passage to the centre of the axis |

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
`BuildPlanned` rejects a layout that does not conform, read both with the street district's policy
and with the template's own, which the report uses (`ERProcedural::PlannedConforms`).

## Map lab

`scripts/map-lab.py` works on plans outside Unreal, in seconds. `scripts/maplab/plan.py` is a port
of `ERTacticalPlan.cpp`: same integer RNG, same rules in the same order, the engine's unstable sort,
the same hard rules, embedding, Weisfeiler–Lehman signature and statistics. For a seed it makes the
plan the game makes. **Change both together:** `parity` fails on any difference.

```sh
python3 scripts/map-lab.py parity                       # every row of plans.csv and every JSON plan
python3 scripts/map-lab.py evolve --team 3               # Town 3v3, half-turn
python3 scripts/map-lab.py evolve --team 8 --symmetry mirror --iterations 20000
```

`evolve` runs MAP-Elites and writes `Saved/Testing/MapLab/<Profile>-<symmetry>/archive.json` and an
`index.html` that draws every elite. A genome is a game seed (or a fresh axiom) plus genes, each a
rule name and its own RNG seed; decoding replays the genes on the alpha half and drops a rewrite
that does not apply or breaks a rule, as `Generate` does. Only plans that pass `Validate` enter, and
only plans the Planned builder can lay in the template's style (`builder.py`, a port of
`FPlannedGrid::Fit`, `Open` and the pitch solve's first check): Fit must separate every pair of
unrelated parts, and outside open fields the ways alone, at the smallest pitch, must stay within the
budget's slack; open fields must hold their smallest field (`field_share`: the field, rooms, ring,
outcrops and steps of `FieldRocks`, painted at 25 cm, with the widest ring and densest lattice).
Spawn screening is not ported: the `Archive` test drops the elites whose spawns a street's middle
can see. Each elite also keeps its `replay`, the genome cut to the genes that applied: a gene
draws from its own seed and one that does not apply changes nothing, so the cut genome decodes to the
same plan. `--team` takes a size, a list or a range (`1-16`).

- **Cells** combine independent ways, raised-room pairs, the share of walk length in long lines and
  cycles per node (`DESCRIPTORS` in `elites.py`). Each cell keeps its best plan.
- **Score** (`elites.playability`) mixes graph proxies: a lateral way slightly longer than the
  direct one, walks within the lateral bound, exits reaching the axis in comparable time, junctions
  per walk length, no corridor over 30 m, and close, mid and long fights present. Uncalibrated.
- The search starts from the game's own plans for the first `--baseline-seeds` seeds, so in every
  cell they reach the archive scores at least as well; `baseline_better` in `ER_MAP_LAB_ARCHIVE`
  counts the cells where it does not, and must be 0.

### Archive

The game plays the lab's elites. `python3 scripts/map-lab.py export` takes, for each builder style and
team size 1 to 16, the archive of the style's lab template (`FAMILY_TEMPLATE`: Town, Village, Rocky),
its best `--per-archive` elites (32) by score, and writes their replay genomes and plan signatures to
`Source/fdm/ERPlanArchiveData.inl`, ordered by descriptor cell. With the `Archive` test's tables
(`Saved/Testing/MapLab/archive-built*.csv`) it keeps only elites the test built on every template of
their style, so the loop is: `evolve`, `export --per-archive 64 --built ''` (candidates), compile,
run `Archive`, `export`, compile, run `Archive` again.

`ERPlanArchive` reads the table: `FamilyFor` maps an archetype to its style (`EERPlanFamily`, as
`raster.STYLE`), `Elites` gives one style and size, `Genome` rebuilds a genome, and
`ERTacticalPlan::Decode` replays it with the shared grammar (`GenerateHalf` for a game seed, `Axiom`
otherwise). `BuildPlannedTry` takes elite `ERPlanArchive::Pick(count, seed, try)`, a hash of the seed
plus the try, checks the decoded signature against the table and rejects on any difference; the next
try takes the next elite. A size without elites falls back to `Generate` on the seed.
`UERMapTemplate::PlannedElite` forces one elite, for the test.

### Reference radars

`scripts/maplab/references.json` lists radar overviews of CS:GO maps (source URL, mode), the
templates each one inspires, and the excluded ones with a reason. The images are third-party art:
they stay in the ignored `Saved/References/Radars/`, are never committed, published or imported,
and give **traits only**, never a layout.

```sh
python3 scripts/map-lab.py radars      # traits.json and an overlay per radar
python3 scripts/map-lab.py families    # families of references, templates among them
python3 scripts/map-lab.py calibrate   # lab drawings against the Planned test's layouts
```

`radar.py` reads each radar at 150×150 cells: walkable floor (a third of the way from the surround to
the median floor), blocks (enclosed holes as dark as the surround; smaller or textured holes are
floor under cover), corridor widths, and a skeleton graph. Spawns are the T and CT ring icons, or
the two largest green zones on flat radars. A base zone is every skeleton node within a quarter of
the spawn-to-spawn walk. Traits are scale-free, since radars share no scale: independent ways,
walk over straight distance, cycles, block and open shares, width, compactness, height contrast.
The overlays in `Saved/Testing/MapLab/references/` show what was read; the reading is approximate.

`families.py` z-scores the traits, clusters them (average linkage, deterministic) and reports, per
template, the spread of its references, the nearest templates and the closest unused maps.

`raster.py` holds the one measurement shared by radars and plans: a 150×150 walkable mask read with
PIL (shape traits), a plan drawn at radar scale (streets 6 m, covered passages 3.5 m, alleys 2.5 m,
base court 10 m, held middle 8 m) in the template's builder style (`STYLE`), and a built layout read
from the `Planned` test's drawing data (arena
floor minus fixed boxes standing past chest height; wall panels stay floor). A built layout is drawn
four times finer and then read as a radar is (`radar.as_radar`: box average, median, the floor
threshold, small holes kept as floor), so a wall thinner than a cell reads as floor on both. Grammar 2
plans are drawn on the Planned builder's grid: its column pitch per team size (`PLANNED_PITCH_M`), its
row pitch rule, and its shops as a band of floor along each street, alley and covered passage
(`PLANNED_SHOP_M`), per style. The band is a stand-in for the shops' area only: built shops are deeper
and narrower, so the lab draws ways wider and outlines smoother than the builds. Yards draw their
ways three quarters wide, fill every block the ways enclose and spread the rows (`ROW_SPREAD`); open
fields draw the area-minimal ellipse round every way, at the pitch whose field less the base rings
holds the budget. `python3 scripts/map-lab.py calibrate [--dir]` compares each drawn plan with the
layout the test built from it, per style, and prints the pitch and the band depth again; refit the
tables when the builder moves.

When `traits.json` and `families.json` exist, `evolve` scores each plan half on the graph proxies and
half on its **resemblance** to a radar family: the mean Gaussian closeness of its traits to the
family medians, over the family's robust spread (`families.RESEMBLANCE`). The radars decide the
families; a template's references only point at the one it resembles (`--family` names another,
`--resemblance-weight` sets the share, `--no-resemblance` drops it). `merged` in `references.json`
plans one template as another: Ruins is planned as Alleys, whose references hold Aztec, Ancient and
Anubis, while the game still ships Ruins. The archive page draws every elite as the lab
measures it, beside its graph, and lists family and archive medians per trait. Offspring are
evaluated in parallel batches; the archive depends on `--seed` and the batch size only.

## Not covered

The grammar has no `Overlook` rule, and the plan's bands and steps are nominal: the realized walk
lengths follow the builder's pitch. Conformance reads the recorded routes, not free movement over
open ground beside them. Neither stage measures balance, and the map lab score is a graph proxy.

## Verify

`EclipseRecoil.Maps.TacticalPlan.*`:

- `Determinism` and `Symmetry`: same bytes for the same seed; mates and edges mirrored.
- `Constraints`: 516 seeds at every size, both symmetries and both grammars meet every rule; writes
  `Saved/Testing/TacticalPlans/plans.csv`, `plan-variety.csv` and JSON plans, with a `-g2` suffix
  for grammar 2.
- `TownBaseline`: signatures of the hand-drawn Town families, `town-baseline*.csv`.
- `Conformance`: a hand-made plan against conforming, blocked, short-cut and unmatched graphs.
- `Planned`: every generated template, each with the flag on a transient copy. Every seed must
  build from the elite it picks, be deterministic, conform, and pass `PLAN_CONFORMANCE` in the
  layout report. `-ERPlannedTemplates=`
  (`town,alleys,ruins,central_building,village,fire_training,rocky`), `-ERPlannedSeeds=` (96) and
  `-ERPlannedTeams=` (`1,2,3,4,8,16`) set the
  sample; it writes `planned-<template>.csv` and, for the first Planned seeds,
  `planned-<template>-<size>-seed<n>.json` drawing data.
- `Archive`: every elite of `ERPlanArchiveData.inl` decodes to its signature and builds on every
  template of its style at its size, through `ERProcedural::Build` with the elite forced, and conforms.
  `-ERArchiveTemplates=`, `-ERArchiveTeams=` (1 to 16) and `-ERArchiveDrawings` (drawing data per
  build in `Saved/Testing/MapLab/archive/`); writes `archive-built.csv` for `export`.

`python3 scripts/map-lab.py parity` after any change to `ERTacticalPlan.cpp` or `scripts/maplab/`,
on a `plans.csv` the `Constraints` test wrote from the current C++.

These are graph and geometry checks on Mac, not playtests.
