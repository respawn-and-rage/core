#!/usr/bin/env python3
"""Check per-mode Combat Graph balances in both pending JSON and daily Parquet."""
import json
from pathlib import Path
import runpy
import tempfile
from uuid import uuid4

import pyarrow.parquet as pq

stats = runpy.run_path(str(Path(__file__).with_name("export-match-stats.py")))
when = "2026-01-02T14:00:00Z"


def event(index, cause, attacker, victim):
    death = cause != "skull_pickup"
    row = dict(event_index=index, cause=cause, event_at=when, hp_damage=100 if death else 0,
               armor_damage=0, is_death=death, is_headshot=False)
    for role, name in (("attacker", attacker), ("victim", victim)):
        row.update({f"{role}_id": ord(name), f"{role}_name": name, f"{role}_is_bot": False,
                    f"{role}_team": "omega" if name == "C" else "alpha"})
    return row


def add_match(root, mode, version, events):
    guid = str(uuid4())
    data = dict(schema_version=version, match_id=guid, match_date=when[:10], map="L_Town",
                match_started_at=when, match_ended_at=when, alpha_score=1, omega_score=0,
                mode=mode, winner="alpha", events=events)
    (root / ".pending" / f"{guid}.json").write_text(json.dumps(data))
    return guid


def check(root, guid, metric, expected, hits, missing=False):
    graph = stats["graph_archive"](root, when[:10], guid)
    assert graph["metric"] == metric and graph["missing_pickups"] == missing, graph
    assert {p["name"]: p["balance"] for p in graph["players"]} == expected, graph
    assert sum(e["hits"] for e in graph["edges"]) == hits, graph
    assert sum(p["deaths"] for p in graph["players"]) == hits, graph
    return graph


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    pending = root / ".pending"
    pending.mkdir()
    # A gets both kills, B collects once and the other skull never scores.
    kills = [event(i, "other", "A", "C") for i in range(2)]
    skull = add_match(root, "skull_hunt", 2, [*kills, event(2, "skull_pickup", "B", "C")])
    old = add_match(root, "skull_hunt", 1, kills)
    tdm = add_match(root, "team_deathmatch", 1, [*kills, event(2, "other", "A", "B")])
    replay = (pending / f"{skull}.json").read_bytes()
    for stage in ("pending", "archived", "replayed"):
        if stage == "replayed":
            (pending / f"{skull}.json").write_bytes(replay)
        if stage != "pending":
            assert stats["export"](root) == 0
            parquet = pq.ParquetFile(root / f"day={when[:10]}" / "events.parquet")
            assert parquet.metadata.num_rows == 8
            parquet.close()
        check(root, skull, "skull_hunt", {"A": 0, "B": 1, "C": -1}, 2)
        check(root, old, "skull_hunt", {"A": 0, "C": 0}, 2, True)
        check(root, tdm, "team_deathmatch", {"A": 3, "B": -1, "C": -2}, 3)
        check(root, "", "mixed", {"A": 3, "B": 0, "C": -3}, 7, True)
        print(f"PASS {stage} — skull transfers, legacy matches, team kills and mixed day")
