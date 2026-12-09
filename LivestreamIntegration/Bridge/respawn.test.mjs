import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import { createBridge } from './bridge.mjs';
import catalog from './mob-catalog.cjs';

async function start(t) {
  let time = 100;
  const keys = { gameToken: 'game', webhookToken: 'hook' };
  const config = { port: 0, presets: {
    hog: { effect: 'creatures', creature: 'hog', count: 1, cooldownSeconds: 0 },
    cluster: { effect: 'nobelisk', nobelisk: 'cluster', count: 10, cooldownSeconds: 0 },
    fireworks: { effect: 'nobelisk-chaos', count: 250, cooldownSeconds: 0 },
    turn: { effect: 'turn-around', count: 1, cooldownSeconds: 0 }
  } };
  const { server } = createBridge(config, keys, () => time);
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  t.after(() => { server.closeAllConnections(); server.close(); });
  config.port = server.address().port;
  const state = { session: randomUUID(), ready: true, free: 4, active: 0, slow: false,
    nobeliskCapacity: 32, nobeliskTypes: ['standard', 'pulse', 'gas', 'cluster', 'nuke'],
    nobeliskChaos: true, pending: { creatures: 0, cluster: 0, nuke: 0 } };
  const post = async (path, body = {}, token = keys.gameToken) => {
    const response = await fetch(`http://127.0.0.1:${config.port}/v1/${path}`, {
      method: 'POST', headers: { Authorization: `Bearer ${token}`, 'Content-Type': 'application/json' },
      body: JSON.stringify(body)
    });
    return [response.status, await response.json()];
  };
  const sync = (changes = {}) => post('game', { ...state, ...changes });
  const redeem = (preset, extra = {}) => post('trigger', { preset, ...extra }, keys.webhookToken);
  const status = async () => {
    const response = await fetch(`http://127.0.0.1:${config.port}/v1/status`, {
      headers: { Authorization: `Bearer ${keys.gameToken}` }
    });
    assert.equal(response.status, 200);
    return response.json();
  };
  assert.equal((await sync())[0], 200);
  assert.equal((await post('arm'))[1].armed, true);
  return { sync, post, redeem, status, advance: delta => { time += delta; } };
}

test('picker queues every named variant with the same native ID and quantity as the direct API', async t => {
  const { sync, post, advance } = await start(t);
  const capabilities = { creatureTypes: catalog.mobs.map(mob => mob.name),
    hatcherTrial: { alive: 0, pending: 0, capacity: 300 }, stackedSpawns: true };
  await sync(capabilities);
  for (const mob of catalog.mobs) {
    const [status, result] = await post('mobs/pick', { tier: mob.tier, selection: mob.name, qty: 1 }, 'hook');
    assert.equal(status, 202, JSON.stringify(result));
    assert.equal(result.selectedMob, mob.name);
    const [, delivery] = await sync(capabilities);
    assert.equal(delivery.job.id, result.id);
    assert.equal(delivery.job.creature, mob.name);
    assert.equal(delivery.job.count, 1);
    await sync({ ...capabilities, ack: result.id });
    advance(61_000);
    await sync(capabilities);
  }
});

test('random picks filter by family, tier and availability, and retries cannot add a second group', async t => {
  const { sync, post } = await start(t);
  const capabilities = { creatureTypes: ['hog', 'spitter-desert', 'alpha-spitter-red', 'bean'], stackedSpawns: true };
  await sync(capabilities);
  const body = { tier: 'advanced', selection: 'family:spitter', qty: 3, multiplier: 4, eventId: 'points-42' };
  assert.equal((await post('mobs/pick', body))[0], 401);
  const [status, receipt] = await post('mobs/pick', body, 'hook');
  assert.equal(status, 202);
  assert.equal(receipt.selectedMob, 'alpha-spitter-red');
  assert.equal(receipt.count, 12);
  assert.deepEqual(await post('mobs/pick', body, 'hook'), [200, { duplicate: true }]);
  const [, { job }] = await sync(capabilities);
  assert.deepEqual([job.creature, job.count, job.multiplier], ['alpha-spitter-red', 3, 4]);
  assert.equal((await sync({ ...capabilities, ack: job.id }))[1].job, undefined);
  assert.deepEqual(await post('mobs/pick', { tier: 'elite', selection: 'family:hog' }, 'hook'), [400, { error: 'invalid_selection' }]);
  assert.deepEqual(await post('mobs/pick', { tier: 'elite', selection: 'random' }, 'hook'), [409, { error: 'creature_unavailable' }]);
});

