// Virtual wind tunnel: 3D lattice-Boltzmann (D3Q19, BGK + Smagorinsky) on the GPU via WebGL2.
// The body is voxelized into the lattice; forces come from momentum exchange at the walls.
import { voxelize } from './voxel.js';

const C = [[0, 0, 0], [1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1], [1, 1, 0], [-1, -1, 0], [1, -1, 0], [-1, 1, 0],
  [1, 0, 1], [-1, 0, -1], [1, 0, -1], [-1, 0, 1], [0, 1, 1], [0, -1, -1], [0, 1, -1], [0, -1, 1]];
const W = [1 / 3, 1 / 18, 1 / 18, 1 / 18, 1 / 18, 1 / 18, 1 / 18, 1 / 36, 1 / 36, 1 / 36, 1 / 36, 1 / 36, 1 / 36, 1 / 36, 1 / 36, 1 / 36, 1 / 36, 1 / 36, 1 / 36];
const OPP = [0, 2, 1, 4, 3, 6, 5, 8, 7, 10, 9, 12, 11, 14, 13, 16, 15, 18, 17];

const HEAD = `#version 300 es
precision highp float; precision highp int; precision highp sampler2D;
uniform sampler2D t0, t1, t2, t3, t4, sol;
uniform ivec3 N; uniform int TX;
const ivec3 C[19] = ivec3[19](${C.map((c) => `ivec3(${c.join(',')})`).join(',')});
const float W[19] = float[19](${W.map((w) => w.toFixed(10)).join(',')});
const int OP[19] = int[19](${OPP.join(',')});
const int MZ[19] = int[19](0,1,2,3,4,6,5,7,8,9,10,13,14,11,12,17,18,15,16);
uniform int FLOOR;
ivec2 A(ivec3 p) { return ivec2(p.x + (p.z % TX) * N.x, p.y + (p.z / TX) * N.y); }
vec4 tex(int k, ivec2 a) {
  if (k == 0) return texelFetch(t0, a, 0);
  if (k == 1) return texelFetch(t1, a, 0);
  if (k == 2) return texelFetch(t2, a, 0);
  if (k == 3) return texelFetch(t3, a, 0);
  return texelFetch(t4, a, 0);
}
float pop(int i, ivec3 p) { return tex(i / 4, A(p))[i % 4]; }
bool solid(ivec3 p) { return texelFetch(sol, A(p), 0).r > 0.25; }
bool body(ivec3 p) { return texelFetch(sol, A(p), 0).r > 0.75; }
float feq(int i, float rho, vec3 u) { float cu = dot(vec3(C[i]), u); return W[i] * rho * (1.0 + 3.0 * cu + 4.5 * cu * cu - 1.5 * dot(u, u)); }
bool cell(out ivec3 x) {
  ivec2 fc = ivec2(gl_FragCoord.xy);
  int tx = fc.x / N.x, ty = fc.y / N.y;
  x = ivec3(fc.x - tx * N.x, fc.y - ty * N.y, ty * TX + tx);
  return x.z < N.z;
}
`;

