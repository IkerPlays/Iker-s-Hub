// Reads a 3DS banner: the 3D model of a CGFX file, alone or inside a .bnr
// (CBMD, compressed). Only what is needed to draw it still: meshes, textures
// and rigid bones. Offsets inside the file are relative to where they are written.

const LIMIT = 4 * 1024 * 1024; // banners are tiny; anything bigger is not one

export function lz11(data) {
  if (data[0] !== 0x11) throw new Error("not LZ11");
  const size = data[1] | (data[2] << 8) | (data[3] << 16);
  if (size > LIMIT) throw new Error("too big");
  const out = new Uint8Array(size);
  let at = 4;
  let done = 0;
  const next = () => {
    if (at >= data.length) throw new Error("cut short");
    return data[at++];
  };
  while (done < size) {
    const flags = next();
    for (let bit = 7; bit >= 0 && done < size; bit--) {
      if (!(flags & (1 << bit))) {
        out[done++] = next();
        continue;
      }
      const a = next();
      let length;
      let distance;
      if (a >> 4 === 0) {
        const b = next();
        const c = next();
        length = (((a & 0xf) << 4) | (b >> 4)) + 0x11;
        distance = (((b & 0xf) << 8) | c) + 1;
      } else if (a >> 4 === 1) {
        const b = next();
        const c = next();
        const d = next();
        length = (((a & 0xf) << 12) | (b << 4) | (c >> 4)) + 0x111;
        distance = (((c & 0xf) << 8) | d) + 1;
      } else {
        const b = next();
        length = (a >> 4) + 1;
        distance = (((a & 0xf) << 8) | b) + 1;
      }
      if (distance > done) throw new Error("bad reference");
      for (let i = 0; i < length && done < size; i++, done++) out[done] = out[done - distance];
    }
  }
  return out;
}

const magicAt = (bytes, at) => String.fromCharCode(...bytes.subarray(at, at + 4));

// The CGFX bytes of a .cgfx, a .bnr or a banner.bin.
export function cgfxOf(bytes) {
  if (magicAt(bytes, 0) === "CGFX") return bytes;
  if (magicAt(bytes, 0) === "CBMD") {
    const start = new DataView(bytes.buffer, bytes.byteOffset).getUint32(8, true);
    const inner = lz11(bytes.subarray(start));
    if (magicAt(inner, 0) === "CGFX") return inner;
  }
  throw new Error("not a 3D banner");
}

/* ---- textures ---- */

const ETC_STEPS = [[2, 8], [5, 17], [9, 29], [13, 42], [18, 60], [24, 80], [33, 106], [47, 183]];
const clamp = (v) => (v < 0 ? 0 : v > 255 ? 255 : v);
const widen = (v, bits) => (bits === 4 ? v * 17 : bits === 5 ? (v << 3) | (v >> 2) : (v << 2) | (v >> 4));

function etcBlock(data, at, alphaAt, put) {
  const low = data[at] | (data[at + 1] << 8) | (data[at + 2] << 16) | (data[at + 3] << 24);
  const [flags, b, g, r] = [data[at + 4], data[at + 5], data[at + 6], data[at + 7]];
  const flip = flags & 1;
  const tables = [flags >> 5, (flags >> 2) & 7];
  const colors = [r, g, b].map((byte) => {
    if (!(flags & 2)) return [widen(byte >> 4, 4), widen(byte & 0xf, 4)];
    const base = byte >> 3;
    const delta = ((byte & 7) << 29) >> 29;
    return [widen(base, 5), widen((base + delta) & 31, 5)];
  });
  for (let x = 0; x < 4; x++) {
    for (let y = 0; y < 4; y++) {
      const n = x * 4 + y;
      const half = (flip ? y : x) < 2 ? 0 : 1;
      const step = ETC_STEPS[tables[half]][(low >>> n) & 1];
      const signed = (low >>> (n + 16)) & 1 ? -step : step;
      const alpha = alphaAt < 0 ? 255 : ((data[alphaAt + (n >> 1)] >> ((n & 1) * 4)) & 0xf) * 17;
      put(x, y, clamp(colors[0][half] + signed), clamp(colors[1][half] + signed), clamp(colors[2][half] + signed), alpha);
    }
  }
}

// position of a pixel inside its 8x8 tile (Morton order)
const morton = (x, y) =>
  (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);