test('random tier tries another eligible variant when one is cooling down', async t => {
  const { sync, post } = await start(t);
  await sync({ creatureTypes: ['spitter', 'spitter-red', 'bean'] });
  for (let i = 0; i < 2; i++) {
    assert.equal((await post('mobs/pick', { tier: 'any', selection: 'random' }, 'hook'))[0], 202);
  }
  const [status, failure] = await post('mobs/pick', { tier: 'standard' }, 'hook');
  assert.equal(status, 429);
  assert.equal(failure.error, 'cooldown');
});

test('wildlife multiplies the ordinary quantity and respects the Manta limit', async t => {
  const { sync, post } = await start(t);
  const capabilities = { creatureTypes: ['bean', 'manta'] };
  await sync(capabilities);
  assert.deepEqual(await post('mobs/pick', { tier: 'wildlife', selection: 'manta', multiplier: 2 }, 'hook'),
    [400, { error: 'invalid_qty' }]);
  assert.deepEqual(await post('mobs/pick', { tier: 'any' }, 'hook'), [409, { error: 'creature_unavailable' }]);
  const [status, receipt] = await post('mobs/pick', { tier: 'wildlife', selection: 'random', qty: 3, multiplier: 4 }, 'hook');
  assert.equal(status, 202);
  assert.equal(receipt.selectedMob, 'bean');
  assert.equal(receipt.count, 12);
  const [, { job }] = await sync(capabilities);
  assert.deepEqual([job.creature, job.count, job.multiplier], ['bean', 12, undefined]);
});

test('a respawn and a long heartbeat gap retain acknowledged work and retry unacknowledged delivery', async t => {
  const { sync, redeem, advance } = await start(t);
  const [, first] = await redeem('cluster', { eventId: 'reward-1' });
  const [, initial] = await sync();
  assert.equal(initial.job.id, first.id);
  const paused = { ready: false, respawning: true };
  assert.equal((await sync(paused))[1].job, undefined);

  advance(1_000_000);
  const [status, second] = await redeem('fireworks', { eventId: 'reward-2' });
  assert.equal(status, 202);
  assert.equal(second.waitingForGame, true);
  assert.equal((await sync(paused))[1].job, undefined);
  const [, resumed] = await sync();
  assert.equal(resumed.armed, true);
  assert.equal(resumed.epoch, initial.epoch);
  assert.equal(resumed.job.id, first.id);

  const active = { ack: first.id, free: 3, pending: { creatures: 0, cluster: 10, nuke: 0 } };
  assert.equal((await sync(active))[1].job, undefined);
  assert.equal((await sync({ ...active, ...paused }))[1].job, undefined);
  assert.equal((await sync(active))[1].job, undefined);
  assert.equal((await sync({ ack: first.id }))[1].job.id, second.id);
});

test('a full Nobelisk lane holds the next redeem and lets a creature proceed', async t => {
  const { sync, redeem, advance } = await start(t);
  const fireworks = { free: 3, pending: { creatures: 0, cluster: 180, nuke: 1, fireworks: true } };
  assert.equal((await sync(fireworks))[0], 200);
  const [bombCode, bomb] = await redeem('cluster');
  const [mobCode, mob] = await redeem('hog');
  assert.equal(bombCode, 202);
  assert.equal(mobCode, 202);
  assert.equal((await sync(fireworks))[1].job.id, mob.id);
  advance(600_000);
  assert.equal((await sync({ ...fireworks, ack: mob.id }))[1].job, undefined);
  assert.equal((await sync({ slow: true }))[1].job, undefined);
  assert.equal((await sync({ slow: true, pacedNobelisks: true }))[1].job.id, bomb.id);
});

