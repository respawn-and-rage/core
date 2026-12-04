#!/usr/bin/env python3
"""Build a standalone, original Alleys blockout from a measured overlap patch."""
import argparse
import json
import math
from dataclasses import dataclass
from pathlib import Path
import alleys_routes as routes


MATERIALS = {
    "Road": (.52, .43, .32),
    "Plaza": (.83, .69, .49),
    "Ramp": (.68, .55, .39),
    "Sandstone": (.73, .61, .46),
    "Trim": (.57, .46, .33),
}
MAX_OPEN_GRADE = .18


@dataclass(frozen=True)
class DistrictPlacement:
    street_width: float
    market_centres: tuple[float, float]
    terrace_offsets: tuple[float, float]
    court_offsets: tuple[float, float]


PLACEMENTS = {
    "standard": DistrictPlacement(7, (-46, 47), (4, 6), (8, -9)),
    "mercati": DistrictPlacement(6, (-49, 50), (3, 5), (11, -11)),
    "terrazze": DistrictPlacement(7.8, (-42, 43), (6, 3), (-10, 10)),
}


DISTRICT_GRAPHS = {
    "standard": ("open_alley", "open_alley"),
    "galleria": ("covered_shortcut", "open_alley"),
    "tetto": ("closed", "open_alley_with_roof_access"),
}


class Blockout:
    def __init__(self):
        self.lines = ["# Alleys surface pilot, Z-up, metres", "mtllib alleys-superfici.mtl"]
        self.vertex_count = 0
        self.runtime_half = []

    def slab(self, name, x0, x1, y0, y1, start, end, material, depth=.5, axis="x"):
        assert x0 < x1 and y0 < y1 and depth > 0
        heights = (start, end, end, start) if axis == "x" else (start, start, end, end)
        if y1 > 0:
            clipped_y = max(y0, 0)
            fraction = (clipped_y - y0) / (y1 - y0)
            low_left, low_right, high_right, high_left = heights
            values = (x0, x1, clipped_y, y1,
                      low_left + (high_left - low_left) * fraction,
                      low_right + (high_right - low_right) * fraction,
                      high_right, high_left, depth)
            self.runtime_half.append([name, material, *(round(value, 4) for value in values)])
        corners = list(zip((x0, x1, x1, x0), (y0, y0, y1, y1), heights))
        self.lines.extend((f"o {name}", f"usemtl {material}"))
        for drop in (0, depth):
            self.lines.extend(f"v {x:.4f} {y:.4f} {z - drop:.4f}" for x, y, z in corners)
        for face in ((1, 2, 3, 4), (8, 7, 6, 5), (1, 5, 6, 2),
                     (2, 6, 7, 3), (3, 7, 8, 4), (4, 8, 5, 1)):
            self.lines.append("f " + " ".join(str(self.vertex_count + index) for index in face))
        self.vertex_count += 8


