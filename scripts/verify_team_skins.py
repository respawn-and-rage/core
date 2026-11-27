"""Verify all twenty role IDs, the two palettes and parity across catalogs."""
import runpy
from pathlib import Path
import unreal as u

A=u.EditorAssetLibrary
data=runpy.run_path(str(Path(__file__).with_name('character_catalog.py')))
core='/Game/EclipseRecoil/Core/BP_ER'
character=A.load_blueprint_class(core+'Character')
assert u.get_default_object(A.load_blueprint_class(core+'PlayerController')).skin_catalog==character
reference=u.get_default_object(character)
for name in ('Character','TrainingTarget','Corpse'):
    defaults=u.get_default_object(A.load_blueprint_class(core+name))
    for team in ('Alpha','Omega'):
        choices=defaults.get_editor_property(team.lower()+'_skins')
        assert len(choices)==10 and len({x.display_name for x in choices})==10
        assert [a.export_text() for a in choices]==[a.export_text() for a in reference.get_editor_property(team.lower()+'_skins')]
        for i,a in enumerate(choices):
            assert a.mesh==reference.alpha_appearance.mesh and a.first_person_mesh==reference.alpha_appearance.first_person_mesh
            assert a.display_name==data['NAMES'][team][i] and a.legacy_loadout_id==data['LEGACY_IDS'][team][i]
            assert not a.hidden_bones and not a.hidden_material_slots and not a.attachments
            assert len(a.mesh.materials)==len(a.materials)
            for slot,material in zip(a.mesh.materials,a.materials):
                slot_name=str(slot.material_slot_name)
                if slot_name in ('Mark_Kitel_1', 'Mark_Pants_1', 'Mark_Helmet1'):
                    part = {'Mark_Kitel_1': 'Jacket', 'Mark_Pants_1': 'Trousers', 'Mark_Helmet1': 'Helmet'}[slot_name]
                    assert material.get_name() == f'MI_TO_{team}_{part}'
                else:
                    assert material==slot.material_interface
u.log('ER_SKINS_SAVED_COMPLETE')
