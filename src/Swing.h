#pragma once
// Where a swing cut someone: the path of the blade (its samples, frame by frame) against the posed skin.
// Engine independent, so it is tested without the game (tests/swing.cpp).
//
// A blade sweeps a surface through space; the cut is the line where that surface crosses the skin. At the first contact
// its direction is cross(n, cross(blade, motion)): along the blade for a chop, along the motion for a drawn slash.

#include "BodyRuns.h"

#include <algorithm>
#include <vector>
#include <span>

namespace RB::Swing
{
	using Runs::V3;
	using Runs::cross;
	using Runs::dot;
	using Runs::len;
	using Runs::norm;

	struct Sample { float t; V3 grip, tip, edge{}; };   // edge: the way the blade is wide (unit; zero if not known)
	struct Tri { V3 a, b, c, n; };   // world space, n points out of the body

	enum class Kind { kNone, kChop, kSlash, kStab };

	struct Cut
	{
		Kind  kind = Kind::kNone;
		V3    first;                // the first contact, on the skin
		V3    centre;               // the middle of the cut, on the skin
		V3    axis;                 // the way it runs (unit, along the skin)
		V3    vel;                  // the blade's motion at the first contact, units/s
		V3    blade;                // grip to tip at the first contact, unit
		V3    normal;               // the skin there
		float length = 0.f;         // units
		float measured = 0.f;       // before the limits
		float t = 0.f;              // when the blade first touched
		std::vector<V3> line;       // slashes: the way the blade went over the skin, start to end
		float ended = 0.f;          // when it left the body, or the path's end
		float depth = 0.f;          // how far under the skin the blade got, units
		V3    edge;                 // the way the blade is wide
		int   steps = 0;            // how many steps of the path crossed the skin
	};

	constexpr float kEdge = 2.f;        // the cutting edge, ahead of the blade's middle line
	constexpr float kHilt = 0.15f;      // this much of the blade, from the grip, does not cut
	constexpr int   kSub = 8;           // steps between two samples
	constexpr float kStabLength = 5.f;

	inline bool Cross(const Tri& tr, const V3& p, const V3& q, V3& at)
	{
		const V3    d = q - p, e1 = tr.b - tr.a, e2 = tr.c - tr.a, h = cross(d, e2);
		const float det = dot(e1, h);
		if (std::fabs(det) < 1e-9f) return false;
		const float f = 1.f / det;
		const V3    s = p - tr.a;
		const float u = f * dot(s, h);
		if (u < 0.f || u > 1.f) return false;
		const V3    k = cross(s, e1);
		const float v = f * dot(d, k);
		if (v < 0.f || u + v > 1.f) return false;
		const float w = f * dot(e2, k);
		if (w < 0.f || w > 1.f) return false;
		at = p + d * w;
		return true;
	}

	// The line a blade leaves on skin facing n
	inline V3 CutAxis(const V3& n, const V3& blade, const V3& vel)
	{
		const V3 go = norm(vel), m = cross(norm(blade), go);
		V3       ax = cross(n, norm(m));
		if (len(m) < 0.2f || len(ax) < 0.2f) ax = go - n * dot(go, n);          // a stab, or the flat of the blade along the skin
		if (len(ax) < 0.05f) ax = blade - n * dot(blade, n);
		if (len(ax) < 1e-3f) ax = cross(n, std::fabs(n.z) < 0.9f ? V3{ 0, 0, 1 } : V3{ 1, 0, 0 });
		return norm(ax);
	}

	constexpr float kStabDrag = 14.f;   // a stab moves about in its wound by less than this
	constexpr float kHeldDrag = 20.f;   // ... and one that is held there: the body springs back round the blade

