import { writeFileSync } from 'node:fs';
import { deflateSync } from 'node:zlib';

const target = new URL('../Assets/Hardware/', import.meta.url);
const tau = Math.PI * 2;
const clamp = (v, low = 0, high = 1) => Math.max(low, Math.min(high, v));
const smooth = (low, high, v) => {
    const t = clamp((v - low) / (high - low));
    return t * t * (3 - 2 * t);
};
const mix = (a, b, t) => a + (b - a) * t;
const key = [-0.53, -0.66, 0.53];
const halfKey = [-0.30, -0.37, 0.88];
const hash = n => {
    n = Math.imul(n ^ (n >>> 16), 0x45d9f3b);
    n = Math.imul(n ^ (n >>> 16), 0x45d9f3b);
    return ((n ^ (n >>> 16)) >>> 0) / 0xffffffff - 0.5;
};

function light(x, y, z, ambient, diffuse, specular, exponent) {
    const len = Math.hypot(x, y, z);
    const incident = Math.max(0, (x * key[0] + y * key[1] + z * key[2]) / len);
    const reflected = Math.max(0, (x * halfKey[0] + y * halfKey[1] + z * halfKey[2]) / len);
    return ambient + diffuse * incident + specular * reflected ** exponent;
}

const crcTable = Array.from({ length: 256 }, (_, index) => {
    for (let bit = 0; bit < 8; ++bit)
        index = (index >>> 1) ^ ((index & 1) ? 0xedb88320 : 0);
    return index >>> 0;
});

function chunk(tag, data) {
    const type = Buffer.from(tag);
    let crc = 0xffffffff;
    for (const part of [type, data])
        for (const byte of part) crc = (crc >>> 8) ^ crcTable[(crc ^ byte) & 255];
    const result = Buffer.alloc(data.length + 12);
    result.writeUInt32BE(data.length);
    type.copy(result, 4);
    data.copy(result, 8);
    result.writeUInt32BE((crc ^ 0xffffffff) >>> 0, data.length + 8);
    return result;
}

function writePng(name, pixels, width, height) {
    const stride = width * 4;
    const filtered = Buffer.alloc((stride + 1) * height);
    const trial = Buffer.alloc(stride);
    for (let y = 0; y < height; ++y) {
        const row = y * stride;
        const out = y * (stride + 1);
        let best = Infinity;
        for (const mode of [0, 1, 2]) {
            let score = 0;
            for (let i = 0; i < stride; ++i) {
                const predictor = mode === 1 && i >= 4 ? pixels[row + i - 4]
                    : mode === 2 && y ? pixels[row + i - stride] : 0;
                const delta = (pixels[row + i] - predictor) & 255;
                trial[i] = delta;
                score += Math.min(delta, 256 - delta);
            }
            if (score < best) {
                best = score;
                filtered[out] = mode;
                trial.copy(filtered, out + 1);
            }
        }
    }
    const header = Buffer.alloc(13);
    header.writeUInt32BE(width, 0);
    header.writeUInt32BE(height, 4);
    header[8] = 8;
    header[9] = 6;
    writeFileSync(new URL(name, target), Buffer.concat([
        Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
        chunk('IHDR', header), chunk('IDAT', deflateSync(filtered, { level: 8 })),
        chunk('IEND', Buffer.alloc(0))
    ]));
}

function pixel(buffer, index, tone, alpha, warmth = 0) {
    const value = Math.round(clamp(tone, 0, 251));
    buffer[index] = Math.max(0, value + warmth);
    buffer[index + 1] = value;
    buffer[index + 2] = Math.max(0, value - warmth);
    buffer[index + 3] = Math.round(clamp(alpha) * 255);
}

