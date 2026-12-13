// Run with node --experimental-test-coverage --test tests/live-scope.test.cjs.
// Exercise the actual embedded controller without a browser or native DLL.
const { test } = require('node:test');
const assert = require('node:assert/strict');
const { readFileSync } = require('node:fs');
const { join } = require('node:path');
const vm = require('node:vm');
const ui = readFileSync(join(__dirname, '../dotnet/Spice.App/WorkbenchUi.cs'), 'utf8');
const source = ui.slice(ui.indexOf('    function appendLiveBatch('), ui.indexOf('    function cycleBypassSelected()'));
function harness() {
  const status = {}, button = {}, plots = [], calls = [];
  const ctx = vm.createContext({
    document: { getElementById: id => id === 'btn-live-run' ? button : status },
    currentSchem: {}, liveCtrl: {}, AbortSignal, setTimeout: resolve => resolve(),
    applyLiveLookOverlay() {}, fmtSiAxis: String,
    schemWaveViewer: { activeSignals: new Set(['v(out)']), measReqToken: 0,
      measEl: { style: {} }, setDataset(data) { plots.push(data); } },
    fetch: async (path, options) => {
      const action = path.split('/').pop();
      if (action === 'start') {
        const { method, startup } = JSON.parse(options.body);
        assert.deepEqual([method, startup], [2, 1]); // BDF2 and initial conditions, matching Simulate
      }
      calls.push(action);
      assert.ok(calls.length <= 10);
      const data = action === 'start' ? { session_id: 'a' } :
        action === 'step' ? await ctx.step() : {};
      return { ok: !data.error, json: async () => data };
    }
  });
  vm.runInContext(source, ctx, { filename: 'live-scope.js' });
  return { ctx, status, button, plots, calls };
}
const batch = axis => ({ axis, series: { 'v(out)': axis.map(t => t * 2) } });
test('bounded time and voltage alignment across irregular chunks, seed 1213', () => {
  const { ctx } = harness();
  let seed = 1213, t = 0, data = batch([]);
  for (let n = 0; n < 256; n++) {
    seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
    data = ctx.appendLiveBatch(data, batch(Array.from({ length: 1 + seed % 31 }, () => ++t)));
    assert.equal(data.axis.length, Math.min(t, 240));
    assert.equal(data.axis[0], t - data.axis.length + 1);
    assert.deepEqual([...data.series['v(out)']], [...data.axis].map(x => x * 2));
  }
  const changed = ctx.appendLiveBatch(data, { axis: [t+1], series: { other: [3] } });
  assert.equal(changed.axis.length, 1);
});
test('reject malformed samples without publishing partial results', () => {
  const { ctx } = harness();
  const prev = batch([1]);
  for (const value of [batch([]), batch([1]), batch([2,2]), batch([NaN]), batch([3,2]),
    { axis:[2], series:{} }, { axis:[2], series:{a:[Infinity]} }, { axis:[2], series:{a:[]} }])
    assert.throws(() => ctx.appendLiveBatch(prev, value), /Invalid or stalled/);
  assert.deepEqual(prev, batch([1]));
});
test('an edit supersedes a pending step and failure stops the session', async () => {
  const { ctx, plots, calls, status, button } = harness();
  let n = 0;
  ctx.step = async () => {
    if (++n === 1) { ctx.hotSwapLiveIfRunning(); return batch([1]); }
    if (n === 2) return batch([2]);
    return { error: 'Newton failure' };
  };
  await ctx.toggleLiveRun();
  assert.deepEqual(calls, ['start','step','edit','step','step','stop']);
  assert.equal(plots.length, 1);
  assert.deepEqual([...plots[0].axis], [2]);
  assert.match(status.textContent, /Newton failure/);
  assert.equal(button.disabled, false);
});
test('stop discards an outstanding result and disposes exactly once', async () => {
  const { ctx, plots, calls, status } = harness();
  ctx.step = async () => { await ctx.toggleLiveRun(); return batch([1]); };
  await ctx.toggleLiveRun();
  assert.deepEqual(calls, ['start','step','stop']);
  assert.equal(plots.length, 0);
  assert.match(status.textContent, /Stopped/);
});


test('schematic scope dispatches the native control rather than the RLC demo', () => {
  const binding = ui.split('\n').find(line => line.includes("getElementById('btn-schem-live').addEventListener"));
  let dispatches = 0;
  const controls = {
    'btn-schem-live': { addEventListener(type, handler) { assert.equal(type, 'click'); handler(); } },
    'btn-live-run': { click() { dispatches++; } }
  };
  vm.runInNewContext(binding, { document: { getElementById: id => controls[id] } });
  assert.equal(dispatches, 1);
});
