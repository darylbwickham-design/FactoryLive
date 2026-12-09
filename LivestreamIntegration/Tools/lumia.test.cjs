const assert = require('node:assert/strict');
const { test } = require('node:test');
const { tmpdir } = require('node:os');
const { join, resolve } = require('node:path');
const { mkdtemp, writeFile, unlink, rmdir } = require('node:fs/promises');
const { randomBytes, randomUUID } = require('node:crypto');
const { once } = require('node:events');
const { createRequire } = require('node:module');
const { pathToFileURL } = require('node:url');
const { validatePluginManifest } = require('@lumiastream/plugin');
const pluginDirectory = process.env.FACTORYLIVE_PLUGIN_TEST_DIR || resolve(__dirname, '../../FactoryLive_Lumia_2.0.0-source');
const load = createRequire(join(pluginDirectory, 'main.js'));
const manifest = load('./manifest.json');
const Plugin = load('./main.js');
const { mobs, pickerFields } = load('./mob-picker.js');

test('the official SDK accepts the shipped manifest and its controls match the catalog', () => {
  assert.deepEqual(validatePluginManifest(manifest), []);
  const action = manifest.config.actions.find(action => action.type === 'spawn_mob');
  assert.deepEqual(action.fields, pickerFields());
  assert.equal(action.fields.find(field => field.key === 'ignoreMultiplier').type, 'checkbox');
  assert.equal(manifest.bundle.commands.length, 21);
  assert.equal(new Set(mobs.map(mob => mob.name)).size, 24);
  for (const field of action.fields.filter(field => field.key.startsWith('name_'))) {
    const tier = field.visibleIf.equals;
    const listed = field.options.filter(option => option.value !== 'random' && !option.value.startsWith('family:'));
    assert.deepEqual(listed.map(option => option.value), mobs.filter(mob => tier === 'any' ? mob.hostile : mob.tier === tier).map(mob => mob.name));
  }
});

test('Lumia runs the new and legacy actions through an isolated bridge with the official SDK', async t => {
  const bridgeFile = process.env.FACTORYLIVE_BRIDGE_TEST_FILE || resolve(__dirname, '../Bridge/bridge.mjs');
  const { createBridge } = await import(pathToFileURL(bridgeFile));
  const directory = await mkdtemp(join(tmpdir(), 'factorylive-lumia-test-'));
  const previousHome = process.env.FACTORYLIVE_CHAOS_HOME;
  process.env.FACTORYLIVE_CHAOS_HOME = directory;
  const linkPath = join(directory, 'link.json');
  t.after(async () => {
    if (previousHome === undefined) delete process.env.FACTORYLIVE_CHAOS_HOME;
    else process.env.FACTORYLIVE_CHAOS_HOME = previousHome;
    await unlink(linkPath);
    await rmdir(directory);
  });
  const keys = { gameToken: randomBytes(32).toString('hex'), webhookToken: randomBytes(32).toString('hex') };
  const config = { port: 0, presets: {} };
  const { server } = createBridge(config, keys);
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  t.after(() => { server.closeAllConnections(); server.close(); });
  config.port = server.address().port;
  await writeFile(linkPath, JSON.stringify({ port: config.port, ...keys }));
  const session = randomUUID();
  const heartbeat = async (changes = {}) => {
    const response = await fetch('http://127.0.0.1:' + config.port + '/v1/game', { method: 'POST',
      headers: { Authorization: 'Bearer ' + keys.gameToken, 'Content-Type': 'application/json' },
      body: JSON.stringify({ session, ready: true, active: 0, free: 4, slow: false,
        creatureTypes: ['hog', 'elite-stinger', 'spitter-aquatic'], stackedSpawns: true, ...changes }) });
    assert.equal(response.status, 200);
    return response.json();
  };
  const menus = [];
  const plugin = new Plugin(manifest, { plugin: manifest, lumia: {
    getSettings: () => ({ streamMultiplierRedemptions: 3 }),
    updateActionFieldOptions: async field => { menus.push(field); return true; }
  } });
  const run = async (type, value) =>
    (await plugin.actions({ actions: [{ type, value }], extraSettings: { queueType: 'chat-command' } })).newlyPassedVariables;
  await heartbeat();
  assert.equal((await plugin.request(undefined, 'arm')).code, 'ready');
  const connection = await plugin.request();
  await plugin.refreshMobMenus(connection.mobTypes);
  assert.deepEqual(menus.find(field => field.fieldKey === 'tier').options.map(option => option.value), ['any', 'standard', 'elite']);
  const updates = menus.length;
  await plugin.refreshMobMenus(connection.mobTypes);
  assert.equal(menus.length, updates);
  const pick = await run('spawn_mob', { tier: 'elite', name_elite: 'random', name_standard: 'hog', quantity: '3' });
  assert.deepEqual([pick.factory_live_result, pick.factory_live_selected_mob, pick.factory_live_quantity], ['queued', 'elite-stinger', 12]);
  const { job } = await heartbeat();
  assert.deepEqual([job.creature, job.count, job.multiplier], ['elite-stinger', 3, 4]);
  await heartbeat({ ack: job.id });
  const fixed = await run('spawn_mob', { tier: 'any', name_any: 'family:spitter', quantity: 3, ignoreMultiplier: true });
  assert.deepEqual([fixed.factory_live_selected_mob, fixed.factory_live_quantity], ['spitter-aquatic', 3]);
  const invalid = await run('spawn_mob', { tier: 'elite', name_elite: 'hog', quantity: 5 });
  assert.equal(invalid.factory_live_result, 'invalid_selection');
  const legacy = await run('spawn_hog', { variant: 0, quantity: 2 });
  assert.deepEqual([legacy.factory_live_result, legacy.factory_live_quantity], ['queued', 2]);
});
