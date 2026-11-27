"""Player-facing operator roles and the identifiers stored in older loadouts."""
LEGACY_IDS = {
    'Alpha': ['Wraith · Officer', 'Wraith · Assault', 'Wraith · Patrol',
              'Twinblast · Recon', 'Twinblast · Support', 'Belica · Infantry',
              'Belica · Arctic Patrol', 'Belica · NBC Defense', 'Belica · Armored',
              'Belica · Support'],
    'Omega': ['Drongo · Raider', 'Drongo · Jackal', 'Drongo · Assault',
              'Drongo · Smuggler', 'Drongo · Militia', 'Gadget · Recon',
              'Gadget · Mechanic', 'Gadget · Patrol', 'Gadget · Field Engineer',
              'Gadget · Veteran'],
}

NAMES = {
    team: ['Tactical Operator · ' + legacy.split(' · ')[1] for legacy in names]
    for team, names in LEGACY_IDS.items()
}
NAMES['Alpha'][9] = 'Tactical Operator · Heavy Support'