const STEP_FS = HEAD + `
uniform float tau0, uin, csm;
layout(location = 0) out vec4 o0; layout(location = 1) out vec4 o1; layout(location = 2) out vec4 o2; layout(location = 3) out vec4 o3; layout(location = 4) out vec4 o4;
void main() {
  ivec3 x;
  float f[19];
  if (!cell(x)) { o0 = o1 = o2 = o3 = o4 = vec4(0.0); return; }
  vec3 ui = vec3(uin, 0.0, 0.0);
  if (solid(x)) {
    for (int i = 0; i < 19; i++) f[i] = W[i];
  } else {
    for (int i = 0; i < 19; i++) {
      ivec3 s = x - C[i];
      if (s.x < 0) f[i] = feq(i, 1.0, ui);
      else if (s.x >= N.x) f[i] = pop(i, ivec3(N.x - 1, clamp(s.y, 0, N.y - 1), clamp(s.z, 0, N.z - 1)));
      else if (FLOOR == 1 && s.z < 0) {
        // slip ground: the particle bounced off the floor like a mirror
        ivec3 q = ivec3(s.x, s.y, x.z);
        if (q.y < 0 || q.y >= N.y) f[i] = feq(i, 1.0, ui);
        else if (solid(q)) f[i] = pop(OP[i], x);
        else f[i] = pop(MZ[i], q);
      }
      else if (s.y < 0 || s.y >= N.y || s.z < 0 || s.z >= N.z) f[i] = feq(i, 1.0, ui);
      else if (solid(s)) f[i] = pop(OP[i], x);
      else f[i] = pop(i, s);
    }
    float rho = 0.0; vec3 m = vec3(0.0);
    for (int i = 0; i < 19; i++) { rho += f[i]; m += f[i] * vec3(C[i]); }
    rho = max(rho, 0.2);
    vec3 u = m / rho;
    float lu = length(u); if (lu > 0.35) u *= 0.35 / lu;
    float pxx = 0.0, pyy = 0.0, pzz = 0.0, pxy = 0.0, pyz = 0.0, pzx = 0.0;
    float fe[19];
    for (int i = 0; i < 19; i++) {
      fe[i] = feq(i, rho, u);
      float d = f[i] - fe[i]; vec3 c = vec3(C[i]);
      pxx += c.x * c.x * d; pyy += c.y * c.y * d; pzz += c.z * c.z * d;
      pxy += c.x * c.y * d; pyz += c.y * c.z * d; pzx += c.z * c.x * d;
    }
    float Q = pxx * pxx + pyy * pyy + pzz * pzz + 2.0 * (pxy * pxy + pyz * pyz + pzx * pzx);
    float tau = 0.5 * (tau0 + sqrt(tau0 * tau0 + 18.0 * 1.41421356 * csm * csm * sqrt(Q) / rho));
    for (int i = 0; i < 19; i++) f[i] = f[i] - (f[i] - fe[i]) / tau;
  }
  o0 = vec4(f[0], f[1], f[2], f[3]); o1 = vec4(f[4], f[5], f[6], f[7]); o2 = vec4(f[8], f[9], f[10], f[11]);
  o3 = vec4(f[12], f[13], f[14], f[15]); o4 = vec4(f[16], f[17], f[18], 0.0);
}`;

const INFO_FS = HEAD + `
layout(location = 0) out vec4 macro; layout(location = 1) out vec4 force;
void main() {
  ivec3 x;
  if (!cell(x)) { macro = vec4(1.0, 0.0, 0.0, 0.0); force = vec4(0.0); return; }
  if (solid(x)) { macro = vec4(1.0, 0.0, 0.0, 0.0); force = vec4(0.0, 0.0, 0.0, 1.0); return; }
  float rho = 0.0; vec3 m = vec3(0.0), F = vec3(0.0);
  for (int i = 0; i < 19; i++) {
    float fi = pop(i, x);
    rho += fi; m += fi * vec3(C[i]);
    ivec3 s = x + C[i];
    if (i > 0 && s.x >= 0 && s.y >= 0 && s.z >= 0 && s.x < N.x && s.y < N.y && s.z < N.z && body(s)) F += 2.0 * (fi - W[i]) * vec3(C[i]);
  }
  macro = vec4(rho, m / max(rho, 0.2));
  force = vec4(F, 0.0);
}`;

const VS = `#version 300 es
in vec2 p; void main() { gl_Position = vec4(p, 0.0, 1.0); }`;

const AXV = { '+X': [1, 0, 0], '-X': [-1, 0, 0], '+Y': [0, 1, 0], '-Y': [0, -1, 0], '+Z': [0, 0, 1], '-Z': [0, 0, -1] };

export const AERO_QUALITY = {
  test: { across: 12, budget: 90000 },
  draft: { across: 20, budget: 350000 },
  normal: { across: 30, budget: 900000 },
  fine: { across: 42, budget: 1400000 },
};

