// Real Blood - permanent scars: included once by Bodies.cpp, inside its anonymous namespace.
// A wound on the player or a companion is noted on the bone it follows. Once it has healed (fScarHealHours of game
// time) it becomes a scar, or not (a roll by kind of wound), and the scar is painted into the blood layer of the skin
// piece under it every time that piece is drawn again (a new game session, armour off, another cell). Scars are kept
// in the SKSE co-save. No two scars overlap: a wound that lands on a fresh wound joins it (the bigger one is kept), and
// one that lands on a scar is moved aside a little, or leaves no scar when there is no room.
// Copyright (C) 2026 Real Blood contributors. GPL v3.

		std::string BoneAt(Body& b, std::int32_t tri);   // (defined further down)
		bool        IsSkinPiece(RE::BSGeometry* g);
		bool        OwnLayerName(std::string_view nm);
		RE::NiAVObject* Root(RE::NiAVObject* a);
		double      FrameLeft();

		enum ScarType : std::uint8_t { kScarCut = 0, kScarHole = 1, kScarSplit = 2 };
		struct ScarMark
		{
			std::uint32_t id = 0;
			std::string   bone;            // the skeleton node it follows
			V3            p[3]{};          // in that bone's space: start, the hit, end (all three the same for a hole or a split)
			float         w = 0.3f;        // half width, game units
			std::uint8_t  type = kScarCut;
			bool          healed = false;  // false: still a fresh wound (not drawn as a scar yet)
			bool          heavy = false;
			float         born = 0.f;      // game days passed when the wound was made
			std::uint32_t seed = 1;
			std::uint64_t serial = 0;      // (this session only) the wound it came from
		};
		struct ActorScars { std::vector<ScarMark> marks; std::uint32_t nextId = 1, gen = 1; };
		std::unordered_map<RE::FormID, ActorScars> g_scars;   // by actor FormID
		std::uint32_t                              g_scarLog = 300;
		float                                      g_scarNext = 0.f;
		bool                                       g_scarReset = false;
		// pieces looked at for scars: done while the actor's scars and the piece's layer are the same
		struct ScarCheck { std::uint32_t gen = 0; const Sheet* sheet = nullptr; std::uint32_t verts = 0; };
		std::unordered_map<const RE::BSTriShape*, ScarCheck> g_scarChecked;

		template <class... A>
		void ScarLog(spdlog::format_string_t<A...> f, A&&... a)
		{
			if (!s.debug || g_scarLog == 0) return;
			--g_scarLog;
			spdlog::info(f, std::forward<A>(a)...);
		}

		// who keeps scars (Skyrim Never Forgets' rivals: 0.9.38 keeps its own rival scars; join them here)
		bool ScarredActor(RE::Actor* a)
		{
			if (!s.scars || !a) return false;
			if (a->IsPlayerRef()) return s.scarsPlayer;
			return s.scarsCompanions && a->IsPlayerTeammate() && !a->IsDead();
		}

		float GameDays()
		{
			auto* cal = RE::Calendar::GetSingleton();
			return cal ? cal->GetDaysPassed() : 0.f;
		}

		bool ScarWorld(RE::NiAVObject* root, const ScarMark& m, V3 (&out)[3])
		{
			auto* n = root ? root->GetObjectByName(RE::BSFixedString(m.bone.c_str())) : nullptr;
			if (!n) return false;
			for (int i = 0; i < 3; ++i) out[i] = P3(n->world * N3(m.p[i]));
			return true;
		}

		// closest points of two segments (Ericson, Real-Time Collision Detection 5.1.9)
		float SegSeg(const V3& p1, const V3& q1, const V3& p2, const V3& q2, V3& c1, V3& c2)
		{
			const V3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
			const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
			float sp = 0.f, tp = 0.f;
			if (a <= 1e-8f && e <= 1e-8f) { c1 = p1; c2 = p2; return len(c1 - c2); }
			if (a <= 1e-8f) tp = std::clamp(f / e, 0.f, 1.f);
			else {
				const float c = dot(d1, r);
				if (e <= 1e-8f) sp = std::clamp(-c / a, 0.f, 1.f);
				else {
					const float b = dot(d1, d2), den = a * e - b * b;
					sp = den > 1e-8f ? std::clamp((b * f - c * e) / den, 0.f, 1.f) : 0.f;
					tp = (b * sp + f) / e;
					if (tp < 0.f) { tp = 0.f; sp = std::clamp(-c / a, 0.f, 1.f); }
					else if (tp > 1.f) { tp = 1.f; sp = std::clamp((b - c) / a, 0.f, 1.f); }
				}
			}
			c1 = p1 + d1 * sp;
			c2 = p2 + d2 * tp;
			return len(c1 - c2);
		}
		// the gap between two scars' centre lines (each two segments: start-hit, hit-end)
		float ScarGap(const V3 (&a)[3], const V3 (&b)[3], V3& ca, V3& cb)
		{
			float best = 1e30f;
			for (int i = 0; i < 2; ++i)
				for (int j = 0; j < 2; ++j) {
					V3 x, y;
					const float d = SegSeg(a[i], a[i + 1], b[j], b[j + 1], x, y);
					if (d < best) { best = d; ca = x; cb = y; }
				}
			return best;
		}
		float ScarLen(const V3 (&q)[3]) { return len(q[1] - q[0]) + len(q[2] - q[1]); }
		// how much skin it covers (to tell which of two wounds is the bigger)
		float ScarSize(const V3 (&q)[3], float w) { return (ScarLen(q) + 2.f * w) * w; }

		RE::NiAVObject* BoneNodeAt(Body& b, std::int32_t tri)
		{
			auto* si = b.geom ? b.geom->GetGeometryRuntimeData().skinInstance.get() : nullptr;
			if (!si || !si->bones || tri < 0 || std::size_t(tri) * 3 >= b.mesh.idx.size()) return nullptr;
			const auto v = b.mesh.idx[tri * 3];
			if (v >= b.bone.size()) return nullptr;
			int k = 0;
			for (int j = 1; j < 4; ++j) if (b.w[v][j] > b.w[v][k]) k = j;
			const auto gi = b.bone[v][k];
			return gi < b.nBones ? si->bones[gi] : nullptr;
		}

		// A wound was made on a piece (posed this frame): note it as a wound that may become a scar.
		// line: its centre line on the mesh (one point for a hole or a split), hit: the point that was struck.
		void NoteScar(Body& b, RE::BSTriShape* piece, const std::vector<RunPoint>& line, std::size_t hit, float halfW, std::uint8_t type, bool heavy,
			std::uint64_t serial)
		{
			if (!s.scars || line.empty() || !piece) return;
			auto* root = Root(piece);
			auto* ref = root ? root->GetUserData() : nullptr;
			auto* a = ref ? ref->As<RE::Actor>() : nullptr;
			if (!ScarredActor(a)) return;
			hit = std::min(hit, line.size() - 1);
			auto* bn = BoneNodeAt(b, line[hit].tri);
			if (!bn || bn->name.empty()) return;
			V3 q[3] = { b.mesh.Point(line.front().tri, line.front().bary), b.mesh.Point(line[hit].tri, line[hit].bary),
				b.mesh.Point(line.back().tri, line.back().bary) };
			if (type != kScarCut) q[0] = q[2] = q[1];
			const float w = std::clamp(halfW * s.scarWidth, 0.12f, 2.5f);
			// the skin's normal at the hit (to move a scar along the skin, not into it)
			V3 n{ 0, 0, 1 };
			{
				const auto t = line[hit].tri;
				const auto j0 = b.mesh.idx[t * 3], j1 = b.mesh.idx[t * 3 + 1], j2 = b.mesh.idx[t * 3 + 2];
				n = norm(cross(b.mesh.pos[j1] - b.mesh.pos[j0], b.mesh.pos[j2] - b.mesh.pos[j0]));
				if (dot(n, b.mesh.nrm[j0] + b.mesh.nrm[j1] + b.mesh.nrm[j2]) < 0.f) n = n * -1.f;
			}
			auto& as = g_scars[a->GetFormID()];
			std::size_t nHealed = 0, nFresh = 0;
			for (auto& m : as.marks) (m.healed ? nHealed : nFresh)++;
			if (nHealed >= s.maxScars) { ScarLog("scar: {:08X} has {} scars already (uMaxScars) - this wound leaves none", a->GetFormID(), nHealed); return; }
			// where everyone's marks are now
			std::vector<std::array<V3, 3>> where(as.marks.size());
			std::vector<bool>              known(as.marks.size(), false);
			for (std::size_t i = 0; i < as.marks.size(); ++i) {
				V3 t3[3];
				if (ScarWorld(root, as.marks[i], t3)) { where[i] = { t3[0], t3[1], t3[2] }; known[i] = true; }
			}
			auto gapTo = [&](std::size_t i, const V3 (&c)[3], V3& ca, V3& cb) {
				const V3 o[3] = { where[i][0], where[i][1], where[i][2] };
				return ScarGap(c, o, ca, cb);
			};
			// 1) a fresh wound there already (the same fight): one wound, the bigger of the two
			const float mySize = ScarSize(q, w);
			std::vector<std::size_t> smaller;
			for (std::size_t i = 0; i < as.marks.size(); ++i) {
				if (!known[i] || as.marks[i].healed) continue;
				V3 ca, cb;
				if (gapTo(i, q, ca, cb) >= w + as.marks[i].w + s.scarSpacing) continue;
				const V3 o[3] = { where[i][0], where[i][1], where[i][2] };
				if (ScarSize(o, as.marks[i].w) >= mySize) {
					as.marks[i].heavy = as.marks[i].heavy || heavy;
					as.marks[i].serial = serial;   // (an arrow's hole from this hit makes the kept wound a hole)
					ScarLog("scar: wound on {:08X} '{}' joins the fresh wound {} under it", a->GetFormID(), bn->name.c_str(), as.marks[i].id);
					return;
				}
				smaller.push_back(i);
			}
			// 2) scars: move aside, along the skin, until it is clear of every one of them
			float moved = 0.f;
			bool  clear = false;
			for (int pass = 0; pass < 8; ++pass) {
				float worst = 0.f;
				V3    push{};
				for (std::size_t i = 0; i < as.marks.size(); ++i) {
					if (!known[i] || !as.marks[i].healed) continue;
					V3 ca, cb;
					const float need = w + as.marks[i].w + s.scarSpacing;
					const float g = gapTo(i, q, ca, cb);
					if (g >= need || need - g <= worst) continue;
					worst = need - g;
					V3 away = ca - cb;
					away = away - n * dot(away, n);
					if (len(away) < 1e-3f) {
						// right on it: sideways from the new cut, or any way along the skin for a hole
						const V3 ax = len(q[2] - q[0]) > 1e-3f ? q[2] - q[0] : V3{ 1, 0, 0 };
						away = cross(n, ax);
						if (len(away) < 1e-3f) away = cross(n, V3{ 0, 1, 0 });
					}
					push = norm(away);
				}
				if (worst <= 0.f) { clear = true; break; }
				const float step = worst + 0.15f;
				if (moved + step > s.scarNudge) break;
				V3 nq[3];
				bool ok = true;
				for (int k = 0; k < 3 && ok; ++k) {
					if (type != kScarCut && k != 1) continue;
					std::int32_t ti; V3 bi;
					const float g2 = NearestNear(b, q[k] + push * step, 3.f, ti, bi);
					ok = ti >= 0 && g2 < 3.f;
					if (ok) nq[k] = b.mesh.Point(ti, bi);
				}
				if (!ok) break;
				if (type != kScarCut) nq[0] = nq[2] = nq[1];
				for (int k = 0; k < 3; ++k) q[k] = nq[k];
				moved += step;
			}
			if (!clear) {
				ScarLog("scar: wound on {:08X} '{}' has no room beside the scars there (moved {:.1f} of {:.1f} units) - it leaves none",
					a->GetFormID(), bn->name.c_str(), moved, s.scarNudge);
				return;
			}
			// the fresh wounds it covers are part of it now
			for (auto it = smaller.rbegin(); it != smaller.rend(); ++it) {
				ScarLog("scar: the fresh wound {} on {:08X} is inside a bigger one - joined", as.marks[*it].id, a->GetFormID());
				as.marks.erase(as.marks.begin() + std::ptrdiff_t(*it));
			}
			if (nFresh - smaller.size() >= 64) return;   // (a long fight: enough fresh wounds noted)
			ScarMark m;
			m.id = as.nextId++;
			m.bone = bn->name.c_str();
			const auto inv = bn->world.Invert();
			for (int k = 0; k < 3; ++k) m.p[k] = P3(inv * N3(q[k]));
			m.w = w;
			m.type = type;
			m.heavy = heavy;
			m.born = GameDays();
			m.seed = (b.rng.s ^ (m.id * 2654435761u)) | 1u;
			m.serial = serial;
			as.marks.push_back(std::move(m));
			ScarLog("scar: wound {} on {:08X} '{}' noted ({}, {:.1f} units long, {:.2f} wide{}, moved {:.1f} units off older scars)", as.marks.back().id,
				a->GetFormID(), bn->name.c_str(), type == kScarCut ? "cut" : type == kScarHole ? "hole" : "split", ScarLen(q), 2.f * w,
				heavy ? ", heavy" : "", moved);
		}

		// an arrow made a hole where its wound was: that wound heals into a round scar
		void ScarHole(RE::FormID a_actor, std::uint64_t a_serial, float a_r)
		{
			auto it = g_scars.find(a_actor);
			if (it == g_scars.end()) return;
			for (auto& m : it->second.marks)
				if (!m.healed && m.serial == a_serial) {
					m.type = kScarHole;
					m.p[0] = m.p[2] = m.p[1];
					m.w = std::clamp(std::max(m.w, a_r * 0.6f * s.scarWidth), 0.2f, 2.5f);
					return;
				}
		}

		// ---- painting a scar into a blood layer

		void ScarNormal(Sheet& sh, int x, int y, float ox, float oy, float slope, float a, std::uint8_t spec)
		{
			if (sh.nrm.empty() || a <= 0.f) return;
			const float g = s.flipGreen ? 1.f : -1.f;
			float nx = -ox * slope, ny = g * oy * slope, nz = 1.f;
			const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
			nx /= l; ny /= l; nz /= l;
			auto* q = &sh.nrm[(std::size_t(y) * kSheetN + x) * 4];
			auto mix = [&](std::uint8_t& c, float to) { c = std::uint8_t(std::clamp(c + (to - c) * a, 0.f, 255.f)); };
			mix(q[0], nx * 127.5f + 127.5f);
			mix(q[1], ny * 127.5f + 127.5f);
			mix(q[2], nz * 127.5f + 127.5f);
			mix(q[3], float(spec));
			sh.nx0 = std::min(sh.nx0, x); sh.ny0 = std::min(sh.ny0, y);
			sh.nx1 = std::max(sh.nx1, x); sh.ny1 = std::max(sh.ny1, y);
		}

		// one texel of scar: a = how much of it is scar, core = 0 at the edge .. 1 on the ridge
		void ScarTexel(Sheet& sh, int x, int y, float a, float core)
		{
			if (a <= 0.004f) return;
			auto* q = &sh.rgba[(std::size_t(y) * kSheetN + x) * 4];
			// pale, a little shiny, pinker towards the edge
			const float cr = s.scarR * 255.f, cg = s.scarG * 255.f, cb = s.scarB * 255.f;
			const float er = cr * 0.86f, eg = cg * 0.70f, eb = cb * 0.72f;
			const float tr = er + (cr - er) * core, tg = eg + (cg - eg) * core, tb = eb + (cb - eb) * core;
			// (where there is no blood the colour is only seen through the alpha: take it whole, no red fringe)
			const float t = q[3] < 8 ? 1.f : std::min(1.f, a * 1.2f);
			q[0] = std::uint8_t(q[0] + (tr - q[0]) * t);
			q[1] = std::uint8_t(q[1] + (tg - q[1]) * t);
			q[2] = std::uint8_t(q[2] + (tb - q[2]) * t);
			q[3] = std::uint8_t(std::max(float(q[3]), std::clamp(a * s.scarOpacity, 0.f, 1.f) * 255.f));
			// a healed wound is closed: no more depth there
			if (!sh.wnd.empty() && a > 0.35f) {
				auto* wq = &sh.wnd[(std::size_t(y) * kSheetN + x) * 4];
				if (wq[3]) {
					wq[3] = 0;
					sh.wx0 = std::min(sh.wx0, x); sh.wy0 = std::min(sh.wy0, y);
					sh.wx1 = std::max(sh.wx1, x); sh.wy1 = std::max(sh.wy1, y);
				}
			}
		}

		void PaintScar(Body& b, const ScarPaint& sp)
		{
			auto* sh = b.sheet.get();
			if (!sh || sp.pts.empty()) return;
			const float N = float(kSheetN);
			auto wrap = [](float t) { return t - std::floor(t); };
			auto restAt = [&](const RunPoint& p) {
				return b.rest[b.mesh.idx[p.tri * 3]] * p.bary.x + b.rest[b.mesh.idx[p.tri * 3 + 1]] * p.bary.y + b.rest[b.mesh.idx[p.tri * 3 + 2]] * p.bary.z;
			};
			int bx0 = kSheetN, by0 = kSheetN, bx1 = -1, by1 = -1;
			auto grow = [&](int x0, int y0, int x1, int y1) { bx0 = std::min(bx0, x0); by0 = std::min(by0, y0); bx1 = std::max(bx1, x1); by1 = std::max(by1, y1); };
			Rng rng;
			rng.s = sp.seed | 1u;
			if (sp.type != kScarCut || sp.pts.size() < 2) {
				// a round scar (arrow, stab) or a short one (split skin): a pale, slightly sunken middle with a raised, uneven rim
				const auto& P = sp.pts[sp.pts.size() / 2];
				const float k = UnitsPerUV(b, P.tri);
				if (k <= 0.f) return;
				const auto uv = UVAt(b, P.tri, P.bary);
				const float cx = wrap(uv[0]) * N, cy = wrap(uv[1]) * N;
				const float R = std::max(1.2f, sp.w / k * N);
				const bool  split = sp.type == kScarSplit;
				const float ang = rng() * 3.14159f, ca = std::cos(ang), sa = std::sin(ang);
				const float stretch = split ? 1.9f : 1.f;   // a split heals into a short line, a hole into a round pucker
				const float Rb = R * stretch * 1.6f + 2.f;
				if (Rb > 200.f) return;
				const int x0 = std::max(0, int(cx - Rb)), x1 = std::min(kSheetN - 1, int(cx + Rb));
				const int y0 = std::max(0, int(cy - Rb)), y1 = std::min(kSheetN - 1, int(cy + Rb));
				const float ph = rng() * 50.f;
				for (int y = y0; y <= y1; ++y)
					for (int x = x0; x <= x1; ++x) {
						const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
						const float lx = (dx * ca + dy * sa) / stretch, ly = -dx * sa + dy * ca;
						const float d = std::sqrt(lx * lx + ly * ly);
						const float th = std::atan2(ly, lx);
						// puckered: the edge in and out with the angle
						const float rr = R * (0.85f + 0.4f * VNoise(th * 2.2f + ph, 3.3f) + 0.08f * VNoise(float(x) / 1.7f, float(y) / 1.7f));
						const float e = d / std::max(0.5f, rr);
						if (e > 1.35f) continue;
						const float a = e < 1.f ? 1.f : std::clamp((1.35f - e) / 0.35f, 0.f, 1.f);
						ScarTexel(*sh, x, y, a, std::clamp(1.f - e, 0.f, 1.f));
						if (d > 1e-3f) {
							const float ox = dx / std::sqrt(dx * dx + dy * dy), oy = dy / std::sqrt(dx * dx + dy * dy);
							// sunken inside half, raised rim round it
							if (e < 0.55f) ScarNormal(*sh, x, y, ox, oy, 0.9f * e / 0.55f, a, 120);
							else ScarNormal(*sh, x, y, -ox, -oy, 0.8f * std::clamp((1.25f - e) / 0.7f, 0.f, 1.f), a, 150);
						}
					}
				grow(x0, y0, x1, y1);
			} else {
				// a cut: a thin raised pale line, pointed at both ends, with stitch marks across a heavy one
				const bool stitched = s.scarStitches && sp.heavy && (sp.seed & 4u);
				float along0 = 0.f;
				for (std::size_t i = 0; i + 1 < sp.pts.size(); ++i) {
					const auto& A = sp.pts[i];
					const auto& B = sp.pts[i + 1];
					float k = UnitsPerUV(b, B.tri);
					if (k <= 0.f) k = UnitsPerUV(b, A.tri);
					if (k <= 0.f) continue;
					const auto ua = UVAt(b, A.tri, A.bary), ub = UVAt(b, B.tri, B.bary);
					const float d3 = len(restAt(A) - restAt(B));
					const float duv = std::hypot(ub[0] - ua[0], ub[1] - ua[1]);
					if (duv * k > d3 * 3.f + 1.f) continue;   // across a UV seam: not drawn across it
					const float ax = wrap(ua[0]) * N, ay = wrap(ua[1]) * N;
					const float bx = ax + (ub[0] - ua[0]) * N, by = ay + (ub[1] - ua[1]) * N;
					auto prof = [](float u) { return 0.22f + 0.78f * std::pow(std::max(0.f, std::sin(3.14159f * std::clamp(u, 0.f, 1.f))), 0.55f); };
					const float rA = std::max(0.7f, sp.w * prof(sp.u[i]) / k * N), rB = std::max(0.7f, sp.w * prof(sp.u[i + 1]) / k * N);
					const float rmax = std::max(rA, rB) * (stitched ? 2.6f : 1.5f) + 2.f;
					const int x0 = std::max(0, int(std::floor(std::min(ax, bx) - rmax))), x1 = std::min(kSheetN - 1, int(std::ceil(std::max(ax, bx) + rmax)));
					const int y0 = std::max(0, int(std::floor(std::min(ay, by) - rmax))), y1 = std::min(kSheetN - 1, int(std::ceil(std::max(ay, by) + rmax)));
					if (x1 < x0 || y1 < y0 || (x1 - x0) * (y1 - y0) > 120000) continue;
					const float ex = bx - ax, ey = by - ay, el2 = ex * ex + ey * ey, el = std::sqrt(el2);
					const float stitchGap = 1.25f / k * N;   // a stitch every ~1.8 cm
					for (int y = y0; y <= y1; ++y)
						for (int x = x0; x <= x1; ++x) {
							const float px = x + 0.5f - ax, py = y + 0.5f - ay;
							const float t = el2 > 1e-6f ? std::clamp((px * ex + py * ey) / el2, 0.f, 1.f) : 0.f;
							const float dx = px - ex * t, dy = py - ey * t;
							const float d = std::sqrt(dx * dx + dy * dy);
							const float r = rA + (rB - rA) * t;
							const float along = along0 + t * el;
							// a healed line is not ruler straight: its edge wavers a little
							const float edge = r * (0.9f + 0.25f * VNoise(along / 7.f, float(sp.seed % 97u)));
							float a = 0.f, core = 0.f;
							if (d < edge * 1.45f) {
								a = d < edge ? 1.f : std::clamp((edge * 1.45f - d) / (edge * 0.45f), 0.f, 1.f);
								core = std::clamp(1.f - d / std::max(0.5f, edge), 0.f, 1.f);
							}
							if (stitched && stitchGap > 2.5f) {
								const float sd = std::fabs(along - std::round(along / stitchGap) * stitchGap);
								const float sw = std::max(0.6f, r * 0.28f);
								if (sd < sw + 0.6f && d < r * 2.5f) {
									const float sa = std::clamp(sw + 0.6f - sd, 0.f, 1.f) * std::clamp((r * 2.5f - d) / (r * 0.5f + 0.5f), 0.f, 1.f) * 0.85f;
									if (sa > a) { a = sa; core = std::max(core, 0.6f); }
								}
							}
							if (a <= 0.f) continue;
							ScarTexel(*sh, x, y, a, core);
							if (d > 1e-3f && d < edge * 1.3f)
								ScarNormal(*sh, x, y, -dx / d, -dy / d, 0.85f * std::clamp(d / std::max(0.5f, edge), 0.f, 1.f), a, 150);
							else if (d <= 1e-3f)
								ScarNormal(*sh, x, y, 0.f, 0.f, 0.f, a, 150);
						}
					grow(x0, y0, x1, y1);
					along0 += el;
				}
			}
			if (bx1 >= bx0) {
				sh->dx0 = std::min(sh->dx0, bx0); sh->dy0 = std::min(sh->dy0, by0);
				sh->dx1 = std::max(sh->dx1, bx1); sh->dy1 = std::max(sh->dy1, by1);
			}
			sh->scars.push_back(sp.id);
		}

		// the scar on this piece: its line sampled along the skin (none of it here: false)
		bool ScarOnPiece(Body& b, const V3 (&q)[3], const ScarMark& m, ScarPaint& out)
		{
			out = {};
			out.id = m.id;
			out.type = m.type;
			out.heavy = m.heavy;
			out.seed = m.seed;
			out.w = m.w;
			const V3   c = q[1] * 2.f - (q[0] + q[2]) * 0.5f;   // (the curve passes through the hit)
			const int  n = m.type == kScarCut ? std::clamp(int(ScarLen(q) / 0.6f) + 1, 2, 48) : 1;
			for (int i = 0; i < n; ++i) {
				const float u = n == 1 ? 0.5f : float(i) / float(n - 1);
				const V3 p = n == 1 ? q[1] : q[0] * ((1.f - u) * (1.f - u)) + c * (2.f * u * (1.f - u)) + q[2] * (u * u);
				std::int32_t ti; V3 bi;
				const float g = NearestNear(b, p, s.scarReach, ti, bi);
				if (ti < 0 || g > s.scarReach) continue;
				out.pts.push_back(RunPoint{ ti, bi, 1.f, 0.f });
				out.u.push_back(u);
			}
			if (m.type == kScarCut && out.pts.size() < 2) return false;
			return !out.pts.empty();
		}

		Sheet* SheetOf(const RE::BSTriShape* t)
		{
			if (auto it = g_bodies.find(const_cast<RE::BSTriShape*>(t)); it != g_bodies.end()) return it->second->sheet.get();
			if (auto fz = g_frozen.find(const_cast<RE::BSTriShape*>(t)); fz != g_frozen.end()) return fz->second.sheet.get();
			return nullptr;
		}

		// twice a second: wounds that have healed become scars, and scars are painted onto the skin pieces that show them
		void StepScars()
		{
			if (!s.scars || g_time < g_scarNext) return;
			g_scarNext = g_time + 0.5f;
			if (g_scarReset) {
				// a game was loaded: the scars painted from the last one go (the pieces are drawn again from the save's scars)
				g_scarReset = false;
				for (auto it = g_frozen.begin(); it != g_frozen.end();)
					if (it->second.sheet && !it->second.sheet->scars.empty()) it = g_frozen.erase(it);
					else ++it;
				for (auto& [k, bp] : g_bodies)
					if (bp->sheet && !bp->sheet->scars.empty()) bp->sheet.reset();
				g_scarChecked.clear();
			}
			if (g_scars.empty()) return;
			const float days = GameDays();
			for (auto& [id, as] : g_scars)
				for (auto it = as.marks.begin(); it != as.marks.end();) {
					if (it->healed || days - it->born < s.scarHealHours / 24.f) { ++it; continue; }
					Rng r;
					r.s = it->seed | 1u;
					r();
					const float chance = it->type == kScarCut ? s.scarChanceCut + (it->heavy ? 0.4f : 0.f) : it->type == kScarHole ? s.scarChanceHole : s.scarChanceBlunt;
					if (r() < chance) {
						it->healed = true;
						++as.gen;
						ScarLog("scar: wound {} on {:08X} healed into a scar", it->id, id);
						++it;
					} else {
						ScarLog("scar: wound {} on {:08X} healed clean (no scar)", it->id, id);
						it = as.marks.erase(it);
					}
				}
			if (g_scarChecked.size() > 512) g_scarChecked.clear();
			int reads = 0;
			for (auto& [id, as] : g_scars) {
				if (FrameLeft() < 1.0) return;
				if (std::none_of(as.marks.begin(), as.marks.end(), [](const ScarMark& m) { return m.healed; })) continue;
				auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
				if (!a || !a->Is3DLoaded()) continue;
				auto* root = a->Get3D(false);
				if (!root) continue;
				std::vector<RE::BSTriShape*> pieces;
				RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* g) {
					auto* t = g ? g->AsTriShape() : nullptr;
					if (!t || t->GetFlags().any(RE::NiAVObject::Flag::kHidden)) return RE::BSVisit::BSVisitControl::kContinue;
					if (OwnLayerName(t->name.c_str() ? t->name.c_str() : "")) return RE::BSVisit::BSVisitControl::kContinue;
					auto* si = t->GetGeometryRuntimeData().skinInstance.get();
					if (!si || !si->skinData || !si->bones || !IsSkinPiece(t)) return RE::BSVisit::BSVisitControl::kContinue;
					pieces.push_back(t);
					return RE::BSVisit::BSVisitControl::kContinue;
				});
				// where the scars are now
				std::vector<std::array<V3, 3>> where;
				std::vector<const ScarMark*>   marks;
				for (auto& m : as.marks) {
					V3 q[3];
					if (m.healed && ScarWorld(root, m, q)) { where.push_back({ q[0], q[1], q[2] }); marks.push_back(&m); }
				}
				for (auto* t : pieces) {
					auto* si = t->GetGeometryRuntimeData().skinInstance.get();
					const std::uint32_t verts = si && si->skinPartition ? si->skinPartition->vertexCount : 0;
					Sheet* cur = SheetOf(t);
					auto& ck = g_scarChecked[t];
					if (ck.gen == as.gen && ck.sheet == cur && ck.verts == verts) continue;
					// scars near this piece that its layer doesn't have yet
					const V3 c = P3(t->worldBound.center);
					const float R = t->worldBound.radius + s.scarReach + 2.f;
					std::vector<std::size_t> want;
					for (std::size_t i = 0; i < marks.size(); ++i) {
						if (cur && std::find(cur->scars.begin(), cur->scars.end(), marks[i]->id) != cur->scars.end()) continue;
						const float gap = std::min({ len(where[i][0] - c), len(where[i][1] - c), len(where[i][2] - c) });
						if (gap < R) want.push_back(i);
					}
					if (want.empty()) { ck = { as.gen, cur, verts }; continue; }
					if (reads >= 1 || FrameLeft() < 2.0) return;   // (one piece read a pass: a read can take a few ms)
					Body* b = GetBody(t, false, true);
					if (!b) continue;
					++reads;
					if (!Pose(*b)) continue;
					int queued = 0;
					for (auto i : want) {
						if (std::any_of(b->pendingScars.begin(), b->pendingScars.end(), [&](const ScarPaint& p) { return p.id == marks[i]->id; })) continue;
						const V3 q[3] = { where[i][0], where[i][1], where[i][2] };
						ScarPaint sp;
						if (!ScarOnPiece(*b, q, *marks[i], sp)) continue;
						b->pendingScars.push_back(std::move(sp));
						++queued;
					}
					if (queued) {
						b->wantSheet = true;
						b->idle = 0.f;
						ScarLog("scar: {} scar(s) of {:08X} go on '{}'", queued, id, t->name.c_str());
					}
					// (waiting for a layer: looked at again next pass; the queue keeps it from being added twice)
					ck = { b->sheet || b->pendingScars.empty() ? as.gen : 0u, b->sheet.get(), verts };
				}
			}
		}

		// ---- the co-save: record 'SCAR' (version 1)
		constexpr std::uint32_t kScarRecord = 'SCAR', kScarVersion = 1;

		void SaveScars(SKSE::SerializationInterface* a_intfc)
		{
			std::scoped_lock l(g_lock);
			if (!a_intfc->OpenRecord(kScarRecord, kScarVersion)) { spdlog::warn("scars: could not write them to the co-save"); return; }
			std::uint32_t n = 0;
			for (auto& [id, as] : g_scars) if (!as.marks.empty()) ++n;
			a_intfc->WriteRecordData(n);
			std::size_t total = 0;
			for (auto& [id, as] : g_scars) {
				if (as.marks.empty()) continue;
				const std::uint32_t fid = id, cnt = std::uint32_t(as.marks.size());
				a_intfc->WriteRecordData(fid);
				a_intfc->WriteRecordData(as.nextId);
				a_intfc->WriteRecordData(cnt);
				for (auto& m : as.marks) {
					a_intfc->WriteRecordData(m.id);
					const std::uint8_t flags[4] = { m.type, std::uint8_t(m.healed), std::uint8_t(m.heavy), 0 };
					a_intfc->WriteRecordData(flags);
					a_intfc->WriteRecordData(m.w);
					a_intfc->WriteRecordData(m.born);
					a_intfc->WriteRecordData(m.seed);
					for (auto& p : m.p) { const float f[3] = { p.x, p.y, p.z }; a_intfc->WriteRecordData(f); }
					const std::uint16_t bl = std::uint16_t(std::min<std::size_t>(m.bone.size(), 200));
					a_intfc->WriteRecordData(bl);
					a_intfc->WriteRecordData(m.bone.data(), bl);
					++total;
				}
			}
			spdlog::info("scars: {} marks of {} people saved", total, n);
		}

		void LoadScars(SKSE::SerializationInterface* a_intfc)
		{
			std::scoped_lock l(g_lock);
			std::uint32_t type, version, length;
			while (a_intfc->GetNextRecordInfo(type, version, length)) {
				if (type != kScarRecord) continue;
				if (version != kScarVersion) { spdlog::warn("scars: co-save record version {} not known - skipped", version); continue; }
				std::uint32_t n = 0;
				if (!a_intfc->ReadRecordData(n)) break;
				std::size_t total = 0;
				for (std::uint32_t i = 0; i < n; ++i) {
					std::uint32_t fid = 0, nextId = 1, cnt = 0;
					if (!a_intfc->ReadRecordData(fid) || !a_intfc->ReadRecordData(nextId) || !a_intfc->ReadRecordData(cnt)) return;
					RE::FormID now = 0;
					const bool keep = a_intfc->ResolveFormID(fid, now);
					ActorScars as;
					as.nextId = nextId;
					for (std::uint32_t j = 0; j < cnt; ++j) {
						ScarMark m;
						std::uint8_t flags[4]{};
						float f[9]{};
						std::uint16_t bl = 0;
						if (!a_intfc->ReadRecordData(m.id) || !a_intfc->ReadRecordData(flags) || !a_intfc->ReadRecordData(m.w) || !a_intfc->ReadRecordData(m.born) ||
							!a_intfc->ReadRecordData(m.seed) || !a_intfc->ReadRecordData(f) || !a_intfc->ReadRecordData(bl) || bl > 200)
							return;
						m.bone.resize(bl);
						if (bl && a_intfc->ReadRecordData(m.bone.data(), bl) != bl) return;
						m.type = flags[0] <= kScarSplit ? flags[0] : kScarCut;
						m.healed = flags[1] != 0;
						m.heavy = flags[2] != 0;
						for (int k = 0; k < 3; ++k) m.p[k] = { f[k * 3], f[k * 3 + 1], f[k * 3 + 2] };
						as.marks.push_back(std::move(m));
					}
					if (keep && !as.marks.empty()) {
						total += as.marks.size();
						g_scars[now] = std::move(as);
					}
				}
				spdlog::info("scars: {} marks of {} people loaded", total, g_scars.size());
			}
			g_scarReset = true;
		}

		void RevertScars(SKSE::SerializationInterface*)
		{
			std::scoped_lock l(g_lock);
			g_scars.clear();
			g_scarReset = true;
		}
