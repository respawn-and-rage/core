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
for rel in state['asset_hashes']:
 package='/Game/'+rel.split('/Content/',1)[1].removesuffix('.uasset').removesuffix('.umap')
 assert not removed.intersection(map(str,R.get_dependencies(package,options))),package
u.log('ER_RUNTIME_CHARACTERS_VERIFIED packages=%d skins=20'%state['character_packages'])
