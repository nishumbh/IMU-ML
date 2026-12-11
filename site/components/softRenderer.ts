// A small CPU renderer for browsers without WebGL. It draws the same three.js scene
// (meshes and edge lines, hemisphere and directional lights) into a 2D canvas with a
// depth buffer, so the models stay clean and can still be spun, opened and animated.
import {
  BufferGeometry, Camera, Color, DirectionalLight, HemisphereLight, LineBasicMaterial, LineSegments, Material,
  Matrix3, Matrix4, Mesh, MeshStandardMaterial, Object3D, Scene, Vector3,
} from "three";

const SRGB = new Uint8Array(1025);
for (let i = 0; i <= 1024; i++) {
  const v = i / 1024;
  SRGB[i] = Math.round(255 * (v <= 0.0031308 ? 12.92 * v : 1.055 * v ** (1 / 2.4) - 0.055));
}
const srgb = (v: number) => SRGB[v >= 1 ? 1024 : v <= 0 ? 0 : (v * 1024) | 0];

type Light = { dir: Vector3; color: Color };

export class SoftRenderer {
  readonly domElement: HTMLCanvasElement;
  private context: CanvasRenderingContext2D;
  private image: ImageData | null = null;
  private depth = new Float32Array(0);
  private screen = new Float32Array(0); // x, y, z, r, g, b per vertex
  // drawn a little larger than shown, then scaled down by the browser: smoother edges
  private readonly ratio = 1.25;

  constructor(canvas: HTMLCanvasElement) {
    this.domElement = canvas;
    const context = this.domElement.getContext("2d");
    if (!context) throw new Error("no 2D canvas");
    this.context = context;
  }

  setPixelRatio() {}

  setSize(width: number, height: number, updateStyle = true) {
    const w = Math.max(1, Math.round(width * this.ratio));
    const h = Math.max(1, Math.round(height * this.ratio));
    this.domElement.width = w;
    this.domElement.height = h;
    if (updateStyle) {
      this.domElement.style.width = `${width}px`;
      this.domElement.style.height = `${height}px`;
    }
    this.image = this.context.createImageData(w, h);
    this.depth = new Float32Array(w * h);
  }

  dispose() {}

  render(scene: Scene, camera: Camera) {
    const image = this.image;
    if (!image) return;
    scene.updateMatrixWorld();
    if (!camera.parent) camera.updateMatrixWorld();
    const view = new Matrix4().multiplyMatrices(camera.projectionMatrix, camera.matrixWorldInverse);

    const lights: Light[] = [];
    const sky = new Color(0, 0, 0);
    const ground = new Color(0, 0, 0);
    const meshes: Mesh[] = [];
    const lines: LineSegments[] = [];
    scene.traverseVisible((o: Object3D) => {
      if (o instanceof HemisphereLight) {
        sky.copy(o.color).multiplyScalar(o.intensity);
        ground.copy(o.groundColor).multiplyScalar(o.intensity);
      } else if (o instanceof DirectionalLight) {
        lights.push({ dir: o.position.clone().normalize(), color: o.color.clone().multiplyScalar(o.intensity) });
      } else if (o instanceof LineSegments) lines.push(o);
      else if (o instanceof Mesh) meshes.push(o);
    });

    image.data.fill(0);
    this.depth.fill(Infinity);
    for (const mesh of meshes) this.mesh(mesh, view, lights, sky, ground);
    for (const line of lines) this.lines(line, view);
    this.context.putImageData(image, 0, 0);
  }

  /** Projects a vertex into this.screen. Depth is -1/distance (smaller is nearer, and
   *  linear across the screen); Infinity marks a vertex behind the camera. */
  private project(out: number, x: number, y: number, z: number, m: number[]) {
    const w = m[3] * x + m[7] * y + m[11] * z + m[15];
    const s = this.screen;
    if (w <= 1e-6) {
      s[out + 2] = Infinity;
      return;
    }
    const { width, height } = this.domElement;
    s[out] = ((m[0] * x + m[4] * y + m[8] * z + m[12]) / w + 1) * 0.5 * width;
    s[out + 1] = (1 - (m[1] * x + m[5] * y + m[9] * z + m[13]) / w) * 0.5 * height;
    s[out + 2] = -1 / w;
  }

