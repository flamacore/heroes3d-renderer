/*
 * relief.h, part of the Heroes3D Renderer
 *
 * Copyright (c) 2026 flamacore
 * License: MIT, see the file LICENSE
 */

// Relief of the ground. The terrain images of the game are flat: HEIGHT_FS derives a height from them, once per composed ground.
// RELIEF reads it in the ground and sprite shaders: visible point (parallax), slope, shadows of the bumps, hollows
#pragma once
namespace hd
{
inline constexpr const char * NOISE = R"(
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float vnoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
float fbm(vec2 p) { return 0.55 * vnoise(p) + 0.3 * vnoise(p * 2.03 + 17.1) + 0.15 * vnoise(p * 4.1 + 5.3); }
)";
// The height texture wraps around: scrolling keeps what is done and draws only the part that comes into view
inline constexpr const char * HEIGHT_VS = R"(
uniform vec4 u_part; // Part of the texture to draw: x0, y0, x1, y1, each 0..1
void main() { gl_Position = vec4(mix(u_part.xy, u_part.zw, vec2(gl_VertexID & 1, gl_VertexID >> 1)) * 2.0 - 1.0, 0.0, 1.0); }
)";
inline constexpr const char * HEIGHT_FS = R"(
uniform usampler2D u_cell;     // See COMPOSE_FS
uniform sampler2DArray u_tiles;
uniform sampler2D u_picture;   // Output of COMPOSE_FS or BATTLE_FS
uniform ivec4 u_org;
uniform int u_level;
uniform int u_kind; // Terrain of a battlefield (T_*), -1: adventure map
uniform vec4 u_make; // x: texels per map pixel, y: size of the bumps, z: strength of the generated structure
layout(location = 0) out float o;
float lumaAt(vec2 t, float lod) // Cubic B-spline interpolation between texels
{
	vec2 sz = vec2(textureSize(u_picture, int(lod)));
	t = t / vec2(textureSize(u_picture, 0)) * sz;
	vec2 i = floor(t - 0.5) + 0.5, f = t - i, w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
	vec2 w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3, g0 = w0 + w1, g1 = w2 + w3, a = (i - 1.0 + w1 / g0) / sz, b = (i + 1.0 + w3 / g1) / sz;
	vec4 c = (textureLod(u_picture, a, lod) * g0.x + textureLod(u_picture, vec2(b.x, a.y), lod) * g1.x) * g0.y + (textureLod(u_picture, vec2(a.x, b.y), lod) * g0.x + textureLod(u_picture, b, lod) * g1.x) * g1.y;
	return dot(c.rgb, vec3(0.3, 0.6, 0.1)) / max(c.a, 0.05);
}
float luma(vec2 t, float lod)
{
	lod = clamp(lod, 0.0, 6.0);
	float l = floor(lod), f = lod - l;
	return f < 0.01 ? lumaAt(t, l) : mix(lumaAt(t, l), lumaAt(t, min(l + 1.0, 6.0)), f);
}
vec3 cells(vec2 p) // Nearest of random points, one per grid cell: distance, how much farther the second one is, random number
{
	vec2 i = floor(p), f = p - i;
	vec3 r = vec3(9.0, 9.0, 0.0);
	for (int k = 0; k < 9; k++) {
		vec2 g = vec2(k % 3 - 1, k / 3 - 1), c = i + g, d = g + 0.15 + 0.7 * vec2(hash(c), hash(c + 37.7)) - f;
		float l = length(d);
		if (l < r.x) r = vec3(l, r.x, hash(c + 71.3)); else r.y = min(r.y, l);
	}
	return vec3(r.x, r.y - r.x, r.z);
}
float stones(vec2 p, float size, float many)
{
	vec3 c = cells(p / size + 0.25 * vec2(vnoise(p / size * 2.1), vnoise(p / size * 2.1 + 9.0)));
	float r = 0.22 + 0.26 * fract(c.z * 7.3);
	return c.z < many ? sqrt(max(1.0 - c.x * c.x / (r * r), 0.0)) * (0.5 + 0.5 * r / 0.48) : 0.0;
}
float crust(vec2 p, float size, float gap) // Plates with cracks between them
{
	vec3 c = cells(p / size + 0.3 * vec2(vnoise(p / size * 1.7), vnoise(p / size * 1.7 + 5.0)));
	return smoothstep(0.0, gap, c.y) * (0.75 + 0.25 * c.z);
}
float structure(int kind, vec2 p) // Finer than the images, by terrain: -1..1
{
	if (kind == 0) return 0.95 * stones(p, 13.0, 0.34) + 0.6 * stones(p + 91.0, 6.5, 0.4) + 0.7 * (fbm(p / 5.0) - 0.5); // Dirt
	if (kind == 1) { // Sand: ripples in some places
		float w = p.y * 0.62 + p.x * 0.21 + 7.5 * vnoise(p / 37.0) + 1.6 * vnoise(p / 9.0), s = 0.5 + 0.5 * sin(w);
		return (s - 0.5) * 0.75 * smoothstep(0.25, 0.7, vnoise(p / 71.0 + 3.0)) * (0.5 + vnoise(p / 13.0)) + 0.3 * (vnoise(p / 1.7) - 0.5) + 0.7 * (fbm(p / 19.0) - 0.5);
	}
	if (kind == 2) return 1.1 * (vnoise(vec2(p.x * 0.85 + 1.2 * vnoise(p / 6.0), p.y * 0.34)) - 0.5) + 1.0 * (vnoise(p / 6.5) - 0.5); // Grass
	if (kind == 3) return 1.5 * (fbm(p / 24.0) - 0.5) + 0.35 * (vnoise(p / 2.3) - 0.5); // Snow
	if (kind == 4) return 0.9 * (vnoise(vec2(p.x * 0.7, p.y * 0.3)) - 0.5) + 1.2 * (fbm(p / 11.0) - 0.5); // Swamp
	if (kind == 5) return 1.1 * stones(p, 15.0, 0.5) + 0.8 * stones(p + 53.0, 7.0, 0.5) + 0.5 * (fbm(p / 6.0) - 0.5); // Rough
	if (kind == 6 || kind == 9) { // Subterranean: broken rock
		vec3 c = cells(p / 14.0 + 0.4 * vnoise(p / 9.0));
		return 0.9 * (c.z - 0.5) * smoothstep(0.0, 0.25, c.y) - 0.5 * (1.0 - smoothstep(0.0, 0.16, c.y)) + 0.6 * (fbm(p / 5.0) - 0.5);
	}
	if (kind == 7) return 1.3 * (crust(p, 17.0, 0.2) - 0.75) + 0.5 * (fbm(p / 5.0) - 0.5); // Lava
	if (kind == 10) return 0.9 * (vnoise(vec2(p.x * 0.85, p.y * 0.36)) - 0.5) + 0.9 * stones(p, 19.0, 0.22) + 0.7 * (vnoise(p / 7.0) - 0.5); // Highlands
	if (kind == 11) return 1.3 * (crust(p, 21.0, 0.14) - 0.8) + 0.4 * (fbm(p / 6.0) - 0.5); // Wasteland
	return 0.0;
}
// By terrain: how much of the fine, medium and large brightness differences is height, strength of the generated structure
const vec4 KIND[12] = vec4[](vec4(1.0, 1.2, 0.5, 0.34), vec4(0.6, 1.2, 0.8, 0.30), vec4(1.1, 1.1, 0.4, 0.30), vec4(0.5, 1.0, 0.9, 0.34), vec4(1.0, 1.2, 0.5, 0.26), vec4(1.0, 1.4, 0.5, 0.36),
	vec4(1.0, 1.4, 0.5, 0.30), vec4(1.0, 1.3, 0.5, 0.32), vec4(0.0), vec4(1.0, 1.4, 0.5, 0.18), vec4(0.8, 0.75, 0.45, 0.24), vec4(0.9, 1.2, 0.5, 0.34));