test('Nobelisks get the first eligible slot even when the creature lane is empty and the game is slow', async t => {
  const { sync, redeem } = await start(t);
  const regularInProgress = {
    free: 3, creatureJobs: [], pending: { creatures: 0, cluster: 10, nuke: 0 },
    slow: true, pacedNobelisks: true
  };
  assert.equal((await sync(regularInProgress))[0], 200);
  assert.equal((await redeem('hog'))[0], 202);
  const [status, bomb] = await redeem('cluster');
  assert.equal(status, 202);
  const [, first] = await sync(regularInProgress);
  assert.equal(first.job.id, bomb.id);
});

test('a nuke in flight lets a Pulse drop through and the waiting nuke keeps its place', async t => {
  const { sync, post } = await start(t);
  const inFlight = { free: 3, pending: { creatures: 0, cluster: 1, nuke: 1 } };
  await sync(inFlight);
  const drop = variant => post('trigger', { entityId: 'nobelisk', qty: 1, variant }, 'hook');
  const [nukeCode, nuke] = await drop(4);
  const [pulseCode, pulse] = await drop(1);
  assert.deepEqual([nukeCode, pulseCode], [202, 202]);
  const [, next] = await sync(inFlight);
  assert.equal(next.job?.id, pulse.id);
  assert.equal((await sync({ ...inFlight, ack: pulse.id }))[1].job, undefined);
  assert.equal((await sync())[1].job.id, nuke.id);
});

test('multipliers preserve their remaining batches without sending a duplicate accepted batch', async t => {
  const { sync, redeem } = await start(t);
  const [code, receipt] = await redeem('cluster', { multiplier: 10, eventId: 'multiplied' });
  assert.equal(code, 202);
  assert.equal(receipt.count, 100);
  assert.deepEqual(await redeem('cluster', { multiplier: 10, eventId: 'multiplied' }), [200, { duplicate: true }]);
  let ack;
  const jobs = [];
  for (const count of [32, 32, 32, 4]) {
    const [, response] = await sync({ ack });
    assert.equal(response.job.count, count);
    assert.equal(response.job.remaining, undefined);
    ack = response.job.id;
    jobs.push(ack);
    assert.equal((await sync({
      ack, free: 3, pending: { creatures: 0, cluster: 32, nuke: 0 }
    }))[1].job, undefined);
  }
  assert.equal(new Set(jobs).size, 4);
  assert.equal((await sync({ ack }))[1].job, undefined);
});

test('Pioneer Salute is authenticated, bounded, and independent of the Nobelisk lane', async t => {
  const { sync, post, redeem } = await start(t);
  const hooks = (body = {}) => post('hooks/fireworks', body, 'hook');
  assert.equal((await post('hooks/fireworks'))[0], 401);
  assert.deepEqual(await hooks(), [409, { error: 'fireworks_unavailable' }]);
  assert.deepEqual(await hooks({ count: 26 }), [400, { error: 'invalid_fireworks_count' }]);
  assert.deepEqual(await hooks({ multiplier: 5 }), [400, { error: 'invalid_fireworks_fields' }]);
  assert.equal((await sync({ saluteFree: 26 }))[0], 400);
  const ready = { saluteFree: 25 };
  assert.equal((await sync(ready))[0], 200);
  const [accepted, salute] = await hooks({ count: 25, eventId: 'one-sub' });
  assert.equal(accepted, 202);
  assert.deepEqual(await hooks({ count: 25, eventId: 'one-sub' }), [200, { duplicate: true }]);
  assert.deepEqual(await hooks({ count: 1 }), [429, { error: 'fireworks_queue_full' }]);
  assert.equal((await sync({ ...ready, slow: true }))[1].job, undefined);
  assert.equal((await sync({ saluteFree: 24 }))[1].job, undefined);

  const [, bomb] = await redeem('fireworks');
  const [, first] = await sync(ready);
  assert.equal(first.job.id, bomb.id);
  assert.equal(first.job.effect, 'nobelisk');
  assert.equal(first.job.nobelisk, 'fireworks');
  const [, second] = await sync({ ...ready, free: 0, ack: bomb.id });
  assert.deepEqual(second.job, { id: salute.id, effect: 'salute', count: 25 });
  const [, done] = await sync({ saluteFree: 0, free: 0, ack: salute.id });
  assert.equal(done.job, undefined);
});