// bits per pixel and how to read one, by PICA format number
const PIXELS = [
  [32, (d, i) => [d[i + 3], d[i + 2], d[i + 1], d[i]]],
  [24, (d, i) => [d[i + 2], d[i + 1], d[i], 255]],
  [16, (d, i) => { const v = d[i] | (d[i + 1] << 8); return [widen(v >> 11, 5), widen((v >> 6) & 31, 5), widen((v >> 1) & 31, 5), v & 1 ? 255 : 0]; }],
  [16, (d, i) => { const v = d[i] | (d[i + 1] << 8); return [widen(v >> 11, 5), widen((v >> 5) & 63, 6), widen(v & 31, 5), 255]; }],
  [16, (d, i) => { const v = d[i] | (d[i + 1] << 8); return [(v >> 12) * 17, ((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17]; }],
  [16, (d, i) => [d[i + 1], d[i + 1], d[i + 1], d[i]]],
  [16, (d, i) => [d[i + 1], d[i], 255, 255]],
  [8, (d, i) => [d[i], d[i], d[i], 255]],
  [8, (d, i) => [255, 255, 255, d[i]]],
  [8, (d, i) => [(d[i] >> 4) * 17, (d[i] >> 4) * 17, (d[i] >> 4) * 17, (d[i] & 15) * 17]],
  [4, (d, i, high) => { const v = ((d[i] >> (high ? 4 : 0)) & 15) * 17; return [v, v, v, 255]; }],
  [4, (d, i, high) => [255, 255, 255, ((d[i] >> (high ? 4 : 0)) & 15) * 17]],
];

export function decodeTexture(data, width, height, format) {
  if (!(width > 0 && height > 0 && width <= 1024 && height <= 1024)) throw new Error("bad texture size");
  const out = new Uint8Array(width * height * 4);
  const set = (x, y, r, g, b, a) => {
    if (x >= width || y >= height) return;
    out.set([r, g, b, a], (y * width + x) * 4);
  };
  const etc = format === 12 || format === 13;
  if (!etc && !PIXELS[format]) throw new Error(`texture format ${format}`);
  let at = 0;
  for (let ty = 0; ty < height; ty += 8) {
    for (let tx = 0; tx < width; tx += 8) {
      if (etc) {
        for (let block = 0; block < 4; block++) {
          const alphaAt = format === 13 ? at : -1;
          const color = format === 13 ? at + 8 : at;
          etcBlock(data, color, alphaAt, (x, y, r, g, b, a) =>
            set(tx + (block & 1) * 4 + x, ty + (block >> 1) * 4 + y, r, g, b, a));
          at += format === 13 ? 16 : 8;
        }
        continue;
      }
      const [bits, read] = PIXELS[format];
      for (let y = 0; y < 8; y++) {
        for (let x = 0; x < 8; x++) {
          const n = morton(x, y);
          set(tx + x, ty + y, ...read(data, at + Math.floor((n * bits) / 8), bits === 4 && n & 1));
        }
      }
      at += bits * 8;
    }
  }
  return out;
}

/* ---- model ---- */

export function parseBanner(file) {
  const bytes = cgfxOf(file);
  if (bytes.length > LIMIT) throw new Error("too big");
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  // DataView throws on anything outside the file
  const u32 = (at) => view.getUint32(at, true);
  const float = (at) => view.getFloat32(at, true);
  const pointer = (at) => (u32(at) ? at + u32(at) : 0);
  const text = (at) => {
    let end = at;
    while (end < bytes.length && bytes[end]) end++;
    return String.fromCharCode(...bytes.subarray(at, end));
  };
  const count = (at) => {
    const n = u32(at);
    if (n > 512) throw new Error("damaged file");
    return n;
  };
  // a list: how many, and where the offsets to each one are
  const list = (at) => Array.from({ length: count(at) }, (_, i) => pointer(pointer(at + 4) + i * 4));
  const dictionary = (at) =>
    !at ? [] : Array.from({ length: count(at + 8) }, (_, i) => {
      const entry = at + 0x1c + i * 16;
      return [text(pointer(entry + 8)), pointer(entry + 12)];
    });

  if (magicAt(bytes, 0x14) !== "DATA") throw new Error("damaged file");
  const [model] = dictionary(pointer(0x20)).map(([, at]) => at);
  if (!model || magicAt(bytes, model + 4) !== "CMDL") throw new Error("no model");

  const textures = {};
  for (const [name, at] of u32(0x24) ? dictionary(pointer(0x28)) : []) {
    const image = pointer(at + 0x38);
    if (!image) continue; // a texture kept somewhere else
    const [height, width, length, data] = [u32(at + 0x18), u32(at + 0x1c), u32(image + 8), pointer(image + 12)];
    try {
      textures[name] = { width, height, pixels: decodeTexture(bytes.subarray(data, data + length), width, height, u32(at + 0x34)) };
    } catch {
      // drawn without it
    }
  }

  const skeletal = u32(model) & 0x80;
  const materials = dictionary(pointer(model + 0xc0)).map(([, at]) => at);
  const order = [...materials].sort((a, b) => a - b);
  // the name of the first texture a material points to
  const textureOf = (material) => {
    const end = order[order.indexOf(material) + 1] || material + 0x800;
    for (let at = material + 8; at + 0x18 <= Math.min(end, bytes.length); at += 4) {
      if (magicAt(bytes, at) === "TXOB" && u32(at - 4) === 0x20000004) return text(pointer(at + 0x14));
    }
    return "";
  };

  const bones = [];
  const skeleton = skeletal ? pointer(model + 0xe0) : 0;
  if (skeleton) {
    for (const [, at] of dictionary(pointer(skeleton + 0x1c)))
      bones[u32(at + 8)] = Array.from({ length: 12 }, (_, i) => float(at + 0x74 + i * 4));
  }

  const READ = {
    0x1400: [1, (at) => view.getInt8(at)],
    0x1401: [1, (at) => view.getUint8(at)],
    0x1402: [2, (at) => view.getInt16(at, true)],
    0x1406: [4, float],
  };
  const NAMES = { 0: "position", 1: "normal", 3: "color", 4: "uv" };
  const shapes = list(model + 0xc4);
  const meshes = [];
  for (const mesh of list(model + 0xb4)) {
    const shape = shapes[u32(mesh + 0x18)];
    const material = materials[u32(mesh + 0x1c)];
    if (!shape) continue;
    const offset = [0, 4, 8].map((k) => float(shape + 0x20 + k));
    const attributes = {};
    const fixed = {};
    let vertices = 0;
    for (const buffer of list(shape + 0x38)) {
      if (u32(buffer) === 0x40000002) {
        const length = u32(buffer + 0x14);
        const data = pointer(buffer + 0x18);
        const stride = u32(buffer + 0x24);
        if (!stride || length > LIMIT) throw new Error("damaged file");
        vertices = Math.floor(length / stride);
        for (const a of list(buffer + 0x28)) {
          const name = NAMES[u32(a + 4)];
          const reader = READ[u32(a + 0x24)];
          if (!name || !reader) continue;
          const [size, read] = reader;
          const parts = Math.min(u32(a + 0x28), 4);
          const scale = float(a + 0x2c);
          const start = u32(a + 0x30);
          const values = new Float32Array(vertices * parts);
          for (let v = 0; v < vertices; v++)
            for (let c = 0; c < parts; c++) values[v * parts + c] = read(data + v * stride + start + c * size) * scale;
          attributes[name] = { parts, values };
        }
      } else if (u32(buffer) === 0x80000000) {
        const name = NAMES[u32(buffer + 4)];
        const n = Math.min(u32(buffer + 0x18), 4);
        if (name && n) fixed[name] = Array.from({ length: n }, (_, i) => float(pointer(buffer + 0x1c) + i * 4));
      }
    }
    if (!attributes.position) continue;
    for (const sub of list(shape + 0x2c)) {
      const indices = [];
      for (const face of list(sub + 0x0c)) {
        for (const d of list(face)) {
          const wide = u32(d) === 0x1403;
          const length = u32(d + 8);
          const data = pointer(d + 12);
          if (length > LIMIT) throw new Error("damaged file");
          for (let i = 0; i < length; i += wide ? 2 : 1) {
            const index = wide ? view.getUint16(data + i, true) : view.getUint8(data + i);
            if (index >= vertices) throw new Error("damaged file");
            indices.push(index);
          }
        }
      }
      // rigid skinning: the vertices are written relative to their bone
      const bone = u32(sub + 8) === 1 && u32(sub) ? bones[u32(pointer(sub + 4))] : null;
      const corners = indices.length - (indices.length % 3);
      const position = new Float32Array(corners * 3);
      const normal = new Float32Array(corners * 3);
      const color = new Float32Array(corners * 4);
      const uv = new Float32Array(corners * 2);
      const get = (name, v, c, fallback) => {
        const a = attributes[name];
        if (a) return c < a.parts ? a.values[v * a.parts + c] : fallback;
        return fixed[name]?.[c] ?? fallback;
      };
      for (let i = 0; i < corners; i++) {
        const v = indices[i];
        const p = [0, 1, 2].map((c) => get("position", v, c, 0) + offset[c]);
        const n = [0, 1, 2].map((c) => get("normal", v, c, c === 2 ? 1 : 0));
        for (let row = 0; row < 3; row++) {
          const m = bone ? bone.slice(row * 4, row * 4 + 4) : null;
          position[i * 3 + row] = m ? m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3] : p[row];
          normal[i * 3 + row] = m ? m[0] * n[0] + m[1] * n[1] + m[2] * n[2] : n[row];
        }
        for (let c = 0; c < 4; c++) color[i * 4 + c] = get("color", v, c, 1);
        uv[i * 2] = get("uv", v, 0, 0);
        uv[i * 2 + 1] = get("uv", v, 1, 0);
      }
      if (corners) meshes.push({ position, normal, color, uv, texture: material ? textureOf(material) : "" });
    }
  }
  if (!meshes.length) throw new Error("no meshes");
  return { meshes, textures };
}
