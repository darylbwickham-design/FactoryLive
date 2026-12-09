// Order within each family is part of the public /v1/trigger variant API.
const families = {
  hog: [
    ['hog', 'Fluffy-tailed Hog', 'standard'],
    ['alpha-hog', 'Alpha Hog', 'advanced'],
    ['cliff-hog', 'Cliff Hog', 'special'],
    ['nuclear-hog', 'Nuclear Hog', 'special'],
    ['jetpack-hog', 'Jetpack Johnny', 'special']
  ],
  spitter: [
    ['spitter', 'Forest Spitter', 'standard'],
    ['spitter-red', 'Red Forest Spitter', 'standard'],
    ['spitter-desert', 'Desert Spitter', 'standard'],
    ['spitter-aquatic', 'Aquatic Spitter', 'standard'],
    ['alpha-spitter', 'Alpha Forest Spitter', 'advanced'],
    ['alpha-spitter-red', 'Alpha Red Forest Spitter', 'advanced'],
    ['alpha-spitter-desert', 'Alpha Desert Spitter', 'advanced'],
    ['alpha-spitter-aquatic', 'Alpha Aquatic Spitter', 'advanced']
  ],
  stinger: [
    ['stinger', 'Small Stinger', 'standard'],
    ['big-stinger', 'Big Stinger', 'advanced'],
    ['elite-stinger', 'Elite Stinger', 'elite']
  ],
  hatcher: [
    ['crab-hatcher', 'Flying Crab Hatcher', 'standard'],
    ['elite-hatcher', 'Elite Flying Crab Hatcher', 'elite']
  ],
  crab: [['flying-crab', 'Flying Crab', 'standard']],
  wildlife: [
    ['lizard-doggo', 'Lizard Doggo', 'wildlife'],
    ['bean', 'Bean', 'wildlife'],
    ['flightless-bird', 'Flightless Bird', 'wildlife'],
    ['beetle', 'Beetle', 'wildlife'],
    ['manta', 'Manta', 'wildlife']
  ]
};

const mobs = Object.entries(families).flatMap(([entityId, rows]) =>
  rows.map(([name, label, tier], variant) => ({
    name, label, tier, entityId, variant, hostile: entityId !== 'wildlife', maxQty: name === 'manta' ? 1 : 300
  }))
);
const tiers = {
  any: 'Any hostile tier', standard: 'Tier 1 · Standard', advanced: 'Tier 2 · Alpha / large',
  elite: 'Tier 3 · Elite', special: 'Special hogs', wildlife: 'Peaceful wildlife'
};
const familyLabels = { hog: 'hog', spitter: 'spitter', stinger: 'stinger', hatcher: 'hatcher', crab: 'flying crab', wildlife: 'wildlife' };

function inTier(mob, tier) {
  return tier === 'any' ? mob.hostile : mob.tier === tier;
}

function matchesSelection(mob, selection) {
  return selection === 'random' || selection === mob.name || selection === 'family:' + mob.entityId;
}

module.exports = { mobs, families, tiers, familyLabels, inTier, matchesSelection };