test('Brownout validates overrides, limits repeated cuts and reports the native outcome', async t => {
  const { sync, post, status, advance } = await start(t);
  const hooks = (body = {}) => post('hooks/brownout', body, 'hook');
  assert.equal((await post('hooks/brownout'))[0], 401);
  assert.deepEqual(await hooks(), [409, { error: 'brownout_unavailable' }]);
  assert.deepEqual(await hooks({ durationSeconds: 31 }), [400, { error: 'invalid_brownout_duration' }]);
  assert.deepEqual(await hooks({ switchTag: 'Brownout ' }), [400, { error: 'invalid_switch_tag' }]);
  assert.deepEqual(await hooks({ count: 3 }), [400, { error: 'invalid_brownout_fields' }]);
  assert.equal((await sync({ brownoutReady: 'yes' }))[0], 400);
  const ready = { brownoutReady: true };
  assert.equal((await sync(ready))[0], 200);
  const [accepted, outage] = await hooks();
  assert.equal(accepted, 202);
  assert.deepEqual(await hooks(), [429, { error: 'brownout_busy' }]);
  const [, delivery] = await sync({ ...ready, free: 0 });
  assert.deepEqual(delivery.job, {
    id: outage.id, effect: 'brownout', switchTag: 'Brownout', durationSeconds: 12
  });
  assert.equal((await sync({ ...ready, lastBrownout: { id: 'invalid', code: 'restored' } }))[0], 400);
  const lastBrownout = { id: outage.id, code: 'restored' };
  assert.equal((await sync({ ...ready, ack: outage.id, lastBrownout }))[1].job, undefined);
  assert.deepEqual((await status()).game.lastBrownout, lastBrownout);
  assert.deepEqual(await hooks(), [429, { error: 'cooldown', retryAfterMs: 30_000 }]);
  advance(30_000);
  await sync(ready);
  assert.equal((await hooks({ switchTag: 'Assembly Wing', durationSeconds: 8 }))[0], 202);
  await post('disarm');
  assert.equal((await sync(ready))[1].job, undefined);
});

test('Choreographed fireworks retain their fixed counts and require the new game capability', async t => {
  const { sync, post, status } = await start(t);
  const hooks = body => post('hooks/fireworks', body, 'hook');
  assert.equal((await sync({ saluteFree: 25, saluteShows: 'yes' }))[0], 400);
  assert.equal((await sync({ saluteFree: 25 }))[0], 200);
  assert.deepEqual(await hooks({ show: 'fan' }), [409, { error: 'fireworks_show_unavailable' }]);

  const [mixedStatus, mixed] = await hooks({ show: 'mixed', count: 7 });
  assert.equal(mixedStatus, 202);
  assert.deepEqual((await sync({ saluteFree: 25 }))[1].job, { id: mixed.id, effect: 'salute', count: 7 });
  assert.equal((await sync({ saluteFree: 25, ack: mixed.id }))[1].job, undefined);

  const ready = { saluteFree: 25, saluteShows: true };
  assert.equal((await sync(ready))[0], 200);
  assert.equal((await status()).game.saluteShows, true);
  assert.deepEqual(await hooks({ show: 'unknown' }), [400, { error: 'invalid_fireworks_show' }]);
  assert.deepEqual(await hooks({ show: 'fan', count: 8 }), [400, { error: 'invalid_fireworks_count' }]);
  for (const [show, count] of [['fan', 9], ['cascade', 12], ['finale', 18]]) {
    const [code, receipt] = await hooks({ show });
    assert.equal(code, 202);
    assert.equal(receipt.count, count);
    assert.equal(receipt.selectedPreset, show);
    assert.equal((await sync({ saluteFree: 25 }))[1].job, undefined);
    assert.equal((await sync({ ...ready, saluteFree: count - 1 }))[1].job, undefined);
    assert.deepEqual((await sync(ready))[1].job, { id: receipt.id, effect: 'salute', count, show });
    assert.equal((await sync({ ...ready, ack: receipt.id }))[1].job, undefined);
  }
});

