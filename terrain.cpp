/*
 * terrain.cpp, part of the Heroes3D Renderer
 *
 * Copyright (c) 2026 flamacore
 * License: MIT, see the file LICENSE
 */
// Generates the ground heights, which the original data lacks: hills depending on terrain type, river beds and sea floors
// under the water pixels of the tiles, and raised cave walls. Also the directions in which the rivers run.
#include "scene.h"
#include <algorithm>
#include <cmath>
#include <queue>
#include <tuple>
namespace hd
{

static float hash(int x, int y)
{
	uint32_t n = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
	n = (n ^ n >> 13) * 1274126177u;
	return ((n ^ n >> 16) & 0xffff) / 65535.f;
}
static float noise(float x, float y)
{
	const float fx = floorf(x);
	const float fy = floorf(y);
	const int i = (int)fx;
	const int j = (int)fy;
	float u = x - fx;
	float v = y - fy;
	u = u * u * (3 - 2 * u);
	v = v * v * (3 - 2 * v);
	const float a = hash(i, j);
	const float b = hash(i + 1, j);
	const float c = hash(i, j + 1);
	const float d = hash(i + 1, j + 1);
	return (a + (b - a) * u) * (1 - v) + (c + (d - c) * u) * v;
}
static float smooth(float a, float b, float x)
{
	x = std::clamp((x - a) / (b - a), 0.f, 1.f);
	return x * x * (3 - 2 * x);
}

/// Replaces each value of f with the squared distance to the nearest zero (Felzenszwalb and Huttenlocher)
static void distances(std::vector<float> & f, int w, int h)
{
	const int n = std::max(w, h);
	std::vector<float> g(n);
	std::vector<float> z(n + 1);
	std::vector<int> v(n);
	auto line = [&](float * p, int step, int len)
	{
		int k = 0;
		for(int i = 0; i < len; i++)
			g[i] = p[i * step];
		v[0] = 0;
		z[0] = -1e20f;
		z[1] = 1e20f;
		for(int q = 1; q < len; q++)
		{
			float s;
			while((s = ((g[q] + static_cast<float>(q) * q) - (g[v[k]] + static_cast<float>(v[k]) * v[k])) / (2.f * (q - v[k]))) <= z[k])
				k--;
			v[++k] = q;
			z[k] = s;
			z[k + 1] = 1e20f;
		}
		k = 0;
		for(int q = 0; q < len; q++)
		{
			while(z[k + 1] < q)
				k++;
			p[q * step] = static_cast<float>(q - v[k]) * (q - v[k]) + g[v[k]];
		}
	};
	for(int y = 0; y < h; y++)
		line(&f[static_cast<size_t>(y) * w], 1, w);
	for(int x = 0; x < w; x++)
		line(&f[x], w, h);
}
static void blur(std::vector<float> & f, int w, int h, int r)
{
	std::vector<float> t(f.size());
	for(int pass = 0; pass < 2; pass++)
	{
		const int n = pass ? h : w;
		const int m = pass ? w : h;
		const int s = pass ? w : 1;
		const int o = pass ? 1 : w;
		for(int j = 0; j < m; j++)
		{
			const float * a = &f[static_cast<size_t>(j) * o];
			float sum = 0;
			for(int k = -r; k <= r; k++)
				sum += a[std::clamp(k, 0, n - 1) * s];
			for(int i = 0; i < n; i++)
			{
				t[static_cast<size_t>(j) * o + i * s] = sum / (2 * r + 1);
				sum += a[std::min(i + r + 1, n - 1) * s] - a[std::max(i - r, 0) * s];
			}
		}
		f.swap(t);
	}
}

/// Access to the pixels of a level of the map
struct Pixels
{
	const MapData & m;
	int level;

