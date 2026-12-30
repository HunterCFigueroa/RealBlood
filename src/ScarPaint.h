// Real Blood - healed scars, painted into a body piece's own texture space.
// Engine independent (tools/scar_offline draws it on a dumped body). Every texel near the scar is looked at as a
// point on the skin in the rest pose, so a scar runs across UV seams and follows the body's curves.
#pragma once
#include "BodyRuns.h"
#include "RealBloodAPI.h"

#include <algorithm>
#include <unordered_map>

namespace RB::Scars
{
	using Runs::V3;
	using Runs::cross;
	using Runs::dot;
	using Runs::len;
	using Runs::norm;

	struct Skin   // a body piece in its rest pose
	{
		const std::vector<V3>&                   rest;
		const std::vector<std::uint32_t>&        idx;
		const std::vector<std::array<float, 2>>& uv;
		const std::vector<V3>&                   nrm;   // smooth, outward (SmoothNormals)
	};
	struct Canvas
	{
		int           n = 1024;
		std::uint8_t* rgba = nullptr;
		std::uint8_t* nm = nullptr;          // may be null
		bool          modelSpace = true;     // the normal map holds model space normals (r = x, g = z, b = y)
		bool          flipGreen = false;
		std::uint8_t* keep = nullptr;        // may be null: set to 1 under every texel a scar covers
		int           x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;   // what was touched
	};
	struct Shape
	{
		int             kind = RealBloodAPI::kCut;
		std::uint32_t   seed = 1;
		float           width = 0.5f;
		std::vector<V3> line, lineN;         // on the skin (one point for a hole or a burn)
	};
	struct Look
	{
		V3    pale{ 205, 160, 143 }, rim{ 158, 98, 86 };   // 0-255
		float strength = 1.f;
	};

	inline float Hash3(int x, int y, int z, std::uint32_t seed)
	{
		std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u + std::uint32_t(z) * 2147483647u + seed * 974634777u;
		h = (h ^ (h >> 13)) * 1274126177u;
		h ^= h >> 16;
		return float(h & 0xFFFF) / 65535.f;
	}
	inline float Noise(const V3& p, std::uint32_t seed)
	{
		const int   xi = int(std::floor(p.x)), yi = int(std::floor(p.y)), zi = int(std::floor(p.z));
		auto        sm = [](float t) { return t * t * (3.f - 2.f * t); };
		const float fx = sm(p.x - xi), fy = sm(p.y - yi), fz = sm(p.z - zi);
		float       r = 0.f;
		for (int k = 0; k < 8; ++k)
			r += Hash3(xi + (k & 1), yi + ((k >> 1) & 1), zi + (k >> 2), seed) * ((k & 1) ? fx : 1.f - fx) * ((k & 2) ? fy : 1.f - fy) * ((k & 4) ? fz : 1.f - fz);
		return r;
	}

	// skin meshes with a model space normal map carry no usable vertex normals: taken from the triangles
	inline std::vector<V3> SmoothNormals(const std::vector<V3>& rest, const std::vector<std::uint32_t>& idx, const std::vector<std::uint32_t>& weld)
	{
		std::vector<V3> n(rest.size());
		auto id = [&](std::uint32_t v) { return v < weld.size() ? weld[v] : v; };
		for (std::size_t t = 0; t + 2 < idx.size(); t += 3) {
			const V3 f = cross(rest[idx[t + 1]] - rest[idx[t]], rest[idx[t + 2]] - rest[idx[t]]);
			for (int k = 0; k < 3; ++k) n[id(idx[t + k])] += f;
		}
		for (std::size_t v = 0; v < n.size(); ++v)
			if (id(std::uint32_t(v)) == v) n[v] = norm(n[v]);
		for (std::size_t v = 0; v < n.size(); ++v) n[v] = n[id(std::uint32_t(v))];
		return n;
	}