function renderKnob(name, size, paddle) {
    const columns = 12, frames = 145;
    const width = size * columns, height = size * Math.ceil(frames / columns);
    const atlas = Buffer.alloc(width * height * 4);
    const sampleStep = 1 / size;

    const gripDistance = paddle
        ? (x, y) => {
            // Two parallel cuts leave a central grip that meets the circular perimeter.
            const side = Math.abs(x) - 0.303;
            const end = Math.hypot(x, y) - 0.897;
            const corner = Math.max(0, 0.068 - Math.abs(side - end));
            return Math.max(side, end) + corner * corner / 0.272;
        }
        : (x, y) => {
            const angle = Math.atan2(y, x) + Math.PI / 2;
            return Math.hypot(x, y) - (0.756 + 0.050 * Math.cos(angle * 3));
        };

    for (let frame = 0; frame < frames; ++frame) {
        const angle = Math.PI * (1.25 + 1.5 * frame / (frames - 1));
        const c = Math.cos(angle), s = Math.sin(angle);
        const left = frame % columns * size, top = Math.floor(frame / columns) * size;

        for (let py = 0; py < size; ++py)
            for (let px = 0; px < size; ++px) {
                const x = (2 * px + 1) / size - 1, y = (2 * py + 1) / size - 1;
                const radius = Math.hypot(x, y);
                const coverage = clamp((0.968 - radius) * size * 0.5 + 0.5);
                if (!coverage) continue;
                const u = c * x + s * y, v = -s * x + c * y;
                const azimuth = Math.atan2(v, u);
                const distance = gripDistance(u, v);
                const radialX = x / radius, radialY = y / radius;

                // The skirt catches a soft rim light, with moulded ribs only at its edge.
                const shoulder = smooth(0.83, 0.966, radius);
                const ribs = Math.sin(azimuth * 56) * smooth(0.87, 0.92, radius);
                let tone = light(radialX * shoulder - radialY * ribs * 0.20,
                    radialY * shoulder + radialX * ribs * 0.20, 0.86 - 0.42 * shoulder,
                    10, 29, 65, 13);
                tone *= 1 - 0.62 * smooth(0.932, 0.98, radius);
                tone *= 1 - 0.38 * Math.exp(-(((distance - 0.028) / 0.060) ** 2));
                const skirtBounce = smooth(0.14, 0.94, radialY) * smooth(0.81, 0.89, radius)
                    * (1 - smooth(0.90, 0.96, radius));
                tone += 8 * skirtBounce;

                if (distance < 0.009) {
                    // Evaluate the grip's normal from its bevel and crown in object space.
                    const dx = (gripDistance(u + sampleStep, v) - gripDistance(u - sampleStep, v)) / (2 * sampleStep);
                    const dy = (gripDistance(u, v + sampleStep) - gripDistance(u, v - sampleStep)) / (2 * sampleStep);
                    const bevelWidth = paddle ? 0.108 : 0.135;
                    const bevel = smooth(-bevelWidth, 0, distance);
                    const pitch = 1.40 * bevel;
                    const crownX = paddle ? 1.12 * u : 0.57 * u;
                    const crownY = paddle ? 0.15 * v : 0.53 * v;
                    const nx = dx * pitch + crownX, ny = dy * pitch + crownY;
                    const worldX = c * nx - s * ny, worldY = s * nx + c * ny;
                    const nz = 1.0 - 0.75 * bevel;
                    const normalLength = Math.hypot(worldX, worldY, nz);
                    const normalX = worldX / normalLength, normalY = worldY / normalLength;
                    // The strip source reads broad on the crown and narrow on the paddle bevel.
                    const du = normalX + 0.30, dv = normalY + 0.34;
                    const cross = (0.88 * du - 0.48 * dv) / (paddle ? 0.165 : 0.265);
                    const along = (0.48 * du + 0.88 * dv) / (paddle ? 0.43 : 0.56);
                    const softbox = Math.exp(-cross * cross - along * along);
                    const keyTone = light(worldX, worldY, nz, 8, 36, 0, 1) + (paddle ? 82 : 98) * softbox;
                    const fillX = (normalX - 0.55) / 0.24, fillY = (normalY + 0.06) / 0.46;
                    const fillTone = (paddle ? 12 : 30) * Math.exp(-fillX * fillX - fillY * fillY);
                    const grain = 5 * hash(Math.floor((u + 1) * 215) + 439 * Math.floor((v + 1) * 215));
                    const bevelLine = 10 * Math.exp(-(((distance + 0.061) / 0.025) ** 2))
                        * Math.max(0, (-0.53 * x - 0.66 * y) / 0.70);
                    const gripTone = (keyTone + fillTone + grain + bevelLine) * (1 - 0.51 * smooth(0.72, 1, bevel));
                    tone = mix(tone, gripTone, clamp(0.5 - distance * size * 0.5));
                }

                // A narrow painted index sits on the grip and follows the same angle.
                const indexEnd = paddle ? -0.815 : -0.736;
                const indexInner = paddle ? -0.596 : -0.570;
                const indexDistance = Math.hypot(u, v - clamp(v, indexEnd, indexInner));
                const indexRadius = paddle ? 0.028 : 0.024;
                const paint = clamp((indexRadius - indexDistance) * size * 0.5 + 0.5);
                tone = mix(tone, 232 + 11 * clamp(-0.6 * x - 0.7 * y), paint);
                pixel(atlas, ((top + py) * width + left + px) * 4, tone, coverage,
                    (paddle ? -0.5 : -2) - 2 * skirtBounce);
            }
    }
    writePng(name, atlas, width, height);
}