	const uint16_t * cell(int tx, int ty) const
	{
		return &m.cell[((static_cast<size_t>(level) * m.h + ty) * m.w + tx) * 4];
	}
	/// Pixel x, y of an image, as in a cell with the mirror flags
	uint32_t of(uint16_t image, int x, int y) const
	{
		return m.px[static_cast<size_t>((image & 0x3fff) - 1) * 1024 + (image & 0x8000 ? 31 - y : y) * 32 + (image & 0x4000 ? 31 - x : x)];
	}
	/// A road across a river is a ford. Roads are drawn half a tile lower
	bool road(int x, int y) const
	{
		y -= 16;
		const uint16_t image = y < 0 ? 0 : cell(x / 32, y / 32)[2];
		return image && of(image, x % 32, y % 32) >> 24;
	}
	bool wet(int x, int y) const
	{
		if(x < 0 || y < 0 || x >= m.w * 32 || y >= m.h * 32)
			return false;
		auto liquid = [this, x, y](uint16_t image)
		{
			const uint32_t type = image ? of(image, x % 32, y % 32) >> 24 : 0;
			return type == LIQ_WATER || type == LIQ_MUD; // Lava is glowing ground: with a bed there would be water next to it
		};
		const uint16_t * c = cell(x / 32, y / 32);
		return (liquid(c[1]) && !road(x, y)) || (c[3] == T_WATER && liquid(c[0]));
	}
};

/// Direction of the rivers. The map does not contain it, so each river runs along its bed to its delta, or else to the end that
/// is nearest to the sea, or without a sea to the southernmost one. Works on samples of 4 px like Land::shore
class RiverFlow
{
	struct V
	{
		float x = 0;
		float y = 0;
	};
	struct End
	{
		int tile;
		int dx; ///< Where the river leaves the tile
		int dy;
		int links; ///< Number of river tiles next to it
	};
	static constexpr float FAR_AWAY = 1e8f;

	const Pixels & pixels;
	const MapData & m;
	Land & l;
	std::vector<char> moves; ///< Samples with flowing liquid
	std::vector<float> sea; ///< By tile: squared distance to the sea
	std::vector<float> left; ///< Distance to the mouth along the river
	std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> queue;

	bool river(int x, int y) const
	{
		return x >= 0 && y >= 0 && x < m.w && y < m.h && pixels.cell(x, y)[1];
	}

	/// Calls f(sample, dx, dy) for all samples up to r away from sample i
	template<typename F>
	void around(int i, int r, const F & f) const
	{
		const int x = i % l.sw;
		const int y = i / l.sw;
		for(int v = std::max(y - r, 0); v <= std::min(y + r, l.sh - 1); v++)
			for(int u = std::max(x - r, 0); u <= std::min(x + r, l.sw - 1); u++)
				f(v * l.sw + u, static_cast<float>(u - x), static_cast<float>(v - y));
	}

	bool findMoving()
	{
		moves.resize(static_cast<size_t>(l.sw) * l.sh);
		bool any = false;
		for(int i = 0; i < l.sw * l.sh; i++)
		{
			const int x = i % l.sw;
			const int y = i / l.sw;
			const uint16_t image = pixels.cell(x / 8, y / 8)[1];
			int n = 0;
			for(int k = 0; image && k < 16; k++)
			{
				const uint32_t type = pixels.of(image, x % 8 * 4 + k % 4, y % 8 * 4 + k / 4) >> 24;
				n += type == LIQ_WATER || type == LIQ_MUD || type == LIQ_LAVA;
			}
			moves[i] = n > 2;
			any |= n > 2;
		}
		return any;
	}

	/// A delta lies in the sea. The river leaves it toward open water
	void openDelta(End & e) const
	{
		int dx = 0;
		int dy = 0;
		for(int k = 0; k < 9; k++)
		{
			const int x = e.tile % m.w + k % 3 - 1;
			const int y = e.tile / m.w + k / 3 - 1;
			if(x >= 0 && y >= 0 && x < m.w && y < m.h && !river(x, y) && sea[y * m.w + x] == 0)
			{
				dx += k % 3 - 1;
				dy += k / 3 - 1;
			}
		}
		if(!dx && !dy)
			return;
		const bool across = std::abs(dx) > std::abs(dy);
		e = {e.tile, across ? dx : 0, across ? 0 : dy, 0};
	}