float road(ivec2 p) // 1 on roads, which are drawn half a tile lower
{
	ivec2 q = p - ivec2(0, 16);
	if (q.y < 0) return 0.0;
	uint c = texelFetch(u_cell, (q >> 5) + ivec2(0, u_level * u_org.w), 0).b;
	if ((c & 0x3fffu) == 0u) return 0.0;
	q &= 31;
	if ((c & 0x4000u) != 0u) q.x = 31 - q.x;
	if ((c & 0x8000u) != 0u) q.y = 31 - q.y;
	return texelFetch(u_tiles, ivec3(q, int(c & 0x3fffu) - 1), 0).a > 0.0 ? 1.0 : 0.0;
}
void main()
{
	vec2 t = mod(gl_FragCoord.xy / u_make.x - vec2(u_org.xy), vec2(textureSize(u_picture, 0))), w = t + vec2(u_org.xy);
	vec4 much = vec4(0.0);
	float mine = 0.0;
	if (u_kind >= 0) much = KIND[u_kind], mine = structure(u_kind, w) * much.w;
	else {
		vec2 g = w / 32.0 - 0.5, f = fract(g);
		int last = -1;
		float v = 0.0;
		for (int i = 0; i < 4; i++) { // Blends the terrains of the nearest four tiles
			ivec2 c = clamp(ivec2(floor(g)) + ivec2(i & 1, i >> 1), ivec2(0), u_org.zw - 1);
			int k = min(int(texelFetch(u_cell, c + ivec2(0, u_level * u_org.w), 0).a), 11);
			float s = ((i & 1) != 0 ? f.x : 1.0 - f.x) * (i > 1 ? f.y : 1.0 - f.y);
			if (k != last) v = structure(k, w), last = k;
			much += s * KIND[k], mine += s * v * KIND[k].w;
		}
		vec2 r = w - 0.5, e = fract(r);
		ivec2 q = clamp(ivec2(floor(r)), ivec2(0), u_org.zw * 32 - 2);
		mine *= 1.0 - mix(mix(road(q), road(q + ivec2(1, 0)), e.x), mix(road(q + ivec2(0, 1)), road(q + ivec2(1, 1)), e.x), e.y);
	}
	float z = log2(u_make.y), a = luma(t, z), b = luma(t, z + 2.0), c = luma(t, z + 3.6), d = luma(t, z + 5.2);
	float x = 1.5 * much.x * (a - b) / (b + 0.12) + 1.9 * much.y * (b - c) / (c + 0.12) + 1.6 * much.z * (c - d) / (d + 0.12);
	x = x / (1.0 + abs(x)) + mine * u_make.z;
	o = 0.5 + 0.5 * x / (1.0 + (x > 0.0 ? 1.9 : 0.35) * abs(x)); // Round on top, narrow and deep between
}
)";