  private mesh(mesh: Mesh, view: Matrix4, lights: Light[], sky: Color, ground: Color) {
    const geometry = mesh.geometry as BufferGeometry;
    const position = geometry.attributes.position;
    const normal = geometry.attributes.normal;
    if (!position || !normal) return;
    const material = mesh.material as MeshStandardMaterial;
    const m = new Matrix4().multiplyMatrices(view, mesh.matrixWorld).elements;
    const normalMatrix = new Matrix3().getNormalMatrix(mesh.matrixWorld);
    if (this.screen.length < position.count * 6) this.screen = new Float32Array(position.count * 6);
    const s = this.screen;
    const n = new Vector3();
    for (let i = 0; i < position.count; i++) {
      this.project(i * 6, position.getX(i), position.getY(i), position.getZ(i), m);
      n.fromBufferAttribute(normal, i).applyMatrix3(normalMatrix).normalize();
      const up = n.y * 0.5 + 0.5;
      let r = ground.r + (sky.r - ground.r) * up;
      let g = ground.g + (sky.g - ground.g) * up;
      let b = ground.b + (sky.b - ground.b) * up;
      for (const light of lights) {
        const d = Math.max(0, n.dot(light.dir));
        r += light.color.r * d;
        g += light.color.g * d;
        b += light.color.b * d;
      }
      s[i * 6 + 3] = (material.color.r * r) / Math.PI;
      s[i * 6 + 4] = (material.color.g * g) / Math.PI;
      s[i * 6 + 5] = (material.color.b * b) / Math.PI;
    }
    const index = geometry.index;
    const count = index ? index.count : position.count;
    for (let i = 0; i < count; i += 3) {
      if (index) this.triangle(index.getX(i) * 6, index.getX(i + 1) * 6, index.getX(i + 2) * 6);
      else this.triangle(i * 6, (i + 1) * 6, (i + 2) * 6);
    }
  }

  private triangle(a: number, b: number, c: number) {
    const s = this.screen;
    if (s[a + 2] === Infinity || s[b + 2] === Infinity || s[c + 2] === Infinity) return;
    const ax = s[a], ay = s[a + 1], bx = s[b], by = s[b + 1], cx = s[c], cy = s[c + 1];
    const area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    if (area === 0) return;
    const { width, height } = this.domElement;
    const x0 = Math.max(0, Math.floor(Math.min(ax, bx, cx)));
    const x1 = Math.min(width - 1, Math.ceil(Math.max(ax, bx, cx)));
    const y0 = Math.max(0, Math.floor(Math.min(ay, by, cy)));
    const y1 = Math.min(height - 1, Math.ceil(Math.max(ay, by, cy)));
    const data = this.image!.data;
    for (let y = y0; y <= y1; y++) {
      const py = y + 0.5;
      for (let x = x0; x <= x1; x++) {
        const px = x + 0.5;
        const wa = ((bx - px) * (cy - py) - (by - py) * (cx - px)) / area;
        const wb = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) / area;
        const wc = 1 - wa - wb;
        if (wa < -1e-5 || wb < -1e-5 || wc < -1e-5) continue;
        const z = wa * s[a + 2] + wb * s[b + 2] + wc * s[c + 2];
        const at = y * width + x;
        if (z >= this.depth[at]) continue;
        this.depth[at] = z;
        data[at * 4] = srgb(wa * s[a + 3] + wb * s[b + 3] + wc * s[c + 3]);
        data[at * 4 + 1] = srgb(wa * s[a + 4] + wb * s[b + 4] + wc * s[c + 4]);
        data[at * 4 + 2] = srgb(wa * s[a + 5] + wb * s[b + 5] + wc * s[c + 5]);
        data[at * 4 + 3] = 255;
      }
    }
  }

  private lines(line: LineSegments, view: Matrix4) {
    const position = (line.geometry as BufferGeometry).attributes.position;
    const material = line.material as LineBasicMaterial & Material;
    const m = new Matrix4().multiplyMatrices(view, line.matrixWorld).elements;
    if (this.screen.length < 12) this.screen = new Float32Array(12);
    const s = this.screen;
    const { width, height } = this.domElement;
    const data = this.image!.data;
    const color = [srgb(material.color.r), srgb(material.color.g), srgb(material.color.b)];
    const alpha = material.transparent ? material.opacity : 1;
    for (let i = 0; i + 1 < position.count; i += 2) {
      this.project(0, position.getX(i), position.getY(i), position.getZ(i), m);
      this.project(6, position.getX(i + 1), position.getY(i + 1), position.getZ(i + 1), m);
      if (s[2] === Infinity || s[8] === Infinity) continue;
      const steps = Math.ceil(Math.max(Math.abs(s[6] - s[0]), Math.abs(s[7] - s[1]))) || 1;
      for (let k = 0; k <= steps; k++) {
        const t = k / steps;
        const x = (s[0] + (s[6] - s[0]) * t) | 0;
        const y = (s[1] + (s[7] - s[1]) * t) | 0;
        if (x < 0 || y < 0 || x >= width || y >= height) continue;
        const at = y * width + x;
        // 0.4% of the distance as slack, so an edge is not hidden by the faces it borders
        if (s[2] + (s[8] - s[2]) * t > this.depth[at] * 0.996) continue;
        const under = data[at * 4 + 3] / 255;
        const out = alpha + under * (1 - alpha);
        for (let c = 0; c < 3; c++) data[at * 4 + c] = (color[c] * alpha + data[at * 4 + c] * under * (1 - alpha)) / out;
        data[at * 4 + 3] = out * 255;
      }
    }
  }
}
