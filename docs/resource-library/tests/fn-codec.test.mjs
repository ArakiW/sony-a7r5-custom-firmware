import assert from 'node:assert/strict';
import test from 'node:test';
import {
  FN3_SIZE,
  FN3_VER,
  FN_PRESETS,
  defaultFnConfig,
  encodeFnConfig,
  decodeFnConfig,
  encodeResetFnConfig,
  isSlotAllowed,
} from '../fn-codec.mjs';

test('FN3CFG.BIN v3 round-trip and preset validity', () => {
  for (const preset of Object.values(FN_PRESETS)) {
    const cfg = preset.build();
    const bin = encodeFnConfig(cfg);
    assert.equal(bin.length, FN3_SIZE);
    const view = new DataView(bin.buffer);
    assert.equal(view.getUint32(0, true), 0x50334E46);
    assert.equal(view.getUint32(4, true), FN3_VER);
    assert.equal(view.getUint32(8, true), FN3_SIZE);
    const decoded = decodeFnConfig(bin);
    assert.deepEqual(decoded, cfg);
  }
});

test('FN3CFG.BIN v3 honors page1Override=false and rejects corrupt CRC or cross-mode slots', () => {
  const cfg = defaultFnConfig();
  cfg.page1Override = false;
  const bin = encodeFnConfig(cfg);
  assert.equal(decodeFnConfig(bin).page1Override, false);

  const badCrc = bin.slice();
  badCrc[64] ^= 0x80;
  assert.throws(() => decodeFnConfig(badCrc), /CRC32/);

  const badStill = defaultFnConfig();
  badStill.still[0][0] = 0x022; // Movie-only File Format in Still slot
  assert.throws(() => encodeFnConfig(badStill), /不支持/);

  const badMovie = defaultFnConfig();
  badMovie.movie[2][0] = 0x021; // Still-only Aspect Ratio in Movie slot
  assert.throws(() => encodeFnConfig(badMovie), /不支持/);

  assert.equal(isSlotAllowed(0x430, false), true);
  assert.equal(isSlotAllowed(0x430, true), true);
  assert.equal(isSlotAllowed(0x63b, false), true);
  assert.equal(isSlotAllowed(0x636, false), true);
  assert.equal(isSlotAllowed(0x636, true), false); // Still-only Shutter Sound
  assert.equal(isSlotAllowed(0x639, false), true);
  assert.equal(isSlotAllowed(0x639, true), false); // Still-only AF Sound
  assert.equal(isSlotAllowed(0x642, false), true); // HD60 Half-Shutter Hi-Res LV
  assert.equal(isSlotAllowed(0x642, true), true);
  assert.equal(isSlotAllowed(0x643, false), true);
  assert.equal(isSlotAllowed(0x644, false), true);
  assert.equal(isSlotAllowed(0x645, false), false); // Movie-only REC Start Sound
  assert.equal(isSlotAllowed(0x645, true), true);
  assert.equal(isSlotAllowed(0x647, false), false); // Movie-only REC Stop Sound
  assert.equal(isSlotAllowed(0x647, true), true);
  assert.equal(isSlotAllowed(0x1e9, false), false);
  assert.equal(isSlotAllowed(0x1e9, true), true);
  assert.equal(isSlotAllowed(0x429, false), false);
  assert.equal(isSlotAllowed(0x429, true), true);
  assert.equal(isSlotAllowed(0x575, true), true);
  assert.equal(encodeResetFnConfig().length, 0);
  assert.equal(decodeFnConfig(new Uint8Array(0)).page1Override, false);
});