if (!process.argv.includes('--wheel-only')) {
    renderKnob('knob-grip.png', 144, false);
    renderKnob('knob-paddle.png', 112, true);
}

const switchWidth = 172, switchHeight = 188;
for (const down of process.argv.some(flag => flag === '--knob-only' || flag === '--wheel-only') ? [] : [false, true]) {
    const sprite = Buffer.alloc(switchWidth * switchHeight * 4);
    const axisX = down ? 0.056 : -0.038;
    const axisY = down ? 0.862 : -0.585;
    const axisZ = Math.sqrt(1 - axisX * axisX - axisY * axisY);
    const stemLength = down ? 0.95 : 0.66;
    const radiusAtBase = 0.092, radiusAtTip = down ? 0.176 : 0.194;
    const slope = (radiusAtTip - radiusAtBase) / stemLength;
    const tipX = axisX * stemLength, tipY = axisY * stemLength, tipZ = axisZ * stemLength;
    const quadratic = 1 - (1 + slope * slope) * axisZ * axisZ;

    for (let py = 0; py < switchHeight; ++py) {
        for (let px = 0; px < switchWidth; ++px) {
            const x = (px + 0.5 - switchWidth / 2) / 76;
            const y = (py + 0.5 - switchHeight / 2) / 76;
            const radius = Math.hypot(x, y);
            const angle = Math.atan2(y, x);
            const sector = Math.round(angle / (tau / 6)) * (tau / 6);
            const hex = radius * Math.cos(angle - sector);
            let alpha = clamp((0.62 - hex) * 76 + 0.5);
            const nx = Math.cos(angle), ny = Math.sin(angle);
            let tone = light(Math.cos(sector) * 0.72, Math.sin(sector) * 0.72, 0.75, 55, 106, 148, 21);
            const facetEdge = smooth(0.56, 0.588, hex) * (1 - smooth(0.592, 0.614, hex));
            tone += 37 * facetEdge * Math.max(0, nx * key[0] + ny * key[1]);
            if (hex > 0.595) tone -= 38 * smooth(0.595, 0.622, hex);
            if (radius < 0.53) {
                const ring = (radius - 0.49) / 0.036;
                tone = radius > 0.451
                    ? light(nx * ring, ny * ring, 0.68, 45, 95, 184, 15)
                    : light(nx, ny, 0.92, 29, 44, 55, 13);
            }
            if (radius < 0.365) {
                tone = 12 + 27 * smooth(0.16, 0.37, radius) * (0.68 - 0.32 * ny);
            }

            // Intersect the view ray with a tapered nickel shaft and its rounded crown.
            const along = x * axisX + y * axisY;
            const projectedRadius = radiusAtBase + slope * along;
            const linear = -2 * axisZ * (along + slope * projectedRadius);
            const constant = x * x + y * y - along * along - projectedRadius * projectedRadius;
            const disc = linear * linear - 4 * quadratic * constant;
            let surfaceZ = -Infinity, normalX = 0, normalY = 0, normalZ = 0;
            if (disc >= 0) {
                const root = Math.sqrt(disc);
                for (const z of [(-linear + root) / (2 * quadratic), (-linear - root) / (2 * quadratic)]) {
                    const length = along + axisZ * z;
                    if (length < 0 || length > stemLength || z <= surfaceZ) continue;
                    surfaceZ = z;
                    const normalOffset = length + slope * (radiusAtBase + slope * length);
                    normalX = x - axisX * normalOffset;
                    normalY = y - axisY * normalOffset;
                    normalZ = z - axisZ * normalOffset;
                }
            }
            const capX = x - tipX, capY = y - tipY;
            const capDepth = radiusAtTip * radiusAtTip - capX * capX - capY * capY;
            if (capDepth > 0 && tipZ + Math.sqrt(capDepth) > surfaceZ) {
                normalX = capX;
                normalY = capY;
                normalZ = Math.sqrt(capDepth);
                surfaceZ = tipZ + normalZ;
            }
            if (surfaceZ > 0.06) {
                const handleTone = light(normalX, normalY, normalZ, 26, 104, 202, 23);
                const reflection = 32 * Math.max(0, normalY + normalX * 0.30) / radiusAtTip;
                const stemPosition = along + axisZ * surfaceZ;
                const rootLight = down ? mix(0.20, 1.0, smooth(0.10, 0.53, stemPosition)) : 1.0;
                tone = 7 + (handleTone + reflection - 7) * rootLight + 5 * hash(py * 19 + px);
                alpha = 1;
            }
            if (alpha > 0) pixel(sprite, (py * switchWidth + px) * 4, tone, alpha, 3);
        }
    }
    writePng(down ? 'toggle-down.png' : 'toggle-up.png', sprite, switchWidth, switchHeight);
}