	// one texel of a scar: how much it covers, its colour, and how the skin leans there
	struct Texel { float a = 0.f; V3 col, lean; };
	inline Texel Shade(const Shape& sh, const Look& lk, const V3& p, const V3& n, const std::vector<float>& arc, bool& out)
	{
		Texel r;
		out = true;
		// nearest point of the line
		float d2 = 1e30f, along = 0.f;
		V3    off{}, dir{ 0, 0, 1 }, ln = sh.lineN[0];
		if (sh.line.size() == 1) {
			off = p - sh.line[0];
			d2 = dot(off, off);
		}
		for (std::size_t i = 0; i + 1 < sh.line.size(); ++i) {
			const V3    e = sh.line[i + 1] - sh.line[i];
			const float l2 = dot(e, e), t = l2 > 1e-9f ? std::clamp(dot(p - sh.line[i], e) / l2, 0.f, 1.f) : 0.f;
			const V3    o = p - (sh.line[i] + e * t);
			if (const float q = dot(o, o); q < d2) { d2 = q; off = o; dir = e; ln = sh.lineN[i]; along = arc[i] + (arc[i + 1] - arc[i]) * t; }
		}
		if (dot(n, ln) < 0.1f) return r;   // the other side of a finger, an ear, a lip
		const float d = std::sqrt(d2);
		V3          away = off - n * dot(off, n);
		away = len(away) > 1e-4f ? norm(away) : V3{};
		auto mix = [](const V3& a, const V3& b, float t) { return a + (b - a) * std::clamp(t, 0.f, 1.f); };
		const float grain = Noise(p * 3.1f, sh.seed + 5u);

		if (sh.kind == RealBloodAPI::kBurn) {
			const float R = std::max(0.5f, sh.width * 0.5f);
			if (d > R * 1.5f) return r;
			// a blotch with a torn outline, webbed inside
			const float edge = 0.62f + 0.75f * Noise(p * (2.2f / R), sh.seed) + 0.22f * (Noise(p * (6.f / R), sh.seed + 1u) - 0.5f);
			const float in = std::clamp((edge - d / R) / 0.22f, 0.f, 1.f);
			const float web = std::fabs(Noise(p * 1.5f, sh.seed + 2u) - Noise(p * 1.5f, sh.seed + 3u));   // thin where the two cross: strands
			const float strand = std::clamp(1.f - web / 0.26f, 0.f, 1.f);
			r.a = in * (0.55f + 0.2f * strand + 0.12f * grain);
			r.col = mix(lk.rim, lk.pale, 0.1f + 0.75f * strand * strand);
			const float h = 0.35f;
			auto        H = [&](const V3& q) { return Noise(q * 1.5f, sh.seed + 2u) + 0.5f * Noise(q * 3.3f, sh.seed + 4u); };
			const float h0 = H(p);
			V3          g{ H(p + V3{ h, 0, 0 }) - h0, H(p + V3{ 0, h, 0 }) - h0, H(p + V3{ 0, 0, h }) - h0 };
			g = (g - n * dot(g, n)) * (1.f / h);
			r.lean = g * (-0.38f * in);
		} else if (sh.kind == RealBloodAPI::kHole) {
			const float R = std::max(0.25f, sh.width * 0.5f);
			if (d > R * 2.4f) return r;
			// a sunken middle, a pale puckered ring, short folds running out of it
			const float fold = Noise(away * 3.2f + V3{ 7.f, 3.f, 1.f }, sh.seed);
			const float rr = d / (R * (0.8f + 0.45f * fold));
			const float ring = std::clamp(1.f - std::fabs(rr - 0.85f) / 0.55f, 0.f, 1.f);
			const float mid = std::clamp(1.f - rr / 0.6f, 0.f, 1.f);
			r.a = std::clamp((2.f - rr) / 1.f, 0.f, 1.f);
			r.a *= r.a * (0.55f + 0.3f * ring + 0.25f * mid);
			r.col = mix(mix(lk.rim, lk.pale, ring), lk.rim * 0.8f, mid);
			r.lean = away * ((rr < 0.85f ? -0.9f : 0.6f) * std::clamp(1.f - std::fabs(rr - 0.8f) / 0.8f, 0.f, 1.f));
		} else {
			const float total = std::max(0.01f, arc.back()), u = along / total;
			const bool  split = sh.kind == RealBloodAPI::kSplit;
			// pointed ends, and a width that wanders slowly
			const float prof = std::pow(std::max(0.f, std::sin(3.14159f * std::pow(std::clamp(u, 0.f, 1.f), 0.92f))), split ? 0.4f : 0.55f);
			const float hw = std::max(0.05f, sh.width * 0.5f * prof * (0.75f + 0.5f * Noise(V3{ along * 0.55f, 3.f, 9.f }, sh.seed)));
			const float ragged = (Noise(p * 2.6f, sh.seed + 7u) - 0.5f) * 0.55f * hw;
			const float x = (d + ragged) / hw;
			const V3    side = norm(cross(dir, n));
			// some slashes were sewn: small marks across the line
			float stitch = 0.f;
			if (!split && total > 7.f && (sh.seed >> 3) % 3 == 0 && u > 0.12f && u < 0.88f) {
				const float step = 1.25f, k = along / step + 0.35f * Noise(V3{ std::floor(along / step), 1.f, 1.f }, sh.seed + 9u);
				const float fr = std::fabs(k - std::floor(k) - 0.5f) * step;   // distance along the line from this mark
				stitch = std::clamp(1.f - fr / 0.13f, 0.f, 1.f) * std::clamp((0.95f - std::fabs(dot(off, side))) / 0.25f, 0.f, 1.f);
			}
			if (x > 3.f && stitch <= 0.f) return r;
			const float core = std::clamp((1.25f - x) / 0.5f, 0.f, 1.f), halo = std::clamp((3.f - x) / 2.f, 0.f, 1.f);
			const float fade = 0.78f + 0.22f * Noise(V3{ along * 0.8f, 5.f, 2.f }, sh.seed + 3u);   // fainter here and there
			r.a = std::max(core * (0.82f + 0.1f * grain) * fade, halo * halo * 0.55f);
			r.col = mix(lk.rim, lk.pale, core * 1.1f - 0.12f * grain);
			if (const float sa = stitch * 0.42f; sa > r.a) { r.a = sa; r.col = mix(lk.rim, lk.pale, 0.55f); }
			// a low ridge, with small tucks across it
			const float ridge = std::clamp(1.f - std::fabs(x - 0.9f) / 0.9f, 0.f, 1.f);
			const float tuck = (Noise(V3{ along * 2.4f, 2.f, 4.f }, sh.seed + 11u) - 0.5f) * core;
			r.lean = away * (0.5f * ridge) + norm(dir) * (0.7f * tuck);
		}
		r.a = std::clamp(r.a * lk.strength, 0.f, 0.95f);
		out = false;
		return r;
	}