def build(graph, full_map=False, placement=PLACEMENTS["standard"], district_graph="standard", seed=None):
    patch = next((p for p in graph["stacked_surfaces"]
                  if p["upper_open_within_5m_ratio"] >= .9 and p["area_m2"] >= 20), None)
    if patch is None:
        raise ValueError("The graph has no large stacked patch with an open upper surface")
    lower, upper = patch["lower"], patch["upper"]
    links = graph["connections"]
    if any({e["from"], e["to"]} == {lower, upper} for e in links):
        raise ValueError("False vertical connection")
    rise = patch["vertical_separation_m"]
    clearance = patch["typical_lower_clearance_m"]
    thickness = rise - clearance
    if thickness < .2 or clearance < 2.2:
        raise ValueError("Overlap measurements cannot fit the pilot deck and standing clearance")

    # Retain the measured area and rise in a new street/plaza arrangement.
    road_half = placement.street_width / 2
    deck_half = patch["area_m2"] / (4 * road_half)
    plaza_half = 9.5
    wall = .55
    street_rise = min(2.2, rise * .4)
    street_length = math.ceil(street_rise / MAX_OPEN_GRADE)
    upper_approach_z = max(street_rise, rise - 2.1)
    upper_length = math.ceil((rise - upper_approach_z) / MAX_OPEN_GRADE)
    x_exit = deck_half + street_length
    y_exit = plaza_half + upper_length

    mesh = Blockout()
    slab = mesh.slab
    slab("Lower_road_under_plaza", -deck_half, deck_half, -road_half, road_half, 0, 0, "Road")
    slab("Plaza_walkable_deck", -deck_half, deck_half, -plaza_half, plaza_half,
         rise, rise, "Plaza", thickness)
    for name, y0, y1 in (("South", -plaza_half, -road_half), ("North", road_half, plaza_half)):
        slab(f"{name}_solid_terrain", -deck_half, deck_half, y0, y1,
             clearance, clearance, "Sandstone", clearance + .5)
    for name, x0, x1, grades, end0, end1 in (
        ("West", -x_exit, -deck_half, (street_rise, 0), -x_exit - 11, -x_exit),
        ("East", deck_half, x_exit, (0, street_rise), x_exit, x_exit + 11),
    ):
        slab(f"Lower_{name}_ramp", x0, x1, -road_half, road_half, *grades, "Ramp", 2.8)
        slab(f"{name}_street_court", end0, end1, -road_half - 3, road_half + 4,
             street_rise, street_rise, "Road", 2.8)
        for edge, y0, y1 in (("South", -road_half - wall, -road_half),
                             ("North", road_half, road_half + wall)):
            slab(f"{name}_{edge}_retaining_wall", x0, x1, y0, y1,
                 street_rise + .8, street_rise + .8, "Sandstone", street_rise + 1.3)

    for name, y0, y1, grades, end0, end1, x0, x1 in (
        ("South", -y_exit, -plaza_half, (upper_approach_z, rise), -y_exit - 9, -y_exit, -4.5, .5),
        ("North", plaza_half, y_exit, (rise, upper_approach_z), y_exit, y_exit + 9, -.5, 4.5),
    ):
        slab(f"Upper_{name}_ramp", x0, x1, y0, y1, *grades, "Ramp", rise + .5, axis="y")
        slab(f"Upper_{name}_landing", x0 - 2, x1 + 2, end0, end1,
             upper_approach_z, upper_approach_z, "Plaza", upper_approach_z + .5)
    for name, x0, x1 in (("West", -deck_half, -deck_half + wall),
                         ("East", deck_half - wall, deck_half)):
        slab(f"Plaza_{name}_parapet", x0, x1, -plaza_half, plaza_half,
             rise + 1.05, rise + 1.05, "Trim", 1.05)
    for name, y0, y1, left, right in (
        ("South", -plaza_half, -plaza_half + wall, -4.5, .5),
        ("North", plaza_half - wall, plaza_half, -.5, 4.5),
    ):
        for index, (x0, x1) in enumerate(((-deck_half, left), (right, deck_half)), 1):
            slab(f"Plaza_{name}_parapet_{index}", x0, x1, y0, y1,
                 rise + 1.05, rise + 1.05, "Trim", 1.05)

    provenance = {}
    if full_map:
        variant, projected = routes.plan(graph, patch, DISTRICT_GRAPHS[district_graph], seed)
        add_districts(mesh, x_exit, y_exit, street_rise, upper_approach_z, placement, projected)
        provenance = dict(seed=seed, districts=projected, checks=routes.validate(mesh.runtime_half, projected),
                          source_nodes=len(graph["surfaces"]), source_edges=len(graph["connections"]),
                          removed_surface_ids=variant["removed_surface_ids"])
        if placement == PLACEMENTS["standard"]:
            provenance["compact_checks"] = routes.validate(routes.compact(mesh.runtime_half), projected)
        # Export exactly the half-turn used by the runtime rather than the
        # independently placed southern draft. Preserve ramp direction.
        half = mesh.runtime_half
        mesh = Blockout()
        mesh.variant_graph = variant
        for piece in half + [routes.mirror(p) for p in half]:
            name, material, x0,x1,y0,y1,a,b,c,d,depth = piece
            mesh.slab(name.replace("/", "_"),x0,x1,y0,y1,a,c,material,depth,"y" if a!=d else "x")

    lower_grade = street_rise / street_length
    upper_grade = (rise - upper_approach_z) / upper_length
    assert max(lower_grade, upper_grade) <= MAX_OPEN_GRADE
    return mesh, {
        **provenance,
        "source_surfaces": [lower, upper],
        "lower_street_width_m": placement.street_width,
        "overlap_m2": round(4 * road_half * deck_half, 2),
        "plaza_above_street_m": rise,
        "clearance_m": clearance,
        "lower_ramp_grade_pct": round(lower_grade * 100, 1),
        "upper_ramp_grade_pct": round(upper_grade * 100, 1),
        "grade_limit_pct": MAX_OPEN_GRADE * 100,
    }


