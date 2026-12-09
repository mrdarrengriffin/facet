import fs from 'node:fs';
const CJ = JSON.parse(fs.readFileSync(new URL('../../tokens/colour.json', import.meta.url))), C = CJ.colours;
const is = (hex, tok) => !!hex && [C[tok].dark, C[tok].light].some((v) => v.toUpperCase() === String(hex).toUpperCase());
const inBox = (o, b) => o.x >= b.x && o.y >= b.y && o.x + o.w <= b.x + b.w && o.y + o.h <= b.y + b.h;
// Entity tile (components/entity_tile.cpp) on its own, and the Home light cards built from it (screens/home.cpp:
// status = "level" of the light, on = its state) driven through the fake Home Assistant: the state line must follow
// the live HA state after a tap, an outside change, unavailable and a reconnect.
// the head draws the name in caps (type label): the first words beside the icon, the rest on the line under it; a
// name two lines do not hold ends in "..."
const name = (label) => {
  const w = label.split(' '), parts = w.flatMap((_, i) => [w.slice(0, i + 1).join(' '), w.slice(i).join(' ')]);
  return new RegExp(`^(${parts.join('|')})$|^${label.slice(0, 4)}[^]*(\\.\\.\\.|…)$`, 'i');
};
const tile = (t, label) => t.part('entity_tile', name(label));
const status = (t, label) => { const p = tile(t, label); return p ? p.texts.filter((s) => !name(label).test(s)) : null; };
const tileBg = (t, label) => { const p = tile(t, label); return p && t.objs().find((o) => o.box && o.x === p.x && o.y === p.y && o.w === p.w && o.h === p.h)?.bg; };
const HOME_LIGHTS = { Ceiling: 'light.living_room_ceiling', 'Sofa table': 'light.sofa_lamp', Chair: 'light.reading_lamp' };
export default {
  id: 'entity_tile', family: 'cards', about: 'Small card for one entity: name + state line, tap toggles or opens. Home light cards (device) included.',
  tests: [
    // ---- the component
    { name: 'Home 1x1: an ordinary long name in two lines (the rest under the icon; at 1x a step down to c-label), no "..."; a short one in one', async run(t) {
      const N = { 'light.sofa_table_light': 'Sofa Table Light', 'light.office_ceiling_light': 'Office Ceiling Light', 'light.driveway_floodlight': 'Driveway Floodlight', 'light.chair': 'Chair' };
      for (const [e, f] of Object.entries(N)) t.ha.s[e] = { '': 'off', friendly_name: f, supported_color_modes: '["brightness"]' };
      await t.device({ v: 2, rev: 9, start: 'p', pages: [{ id: 'p', kind: 'home', name: 'Home', cards: Object.keys(N).map((e) => ({ t: 'light', e, size: '1x1', tap: 'toggle' })) }] });
      t.wait(600);
      for (const f of Object.values(N)) {
        const p = t.part('entity_tile', new RegExp(`^${f.split(' ')[0]}`, 'i')), lines = p ? p.texts.filter((s) => name(f).test(s)) : [];
        t.eq(lines.join(' ').toUpperCase(), f.toUpperCase(), `${f}: the whole name in its lines`);
        t.eq(lines.length, f.includes(' ') ? 2 : 1, `${f}: lines`);
        t.ok(!lines.some((s) => /(\.\.\.|…)$/.test(s)), `${f}: no "..."`);
      }
    } },
    { name: 'shows its name and status', mount: ['entity_tile', { label: 'Sofa table', status: '64%', on: true }], run(t) {
      t.has(t.texts(), name('Sofa table'), 'name'); t.has(status(t, 'Sofa table'), /^64%$/i, 'status');
    } },
    { name: 'tap on an on toggle tile: tap event + toggle-off', mount: ['entity_tile', { label: 'Sofa table', on: true }], run(t) {
      const ev = t.tap(name('Sofa table')); t.emitted(ev, 'tap', /Sofa table/); t.sounds(ev, ['toggle-off']);
    } },
    { name: 'tap on an off toggle tile: toggle-on', mount: ['entity_tile', { label: 'Chair', on: false, status: 'Off' }], run(t) {
      t.sounds(t.tap(name('Chair')), ['toggle-on']);
    } },
    { name: 'act open: open sound, one tap', mount: ['entity_tile', { label: 'Blind', act: 'open', on: false }], run(t) {
      const ev = t.tap(name('Blind')); t.sounds(ev, ['open']); t.eq(ev.filter((e) => e.name === 'tap').length, 1, 'tap count');
    } },
    { name: 'act none (sensor): a tap does nothing', mount: ['entity_tile', { label: 'Garage', act: 'none', on: false, status: '18.5 °C' }], run(t) {
      const ev = t.tap(name('Garage')); t.notEmitted(ev, 'tap'); t.silent(ev);
    } },
    { name: 'hold fires at most one tap', mount: ['entity_tile', { label: 'Sofa table' }], run(t) {
      t.ok(t.hold(name('Sofa table')).filter((e) => e.name === 'tap').length <= 1, 'one tap at most');
    } },
    { name: 'unavailable: no tap, error only', mount: ['entity_tile', { label: 'Sofa table', state: 'unavailable' }], run(t) {
      const ev = t.tap(name('Sofa table')); t.notEmitted(ev, 'tap'); t.sounds(ev, ['error']);
    } },
    { name: 'missing: "Not found", no tap; to unavailable: "Unavailable"', mount: ['entity_tile', { label: 'Sofa table', state: 'missing' }], run(t) {
      t.has(t.texts(), /^not found$/i, 'word (caps: type label)'); t.hasNot(t.texts(), /^unavailable$/i, 'not the other word');
      const ev = t.tap(name('Sofa table')); t.notEmitted(ev, 'tap'); t.sounds(ev, ['error']);
      t.update({ state: 'unavailable' }); t.has(t.texts(), /^unavailable$/i, 'unavailable word'); t.hasNot(t.texts(), /^not found$/i, 'missing word gone');
    } },
    { name: 'update status + on: new line shows, silently', mount: ['entity_tile', { label: 'Sofa table', status: '64%', on: true }], run(t) {
      const ev = t.update({ status: 'Off', on: false }); t.silent(ev);
      t.has(status(t, 'Sofa table'), /^off$/i, 'status after update'); t.hasNot(status(t, 'Sofa table'), /64%/, 'old status');
    } },
    // the card keeps the surface: on shows in the icon (accent) and the state (accent-text), never a filled card
    { name: 'on and off: the card stays the surface', mount: ['entity_tile', { label: 'Sofa table', status: '64%', on: true }], run(t) {
      t.ok(is(tileBg(t, 'Sofa table'), 'surface'), `on: fill ${tileBg(t, 'Sofa table')}`);
      t.ok(!is(tileBg(t, 'Sofa table'), 'accent'), 'on: not the accent');
      const st = t.objs().find((o) => o.text === '64%' && inBox(o, tile(t, 'Sofa table')));
      t.ok(st && is(st.ink, 'accent-text'), `on: state ink ${st?.ink}`);
      t.update({ on: false, status: 'Off' });
      t.ok(is(tileBg(t, 'Sofa table'), 'surface'), `off: fill ${tileBg(t, 'Sofa table')}`);
      t.update({ on: true, status: '64%' });
      t.ok(is(tileBg(t, 'Sofa table'), 'surface'), `on again: fill ${tileBg(t, 'Sofa table')}`);
    } },
    { name: 'taps both ways keep the surface', mount: ['entity_tile', { label: 'Chair', on: false, status: 'Off' }], run(t) {
      t.ok(is(tileBg(t, 'Chair'), 'surface'), 'off: surface'); t.tap(name('Chair')); t.wait(600);
      t.ok(is(tileBg(t, 'Chair'), 'surface'), `on after a tap: ${tileBg(t, 'Chair')}`);
      t.tap(name('Chair')); t.wait(600);
      t.ok(is(tileBg(t, 'Chair'), 'surface'), `off after a tap: ${tileBg(t, 'Chair')}`);
    } },
    { name: 'sensor (act none) stays unfilled', mount: ['entity_tile', { label: 'Garage', act: 'none', on: false, status: '18.5 °C' }], run(t) {
      t.ok(is(tileBg(t, 'Garage'), 'surface'), 'surface');
    } },
    // ---- Home light cards on the device, live HA
    { name: 'Home: light cards show their HA level', async run(t) {
      await t.device('house');
      for (const [label, e] of Object.entries(HOME_LIGHTS)) {
        const on = t.ha.get(e) === 'on', want = on ? `${Math.round(t.ha.get(e, 'brightness') / 2.55)}%` : 'Off';
        t.has(status(t, label) || [], new RegExp(`^${want}$`, 'i'), `${label} state line`);
      }
    } },
    { name: 'Home: toggling Sofa table calls HA and the state line follows', async run(t) {
      await t.device('house');
      t.ha.set('light.sofa_lamp', 'on', { brightness: 115 });
      t.tap(name('Sofa table')); t.call({ service: 'light.toggle', entity: 'light.sofa_lamp' }, 'toggle call');
      t.has(status(t, 'Sofa table') || [], /^off$/i, 'after turning off');
      t.tap(name('Sofa table')); t.has(status(t, 'Sofa table') || [], /^45%$/, 'after turning back on');
    } },
    { name: 'Home: Chair off -> on shows its brightness, not Off', async run(t) {
      await t.device('house');
      t.ha.set('light.reading_lamp', 'off', { brightness: null });
      t.tap(name('Chair')); t.hasNot(status(t, 'Chair') || [], /^off$/i, 'state line after turning on');
      t.has(status(t, 'Chair') || [], /^(\d+%|on)$/i, 'shows a level');
    } },
    { name: 'Home: a light that turns off shows Off, not its last brightness (ceiling at 50%)', async run(t) {
      await t.device('house');
      t.ha.set('light.living_room_ceiling', 'on', { brightness: 128 }); t.has(status(t, 'Ceiling') || [], /^50%$/, 'on at 50%');
      t.ha.set('light.living_room_ceiling', 'off', { brightness: null }); t.has(status(t, 'Ceiling') || [], /^off$/i, 'off');
      t.ha.set('light.living_room_ceiling', 'off', { brightness: 128 }); t.has(status(t, 'Ceiling') || [], /^off$/i, 'off even if HA still reports a brightness');
    } },
    { name: 'Home: outside changes (HA, not a tap) update the line silently', async run(t) {
      await t.device('house');
      t.ha.set('light.sofa_lamp', 'off', { brightness: null }); let ev = t.wait(600);
      t.has(status(t, 'Sofa table') || [], /^off$/i, 'off'); t.silent(ev, 'outside off');
      t.ha.set('light.sofa_lamp', 'on', { brightness: 255 }); ev = t.wait(600);
      t.has(status(t, 'Sofa table') || [], /^100%$/, 'on 100%'); t.silent(ev, 'outside on');
    } },
    { name: 'Home: unavailable light: no HA call on tap, comes back with its level', async run(t) {
      await t.device('house');
      t.ha.unavailable('light.sofa_lamp'); const n = t.ha.calls.length;
      const ev = t.tap(name('Sofa table')); t.eq(t.ha.calls.length, n, 'HA calls while unavailable'); t.sounds(ev, ['error']);
      t.ha.set('light.sofa_lamp', 'on', { brightness: 115 }); t.has(status(t, 'Sofa table') || [], /^45%$/, 'back');
      t.emitted(t.tap(name('Sofa table')), 'ha', /light\.sofa_lamp/, 'taps again once back');
    } },
    { name: 'Home: the panel theme set unlike the stage: taps keep the panel\'s card surface (Guition black off card)', async run(t) {
      await t.device('house');
      const bg0 = String(tileBg(t, 'Sofa table') || '').toUpperCase();
      const stageLight = bg0 === C.surface.light.toUpperCase(), want = stageLight ? 'dark' : 'light';
      t.b.str('theme', (a) => t.b.str(want, (v) => t.b.m.UTF8ToString(t.b.m._fw_setting(a, v)))); t.wait(1200);
      const surf = C.surface[want].toUpperCase(), bg = () => String(tileBg(t, 'Sofa table') || '').toUpperCase();
      t.eq(bg(), surf, `${want} panel: card surface`);
      for (const s of ['on', 'off', 'on']) {
        t.ha.set('light.sofa_lamp', s === 'on' ? 'off' : 'on', s === 'on' ? { brightness: null } : { brightness: 115 }); t.wait(600);
        t.tap(name('Sofa table')); t.wait(600); t.eq(bg(), surf, `after a tap to ${s}`);
      }
    } },
    { name: 'Home: on -> off -> another accent -> on: the current accent; a tile lit before the change follows it', async run(t) {
      await t.device('house');
      const light = String(tileBg(t, 'Sofa table') || '').toUpperCase() === C.surface.light.toUpperCase();
      const set = CJ.accent.sets.find((a) => a.id !== (t.setting('accent') || CJ.accent.default));
      const ink = (label, re) => t.objs().find((o) => o.text && re.test(o.text) && inBox(o, tile(t, label)))?.ink;
      t.ha.set('light.living_room_ceiling', 'on', { brightness: 128 }); t.ha.set('light.sofa_lamp', 'on', { brightness: 115 }); t.wait(600);
      t.tap(name('Sofa table')); t.wait(600); t.has(status(t, 'Sofa table') || [], /^off$/i, 'sofa off');
      t.b.str('accent', (a) => t.b.str(set.id, (v) => t.b.m.UTF8ToString(t.b.m._fw_setting(a, v)))); t.wait(1500);
      const want = set[light ? 'light' : 'dark']['accent-text'].toUpperCase();
      t.eq(String(ink('Ceiling', /^50%$/) || '').toUpperCase(), want, `lit before the change: ${set.id} accent text`);
      t.tap(name('Sofa table')); t.wait(600);
      t.eq(String(ink('Sofa table', /^\d+%$/) || '').toUpperCase(), want, `on after the change: ${set.id} accent text`);
      t.eq(String(tileBg(t, 'Sofa table') || '').toUpperCase(), C.surface[light ? 'light' : 'dark'].toUpperCase(), 'still the surface');
    } },
    { name: 'Home: a sensor card with a 110-character entity id (HA allows 255) is taken and shows its state', async run(t) {
      const e = 'sensor.octopus_energy_electricity_' + 'a1b2c3d4e5'.repeat(6) + '_current_demand_now';
      t.ok(e.length >= 110, `id length ${e.length}`);
      t.ha.s[e] = { '': '412', friendly_name: 'Current demand', unit_of_measurement: 'W' };
      await t.device({ v: 2, rev: 9, start: 'p', pages: [{ id: 'p', kind: 'home', name: 'Home', cards: [{ t: 'sensor', e, size: '1x1' }] }] });
      t.wait(600);
      t.has(status(t, 'Current demand') || [], /^412 W$/, 'its state');
    } },
    { name: 'Home: unknown is normal for a button, an input button and a scene (never pressed): available, the tap calls HA; a sensor unknown is Unavailable', async run(t) {
      const E = { 'button.doorbell_chime': ['Doorbell chime', 'button.press'], 'input_button.reset_count': ['Reset count', 'input_button.press'], 'scene.movie_night': ['Movie night', 'scene.turn_on'] };
      for (const [e, [f]] of Object.entries(E)) t.ha.s[e] = { '': 'unknown', friendly_name: f };
      t.ha.s['sensor.outside_temp'] = { '': 'unknown', friendly_name: 'Outside temp' };
      await t.device({ v: 2, rev: 9, start: 'p', pages: [{ id: 'p', kind: 'home', name: 'Home', cards: [...Object.keys(E).map((e) => ({ t: 'entity', e, size: '1x1', tap: 'run' })), { t: 'entity', e: 'sensor.outside_temp', size: '1x1', tap: 'none' }] }] });
      t.wait(600);
      for (const [e, [f, svc]] of Object.entries(E)) {
        t.ok(!(status(t, f) || []).some((s) => /unavailable/i.test(s)), `${f}: not Unavailable (${JSON.stringify(status(t, f))})`);
        t.tap(name(f)); t.call({ service: svc, entity: e }, `${f}: tap`);
      }
      t.has(status(t, 'Outside temp') || [], /^unavaila/i, 'a sensor at unknown is still Unavailable (cut to fit at 1x)');
    } },
    { name: 'Home: a 1x1 Media card says what the player is doing, not Off (#182): the title while playing or paused, Playing without one, Off', async run(t) {
      t.ha.s['media_player.kitchen'] = { '': 'playing', friendly_name: 'Kitchen', media_title: 'Halo' };
      await t.device({ v: 2, rev: 9, start: 'p', pages: [{ id: 'p', kind: 'home', name: 'Home', cards: [{ t: 'media', e: 'media_player.kitchen', size: '1x1' }, { t: 'media', e: 'media_player.kitchen', size: 'half' }] }] });
      t.wait(600);
      t.has(status(t, 'Kitchen') || [], /^Halo$/, 'playing: the title');
      t.ha.set('media_player.kitchen', 'paused', { media_title: 'Halo' }); t.wait(300);
      t.has(status(t, 'Kitchen') || [], /^Halo$/, 'paused: the title');
      t.ha.set('media_player.kitchen', 'playing', { media_title: '' }); t.wait(300);
      t.has(status(t, 'Kitchen') || [], /^Playing$/, 'no title: Playing');
      t.ha.set('media_player.kitchen', 'off', {}); t.wait(300);
      t.has(status(t, 'Kitchen') || [], /^Off$/, 'off');
    } },
    { name: 'Home: HA disconnect + reconnect: every light line comes back', async run(t) {
      await t.device('house');
      const before = Object.keys(HOME_LIGHTS).map((l) => (status(t, l) || []).join());
      t.ha.disconnect(); t.ha.reconnect(); t.wait(600);
      t.eq(Object.keys(HOME_LIGHTS).map((l) => (status(t, l) || []).join()), before, 'state lines after reconnect');
    } },
    { name: 'Home: after a reconnect, a value Home Assistant does not send again turns dim after 10 s; one it re-sends stays normal (#138)', async run(t) {
      const A = 'sensor.test_resent', B = 'sensor.test_not_resent';
      t.ha.s[A] = { '': '412', friendly_name: 'Power', unit_of_measurement: 'W' };
      t.ha.s[B] = { '': '37', friendly_name: 'Garage', unit_of_measurement: 'W' };
      await t.device({ v: 2, rev: 9, start: 'p', pages: [{ id: 'p', kind: 'home', name: 'Home', cards: [A, B].map((e) => ({ t: 'sensor', e, size: '1x1' })) }] });
      t.b.m._fw_ha_connected(1); t.ha.push(); t.wait(600);
      const opa = (label, re) => { const p = tile(t, label); return p ? Math.min(...t.objs().filter((o) => o.text && re.test(String(o.text)) && inBox(o, p)).map((o) => o.opa)) : -1; };
      t.eq([opa('Power', /^412 W$/), opa('Garage', /^37 W$/)], [255, 255], 'connected: both normal');
      t.b.m._fw_ha_connected(0); t.wait(600);
      t.b.m._fw_ha_connected(1); t.ha.push(A); t.wait(5000);
      t.eq(opa('Garage', /^37 W$/), 255, '5 s after the reconnect: not dim yet');
      t.wait(5500);
      t.eq(opa('Power', /^412 W$/), 255, '10 s: the re-sent value stays normal');
      t.ok(opa('Garage', /^37 W$/) < 255, `10 s: the value not sent again is dim (${opa('Garage', /^37 W$/)})`);
      t.ha.push(B); t.wait(100);
      t.eq(opa('Garage', /^37 W$/), 255, 'sent again (the same value): normal');
    } },
  ],
};