	// Did a thrust lead to this contact? By the way the point went over the tenth of a second before it: a hand never
	// stabs quite straight, and turns the blade once it is in.
	inline bool Thrust(std::span<const Sample> a_path, float a_t, float a_along)
	{
		const Sample *at = nullptr, *from = nullptr;
		for (auto& x : a_path) {
			if (x.t <= a_t + 0.012f) at = &x;
			if (x.t <= a_t - 0.09f || !from) from = &x;
		}
		if (!at || !from || at == from || at->t - from->t > 0.2f) return false;
		const V3    blade = at->tip - at->grip, d = at->tip - from->tip;
		const float on = dot(d, norm(norm(blade) + norm(from->tip - from->grip)));   // (the blade on the way: a fast swing turns a lot meanwhile)
		return on > 6.f && on > 0.64f * len(d) && a_along > 0.55f * len(blade);
	}

	// Went in point first and is not being drawn along: nothing to wait for. a_t0: when the hit was reported
	inline bool Stuck(std::span<const Sample> a_path, float a_t0)
	{
		if (a_path.size() < 2 || !Thrust(a_path, a_t0, 1e9f)) return false;
		const auto &A = a_path[a_path.size() - 2], &B = a_path.back();
		const V3    bl = norm(B.tip - B.grip), v = (B.tip - A.tip) * (1.f / std::max(1e-3f, B.t - A.t));
		return len(v - bl * dot(v, bl)) < 100.f;
	}

	struct Touch { int step; float t; V3 at, n, vel, blade, edge, tip, deep; float along; };

	// Skin the blade cuts here: it faces the blow, or the blade goes in through it (sliding down a back, much of the skin
	// slopes away from the motion and is cut all the same). Where it comes out behind is neither.
	inline bool CutsHere(const Touch& q)
	{
		const float f = dot(q.n, norm(q.vel));
		return f <= 0.25f || (f < 0.9f && dot(q.n, q.blade) < -0.25f);
	}

	// The line a slash leaves: where the blade went in, step by step. Kept to a_max round the first contact at a_first.
	inline std::vector<V3> SlashLine(const std::vector<Touch>& part, const V3& a_axis, float a_max)
	{
		std::vector<V3> raw;
		for (std::size_t i = 0; i < part.size();) {
			std::size_t   e = i;
			const Touch*  in = nullptr;
			for (; e < part.size() && part[e].step == part[i].step; ++e)
				if (CutsHere(part[e]) && (!in || part[e].along < in->along)) in = &part[e];
			i = e;
			if (!in) continue;
			if (!raw.empty()) {
				const V3 d = in->at - raw.back();
				if (len(d) > 12.f || dot(d, a_axis) < -3.f) break;   // another surface, or the swing turned back
				if (len(d) < 0.4f) continue;
			}
			raw.push_back(in->at);
		}
		if (raw.size() < 3) return {};
		std::vector<V3> soft = raw;
		for (std::size_t i = 1; i + 1 < raw.size(); ++i) soft[i] = raw[i - 1] * 0.25f + raw[i] * 0.5f + raw[i + 1] * 0.25f;
		std::vector<V3> out{ soft[0] };
		float got = 0.f, left = 1.5f;
		for (std::size_t i = 1; i < soft.size() && got < a_max; ++i) {
			V3    from = soft[i - 1];
			float d = len(soft[i] - from);
			while (d >= left && got < a_max) {
				from = from + (soft[i] - from) * (left / d);
				d = len(soft[i] - from);
				out.push_back(from);
				got += 1.5f;
				left = 1.5f;
			}
			left -= d;
		}
		if (got < a_max && len(soft.back() - out.back()) > 0.3f) out.push_back(soft.back());
		return out.size() >= 3 ? out : std::vector<V3>{};
	}