def add_districts(mesh, street_exit, plaza_exit, street_z, terrace_z, placement, links):
    """Wrap the crossing in two side streets and two elevated district routes."""
    slab = mesh.slab

    def floor(name, x0, x1, y0, y1, z, material="Road"):
        slab(name, x0, x1, y0, y1, z, z, material, z + .55)

    def building(name, x0, x1, y0, y1, height):
        floor(name, x0, x1, y0, y1, height, "Sandstone")

    # The upper ramps end at these terraces. Lower streets split into
    # northbound and southbound runs at the ends of the underpass.
    south_edge = -placement.street_width / 2 - 3
    north_edge = placement.street_width / 2 + 4
    for (direction, sign), market_center in zip((("West", -1), ("East", 1)), placement.market_centres):
        west = sign < 0
        near, far = sorted((sign * (street_exit + 2.5), sign * (street_exit + 9.5)))
        float_edge = near if west else far
        market_outer = market_center + (-8 if west else 9)
        court_edge = -street_exit - 11 if west else street_exit + 11
        mx0, mx1 = sorted((market_outer, court_edge))
        floor(f"{direction}_market_street", mx0, mx1, south_edge, north_edge, street_z)
        for district, north, landing_edge in (("North", True, -2.5 if west else 6.5),
                                                ("South", False, -6.5 if west else 2.5)):
            terrace_y = plaza_exit + placement.terrace_offsets[0 if north else 1]
            y0, y1 = sorted((terrace_y - 3, terrace_y + 3) if north
                            else (-terrace_y - 3, -terrace_y + 3))
            base_y = north_edge if north else south_edge
            bend_y = y0 if north else y1
            floor(f"{direction}_{district}_side_street", near, far,
                  min(base_y, bend_y), max(base_y, bend_y), street_z)
            floor(f"{direction}_{district}_corner", near, far, y0, y1, street_z, "Plaza")
            ramp_edge = far if west else near
            rx0, rx1 = sorted((ramp_edge, landing_edge))
            assert abs(terrace_z - street_z) / (rx1 - rx0) <= MAX_OPEN_GRADE
            levels = (street_z, terrace_z) if west else (terrace_z, street_z)
            slab(f"{direction}_{district}_terrace_ramp", rx0, rx1, y0, y1,
                 *levels, "Ramp", terrace_z + .55)
            market_edge = base_y
            district_id = f"{direction}_{district}"
            kind = links[district_id]["kind"]
            width = links[district_id]["width_m"]
            alley_edge = market_center + 3 if west else market_center - 3
            ax0, ax1 = sorted((alley_edge, float_edge))
            bx0, bx1 = ax0 + 1, ax1 - 1
            block_y0, block_y1 = sorted((market_edge + (1 if north else -1), bend_y + (-1 if north else 1)))
            roof_z = 8.5 if north == west else 10
            # Generate only the approaches that still have a destination.
            link_center = (y0+y1)/2
            if kind != "closed":
                if kind in ("covered_shortcut","cross_lane"):
                    link_center = block_y0+(block_y1-block_y0)*links[district_id]["position_fraction"]
                back_y = link_center + (1 if north else -1)*width/2
                side0, side1 = sorted((market_edge, back_y))
                floor(f"{district_id}_market_alley", market_center-3, market_center+3,
                      side0, side1, street_z)
            if kind in ("covered_shortcut","cross_lane"):
                entry_y, exit_y = link_center-width/2, link_center+width/2
                covered = kind=="covered_shortcut"
                suffix = "covered_shortcut" if covered else "market_link"
                floor(f"{district_id}_{suffix}", ax0, ax1, entry_y, exit_y, street_z)
                building(f"{district_id}_block_before_gallery", bx0, bx1, block_y0, entry_y, roof_z)
                building(f"{district_id}_block_after_gallery", bx0, bx1, exit_y, block_y1, roof_z)
                if covered:
                    slab(f"{district_id}_gallery_ceiling", bx0, bx1, entry_y, exit_y,
                         roof_z, roof_z, "Sandstone", roof_z - street_z - 3.2)
            else:
                if kind != "closed":
                    floor(f"{district_id}_market_link", ax0, ax1, link_center-width/2, link_center+width/2, street_z)
                if kind == "open_alley_with_roof_access":
                    # Move the façade to the market edge and cap the block with a marked roof.
                    if west:
                        bx0 = alley_edge
                    else:
                        bx1 = alley_edge
                    roof_z = street_z + 4.2
                    building(f"{district_id}_market_block", bx0, bx1, block_y0, block_y1, roof_z)
                    slab(f"{district_id}_roof", bx0, bx1, block_y0, block_y1,
                         roof_z + .12, roof_z + .12, "Plaza", .12)
                    ladder_y = (block_y0 + block_y1) / 2
                    ladder_x = alley_edge + sign * .18
                    for side in (-1, 1):
                        y = ladder_y + side * .42
                        slab(f"{district_id}_ladder_rail_{side}", ladder_x - .09, ladder_x + .07,
                             y - .045, y + .045, roof_z + .72, roof_z + .72, "Trim",
                             roof_z + .72 - street_z)
                    for index in range(1, 15):
                        z = street_z + index * .29
                        slab(f"{district_id}_ladder_rung_{index}", ladder_x - .08, ladder_x + .07,
                             ladder_y - .42, ladder_y + .42, z, z, "Trim", .055)
                    parapet_x0 = bx1 - .3 if west else bx0
                    slab(f"{district_id}_roof_far_parapet", parapet_x0, parapet_x0 + .3, block_y0, block_y1,
                         roof_z + 1.15, roof_z + 1.15, "Trim", 1.03)
                else:
                    building(f"{district_id}_market_block", bx0, bx1, block_y0, block_y1, roof_z)
            ix0, ix1 = (-street_exit - 1.5, -8.0) if west else (8.0, street_exit + 1.5)
            building(f"{direction}_{district}_inner_block", ix0, ix1,
                     8.5 if north else -18, 18 if north else -7.5, 9.0)

    for name, north, center, far in (("North", True, 2, 65), ("South", False, -2, -69)):
        landing_end = (plaza_exit + 9) * (1 if north else -1)
        bend = (landing_end + far) / 2
        outer_center = center + placement.court_offsets[0 if north else 1]
        floor(f"{name}_district_approach", center - 3.5, center + 3.5,
              *sorted((landing_end, bend)), terrace_z)
        floor(f"{name}_district_dogleg", min(center, outer_center) - 3.5,
              max(center, outer_center) + 3.5, *sorted((bend, bend + (7 if north else -7))),
              terrace_z, "Plaza")
        floor(f"{name}_district_lane", outer_center - 3, outer_center + 3,
              *sorted((bend + (7 if north else -7), far - (11 if north else -11))),
              terrace_z)
        court_edge = far - (11 if north else -11)
        floor(f"{name}_terminal_court", outer_center - 10, outer_center + 10,
              *sorted((court_edge, far)), terrace_z, "Plaza")
        building(f"{name}_court_screen", outer_center - 3.8, outer_center + 3.8,
                 *sorted((court_edge + (3 if north else -3), court_edge + (5 if north else -5))),
                 terrace_z + 3.0)
        building(f"{name}_approach_west_block", center - 15, center - 4,
                 *sorted((landing_end + (1 if north else -1), bend)), terrace_z + 5.5)
        building(f"{name}_approach_east_block", center + 4, center + 14,
                 *sorted((landing_end + (1 if north else -1), bend)), terrace_z + 4.5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--full-map", action="store_true", help="Extend the crossing into the full district blockout")
    parser.add_argument("--seed", type=int, help="Mutate paired routes from the measured graph (offline previews)")
    parser.add_argument("--variant", choices=PLACEMENTS, default="standard")
    parser.add_argument("--district-graph", choices=DISTRICT_GRAPHS, default="standard")
    parser.add_argument("--runtime-recipe", type=Path, help="Write the standard Galleria half for Unreal")
    parser.add_argument("graph", type=Path)
    parser.add_argument("output_directory", type=Path)
    args = parser.parse_args()
    if (args.variant != "standard" or args.district_graph != "standard") and not args.full_map:
        parser.error("Non-standard district options require --full-map")
    if args.runtime_recipe and (not args.full_map or args.variant != "standard" or args.district_graph != "galleria"):
        parser.error("--runtime-recipe requires --full-map --district-graph galleria and standard placement")
    if args.seed is not None and (not args.full_map or args.runtime_recipe):
        parser.error("Seeded previews require --full-map without --runtime-recipe")
    source = json.loads(args.graph.read_text())
    mesh, report = build(source, full_map=args.full_map, seed=args.seed,
                         placement=PLACEMENTS[args.variant], district_graph=args.district_graph)
    args.output_directory.mkdir(parents=True, exist_ok=True)
    (args.output_directory / "alleys-superfici.obj").write_text("\n".join(mesh.lines) + "\n")
    (args.output_directory / "alleys-superfici.mtl").write_text(
        "\n".join(f"newmtl {name}\nKd {r} {g} {b}\n" for name, (r, g, b) in MATERIALS.items()))
    if args.full_map:
        (args.output_directory / "grafo-variante.json").write_text(json.dumps(mesh.variant_graph)+"\n")
        (args.output_directory / "modifiche-grafo.json").write_text(json.dumps(report, indent=2)+"\n")
    if args.runtime_recipe:
        records = ",\n".join(f"    {json.dumps(piece)}" for piece in mesh.runtime_half)
        args.runtime_recipe.write_text('{\n  "half_pieces": [\n' + records + '\n  ]\n}\n')
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