	// Paints one scar. What is already on the canvas (blood) stays on top. Returns the texels painted.
	inline std::size_t Paint(const Skin& sk, const Shape& sh, const Look& lk, Canvas& cv)
	{
		if (sh.line.empty() || sh.lineN.size() != sh.line.size() || !cv.rgba) return 0;
		std::vector<float> arc(sh.line.size(), 0.f);
		for (std::size_t i = 1; i < arc.size(); ++i) arc[i] = arc[i - 1] + len(sh.line[i] - sh.line[i - 1]);
		const float reach = sh.kind == RealBloodAPI::kBurn ? sh.width * 0.75f : sh.kind == RealBloodAPI::kHole ? sh.width * 1.25f : std::max(1.f, sh.width * 2.f);
		V3 lo{ 1e30f, 1e30f, 1e30f }, hi{ -1e30f, -1e30f, -1e30f };
		for (auto& p : sh.line) {
			lo = { std::min(lo.x, p.x - reach), std::min(lo.y, p.y - reach), std::min(lo.z, p.z - reach) };
			hi = { std::max(hi.x, p.x + reach), std::max(hi.y, p.y + reach), std::max(hi.z, p.z + reach) };
		}
		// a texel belongs to the triangle it lies deepest in (the ones just outside a UV island's edge are filled too,
		// so filtering finds the scar's colour there)
		struct Hit { float in; Texel t; V3 n; V3 tu, tv; };
		std::unordered_map<int, Hit> hits;
		const float N = float(cv.n);
		for (std::size_t t = 0; t + 2 < sk.idx.size(); t += 3) {
			const auto i0 = sk.idx[t], i1 = sk.idx[t + 1], i2 = sk.idx[t + 2];
			const V3 &a = sk.rest[i0], &b = sk.rest[i1], &c = sk.rest[i2];
			if (std::max({ a.x, b.x, c.x }) < lo.x || std::min({ a.x, b.x, c.x }) > hi.x || std::max({ a.y, b.y, c.y }) < lo.y ||
				std::min({ a.y, b.y, c.y }) > hi.y || std::max({ a.z, b.z, c.z }) < lo.z || std::min({ a.z, b.z, c.z }) > hi.z)
				continue;
			const float fu = std::floor((sk.uv[i0][0] + sk.uv[i1][0] + sk.uv[i2][0]) / 3.f), fv = std::floor((sk.uv[i0][1] + sk.uv[i1][1] + sk.uv[i2][1]) / 3.f);
			const float ax = (sk.uv[i0][0] - fu) * N, ay = (sk.uv[i0][1] - fv) * N, bx = (sk.uv[i1][0] - fu) * N, by = (sk.uv[i1][1] - fv) * N,
						cx = (sk.uv[i2][0] - fu) * N, cy = (sk.uv[i2][1] - fv) * N;
			const float det = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
			if (!(std::fabs(det) > 1e-4f)) continue;
			const int x0 = std::max(0, int(std::floor(std::min({ ax, bx, cx }) - 1.f))), x1 = std::min(cv.n - 1, int(std::ceil(std::max({ ax, bx, cx }) + 1.f)));
			const int y0 = std::max(0, int(std::floor(std::min({ ay, by, cy }) - 1.f))), y1 = std::min(cv.n - 1, int(std::ceil(std::max({ ay, by, cy }) + 1.f)));
			if (x1 < x0 || y1 < y0 || (x1 - x0) * (y1 - y0) > 60000) continue;
			// a texel of slack past each edge, in barycentrics
			const float ea = std::hypot(cx - bx, cy - by) / std::fabs(det), eb = std::hypot(cx - ax, cy - ay) / std::fabs(det), ec = std::hypot(bx - ax, by - ay) / std::fabs(det);
			const V3 e1 = b - a, e2 = c - a;
			const V3 tu = norm((e1 * (cy - ay) - e2 * (by - ay)) * (1.f / det)), tv = norm((e2 * (bx - ax) - e1 * (cx - ax)) * (1.f / det));
			for (int y = y0; y <= y1; ++y)
				for (int x = x0; x <= x1; ++x) {
					const float px = x + 0.5f - ax, py = y + 0.5f - ay;
					const float wb = (px * (cy - ay) - (cx - ax) * py) / det, wc = ((bx - ax) * py - px * (by - ay)) / det, wa = 1.f - wb - wc;
					// how far inside, in texels
					const float in = std::min({ wa / ea, wb / eb, wc / ec });
					if (in < -1.2f) continue;
					const int key = y * cv.n + x;
					auto      it = hits.find(key);
					if (it != hits.end() && it->second.in >= in) continue;
					const V3 p = a * wa + b * wb + c * wc;
					const V3 n = norm(sk.nrm[i0] * wa + sk.nrm[i1] * wb + sk.nrm[i2] * wc);
					bool     none;
					const Texel tx = Shade(sh, lk, p, n, arc, none);
					if (none) { if (it != hits.end() && in >= 0.f) hits.erase(it); continue; }
					hits[key] = { in, tx, n, tu, tv };
				}
		}
		std::size_t painted = 0;
		for (auto& [key, h] : hits) {
			auto*       q = cv.rgba + std::size_t(key) * 4;
			const float top = q[3] / 255.f, a = h.t.a, oa = top + a * (1.f - top);
			const float cc[3] = { h.t.col.x, h.t.col.y, h.t.col.z };
			// (texels it doesn't cover get its colour too, still clear: filtering must not drag the blood red into its edge)
			for (int k = 0; k < 3; ++k)
				q[k] = std::uint8_t(std::clamp(oa > 1e-3f ? (q[k] * top + cc[k] * a * (1.f - top)) / oa : cc[k], 0.f, 255.f));
			q[3] = std::uint8_t(std::clamp(oa * 255.f + 0.5f, 0.f, 255.f));
			if (cv.keep && a > 0.04f) cv.keep[key] = 1;
			const int x = key % cv.n, y = key / cv.n;
			if (cv.nm && top < 0.5f) {
				auto* m = cv.nm + std::size_t(key) * 4;
				V3    v;
				if (cv.modelSpace) {
					const V3 w = norm(h.n + h.t.lean);
					v = { w.x, w.z, w.y };
				} else {
					const float g = cv.flipGreen ? 1.f : -1.f;
					v = norm(V3{ dot(h.t.lean, h.tu), -g * dot(h.t.lean, h.tv), 1.f });
				}
				m[0] = std::uint8_t(std::clamp(v.x * 127.5f + 127.5f, 0.f, 255.f));
				m[1] = std::uint8_t(std::clamp(v.y * 127.5f + 127.5f, 0.f, 255.f));
				m[2] = std::uint8_t(std::clamp(v.z * 127.5f + 127.5f, 0.f, 255.f));
				m[3] = 34;   // a dull skin shine, not wet
			}
			cv.x0 = std::min(cv.x0, x); cv.y0 = std::min(cv.y0, y);
			cv.x1 = std::max(cv.x1, x); cv.y1 = std::max(cv.y1, y);
			painted += a > 0.03f;
		}
		return painted;
	}