if (!process.argv.includes('--knob-only')) {
    const railWidth = 48, railHeight = 240, railFrames = 65, railColumns = 9;
    const width = railWidth * railColumns;
    const height = railHeight * Math.ceil(railFrames / railColumns);
    const rails = Buffer.alloc(width * height * 4);
    for (let frame = 0; frame < railFrames; ++frame) {
        const rotation = 1.44 * frame / (railFrames - 1);
        const offsetX = frame % railColumns * railWidth;
        const offsetY = Math.floor(frame / railColumns) * railHeight;
        for (let y = 0; y < railHeight; ++y) {
            const sin = (2 * (y + 0.5) / railHeight - 1) / 1.30;
            const angle = Math.asin(sin);
            const cos = Math.cos(angle);
            for (let x = 0; x < railWidth; ++x) {
                const u = (x + 0.5) / railWidth;
                const v = (angle + rotation) * 13;
                const a = tau * (v + 4.2 * u), b = tau * (v - 4.2 * u);
                const aSlope = Math.sin(a), bSlope = Math.sin(b);
                const ridge = 0.5 + 0.5 * Math.cos(a) * Math.cos(b);
                const incident = light((aSlope - bSlope) * 0.30, sin - (aSlope + bSlope) * 0.24,
                    cos, 20, 109, 97, 15);
                const edge = smooth(0, 0.10, u) * smooth(1, 0.90, u);
                const occlusion = 0.30 + 0.70 * (1 - Math.abs(sin) ** 2);
                const tone = 9 + edge * occlusion * (incident * (0.50 + 0.50 * ridge) + 5 * hash(x + y * 57));
                pixel(rails, ((offsetY + y) * width + offsetX + x) * 4, tone, 1, 2);
            }
        }
    }
    writePng('octave-rail.png', rails, width, height);
}