inline constexpr const char * RELIEF = R"(
uniform sampler2D u_high; // Output of HEIGHT_FS
uniform vec4 u_rel;  // x: visible depth (map px), y: strength of the light, z: of the shadows, w: of the hollows
uniform vec4 u_relq; // x: steps of the view ray, y: steps toward the sun, z: texels per map pixel, w: 1 if the relief is on
uniform vec3 u_sunw;
float calmAt(float wet) { return 1.0 - smoothstep(-12.0, -3.0, wet); } // Flat at the bank, where the water begins
float reliefOut(float f) { return clamp((f - 1.0) / 3.0, -0.31, 1.0); } // Encoded for LIGHT_FS
float highAt(vec2 p, float lod) { return textureLod(u_high, p * u_win.zw, lod).r; }
// First point that the view ray hits. way: horizontal distance over the whole depth. The flat ground is at half depth
vec2 reliefAt(vec2 p, vec2 way, float lod)
{
	int n = int(clamp(length(way) * u_relq.z * exp2(-lod) * 1.5 + 3.0, 4.0, u_relq.x));
	float s = 1.0 / float(n), z = 1.0, h = 0.0, z0 = 1.0, h0 = 0.0;
	p -= way * 0.5;
	for (int i = 0; i <= n; i++) {
		h = highAt(p + way * (1.0 - z), lod);
		if (h >= z) break;
		z0 = z, h0 = h, z -= s;
	}
	float a = z0 - h0, b = h - z;
	return p + way * (1.0 - mix(z0, z, a + b > 1e-5 ? clamp(a / (a + b), 0.0, 1.0) : 1.0));
}
// x: factor of the sunlight, y: brightness (hollows are darker). The light uses its own depth, so it stays without parallax
vec2 reliefLight(vec2 p, float depth, float px, float lod, vec3 n, vec3 sun, out vec2 slope)
{
	float e = max(0.7, px), h = highAt(p, lod), d = depth * u_rel.y;
	slope = vec2(highAt(p + vec2(e, 0), lod) - highAt(p - vec2(e, 0), lod), highAt(p + vec2(0, e), lod) - highAt(p - vec2(0, e), lod)) * d / (2.0 * e);
	vec3 m = normalize(vec3(n.xy / max(n.z, 0.2) - slope, 1.0));
	float f = max(1.0 + (dot(m, sun) / max(dot(n, sun), 0.2) - 1.0) * (0.6 + 0.6 * u_rel.y), 0.0);
	vec2 way = sun.xy / max(sun.z, 0.25) * depth;
	float dark = 0.0, k = 1.0 / u_relq.y;
	if (u_rel.z > 0.0) for (float i = 0.5; i < u_relq.y; i++) {
		float up = i * k * (1.0 - h);
		dark = max(dark, (highAt(p + way * up, lod) - h - up) * (1.0 - 0.5 * i * k));
	}
	float hollow = 0.6 * highAt(p, lod + 2.0 + log2(u_relq.z)) + 0.4 * highAt(p, lod + 3.5 + log2(u_relq.z)) - h;
	return vec2(f * (1.0 - clamp(dark * 5.0 * u_rel.z, 0.0, 0.85)), clamp(1.0 - u_rel.w * hollow * (hollow > 0.0 ? 1.7 : 0.6), 0.15, 1.6));
}
)";
}