	// One part's crossings (in order of time) to its cut
	inline Cut Build(const std::vector<Touch>& part, std::span<const Tri> a_skin, float a_maxLength, bool a_thrust)
	{
		Cut out;
		if (part.empty()) return out;
		const std::size_t last_ = part.size() - 1;
		bool any = false;
		for (auto& q : part) any = any || dot(q.n, norm(q.vel)) <= 0.25f;
		if (!any) return out;       // only where the blade came out
		// the first contact: the middle of what the first step crossed on the side facing the blow, brought back out to the skin
		const auto faces = [](const Touch& q) { return CutsHere(q); };
		const auto toSkin = [&](const V3& p, const V3& vel, V3& at, V3& nrm) {
			const V3 go = norm(vel);
			std::vector<std::pair<float, const Tri*>> on;
			for (auto& tr : a_skin) {
				V3 x;
				if (dot(tr.n, go) > -0.1f || !Cross(tr, p + go * 1.f, p - go * 30.f, x)) continue;
				on.push_back({ dot(p - x, go), &tr });
			}
			if (on.empty()) return false;
			std::sort(on.begin(), on.end(), [](auto& x, auto& y) { return x.first < y.first; });
			// the nearest, or what is worn close over it
			std::size_t k = 0;
			while (k + 1 < on.size() && on[k + 1].first - on[k].first < 2.5f) ++k;
			at = p - go * on[k].first;
			nrm = on[k].second->n;
			return true;
		};
		std::size_t s0 = 0;
		while (s0 < last_ && !faces(part[s0])) ++s0;
		if (!faces(part[s0])) s0 = 0;
		const Touch* f0 = &part[s0];
		V3           sum{};
		int          n = 0;
		for (std::size_t i = s0; i <= last_ && part[i].step == f0->step; ++i)
			if (faces(part[i])) { sum += part[i].at; ++n; }
		out.first = f0->at;
		out.normal = f0->n;
		if (n > 1) toSkin(sum * (1.f / float(n)), f0->vel, out.first, out.normal);
		out.vel = f0->vel;
		out.blade = f0->blade;
		out.t = f0->t;
		const float speed = len(f0->vel);
		const V3    across = f0->vel - f0->blade * dot(f0->vel, f0->blade);
		out.axis = CutAxis(out.normal, f0->blade, f0->vel);
		bool stab = a_thrust || (speed > 1.f && len(across) < 0.35f * speed);
		// the cut's ends: how far the blade's crossings reached along that line, on the side facing the blow
		float lo = 0.f, hi = 0.f;
		int   last = -1;
		float depth = 0.f;
		for (std::size_t i = 0; i <= last_; ++i) {
			const auto& q = part[i];
			if (q.step != last) { ++out.steps; last = q.step; }
			depth = std::max(depth, dot(out.first - q.deep, out.normal));
			if (!faces(q)) continue;
			const float s = dot(q.at - out.first, out.axis);
			lo = std::min(lo, s);
			hi = std::max(hi, s);
		}
		out.measured = hi - lo;
		if (out.measured > (a_thrust && part.back().t - part.front().t > 0.1f ? kHeldDrag : kStabDrag)) stab = false;   // went in, and was then drawn along
		out.depth = depth;
		out.edge = f0->edge;
		out.length = stab ? kStabLength : std::clamp(out.measured, kStabLength, a_maxLength);
		if (stab) {
			out.kind = Kind::kStab;
			// a stab opens the skin the way the blade is wide
			if (const V3 e = f0->edge - out.normal * dot(f0->edge, out.normal); len(e) > 0.3f) out.axis = norm(e);
		}
		else out.kind = std::fabs(dot(out.axis, f0->blade)) > 0.7f ? Kind::kChop : Kind::kSlash;
		// too long: keep the part round the first contact
		float mid = (lo + hi) * 0.5f;
		if (out.measured > a_maxLength) mid = std::clamp(0.f, lo + a_maxLength * 0.5f, hi - a_maxLength * 0.5f);
		// the middle of the cut: between its ends, out on the skin
		out.centre = out.first;
		if (!stab) {
			float     bd = 1e30f;
			const V3  want = out.first + out.axis * mid;
			V3        lowEnd = out.first, highEnd = out.first;
			float     dl = 1e30f, dh = 1e30f;
			for (std::size_t i = 0; i <= last_; ++i) {
				const auto& q = part[i];
				if (!faces(q)) continue;
				const float s = dot(q.at - out.first, out.axis);
				if (const float d = std::fabs(s - (mid - out.length * 0.5f)); d < dl) { dl = d; lowEnd = q.at; }
				if (const float d = std::fabs(s - (mid + out.length * 0.5f)); d < dh) { dh = d; highEnd = q.at; }
				if (const float d = std::fabs(s - mid); d < bd) { bd = d; out.centre = q.at; }
			}
			// a chop crosses the skin at the cut's ends only: its middle is found from between them
			V3 nn;
			if (out.kind == Kind::kChop && !toSkin((lowEnd + highEnd) * 0.5f, f0->vel, out.centre, nn)) out.centre = want;
		}
		if (out.kind == Kind::kSlash)
			if (auto l = SlashLine(part, out.axis, a_maxLength); !l.empty()) {
				float sum = 0.f;
				for (std::size_t i = 1; i < l.size(); ++i) sum += len(l[i] - l[i - 1]);
				if (sum >= kStabLength) {
					out.centre = l[l.size() / 2];
					out.length = std::min(sum, a_maxLength);
					if (const V3 a = l.back() - l.front(); len(a) > 0.5f * sum) out.axis = norm(a);
					out.line = std::move(l);
				}
			}
		return out;
	}

