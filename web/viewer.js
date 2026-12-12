// Draws a parsed banner with WebGL; it can be turned by dragging.
import { parseBanner } from "./cgfx.js";

const VERTEX = `
attribute vec3 position; attribute vec3 normal; attribute vec4 color; attribute vec2 uv;
uniform mat4 matrix; uniform mat3 turn;
varying vec4 vColor; varying vec2 vUv; varying float vLight;
void main() {
  vec3 n = turn * normal;
  float len = length(n);
  vLight = len > 0.0 ? 0.72 + 0.28 * max(dot(n / len, normalize(vec3(0.3, 0.5, 0.8))), 0.0) : 1.0;
  vColor = color; vUv = vec2(uv.x, 1.0 - uv.y); // the 3DS counts from the bottom
  gl_Position = matrix * vec4(position, 1.0);
}`;
const FRAGMENT = `
precision mediump float;
uniform sampler2D picture;
varying vec4 vColor; varying vec2 vUv; varying float vLight;
void main() {
  vec4 c = vColor * texture2D(picture, vUv);
  if (c.a < 0.05) discard;
  gl_FragColor = vec4(c.rgb * vLight, c.a);
}`;

// Fetches a banner and gives a canvas that shows it. Throws if it cannot.
export async function bannerViewer(url) {
  const response = await fetch(url, { referrerPolicy: "no-referrer" });
  if (!response.ok || Number(response.headers.get("content-length")) > 4 * 1024 * 1024) throw new Error("no banner");
  const model = parseBanner(new Uint8Array(await response.arrayBuffer()));
  return viewer(model);
}

export function viewer(model) {
  const canvas = document.createElement("canvas");
  canvas.width = 800;
  canvas.height = 480;
  canvas.className = "model";
  const gl = canvas.getContext("webgl", { antialias: true, premultipliedAlpha: false });
  if (!gl) throw new Error("no WebGL");

  const program = gl.createProgram();
  for (const [type, source] of [[gl.VERTEX_SHADER, VERTEX], [gl.FRAGMENT_SHADER, FRAGMENT]]) {
    const shader = gl.createShader(type);
    gl.shaderSource(shader, source);
    gl.compileShader(shader);
    gl.attachShader(program, shader);
  }
  gl.linkProgram(program);
  if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error("shader");
  gl.useProgram(program);

  const texture = (width, height, pixels) => {
    const id = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, id);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, width, height, 0, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
    const repeats = !(width & (width - 1)) && !(height & (height - 1));
    for (const side of [gl.TEXTURE_WRAP_S, gl.TEXTURE_WRAP_T])
      gl.texParameteri(gl.TEXTURE_2D, side, repeats ? gl.REPEAT : gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    return id;
  };
  const white = texture(1, 1, new Uint8Array([255, 255, 255, 255]));
  const textures = Object.fromEntries(Object.entries(model.textures).map(([name, t]) =>
    [name, texture(t.width, t.height, t.pixels)]));

  const SIZES = { position: 3, normal: 3, color: 4, uv: 2 };
  // the see-through ones are drawn last
  const meshes = [...model.meshes].sort((a, b) => Boolean(textures[a.texture]) - Boolean(textures[b.texture]))
    .map((mesh) => ({
      count: mesh.position.length / 3,
      texture: textures[mesh.texture] || white,
      buffers: Object.keys(SIZES).map((name) => {
        const buffer = gl.createBuffer();
        gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
        gl.bufferData(gl.ARRAY_BUFFER, mesh[name], gl.STATIC_DRAW);
        return [gl.getAttribLocation(program, name), SIZES[name], buffer];
      }),
    }));

  const low = [Infinity, Infinity, Infinity];
  const high = [-Infinity, -Infinity, -Infinity];
  for (const { position } of model.meshes)
    position.forEach((v, i) => {
      low[i % 3] = Math.min(low[i % 3], v);
      high[i % 3] = Math.max(high[i % 3], v);
    });
  const center = low.map((v, i) => (v + high[i]) / 2);
  const radius = Math.hypot(...high.map((v, i) => v - low[i])) / 2 || 1;

  gl.enable(gl.DEPTH_TEST);
  gl.enable(gl.BLEND);
  gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
  gl.clearColor(0, 0, 0, 0);
  const matrixAt = gl.getUniformLocation(program, "matrix");
  const turnAt = gl.getUniformLocation(program, "turn");

  let yaw = 0;
  let pitch = 0.12;
  const draw = (turned = yaw) => {
    const [cy, sy, cx, sx] = [Math.cos(turned), Math.sin(turned), Math.cos(pitch), Math.sin(pitch)];
    // turn around the up axis, then tip towards the viewer (column by column)
    const turn = [cy, sx * sy, -cx * sy, 0, cx, sx, sy, -sx * cy, cx * cy];
    const f = 1 / Math.tan(0.25);
    const distance = radius / Math.sin(0.25);
    const [near, far] = [distance - radius * 2, distance + radius * 2];
    const zz = (far + near) / (near - far);
    const zw = (2 * far * near) / (near - far);
    const moved = [0, 1, 2].map((row) => -(turn[row] * center[0] + turn[3 + row] * center[1] + turn[6 + row] * center[2]));
    moved[2] -= distance;
    const fx = (f * canvas.height) / canvas.width;
    const matrix = [];
    for (let column = 0; column < 4; column++) {
      const [x, y, z] = column < 3 ? [turn[column * 3], turn[column * 3 + 1], turn[column * 3 + 2]] : moved;
      matrix.push(fx * x, f * y, zz * z + (column === 3 ? zw : 0), -z);
    }
    gl.uniformMatrix4fv(matrixAt, false, matrix);
    gl.uniformMatrix3fv(turnAt, false, turn);
    gl.viewport(0, 0, canvas.width, canvas.height);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    for (const mesh of meshes) {
      for (const [at, size, buffer] of mesh.buffers) {
        if (at < 0) continue;
        gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
        gl.enableVertexAttribArray(at);
        gl.vertexAttribPointer(at, size, gl.FLOAT, false, 0, 0);
      }
      gl.bindTexture(gl.TEXTURE_2D, mesh.texture);
      gl.drawArrays(gl.TRIANGLES, 0, mesh.count);
    }
  };
  draw();
  const still = canvas.toDataURL();

  let held = null;
  let touched = 0;
  canvas.addEventListener("pointerdown", (event) => {
    held = [event.clientX, event.clientY];
    canvas.setPointerCapture(event.pointerId);
  });
  canvas.addEventListener("pointermove", (event) => {
    if (!held) return;
    yaw += (event.clientX - held[0]) * 0.01;
    pitch = Math.max(-1.3, Math.min(1.3, pitch + (event.clientY - held[1]) * 0.01));
    held = [event.clientX, event.clientY];
    touched = performance.now();
  });
  for (const name of ["pointerup", "pointercancel"]) canvas.addEventListener(name, () => (held = null));

  const calm = matchMedia("(prefers-reduced-motion: reduce)").matches;
  let seen = false;
  const frame = (time) => {
    // once it has been on the page and left, it is over
    if (!canvas.isConnected && seen) return void (seen = false);
    if (canvas.isConnected) {
      seen = true;
      // it sways by itself until someone takes it
      draw(calm || held || time - touched < 4000 ? yaw : yaw + Math.sin(time / 1400) * 0.45);
    }
    requestAnimationFrame(frame);
  };
  // started by whoever puts it on the page, again each time it comes back
  const start = () => {
    seen = false;
    requestAnimationFrame(frame);
  };
  return { canvas, still, start };
}