	/// All tiles of the river that contains the given one
	std::vector<End> tilesOf(int tile, std::vector<char> & seen) const
	{
		static constexpr std::array<std::pair<int, int>, 4> NEXT = {{{0, 1}, {1, 0}, {0, -1}, {-1, 0}}};
		std::vector<End> all = {{tile, 0, 1, 0}};
		seen[tile] = 1;
		for(size_t i = 0; i < all.size(); i++)
			for(const auto & [dx, dy] : NEXT)
			{
				const int x = all[i].tile % m.w + dx;
				const int y = all[i].tile / m.w + dy;
				if(!river(x, y))
					continue;
				all[i].links++;
				all[i].dx = -dx;
				all[i].dy = -dy;
				const int n = y * m.w + x;
				if(!seen[n])
				{
					seen[n] = 1;
					all.push_back({n, 0, 1, 0});
				}
			}
		for(End & e : all)
			if(sea[e.tile] == 0)
				openDelta(e);
		return all;
	}

	/// The river ends at the edge of this tile
	void startAt(const End & e)
	{
		for(int k = 0; k < 64; k++)
		{
			const int x = k % 8;
			const int y = k / 8;
			const int i = (e.tile / m.w * 8 + y) * l.sw + e.tile % m.w * 8 + x;
			if(!moves[i])
				continue;
			left[i] = static_cast<float>(e.dx > 0 ? 7 - x : e.dx < 0 ? x : e.dy > 0 ? 7 - y : y);
			queue.emplace(left[i], i);
		}
	}

	void findMouths()
	{
		sea.resize(static_cast<size_t>(m.w) * m.h);
		for(int i = 0; i < m.w * m.h; i++)
			sea[i] = pixels.cell(i % m.w, i / m.w)[3] == T_WATER ? 0 : 1e12f;
		distances(sea, m.w, m.h);

		std::vector<char> seen(sea.size());
		for(int tile = 0; tile < m.w * m.h; tile++)
		{
			if(seen[tile] || !river(tile % m.w, tile / m.w))
				continue;
			const std::vector<End> all = tilesOf(tile, seen);
			auto rank = [this](const End & e)
			{
				return std::tuple(e.links > 1, sea[e.tile], -e.tile);
			};
			const auto mouth = std::min_element(
				all.begin(),
				all.end(),
				[&rank](const End & a, const End & b)
				{
					return rank(a) < rank(b);
				}
			);
			for(const End & e : all)
				if(e.tile == mouth->tile || (e.links < 2 && sea[e.tile] <= 9)) // A river can have several mouths
					startAt(e);
		}
	}

	void measureWay()
	{
		while(!queue.empty())
		{
			const auto [way, i] = queue.top();
			queue.pop();
			if(way > left[i])
				continue;
			around(
				i,
				1,
				[this, way = way](int n, float dx, float dy)
				{
					if(!river(n % l.sw / 8, n / l.sw / 8))
						return;
					const float to = way + (dx != 0 && dy != 0 ? 1.414f : 1.f) * (moves[n] ? 1 : 5); // Small gaps in the images do not end a river
					if(to < left[n])
					{
						left[n] = to;
						queue.emplace(to, n);
					}
				}
			);
		}
	}

	/// Direction in which the way to the mouth gets shorter, length 1; 0: no river
	V downhill(int i) const
	{
		V g;
		if(!moves[i] || left[i] > FAR_AWAY)
			return g;
		around(
			i,
			3,
			[this, i, &g](int n, float dx, float dy)
			{
				if(n == i || !moves[n] || left[n] > FAR_AWAY)
					return;
				const float s = std::clamp(left[i] - left[n], -6.f, 6.f) / (dx * dx + dy * dy);
				g.x += dx * s;
				g.y += dy * s;
			}
		);
		const float s = std::hypot(g.x, g.y);
		return s > 1e-3f ? V{g.x / s, g.y / s} : V();
	}

	/// Smooths the directions and extends them over the banks
	V average(const std::vector<V> & way, int i) const
	{
		V s;
		float weight = 0;
		around(
			i,
			3,
			[&](int n, float dx, float dy)
			{
				if(way[n].x == 0 && way[n].y == 0)
					return;
				const float a = 1 / (1 + dx * dx + dy * dy);
				s.x += way[n].x * a;
				s.y += way[n].y * a;
				weight += a;
			}
		);
		const float length = std::hypot(s.x, s.y) / weight;
		const float k = std::min(1 / std::max(length, 1e-3f), 1.5f) / weight;
		return {s.x * k, s.y * k};
	}

