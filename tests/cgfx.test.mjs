import test from "node:test";
import assert from "node:assert/strict";
import { cgfxOf, decodeTexture, lz11, parseBanner } from "../web/cgfx.js";
import { chooseMedia } from "../web/media.js";

test("LZ11 expands literals and back references", () => {
  // 'ABC', then copy 6 bytes from 3 back
  const packed = new Uint8Array([0x11, 9, 0, 0, 0x10, 65, 66, 67, 0x50, 0x02]);
  assert.equal(String.fromCharCode(...lz11(packed)), "ABCABCABC");
  assert.throws(() => lz11(new Uint8Array([0x11, 9, 0, 0, 0x80, 0x50, 0x02])), /bad reference/);
  assert.throws(() => lz11(new Uint8Array([0x11, 0xff, 0xff, 0xff])), /too big/);
});

test("textures are untiled, and ETC1 blocks decoded", () => {
  // RGB565 8x8: the pixel stored fourth belongs at (1,1)
  const data = new Uint8Array(128);
  data.set([0x00, 0xf8], 3 * 2);
  assert.deepEqual([...decodeTexture(data, 8, 8, 3).subarray(36, 40)], [255, 0, 0, 255]);
  // an ETC1 block of one flat colour: both halves 8,8,8 plus the smallest step
  const block = [0, 0, 0, 0, 0, 0x88, 0x88, 0x88];
  const etc = decodeTexture(new Uint8Array([...block, ...block, ...block, ...block]), 8, 8, 12);
  assert.deepEqual([...etc.subarray(0, 4)], [138, 138, 138, 255]);
  assert.deepEqual([...etc.subarray(252, 256)], [138, 138, 138, 255]);
});

test("anything that is not a banner is refused, not crashed on", () => {
  assert.throws(() => cgfxOf(new Uint8Array(64)), /not a 3D banner/);
  const broken = new Uint8Array(64);
  broken.set([...Buffer.from("CGFX")], 0);
  assert.throws(() => parseBanner(broken));
  broken.set([...Buffer.from("DATA")], 0x14);
  broken.set([0xff, 0xff, 0xff, 0x7f], 0x20);
  assert.throws(() => parseBanner(broken));
});

test("the repository's 3D banner is noticed", () => {
  const found = chooseMedia(["app/other.cgfx", "app/banner.cgfx", "vendor/x/banner.cgfx", "a.bin"], "https://x.test/");
  assert.equal(found.banner3d, "https://x.test/app/banner.cgfx");
  assert.equal(chooseMedia(["meta/banner.png"], "https://x.test/").banner3d, "");
});