	// A stab's hole goes where the middle of the blade went through the skin. (A cut is found with the edge, ahead of that
	// line on the side the blade moves to; for a point going in, that is only the hand's drift.) The blade wanders while it
	// is in there. Pulled out again: of the places it went through, the one nearest their middle. Still in: where it is now,
	// for that is what will be looked at, and the slit lies as the blade is turned now.
	inline void Hole(Cut& c, std::span<const Sample> a_path, std::span<const Tri> a_skin)
	{
		constexpr float reach = 12.f, area = 24.f;
		std::vector<const Tri*> near_;
		for (auto& tr : a_skin) {
			const V3 m = (tr.a + tr.b + tr.c) * (1.f / 3.f);
			const float size = std::max({ len(tr.a - m), len(tr.b - m), len(tr.c - m) });
			if (len(m - c.centre) < area + size) near_.push_back(&tr);
		}
		struct In { V3 at, n; float t; };
		std::vector<In> in;
		V3 sum{}, last = c.centre;
		for (std::size_t i = 1; i < a_path.size(); ++i) {
			const auto &A = a_path[i - 1], &B = a_path[i];
			const float dt = B.t - A.t;
			if (B.t < c.t || A.t > c.ended || dt <= 1e-4f || dt > 0.2f) continue;
			for (int j = 0; j < kSub; ++j) {
				const float u = (float(j) + 1.f) / float(kSub), t = A.t + dt * u;
				if (t < c.t - 1e-3f || t > c.ended + 1e-3f) continue;
				const V3   g = A.grip + (B.grip - A.grip) * u, p = A.tip + (B.tip - A.tip) * u;
				const Tri* on = nullptr;
				V3         at;
				float      best = reach;
				for (auto* tr : near_) {
					V3 x;
					if (dot(tr->n, p - g) >= 0.f || !Cross(*tr, g, p, x)) continue;
					if (const float d = len(x - last); d < best) { best = d; at = x; on = tr; }
				}
				if (on) { in.push_back({ at, on->n, t }); sum += at; last = at; }
			}
		}
		if (in.empty()) return;   // (only the edge touched)
		if (const auto& end = a_path.back(); end.t - in.back().t < 0.005f) {
			c.centre = in.back().at;
			c.normal = in.back().n;
			if (const V3 a = end.edge - c.normal * dot(end.edge, c.normal); len(a) > 0.3f) c.axis = norm(a);
			return;
		}
		const V3 mid = sum * (1.f / float(in.size()));
		const auto it = std::min_element(in.begin(), in.end(), [&](auto& x, auto& y) { return len(x.at - mid) < len(y.at - mid); });
		c.centre = it->at;
		c.normal = it->n;
	}