	/// Lets the flow fade out in the sea
	void intoSea(std::vector<V> & flow, std::vector<char> & done, std::vector<int> & rim) const
	{
		for(int ring = 0; ring < 12; ring++)
		{
			std::vector<int> next;
			for(const int i : rim)
				around(
					i,
					1,
					[&](int n, float, float)
					{
						if(!done[n] && l.shore[n] > 0)
						{
							done[n] = 1;
							next.push_back(n);
						}
					}
				);
			std::vector<V> faded;
			for(const int i : next)
			{
				V s;
				int n = 0;
				around(
					i,
					1,
					[&](int k, float, float)
					{
						s.x += flow[k].x;
						s.y += flow[k].y;
						n += flow[k].x != 0 || flow[k].y != 0;
					}
				);
				faded.push_back({s.x * .87f / std::max(n, 1), s.y * .87f / std::max(n, 1)});
			}
			for(size_t k = 0; k < next.size(); k++)
				flow[next[k]] = faded[k];
			rim.swap(next);
		}
	}

public:
	RiverFlow(const Pixels & pixels, Land & l) : pixels(pixels), m(pixels.m), l(l) {}

	void make()
	{
		if(!findMoving())
			return;
		left.assign(moves.size(), 1e9f);
		findMouths();
		measureWay();

		std::vector<V> way(left.size());
		std::vector<int> cells;
		for(int i = 0; i < static_cast<int>(left.size()); i++)
		{
			way[i] = downhill(i);
			if(way[i].x != 0 || way[i].y != 0)
				cells.push_back(i);
		}
		std::vector<V> flow(left.size());
		std::vector<char> done(left.size());
		std::vector<int> rim;
		for(const int i : cells)
			around(
				i,
				3,
				[&](int n, float, float)
				{
					if(done[n])
						return;
					done[n] = 1;
					flow[n] = average(way, n);
					rim.push_back(n);
				}
			);
		intoSea(flow, done, rim);

		l.flow.resize(flow.size() * 2);
		for(size_t i = 0; i < flow.size(); i++)
		{
			l.flow[i * 2] = static_cast<uint8_t>(128 + std::lround(flow[i].x * 127));
			l.flow[i * 2 + 1] = static_cast<uint8_t>(128 + std::lround(flow[i].y * 127));
		}
	}
};

/// Distance to the shore measured in pixels: rivers can be hardly wider than a sample. Returns -9 for samples without a river
static std::vector<float> measureRivers(const Pixels & pixels, int sw, int sh)
{
	std::vector<float> result(static_cast<size_t>(sw) * sh, -9.f);
	for(int i = 0; i < sw * sh; i++)
	{
		const int x = i % sw;
		const int y = i / sw;
		if(!pixels.cell(x / 8, y / 8)[1])
			continue;
		std::array<float, 2> nearest = {49, 49}; // Squared distance to the nearest dry and to the nearest wet pixel
		for(int v = -6; v < 6; v++)
			for(int u = -6; u < 6; u++)
			{
				float & n = nearest[pixels.wet(x * 4 + 2 + u, y * 4 + 2 + v) ? 1 : 0];
				n = std::min(n, (u + .5f) * (u + .5f) + (v + .5f) * (v + .5f));
			}
		// Steeper than the real distance, so that the narrowest rivers are full of water too
		result[i] = (nearest[1] < nearest[0] ? sqrtf(nearest[0]) : 1 - sqrtf(nearest[1])) * 1.6f + .8f;
	}
	return result;
}

void make_land(MapData & m, int level)
{
	Land & l = m.land[level];
	const Pixels pixels{m, level};
	l.sw = m.w * 8;
	l.sh = m.h * 8;
	std::vector<float> wet((size_t)l.sw * l.sh);
	std::vector<float> rock((size_t)l.sw * l.sh); // Share of the 4 x 4 px of each sample
	bool rivers = false;
	for(int ty = 0; ty < m.h; ty++)
		for(int tx = 0; tx < m.w; tx++)
		{
			const uint16_t * c = pixels.cell(tx, ty);
			const bool stone = c[3] == T_ROCK;
			if(c[3] != T_WATER && !stone && !c[1])
				continue;
			rivers |= c[1] != 0;
			for(int y = 0; y < 32; y++)
				for(int x = 0; x < 32; x++)
				{
					const size_t i = static_cast<size_t>(ty * 8 + y / 4) * l.sw + tx * 8 + x / 4;
					if(pixels.wet(tx * 32 + x, ty * 32 + y))
						wet[i] += 1 / 16.f;
					if(stone && c[0] && !(pixels.of(c[0], x, y) & 0xffffff))
						rock[i] += 1 / 16.f;
				}
		}
	std::vector<float> in(wet.size());
	std::vector<float> out(wet.size());
	for(size_t i = 0; i < wet.size(); i++)
	{
		in[i] = wet[i] >= .5f ? 1e12f : 0;
		out[i] = wet[i] >= .5f ? 0 : 1e12f;
	}
	distances(in, l.sw, l.sh);
	distances(out, l.sw, l.sh);
	l.shore.resize(wet.size());
	for(size_t i = 0; i < wet.size(); i++)
		l.shore[i] = std::clamp(4 * (sqrtf(std::min(in[i], 1e6f)) - sqrtf(std::min(out[i], 1e6f)) + (wet[i] >= .5f ? -.5f : .5f)), -200.f, 200.f);
	blur(l.shore, l.sw, l.sh, 1);
	std::vector<float> stream;
	if(rivers)
	{
		stream = measureRivers(pixels, l.sw, l.sh);
		for(size_t i = 0; i < stream.size(); i++)
			l.shore[i] = std::max(l.shore[i], stream[i]);
		RiverFlow(pixels, l).make();
	}
	auto bed = [&stream, &l](int sx, int sy) // True next to a river: the ground between the height samples would cover a narrow one
	{
		for(int k = 0; k < 25 && !stream.empty(); k++)
			if(stream[static_cast<size_t>(std::clamp(sy + k / 5 - 2, 0, l.sh - 1)) * l.sw + std::clamp(sx + k % 5 - 2, 0, l.sw - 1)] > 0)
				return true;
		return false;
	};
	blur(rock, l.sw, l.sh, 2);
	blur(rock, l.sw, l.sh, 1);
	// Hill height per terrain type, px
	static const std::array<float, 12> AMP = {9, 12, 9, 12, 4, 15, 8, 11, 0, 0, 24, 15};
	std::vector<float> amp(static_cast<size_t>(m.w) * m.h);
	for(size_t i = 0; i < amp.size(); i++)
		amp[i] = AMP[std::min<int>(m.cell[(i + static_cast<size_t>(level) * m.w * m.h) * 4 + 3], 11)];
	blur(amp, m.w, m.h, 1);
	l.w = m.w * 4 + 1;
	l.h = m.h * 4 + 1;
	l.z.resize(static_cast<size_t>(l.w) * l.h);
	for(int j = 0; j < l.h; j++)
		for(int i = 0; i < l.w; i++)
		{
			const int sx = std::min(i * 2, l.sw - 1);
			const int sy = std::min(j * 2, l.sh - 1);
			const float d = l.shore[(size_t)sy * l.sw + sx];
			const float x = i * 8.f;
			const float y = j * 8.f;
			const float a = amp[static_cast<size_t>(std::min(j / 4, m.h - 1)) * m.w + std::min(i / 4, m.w - 1)];
			const float n =
				(noise(x / 230 + 7 * level, y / 230) - .5f) * 1.5f + (noise(x / 95, y / 95 + 31) - .5f) * .7f + (noise(x / 41 + 11, y / 41) - .5f) * .3f;
			float z = d < 0 ? a * n * smooth(6, 100, -d) - 4 * smooth(-9, 0, d) : -4 - std::min(d * .6f, 24.f);
			if(bed(sx, sy))
				z = std::min(z, -4.8f);
			z += 44 * smooth(.25f, .95f, rock[static_cast<size_t>(sy) * l.sw + sx]);
			l.z[static_cast<size_t>(j) * l.w + i] = z;
		}
}

float land_height(const Land & l, float x, float y)
{
	if(l.z.empty())
		return 0;
	x = std::clamp(x / 8, 0.f, l.w - 1.001f);
	y = std::clamp(y / 8, 0.f, l.h - 1.001f);
	const int i = (int)x;
	const int j = (int)y;
	const float u = x - i;
	const float v = y - j;
	const float * p = &l.z[(size_t)j * l.w + i];
	return std::max(l.floor, (p[0] * (1 - u) + p[1] * u) * (1 - v) + (p[l.w] * (1 - u) + p[l.w + 1] * u) * v);
}
}