test('a whole blocked fireworks show reserves capacity across a long hold', async t => {
  const { sync, post, status, advance } = await start(t);
  const hooks = body => post('hooks/fireworks', body, 'hook');
  const ready = { saluteFree: 25, saluteShows: true, saluteHeld: 0 };
  for (const changes of [
    { saluteHeld: 1 },
    { ...ready, saluteHeld: -1 },
    { ...ready, saluteHeld: 0.5 },
    { ...ready, saluteFree: 16, saluteHeld: 10 }
  ]) {
    assert.deepEqual(await sync(changes), [400, { error: 'invalid_game_status' }]);
  }
  assert.equal((await sync(ready))[0], 200);
  const [fanCode, fan] = await hooks({ show: 'fan' });
  assert.equal(fanCode, 202);
  const [, initial] = await sync(ready);
  assert.deepEqual(initial.job, { id: fan.id, effect: 'salute', count: 9, show: 'fan' });

  const held = { ...ready, ack: fan.id, saluteFree: 16, saluteHeld: 9 };
  assert.equal((await sync(held))[1].job, undefined);
  const [finaleCode, finale] = await hooks({ show: 'finale' });
  assert.equal(finaleCode, 202);
  assert.equal(finale.waitingForGame, true);
  assert.equal((await sync(held))[1].job, undefined);
  assert.equal((await status()).game.saluteHeld, 9);

  advance(1_000_000);
  const offline = await status();
  assert.equal(offline.connected, false);
  assert.equal(offline.game.saluteHeld, 9);
  assert.equal(offline.queued, 1);
  const [, paused] = await sync({ ...held, ready: false, respawning: true });
  assert.equal(paused.epoch, initial.epoch);
  assert.equal(paused.job, undefined);
  assert.equal((await sync(held))[1].job, undefined);

  const fanPlaying = { ...held, saluteHeld: 0 };
  assert.equal((await sync(fanPlaying))[1].job, undefined);
  const freeForFinale = { ...fanPlaying, saluteFree: 18 };
  const [, resumed] = await sync(freeForFinale);
  assert.equal(resumed.epoch, initial.epoch);
  assert.deepEqual(resumed.job, { id: finale.id, effect: 'salute', count: 18, show: 'finale' });
  assert.equal((await status()).game.saluteHeld, 0);
  assert.equal((await sync({ ...freeForFinale, ack: finale.id, saluteFree: 0 }))[1].job, undefined);
  assert.equal((await status()).queued, 0);

  await post('disarm');
  const [, disarmed] = await sync(ready);
  assert.equal(disarmed.armed, false);
  assert.notEqual(disarmed.epoch, initial.epoch);
  assert.equal((await status()).game.saluteHeld, 0);
});

test('a blocked player action waits and explicit disarm or world change clears pending work', async t => {
  const { sync, post, redeem, advance } = await start(t);
  await sync({ turnReady: false });
  const [actionCode, action] = await redeem('turn');
  assert.equal(actionCode, 202);
  assert.equal((await sync({ turnReady: false }))[1].backpackCommand, undefined);
  advance(120_000);
  assert.equal((await sync({ turnReady: true }))[1].backpackCommand.id, action.id);
  assert.equal((await redeem('cluster'))[0], 202);
  await post('disarm');
  const [, disarmed] = await sync({ turnReady: true });
  assert.equal(disarmed.armed, false);
  assert.equal(disarmed.backpackCommand, undefined);
  await post('arm');
  assert.equal((await sync())[1].job, undefined);
  assert.equal((await redeem('cluster'))[0], 202);
  advance(10_000);
  const [, replacement] = await sync({ session: randomUUID() });
  assert.equal(replacement.armed, false);
  assert.equal(replacement.job, undefined);
});