	// a_t0: when the hit was reported. Looks for the blade's stay in the body nearest that moment, between a_from and a_to.
	// One cut for each part of the body it went through, first touched first.
	inline std::vector<Cut> FindAll(std::span<const Sample> a_path, std::span<const Tri> a_skin, float a_t0, float a_from, float a_to, float a_maxLength)
	{
		std::vector<Touch> touches;
		std::vector<std::uint32_t> near_;
		int step = 0;
		// each triangle's bounds, once, and only those anywhere near the whole swing
		struct Box { float x0, y0, z0, x1, y1, z1; std::uint32_t k; };
		std::vector<Box> boxes;
		{
			V3 lo{ 1e30f, 1e30f, 1e30f }, hi{ -1e30f, -1e30f, -1e30f };
			for (auto& x : a_path)
				for (const V3& p : { x.grip, x.tip }) {
					lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) };
					hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
				}
			constexpr float m = kEdge + 0.5f;
			boxes.reserve(a_skin.size());
			for (std::uint32_t k = 0; k < a_skin.size(); ++k) {
				const auto& s = a_skin[k];
				const Box   b{ std::min({ s.a.x, s.b.x, s.c.x }) - m, std::min({ s.a.y, s.b.y, s.c.y }) - m, std::min({ s.a.z, s.b.z, s.c.z }) - m,
					  std::max({ s.a.x, s.b.x, s.c.x }) + m, std::max({ s.a.y, s.b.y, s.c.y }) + m, std::max({ s.a.z, s.b.z, s.c.z }) + m, k };
				if (b.x1 < lo.x || b.x0 > hi.x || b.y1 < lo.y || b.y0 > hi.y || b.z1 < lo.z || b.z0 > hi.z) continue;
				boxes.push_back(b);
			}
		}
		for (std::size_t i = 1; i < a_path.size(); ++i) {
			const auto &A = a_path[i - 1], &B = a_path[i];
			const float dt = B.t - A.t;
			if (B.t < a_from || A.t > a_to || dt <= 1e-4f || dt > 0.2f) { step += kSub + 2; continue; }
			// only triangles near this stretch
			V3 lo{ 1e30f, 1e30f, 1e30f }, hi{ -1e30f, -1e30f, -1e30f };
			for (const V3& p : { A.grip, A.tip, B.grip, B.tip }) {
				lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) };
				hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
			}
			near_.clear();
			for (auto& b : boxes)
				if (!(b.x1 < lo.x || b.x0 > hi.x || b.y1 < lo.y || b.y0 > hi.y || b.z1 < lo.z || b.z0 > hi.z)) near_.push_back(std::uint32_t(&b - boxes.data()));
			for (int j = 0; j < kSub; ++j, ++step) {
				const float u = (float(j) + 1.f) / float(kSub);
				const V3    g = A.grip + (B.grip - A.grip) * u, t = A.tip + (B.tip - A.tip) * u, bl = norm(t - g);
				// (a long blade sweeps past most of a body in one stretch: only what this step reaches is worked out. The bounds
				// have the edge's reach in them)
				const V3 l{ std::min(g.x, t.x), std::min(g.y, t.y), std::min(g.z, t.z) }, h{ std::max(g.x, t.x), std::max(g.y, t.y), std::max(g.z, t.z) };
				const V3 half = (t - g) * 0.5f, centre = (t + g) * 0.5f;
				for (auto bi : near_) {
					const auto& b = boxes[bi];
					if (b.x1 < l.x || b.x0 > h.x || b.y1 < l.y || b.y0 > h.y || b.z1 < l.z || b.z0 > h.z) continue;
					// the blade's line passes the box by: the three axes across both
					const V3 c = V3{ (b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f, (b.z0 + b.z1) * 0.5f } - centre;
					const V3 w{ (b.x1 - b.x0) * 0.5f, (b.y1 - b.y0) * 0.5f, (b.z1 - b.z0) * 0.5f }, a{ std::fabs(half.x), std::fabs(half.y), std::fabs(half.z) };
					if (std::fabs(c.y * half.z - c.z * half.y) > w.y * a.z + w.z * a.y + 1e-2f ||
						std::fabs(c.z * half.x - c.x * half.z) > w.z * a.x + w.x * a.z + 1e-2f ||
						std::fabs(c.x * half.y - c.y * half.x) > w.x * a.y + w.y * a.x + 1e-2f) continue;
					const auto k = b.k;
					V3 at;
					// the motion where this triangle is, to put the edge ahead of the middle line
					const V3    mid = (a_skin[k].a + a_skin[k].b + a_skin[k].c) * (1.f / 3.f);
					const float f = std::clamp(dot(mid - g, bl) / std::max(1e-3f, len(t - g)), 0.f, 1.f);
					const V3    va = A.grip + (A.tip - A.grip) * f, vb = B.grip + (B.tip - B.grip) * f, vel = (vb - va) * (1.f / dt);
					const V3    side = vel - bl * dot(vel, bl);
					const V3    e = len(side) > 5.f ? norm(side) * kEdge : V3{};
					if (Cross(a_skin[k], g + (t - g) * kHilt + e, t + e, at)) touches.push_back({ step, A.t + dt * u, at, a_skin[k].n, vel, bl, B.edge, t + e, at, dot(at - g, bl) });
				}
			}
		}
		if (touches.empty()) return {};
		// stays in the body: breaks of a moment (between an arm and the chest behind it) are the same swing
		std::size_t bestA = 0, bestB = 0;
		float       bestGap = 1e30f;
		for (std::size_t a = 0; a < touches.size();) {
			std::size_t b = a;
			while (b + 1 < touches.size() && touches[b + 1].t - touches[b].t < 0.07f) ++b;
			const float gap = a_t0 < touches[a].t ? touches[a].t - a_t0 : a_t0 > touches[b].t ? a_t0 - touches[b].t : 0.f;
			if (gap <= bestGap) { bestGap = gap; bestA = a; bestB = b; }
			a = b + 1;
		}
		std::vector<Touch> stay(touches.begin() + std::ptrdiff_t(bestA), touches.begin() + std::ptrdiff_t(bestB) + 1);
		const float ended = stay.back().t;

		// one swing can cut an arm and the chest behind it: crossings that belong to the same part are put together.
		// Two of one step do when the blade is inside something from one to the other; two of neighbouring steps when they
		// are close and the skin faces the same way
		std::vector<int> up(stay.size());
		for (std::size_t i = 0; i < up.size(); ++i) up[i] = int(i);
		const auto root = [&](int i) { while (up[i] != i) i = up[i] = up[up[i]]; return i; };
		const auto join = [&](std::size_t i, std::size_t j) { up[root(int(j))] = root(int(i)); };
		for (std::size_t i = 0; i < stay.size();) {
			std::size_t e = i;
			while (e < stay.size() && stay[e].step == stay[i].step) ++e;
			std::sort(stay.begin() + std::ptrdiff_t(i), stay.begin() + std::ptrdiff_t(e), [](const Touch& x, const Touch& y) { return x.along < y.along; });
			i = e;
		}
		for (std::size_t i = 0; i < stay.size();) {
			std::size_t e = i;
			int         inside = 0;
			while (e < stay.size() && stay[e].step == stay[i].step) {
				if (e > i && inside > 0 && len(stay[e].at - stay[e - 1].at) < 40.f) {
					join(e - 1, e);
					stay[e - 1].deep = (stay[e - 1].at + stay[e].at) * 0.5f;
				}
				inside = std::max(0, inside + (dot(stay[e].n, stay[e].blade) < 0.f ? 1 : -1));
				if (e + 1 == stay.size() || stay[e + 1].step != stay[i].step) stay[e].deep = inside > 0 ? stay[e].tip : stay[e].at;
				++e;
			}
			for (std::size_t k = i; k < e; ++k)
				for (std::size_t j = i; j-- > 0 && stay[k].step - stay[j].step <= 3;)
					if (len(stay[k].at - stay[j].at) < std::max(5.f, 3.f + 1.5f * len(stay[k].vel) * (stay[k].t - stay[j].t)) && dot(stay[k].n, stay[j].n) > 0.f) join(j, k);
			i = e;
		}
		// (the point goes in first: the crossing farthest along the blade in the first step)
		float along = 0.f;
		for (auto& q : stay) if (q.step == stay.front().step) along = std::max(along, q.along);
		const bool thrust = Thrust(a_path, stay.front().t, along);
		std::vector<Cut> cuts;
		for (std::size_t r = 0; r < stay.size(); ++r) {
			if (root(int(r)) != int(r)) continue;
			std::vector<Touch> part;
			for (std::size_t i = 0; i < stay.size(); ++i) if (root(int(i)) == int(r)) part.push_back(stay[i]);
			if (Cut c = Build(part, a_skin, a_maxLength, thrust); c.kind != Kind::kNone) { c.ended = ended; cuts.push_back(c); }
		}
		std::sort(cuts.begin(), cuts.end(), [](const Cut& x, const Cut& y) { return x.t < y.t; });
		// slivers, and a second layer of cloth over the same spot, are not cuts of their own
		std::vector<Cut> out;
		for (auto& c : cuts) {
			if (cuts.size() > 1 && c.kind != Kind::kStab && c.measured < 3.f) continue;
			bool same = false;
			for (auto& o : out) same = same || (len(o.centre - c.centre) < 6.f && dot(o.normal, c.normal) > 0.2f) ||
				(o.kind == Kind::kStab && c.kind == Kind::kStab && len(o.centre - c.centre) < 14.f);
			if (!same && out.size() < 4) out.push_back(c);
		}
		if (out.empty() && !cuts.empty()) out.push_back(cuts.front());
		for (auto& c : out) if (c.kind == Kind::kStab) Hole(c, a_path, a_skin);
		return out;
	}

	// ---- the victim moves while they are cut, and bends: their skin is known only as it ends up. Each bone's place is
	// kept, and the blade is carried along with the bones it is near.
	struct Place
	{
		V3   x, y, z, p;       // axes and origin in the world
		bool ok = false;
		V3   To(const Place& o, const V3& a) const   // a point that goes with this bone, when the bone is at o
		{
			const V3 d = a - p, l{ dot(d, x), dot(d, y), dot(d, z) };
			return o.p + o.x * l.x + o.y * l.y + o.z * l.z;
		}
	};
	inline V3 OnBlade(const V3& grip, const V3& tip, const V3& p)
	{
		const V3    d = tip - grip;
		const float l2 = dot(d, d);
		return grip + d * (l2 > 1e-6f ? std::clamp(dot(p - grip, d) / l2, kHilt, 1.f) : 0.f);
	}
	inline Sample Follow(const Sample& a, std::span<const Place> a_then, std::span<const Place> a_now)
	{
		V3    g{}, t{};
		float sum = 0.f;
		for (std::size_t i = 0; i < a_then.size() && i < a_now.size(); ++i) {
			if (!a_then[i].ok || !a_now[i].ok) continue;
			const V3    q = OnBlade(a.grip, a.tip, a_then[i].p) - a_then[i].p;
			const float w = 1.f / ((dot(q, q) + 16.f) * (dot(q, q) + 16.f));
			g += a_then[i].To(a_now[i], a.grip) * w;
			t += a_then[i].To(a_now[i], a.tip) * w;
			sum += w;
		}
		if (sum <= 0.f) return a;
		return { a.t, g * (1.f / sum), t * (1.f / sum), a.edge };
	}
	// A blow the game counted though the blade stayed just off the skin (its hit shapes are a little bigger than what is
	// drawn): the way to move the blade so it goes a little under. False when it was farther than a_most, or did touch.
	inline bool Graze(std::span<const Sample> a_path, std::span<const Tri> a_skin, float a_from, float a_to, float a_most, V3& a_move)
	{
		float best = a_most * a_most;
		bool  found = false;
		for (auto& x : a_path) {
			if (x.t < a_from || x.t > a_to) continue;
			for (auto& tr : a_skin) {
				const V3 d = tr.a - OnBlade(x.grip, x.tip, tr.a);
				if (const float d2 = dot(d, d); d2 < best) { best = d2; found = true; a_move = d - tr.n * 1.5f; }
			}
		}
		return found;
	}

	inline Cut Find(std::span<const Sample> a_path, std::span<const Tri> a_skin, float a_t0, float a_from, float a_to, float a_maxLength)
	{
		const auto v = FindAll(a_path, a_skin, a_t0, a_from, a_to, a_maxLength);
		return v.empty() ? Cut{} : v.front();
	}
}
