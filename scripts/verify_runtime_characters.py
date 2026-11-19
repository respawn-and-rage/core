"""Verify current runtime character assets without Saved receipts or staging inputs."""
from pathlib import Path
import json,hashlib,runpy
import unreal as u
p=Path(u.Paths.project_dir()).resolve();state=json.loads((p/'docs/CHARACTER_RUNTIME_STATE.json').read_text())
for rel,h in dict(state['asset_hashes'],**state['catalog_hashes']).items():
 assert (p/rel).is_file(),rel
 assert hashlib.sha256((p/rel).read_bytes()).hexdigest()==h,rel
for rel in state['removed_packages'].values():assert not (p/rel).exists(),rel
for script in ['verify_team_skins.py','verify_team_characters.py','verify_skin_first_person_forearms.py']:runpy.run_path(str(p/'scripts'/script))
R=u.AssetRegistryHelpers.get_asset_registry();R.search_all_assets(True);R.wait_for_completion()
options=u.AssetRegistryDependencyOptions(include_hard_package_references=True,include_soft_package_references=True,include_searchable_names=False,include_soft_management_references=True,include_hard_management_references=True)
removed=set(state['removed_packages'])
for package in removed:
 referencers=sorted(map(str,R.get_referencers(package,options) or ()))
 assert not referencers,(package,referencers)
assert not any(str(asset.package_name).startswith('/Game/Paragon')
               for asset in R.get_assets_by_path('/Game',recursive=True))
u.log('ER_RETIRED_CHARACTER_REFERENCES_VERIFIED packages=%d incoming=0'%len(removed))
u.log('ER_RUNTIME_CHARACTERS_VERIFIED packages=%d skins=20'%state['character_packages'])