export class WindTunnel {
  constructor() {
    this.canvas = (typeof OffscreenCanvas !== 'undefined') ? new OffscreenCanvas(4, 4) : document.createElement('canvas');
    const gl = this.canvas.getContext('webgl2', { antialias: false, depth: false, stencil: false, preserveDrawingBuffer: false });
    if (!gl) throw new Error('This computer\'s graphics do not support WebGL2, which the wind tunnel needs.');
    if (!gl.getExtension('EXT_color_buffer_float')) throw new Error('This computer\'s graphics cannot render to float textures, which the wind tunnel needs.');
    if (gl.getParameter(gl.MAX_DRAW_BUFFERS) < 5) throw new Error('This computer\'s graphics have too few render targets for the wind tunnel.');
    this.gl = gl;
    this.stepProg = this._prog(STEP_FS);
    this.infoProg = this._prog(INFO_FS);
    const buf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buf);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);
    this.vao = gl.createVertexArray();
    gl.bindVertexArray(this.vao);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
    this.textures = [];
  }
  _prog(fs) {
    const gl = this.gl;
    const mk = (type, src) => {
      const s = gl.createShader(type);
      gl.shaderSource(s, src); gl.compileShader(s);
      if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error('Wind tunnel shader error: ' + gl.getShaderInfoLog(s));
      return s;
    };
    const p = gl.createProgram();
    gl.attachShader(p, mk(gl.VERTEX_SHADER, VS));
    gl.attachShader(p, mk(gl.FRAGMENT_SHADER, fs));
    gl.bindAttribLocation(p, 0, 'p');
    gl.linkProgram(p);
    if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error('Wind tunnel shader link error: ' + gl.getProgramInfoLog(p));
    return p;
  }
  _tex(internal, format, type, data) {
    const gl = this.gl;
    const t = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, t);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texImage2D(gl.TEXTURE_2D, 0, internal, this.W, this.H, 0, format, type, data);
    this.textures.push(t);
    return t;
  }

  // V,T: body mesh in world mm. opts: {wind:'+X', quality, speed (m/s), density (kg/m3)}
  setup(V, T, opts) {
    this.disposeData();
    const gl = this.gl;
    const ex = AXV[opts.wind] || AXV['+X'];
    const up = Math.abs(ex[2]) > 0.5 ? [1, 0, 0] : [0, 0, 1];
    const ez = up;
    const ey = [ez[1] * ex[2] - ez[2] * ex[1], ez[2] * ex[0] - ez[0] * ex[2], ez[0] * ex[1] - ez[1] * ex[0]];
    this.ex = ex; this.ey = ey; this.ez = ez;
    const n = V.length / 3;
    const L = new Float32Array(V.length);
    const mn = [Infinity, Infinity, Infinity], mx = [-Infinity, -Infinity, -Infinity];
    for (let i = 0; i < n; i++) {
      const x = V[3 * i], y = V[3 * i + 1], z = V[3 * i + 2];
      const q = [x * ex[0] + y * ex[1] + z * ex[2], x * ey[0] + y * ey[1] + z * ey[2], x * ez[0] + y * ez[1] + z * ez[2]];
      for (let a = 0; a < 3; a++) { L[3 * i + a] = q[a]; if (q[a] < mn[a]) mn[a] = q[a]; if (q[a] > mx[a]) mx[a] = q[a]; }
    }
    const ext = [mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]];
    const char = Math.max(ext[1], ext[2], ext[0] * 0.35, 1e-3);
    const Q = AERO_QUALITY[opts.quality] || AERO_QUALITY.normal;
    let dx = char / Q.across;
    const floor = false;
    const mirrorZ = opts.mirrorZ;
    const dims = (d) => [Math.ceil((ext[0] + 4.2 * char) / d), Math.ceil((ext[1] + 2.4 * char) / d), Math.ceil((ext[2] + 2.4 * char) / d)];
    let Nd = dims(dx);
    while (Nd[0] * Nd[1] * Nd[2] > Q.budget) { dx *= 1.08; Nd = dims(dx); }
    const maxTex = gl.getParameter(gl.MAX_TEXTURE_SIZE);
    let TX = Math.ceil(Math.sqrt(Nd[2] * Nd[1] / Nd[0]));
    TX = Math.max(1, Math.min(Nd[2], TX));
    while (TX * Nd[0] > maxTex && TX > 1) TX--;
    const TY = Math.ceil(Nd[2] / TX);
    if (TY * Nd[1] > maxTex) throw new Error('The wind tunnel grid is too big for this graphics card. Use a lower quality.');
    this.charCells = char / dx;
    this.N = Nd; this.TX = TX; this.W = Nd[0] * TX; this.H = Nd[1] * TY; this.dx = dx;
    // lattice origin in the rotated frame
    const o = [mn[0] - 1.2 * char, (mn[1] + mx[1]) / 2 - Nd[1] * dx / 2, floor ? (opts.floorZ ?? mn[2]) : (mn[2] + mx[2]) / 2 - Nd[2] * dx / 2];
    this.floor = floor;
    // ground by mirror image: only cells above the mirror plane count for forces and area
    this.zCut = mirrorZ != null && Math.abs(ez[2]) > 0.5 ? (mirrorZ - o[2]) / dx : -Infinity;
    this.o = o;
    for (let i = 0; i < n; i++) for (let a = 0; a < 3; a++) L[3 * i + a] = (L[3 * i + a] - o[a]) / dx;
    const occ = voxelize(L, T, [0, 0, 0], 1, Nd[0], Nd[1], Nd[2]);
    this.occ = occ;
    // frontal area (cells) and body extent in lattice
    const front = new Uint8Array(Nd[1] * Nd[2]);
    let solidCells = 0;
    for (let z = 0; z < Nd[2]; z++) for (let y = 0; y < Nd[1]; y++) for (let x = 0; x < Nd[0]; x++) if (occ[x + Nd[0] * (y + Nd[1] * z)] === 1 && z + 0.5 > this.zCut) { front[y + Nd[1] * z] = 1; solidCells++; }
    this.areaCells = front.reduce((s, v) => s + v, 0);
    if (!solidCells) throw new Error('The part is too thin to show up in the wind tunnel. Use a higher quality.');
    // atlas data
    const solidData = new Uint8Array(this.W * this.H);
    for (let z = 0; z < Nd[2]; z++) {
      const ox = (z % TX) * Nd[0], oy = Math.floor(z / TX) * Nd[1];
      for (let y = 0; y < Nd[1]; y++) for (let x = 0; x < Nd[0]; x++) { const v = occ[x + Nd[0] * (y + Nd[1] * z)]; solidData[(oy + y) * this.W + ox + x] = v === 1 ? 255 : v === 2 ? 128 : 0; }
    }
    gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
    this.solTex = this._tex(gl.R8, gl.RED, gl.UNSIGNED_BYTE, solidData);
    const init = new Float32Array(this.W * this.H * 4);
    this.ping = []; this.pong = [];
    for (let k = 0; k < 5; k++) {
      for (let p = 0; p < this.W * this.H; p++) for (let c = 0; c < 4; c++) { const i = k * 4 + c; init[p * 4 + c] = i < 19 ? W[i] : 0; }
      this.ping.push(this._tex(gl.RGBA32F, gl.RGBA, gl.FLOAT, init));
      this.pong.push(this._tex(gl.RGBA32F, gl.RGBA, gl.FLOAT, init));
    }
    this.macroTex = this._tex(gl.RGBA32F, gl.RGBA, gl.FLOAT, null);
    this.forceTex = this._tex(gl.RGBA32F, gl.RGBA, gl.FLOAT, null);
    const mkFbo = (texs) => {
      const fb = gl.createFramebuffer();
      gl.bindFramebuffer(gl.FRAMEBUFFER, fb);
      texs.forEach((t, i) => gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0 + i, gl.TEXTURE_2D, t, 0));
      gl.drawBuffers(texs.map((_, i) => gl.COLOR_ATTACHMENT0 + i));
      const st = gl.checkFramebufferStatus(gl.FRAMEBUFFER);
      if (st !== gl.FRAMEBUFFER_COMPLETE) throw new Error('Wind tunnel could not set up the graphics buffers (' + st + ').');
      return fb;
    };
    this.fbPing = mkFbo(this.ping);
    this.fbPong = mkFbo(this.pong);
    this.fbInfo = mkFbo([this.macroTex, this.forceTex]);
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    this.cur = 0; // 0: data in ping
    this.steps = 0;
    this.u0 = 0.06;
    this.re = opts.re || 600;
    this.speed = opts.speed || 10;
    this.density = opts.density || 1.225;
    this.macro = new Float32Array(this.W * this.H * 4);
    this.forceBuf = new Float32Array(this.W * this.H * 4);
    this.hist = [];
    this.rhoAvg = null;
    this.flowThrough = Nd[0] / this.u0;
    return { N: Nd, dx, cells: Nd[0] * Nd[1] * Nd[2], areaCells: this.areaCells };
  }

  _bindInputs(prog, texs) {
    const gl = this.gl;
    gl.useProgram(prog);
    ['t0', 't1', 't2', 't3', 't4'].forEach((nm, i) => {
      gl.activeTexture(gl.TEXTURE0 + i);
      gl.bindTexture(gl.TEXTURE_2D, texs[i]);
      gl.uniform1i(gl.getUniformLocation(prog, nm), i);
    });
    gl.activeTexture(gl.TEXTURE5);
    gl.bindTexture(gl.TEXTURE_2D, this.solTex);
    gl.uniform1i(gl.getUniformLocation(prog, 'sol'), 5);
    gl.uniform3i(gl.getUniformLocation(prog, 'N'), this.N[0], this.N[1], this.N[2]);
    gl.uniform1i(gl.getUniformLocation(prog, 'TX'), this.TX);
  }

  step(count = 1) {
    const gl = this.gl;
    gl.viewport(0, 0, this.W, this.H);
    gl.bindVertexArray(this.vao);
    const nu = this.u0 * this.charCells / this.re;
    const tau0 = 0.5 + 3 * nu;
    for (let s = 0; s < count; s++) {
      const src = this.cur === 0 ? this.ping : this.pong;
      const dst = this.cur === 0 ? this.fbPong : this.fbPing;
      this._bindInputs(this.stepProg, src);
      const ramp = Math.min(1, (this.steps + 1) / 300);
      gl.uniform1f(gl.getUniformLocation(this.stepProg, 'tau0'), tau0);
      gl.uniform1f(gl.getUniformLocation(this.stepProg, 'uin'), this.u0 * ramp);
      gl.uniform1f(gl.getUniformLocation(this.stepProg, 'csm'), 0.16);
      gl.uniform1i(gl.getUniformLocation(this.stepProg, 'FLOOR'), this.floor ? 1 : 0);
      gl.bindFramebuffer(gl.FRAMEBUFFER, dst);
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      this.cur ^= 1;
      this.steps++;
    }
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
  }

  // Read macro fields + wall force back to the CPU.
  analyze() {
    const gl = this.gl;
    gl.viewport(0, 0, this.W, this.H);
    gl.bindVertexArray(this.vao);
    this._bindInputs(this.infoProg, this.cur === 0 ? this.ping : this.pong);
    gl.bindFramebuffer(gl.FRAMEBUFFER, this.fbInfo);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    gl.readBuffer(gl.COLOR_ATTACHMENT0);
    gl.readPixels(0, 0, this.W, this.H, gl.RGBA, gl.FLOAT, this.macro);
    gl.readBuffer(gl.COLOR_ATTACHMENT1);
    gl.readPixels(0, 0, this.W, this.H, gl.RGBA, gl.FLOAT, this.forceBuf);
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    let fx = 0, fy = 0, fz = 0, bad = false, umax = 0, rref = 0, nref = 0;
    const N = this.N;
    for (let z = 0; z < N[2]; z++) {
      const ox = (z % this.TX) * N[0], oy = Math.floor(z / this.TX) * N[1];
      for (let y = 0; y < N[1]; y++) {
        let p = ((oy + y) * this.W + ox) * 4;
        const upper = z + 0.5 > this.zCut;
        for (let x = 0; x < N[0]; x++, p += 4) {
          if (upper) { fx += this.forceBuf[p]; fy += this.forceBuf[p + 1]; fz += this.forceBuf[p + 2]; }
          const r = this.macro[p];
          if (!(r > 0.3 && r < 3)) bad = true;
          if (x === 2) { rref += r; nref++; }
          const um = Math.abs(this.macro[p + 1]) + Math.abs(this.macro[p + 2]) + Math.abs(this.macro[p + 3]);
          if (um > umax) umax = um;
        }
      }
    }
    if (!isFinite(fx + fy + fz)) bad = true;
    this.rhoRef = nref ? rref / nref : 1;
    if (!this.rhoAvg || this.rhoAvg.length !== this.macro.length / 4) this.rhoAvg = new Float32Array(this.macro.length / 4).fill(1);
    const kk = this.steps < 400 ? 1 : 0.15;
    for (let i = 0, j = 0; i < this.rhoAvg.length; i++, j += 4) this.rhoAvg[i] += (this.macro[j] - this.rhoAvg[i]) * kk;
    this.hist.push({ step: this.steps, f: [fx, fy, fz] });
    if (this.hist.length > 400) this.hist.shift();
    return { bad, umax, f: [fx, fy, fz] };
  }

  // averaged forces in Newtons (world axes) + coefficients, using samples after settling
  forces() {
    const settle = this.flowThrough * 1.2;
    const use = this.hist.filter((h) => h.step > settle);
    const pick = use.length >= 3 ? use.slice(-Math.max(3, Math.floor(use.length * 0.6))) : this.hist.slice(-3);
    const avg = [0, 0, 0];
    for (const h of pick) for (let a = 0; a < 3; a++) avg[a] += h.f[a] / pick.length;
    const dxm = this.dx / 1000;
    const scale = this.density * dxm * dxm * (this.speed / this.u0) ** 2;
    const q = 0.5 * this.u0 * this.u0;
    const area = this.areaCells;
    // mild wind-tunnel blockage correction (Maskell-style) for the finite domain
    const cdRaw = avg[0] / (q * area);
    const blk = area / (this.N[1] * this.N[2]);
    const corr = 1 / (1 + 1.5 * Math.max(0, cdRaw) * blk);
    const lat = avg.map((v) => v * scale * corr); // N in lattice axes (drag, side, lift)
    return {
      drag: lat[0], side: lat[1], lift: lat[2],
      cd: cdRaw * corr, cl: avg[2] * corr / (q * area),
      areaMM2: area * this.dx * this.dx,
      settled: use.length >= 3,
      progress: Math.min(1, this.steps / (settle + this.flowThrough * 0.6)),
    };
  }

  // world mm -> lattice coords (cell units, cell centres at i+0.5)
  toLattice(p) {
    const q = [p[0] * this.ex[0] + p[1] * this.ex[1] + p[2] * this.ex[2], p[0] * this.ey[0] + p[1] * this.ey[1] + p[2] * this.ey[2], p[0] * this.ez[0] + p[1] * this.ez[1] + p[2] * this.ez[2]];
    return [(q[0] - this.o[0]) / this.dx, (q[1] - this.o[1]) / this.dx, (q[2] - this.o[2]) / this.dx];
  }
  toWorld(l) {
    const q = [l[0] * this.dx + this.o[0], l[1] * this.dx + this.o[1], l[2] * this.dx + this.o[2]];
    return [q[0] * this.ex[0] + q[1] * this.ey[0] + q[2] * this.ez[0], q[0] * this.ex[1] + q[1] * this.ey[1] + q[2] * this.ez[1], q[0] * this.ex[2] + q[1] * this.ey[2] + q[2] * this.ez[2]];
  }
  dirToWorld(v) {
    return [v[0] * this.ex[0] + v[1] * this.ey[0] + v[2] * this.ez[0], v[0] * this.ex[1] + v[1] * this.ey[1] + v[2] * this.ez[1], v[0] * this.ex[2] + v[1] * this.ey[2] + v[2] * this.ez[2]];
  }
  _idx(x, y, z) {
    const N = this.N;
    return (((Math.floor(z / this.TX) * N[1]) + y) * this.W + (z % this.TX) * N[0] + x) * 4;
  }
  isSolid(x, y, z) {
    const N = this.N;
    if (x < 0 || y < 0 || z < 0 || x >= N[0] || y >= N[1] || z >= N[2]) return false;
    return this.occ[x + N[0] * (y + N[1] * z)] === 1;
  }
  // trilinear sample of the macro field at lattice coords; returns [rho,ux,uy,uz] (fluid cells only)
  sample(l, out = [0, 0, 0, 0]) {
    const N = this.N;
    const gx = l[0] - 0.5, gy = l[1] - 0.5, gz = l[2] - 0.5;
    const x0 = Math.floor(gx), y0 = Math.floor(gy), z0 = Math.floor(gz);
    const fx = gx - x0, fy = gy - y0, fz = gz - z0;
    out[0] = out[1] = out[2] = out[3] = 0;
    let ws = 0;
    for (let c = 0; c < 8; c++) {
      const x = x0 + (c & 1), y = y0 + ((c >> 1) & 1), z = z0 + ((c >> 2) & 1);
      if (x < 0 || y < 0 || z < 0 || x >= N[0] || y >= N[1] || z >= N[2]) continue;
      if (this.occ[x + N[0] * (y + N[1] * z)]) continue;
      const w = ((c & 1) ? fx : 1 - fx) * (((c >> 1) & 1) ? fy : 1 - fy) * (((c >> 2) & 1) ? fz : 1 - fz) + 1e-6;
      const p = this._idx(x, y, z);
      out[0] += w * this.macro[p]; out[1] += w * this.macro[p + 1]; out[2] += w * this.macro[p + 2]; out[3] += w * this.macro[p + 3];
      ws += w;
    }
    if (ws) { out[0] /= ws; out[1] /= ws; out[2] /= ws; out[3] /= ws; } else out[0] = 1;
    return out;
  }
  // trilinear sample of time-averaged density in fluid cells only
  sampleRho(l) {
    const N = this.N;
    const gx = l[0] - 0.5, gy = l[1] - 0.5, gz = l[2] - 0.5;
    const x0 = Math.floor(gx), y0 = Math.floor(gy), z0 = Math.floor(gz);
    const fx = gx - x0, fy = gy - y0, fz = gz - z0;
    let s = 0, ws = 0;
    for (let c = 0; c < 8; c++) {
      const x = x0 + (c & 1), y = y0 + ((c >> 1) & 1), z = z0 + ((c >> 2) & 1);
      if (x < 0 || y < 0 || z < 0 || x >= N[0] || y >= N[1] || z >= N[2]) continue;
      if (this.occ[x + N[0] * (y + N[1] * z)]) continue;
      const w = ((c & 1) ? fx : 1 - fx) * (((c >> 1) & 1) ? fy : 1 - fy) * (((c >> 2) & 1) ? fz : 1 - fz) + 1e-6;
      s += w * this.rhoAvg[this._idx(x, y, z) / 4]; ws += w;
    }
    return ws ? s / ws : null;
  }
  cp(rho) {
    const ui = this.u0 * Math.min(1, this.steps / 300);
    return ui > 1e-6 ? (rho - (this.rhoRef || 1)) / 3 / (0.5 * ui * ui) : 0;
  }

  disposeData() {
    const gl = this.gl;
    for (const t of this.textures) gl.deleteTexture(t);
    this.textures = [];
    for (const fb of [this.fbPing, this.fbPong, this.fbInfo]) if (fb) gl.deleteFramebuffer(fb);
    this.fbPing = this.fbPong = this.fbInfo = null;
  }
  dispose() {
    this.disposeData();
    const ext = this.gl.getExtension('WEBGL_lose_context');
    if (ext) ext.loseContext();
  }
}