	// The skin at (x, z) seen from the front (+y, the way every head faces in its rest pose).
	inline bool FrontPoint(const Skin& sk, float x, float z, V3& p, V3& n)
	{
		float best = -1e30f;
		for (std::size_t t = 0; t + 2 < sk.idx.size(); t += 3) {
			const auto i0 = sk.idx[t], i1 = sk.idx[t + 1], i2 = sk.idx[t + 2];
			const V3 & a = sk.rest[i0], &b = sk.rest[i1], &c = sk.rest[i2];
			const float det = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
			if (std::fabs(det) < 1e-9f) continue;
			const float wb = ((x - a.x) * (c.z - a.z) - (c.x - a.x) * (z - a.z)) / det, wc = ((b.x - a.x) * (z - a.z) - (x - a.x) * (b.z - a.z)) / det;
			if (wb < 0.f || wc < 0.f || wb + wc > 1.f) continue;
			const float y = a.y + (b.y - a.y) * wb + (c.y - a.y) * wc;
			if (y > best) { best = y; p = { x, y, z }; n = norm(sk.nrm[i0] * (1.f - wb - wc) + sk.nrm[i1] * wb + sk.nrm[i2] * wc); }
		}
		return best > -1e29f && n.y > 0.f;
	}

	// The colours for a person's skin. a_tint: the game's skin tone for them, 0-1 (it is laid over the skin texture
	// with a soft light blend).
	inline Look LookFor(const V3& a_tint, float a_strength)
	{
		auto soft = [](float raw, float t) { return std::clamp(raw * raw + 2.f * t * raw - 2.f * t * raw * raw, 0.f, 1.f); };
		const V3 skin{ soft(0.80f, a_tint.x), soft(0.62f, a_tint.y), soft(0.53f, a_tint.z) };
		const V3 light{ 0.97f, 0.84f, 0.80f };
		Look     l;
		l.pale = (skin * 0.5f + light * 0.5f) * 255.f;
		l.rim = V3{ skin.x * 0.78f, skin.y * 0.52f, skin.z * 0.52f } * 255.f;
		l.strength = a_strength;
		return l;
	}
}