test('Pioneer Pop preserves strength while the game is unready and records the result once', async t => {
  const { sync, post, advance } = await start(t);
  const route = 'hooks/pioneer-pop';
  assert.equal((await post(route, { strength: 'high' }))[0], 401);
  assert.deepEqual(await post(route, {}, 'hook'), [409, { error: 'pioneer_pop_unavailable' }]);
  assert.equal((await sync({ pioneerPopReady: 'true' }))[0], 400);
  assert.equal((await sync({ pioneerPopReady: false }))[0], 200);
  assert.deepEqual(await post(route, { strength: 'extreme' }, 'hook'), [400, { error: 'invalid_pioneer_pop_strength' }]);
  assert.deepEqual(await post(route, { strength: null }, 'hook'), [400, { error: 'invalid_pioneer_pop_strength' }]);
  assert.deepEqual(await post(route, { strength: 10 }, 'hook'), [400, { error: 'invalid_pioneer_pop_strength' }]);
  assert.deepEqual(await post(route, { multiplier: 10 }, 'hook'), [400, { error: 'invalid_pioneer_pop_fields' }]);

  const [code, receipt] = await post(route, { strength: 'high', eventId: 'pop-1' }, 'hook');
  assert.equal(code, 202);
  assert.equal(receipt.waitingForGame, true);
  assert.deepEqual(await post(route, { strength: 'high', eventId: 'pop-1' }, 'hook'), [200, { duplicate: true }]);
  assert.equal((await sync({ pioneerPopReady: false }))[1].backpackCommand, undefined);
  assert.equal((await sync({ ready: false, respawning: true, pioneerPopReady: true }))[1].backpackCommand, undefined);
  assert.equal((await sync({ slow: true, pioneerPopReady: true }))[1].backpackCommand, undefined);
  const command = { id: receipt.id, action: 'pioneer-pop', strength: 'high' };
  assert.deepEqual((await sync({ pioneerPopReady: true }))[1].backpackCommand, command);
  const last = { id: command.id, action: command.action, code: 'popped', stacks: 0 };
  assert.equal((await sync({ pioneerPopReady: true,
    backpack: { ready: false, snapshot: false, recovery: false, last } }))[1].backpackCommand, undefined);
  assert.equal((await sync({ pioneerPopReady: true }))[1].backpackCommand, undefined);

  assert.deepEqual(await post(route, {}, 'hook'), [429, { error: 'cooldown', retryAfterMs: 12_000 }]);
  advance(12_000);
  await sync({ pioneerPopReady: true });
  assert.equal((await post(route, {}, 'hook'))[0], 202);
  assert.equal((await sync({ pioneerPopReady: true }))[1].backpackCommand.strength, 'standard');
});

test('Pioneer Pop forwards the 5x and 20x strengths without changing the action', async t => {
  const { sync, post, advance } = await start(t);
  const route = 'hooks/pioneer-pop';
  const ready = { pioneerPopReady: true };
  assert.equal((await sync(ready))[0], 200);

  for (const strength of ['5x', '20x']) {
    const [status, receipt] = await post(route, { strength }, 'hook');
    assert.equal(status, 202);
    const command = { id: receipt.id, action: 'pioneer-pop', strength };
    assert.deepEqual((await sync(ready))[1].backpackCommand, command);

    const last = { id: command.id, action: command.action, code: 'popped', stacks: 0 };
    assert.equal((await sync({ ...ready,
      backpack: { ready: false, snapshot: false, recovery: false, last } }))[1].backpackCommand, undefined);
    advance(12_000);
    assert.equal((await sync(ready))[0], 200);
  }
});

test('operator mob recovery clears the queue, is retried until acknowledged, and holds rearming', async t => {
  const { sync, post, redeem } = await start(t);
  const emptyRecovery = { id: '', running: false, removed: 0, failed: 0 };
  assert.deepEqual(await post('recover-mobs'), [409, { error: 'mob_recovery_unavailable' }]);
  assert.equal((await sync({ mobRecovery: emptyRecovery }))[0], 200);
  assert.equal((await post('recover-mobs', {}, 'hook'))[0], 401);
  assert.equal((await redeem('cluster'))[0], 202);
  const [, before] = await sync({ mobRecovery: emptyRecovery });
  assert.ok(before.job);
  assert.equal((await redeem('hog'))[0], 202);

  const [code, request] = await post('recover-mobs');
  assert.equal(code, 202);
  assert.equal(request.state, 'queued');
  assert.deepEqual(await post('recover-mobs'), [202, request]);
  const [, delivery] = await sync({ mobRecovery: emptyRecovery });
  assert.equal(delivery.armed, false);
  assert.notEqual(delivery.epoch, before.epoch);
  assert.equal(delivery.recoverMobs, request.id);
  assert.equal(delivery.job, undefined);
  assert.equal((await sync({ mobRecovery: emptyRecovery }))[1].recoverMobs, request.id);
  assert.deepEqual(await post('arm'), [409, { error: 'mob_recovery_in_progress' }]);

  const running = { id: request.id, running: true, removed: 1, failed: 0 };
  const mobs = { spawned: 4, killed: 1, missing: 0, despawned: 1 };
  const [, progress] = await sync({ mobRecovery: running, ready: false, active: 2, mobs });
  assert.equal(progress.recoveryAck, request.id);
  assert.equal(progress.recoverMobs, undefined);
  assert.deepEqual(await post('recover-mobs'), [202, { id: request.id, state: 'running' }]);
  assert.equal((await redeem('cluster'))[0], 409);
  assert.equal((await post('arm'))[0], 409);
  assert.equal((await sync({ mobRecovery: running, ready: false, active: 3, mobs }))[0], 400);

  const [, completed] = await sync({ mobRecovery: { ...running, running: false, removed: 3 },
    mobs: { ...mobs, despawned: 3 } });
  assert.equal(completed.armed, false);
  assert.equal(completed.job, undefined);
  assert.equal((await post('arm'))[1].armed, true);
  assert.equal((await sync())[1].job, undefined);
});

