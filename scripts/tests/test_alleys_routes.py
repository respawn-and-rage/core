"""Regression cases for the measured graph and the mirrored market adapter."""
import copy
import json
from pathlib import Path
import runpy
import sys
import unittest

SCRIPTS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SCRIPTS))
import alleys_routes as routes

pilot = runpy.run_path(str(SCRIPTS / "generate-alleys-surface-pilot.py"))


def measured():
    # Deliberately use IDs unrelated to Dust2. Two alternate paths in each
    # direction, and an indirect connection to the upper floor.
    return {
        "sample_spacing_m": .61,
        "surfaces": [dict(id=i, area_m2=100 if i in (31,32) else 10,
                          floor_samples=[[i,0,0,None]]) for i in range(30,38)],
        "connections": [{"from":a,"to":b,"contact_pairs_xyz_m":[[[0,0,0],[1,0,0]]]*8}
                        for a,b in [(30,33),(33,31),(30,34),(34,31),
                                    (30,35),(35,32),(30,36),(36,32),(32,37),(31,37)]],
        "stacked_surfaces": [dict(lower=30,upper=37,area_m2=74,vertical_separation_m=5.69,
                                  typical_lower_clearance_m=4.877,upper_open_within_5m_ratio=1.)]
    }


class AlleysRoutes(unittest.TestCase):
    def setUp(self):
        self.source = measured()
        self.mesh, self.report = pilot["build"](self.source, True, district_graph="galleria")
        self.half = self.mesh.runtime_half
        self.plan = self.report["districts"]

    def test_original_is_immutable_and_seed_is_repeatable(self):
        original = copy.deepcopy(self.source)
        seen = set()
        for seed in range(40):
            mesh, report = pilot["build"](self.source, True, seed=seed)
            again, _ = pilot["build"](self.source, True, seed=seed)
            self.assertEqual(mesh.runtime_half, again.runtime_half)
            self.assertEqual(mesh.variant_graph, again.variant_graph)
            seen.add(tuple(d["kind"] for d in report["districts"].values()))
            ids = {s["id"] for s in mesh.variant_graph["surfaces"]}
            for edge in mesh.variant_graph["connections"]:
                self.assertTrue({edge["from"],edge["to"]} <= ids)
        self.assertGreaterEqual(len(seen),6)
        self.assertEqual(original,self.source)

    def test_old_blind_extension_is_rejected_even_when_connected(self):
        next(p for p in self.half if p[0]=="West_North_market_alley")[5]=39.5
        with self.assertRaisesRegex(ValueError,"Blind"):
            routes.validate(self.half,self.plan)

    def test_missing_or_elevated_exit_is_rejected(self):
        link=next(p for p in self.half if p[0]=="East_North_market_link")
        link[6:10]=[9.]*4
        with self.assertRaises(ValueError):
            routes.validate(self.half,self.plan)
        self.half.remove(link)
        with self.assertRaises(ValueError):
            routes.validate(self.half,self.plan)

    def test_asymmetric_mutation_is_rejected(self):
        self.plan["West_South"]["kind"]="closed"
        with self.assertRaisesRegex(ValueError,"Unpaired"):
            routes.validate(self.half,self.plan)

    def test_stacked_floors_cannot_be_joined_directly(self):
        self.source["connections"].append({"from":30,"to":37,"contact_pairs_xyz_m":[1]})
        with self.assertRaisesRegex(ValueError,"vertical"):
            pilot["build"](self.source,True)

    def test_removing_last_return_route_is_rejected(self):
        self.source["connections"].pop()
        with self.assertRaisesRegex(ValueError,"new dead end"):
            routes.plan(self.source,self.source["stacked_surfaces"][0],("closed","open_alley"))

    def test_missing_source_path_cannot_be_invented_by_adapter(self):
        self.source["connections"].pop(0)
        with self.assertRaisesRegex(ValueError,"route bundles"):
            pilot["build"](self.source,True)

    def test_play_offline_recipe_matches_measurements_when_available(self):
        ref=SCRIPTS.parent/"Saved/Testing/AlleysGraph/dust2-superfici.json"
        if not ref.exists():
            self.skipTest("Local measured reference unavailable")
        mesh,_=pilot["build"](json.loads(ref.read_text()),True,district_graph="galleria")
        recipe=json.loads((SCRIPTS.parent/"Config/AlleysGalleria.json").read_text())
        self.assertEqual(mesh.runtime_half,recipe["half_pieces"])


if __name__=="__main__":
    unittest.main()
