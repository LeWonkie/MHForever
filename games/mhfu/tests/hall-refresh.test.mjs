import { test } from 'node:test';
import assert from 'node:assert/strict';
import { RefreshCoordinator } from '../tools/hall-refresh.mjs';
const ready = { hallEnabled: true, frameBoundary: true, stagingFree: true, stagingOwned: true };
const clean = { committed: false, cleanupComplete: true, originalIntact: true };
const success = { ...clean, committed: true };
function fixture() {
  const c = new RefreshCoordinator();
  c.join('peer', 'session', 'old');
  return c;
}
test('unchanged, duplicate, invalid and out-of-order updates', () => {
  const c = fixture();
  assert.equal(c.announce('peer','session',1,'old',true),true);
  assert.equal(c.announce('peer','session',1,'new',true),false);
  assert.equal(c.announce('peer','session',2,'new',false),false);
  assert.equal(c.announce('peer','session',0,'new',true),false);
  assert.equal(c.begin(ready),null);
});
test('defer when disabled, resources exhausted or outside frame boundary', () => {
  const c = fixture(); c.announce('peer','session',1,'new',true);
  for (const key of ['hallEnabled','frameBoundary','stagingFree']) assert.equal(c.begin({...ready,[key]:false}),null);
  const t = c.begin(ready); assert.ok(t); assert.equal(c.begin(ready),null);
  assert.equal(c.canCommit(t,{...ready,stagingOwned:false}),false);
  assert.equal(c.canCommit(t,ready),true);
  assert.equal(c.finish(t,success,ready),true); assert.equal(c.begin(ready),null);
});
test('latest revision coalesces and invalidates in-flight work', () => {
  const c = fixture(); c.announce('peer','session',1,'first',true);
  const t = c.begin(ready); c.announce('peer','session',2,'second',true);
  assert.equal(c.canCommit(t,ready),false); assert.equal(c.finish(t,clean),true);
  const next = c.begin(ready); assert.equal(next.appearance,'second');
  assert.equal(c.finish(t,success,ready),false); assert.equal(c.canCommit(next,ready),true);
  assert.equal(c.finish(next,success,ready),true);
});
test('departure and rejoin cannot reuse old in-flight token', () => {
  const c = fixture(); c.announce('peer','session',1,'new',true); const t = c.begin(ready);
  c.leave('peer','session'); c.join('peer','new-session','other');
  assert.equal(c.announce('peer','session',2,'stale',true),false);
  assert.equal(c.canCommit(t,ready),false); assert.equal(c.finish(t,clean),true);
  assert.equal(c.begin(ready),null);
});
test('clean rollback retries but failed cleanup quarantines staging', () => {
  const c = fixture(); c.announce('peer','session',1,'new',true);
  assert.equal(c.finish(c.begin(ready),clean),true);
  const t = c.begin(ready); assert.ok(t);
  assert.equal(c.finish(t,{...clean,cleanupComplete:false}),false);
  assert.equal(c.begin(ready),null);
});
test('stale commit or failed restore permanently quarantines', () => {
  for (const failure of ['stale','restore']) {
    const c = fixture(); c.announce('peer','session',1,'new',true); const t = c.begin(ready);
    if (failure === 'stale') c.announce('peer','session',2,'other',true);
    assert.equal(c.finish(t,failure === 'stale' ? success : {...clean,originalIntact:false},ready),false);
    assert.equal(c.begin(ready),null);
  }
});

test('claiming a commit without a current safe boundary quarantines', () => {
  const c = fixture(); c.announce('peer','session',1,'new',true);
  const t = c.begin(ready);
  assert.equal(c.finish(t,success,{...ready,frameBoundary:false}),false);
  assert.equal(c.begin(ready),null);
});