test('a console recovery disarms the bridge and acknowledges the same recovery on later heartbeats', async t => {
  const { sync, post, redeem } = await start(t);
  assert.equal((await redeem('cluster'))[0], 202);
  const [, armed] = await sync();
  const running = { id: randomUUID(), running: true, removed: 0, failed: 0 };
  const [, first] = await sync({ ready: false, mobRecovery: running });
  assert.equal(first.armed, false);
  assert.equal(first.recoveryAck, running.id);
  assert.notEqual(first.epoch, armed.epoch);
  const [, second] = await sync({ ready: false, mobRecovery: running });
  assert.equal(second.epoch, first.epoch);
  assert.equal((await post('arm'))[0], 409);
  await sync({ mobRecovery: { ...running, running: false } });
  assert.equal((await post('arm'))[0], 200);
  assert.equal((await sync())[1].job, undefined);
});

test('mob recovery preserves arming, clears older work, and releases new redeems after cleanup', async t => {
  const { sync, post, redeem } = await start(t);
  const idle = { id: '', running: false, removed: 0, failed: 0, keepArmed: true };
  assert.equal((await sync({ mobRecovery: idle }))[0], 200);
  assert.equal((await redeem('hog'))[0], 202);
  const [, before] = await sync({ mobRecovery: idle });
  assert.ok(before.job);

  const [code, request] = await post('recover-mobs');
  assert.equal(code, 202);
  const [redeemCode, receipt] = await redeem('cluster');
  assert.equal(redeemCode, 202);
  assert.equal(receipt.waitingForGame, true);

  const [, starting] = await sync({ mobRecovery: idle });
  assert.equal(starting.armed, true);
  assert.equal(starting.recoverMobs, request.id);
  assert.notEqual(starting.epoch, before.epoch);
  assert.equal(starting.job, undefined);

  const active = { ...idle, id: request.id, running: true };
  const [, paused] = await sync({ ready: false, mobRecovery: active });
  assert.equal(paused.armed, true);
  assert.equal(paused.recoveryAck, request.id);
  assert.equal(paused.epoch, starting.epoch);
  assert.equal(paused.job, undefined);

  const [, completed] = await sync({ mobRecovery: { ...active, running: false } });
  assert.equal(completed.armed, true);
  assert.equal(completed.job.id, receipt.id);
  assert.equal((await sync({ ack: receipt.id, mobRecovery: { ...active, running: false } }))[1].job, undefined);
});

test('manual disarm during a console recovery remains in effect after completion', async t => {
  const { sync, post, redeem } = await start(t);
  assert.equal((await redeem('hog'))[0], 202);
  const active = { id: randomUUID(), running: true, removed: 0, failed: 0, keepArmed: true };
  const [, started] = await sync({ ready: false, mobRecovery: active });
  assert.equal(started.armed, true);
  assert.equal(started.recoveryAck, active.id);
  assert.equal(started.job, undefined);
  assert.equal((await redeem('cluster'))[0], 202);
  assert.equal((await post('disarm'))[1].armed, false);
  const [, complete] = await sync({ mobRecovery: { ...active, running: false } });
  assert.equal(complete.armed, false);
  assert.equal(complete.job, undefined);
  assert.equal((await redeem('hog'))[0], 409);
});
