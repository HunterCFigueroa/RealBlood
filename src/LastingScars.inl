// ================= lasting scars (the player and companions) =================
// Part of Bodies.cpp, included after Scars.inl. Scars.inl paints the scars other plugins hand it (Skyrim Never
// Forgets' rivals). This adds scars nobody has to hand over: a wound on the player or a companion is noted, heals
// after fScarHealHours of game time into a scar or clean (a roll by kind of wound), and the scar is kept in the
// SKSE co-save. Healed ones are added to the person's scar list in Scars.inl, which paints them.
//
// No overlaps, for every scar Real Blood paints (rivals' too): a new wound is held against the person's scars and
// fresh wounds where they are now. On a fresh wound it joins it (the bigger is kept); on a scar it is moved along the
// skin, up to fScarNudge units, to keep fScarSpacing of clear skin; with no room it leaves no scar.

		struct Lasting
		{
			RealBloodAPI::Scar sc;
			bool               healed = false;
			bool               heavy = false;
			float              born = 0.f;     // game days passed when the wound was made
		};
		struct LastingSet { std::vector<Lasting> marks; };
		std::unordered_map<std::uint32_t, LastingSet> g_lasting;   // by actor form ID
		float                                         g_lastingNext = 0.f;

		bool LastingActor(RE::Actor* a)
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

		// a scar's centre line where it is now (a hole or a burn: one point). False: its bone isn't there (face scars
		// are placed another way and are not checked)
		bool ScarSegment(RE::NiAVObject* root, const RealBloodAPI::Scar& sc, V3& a, V3& b)
		{
			if ((sc.flags & RealBloodAPI::kFace) || !root || !sc.bone[0]) return false;
			auto* n = root->GetObjectByName(RE::BSFixedString(sc.bone));
			if (!n) return false;
			const V3 c = P3(n->world * RE::NiPoint3{ sc.pos[0], sc.pos[1], sc.pos[2] });
			const bool line = (sc.kind == RealBloodAPI::kCut || sc.kind == RealBloodAPI::kSplit) && sc.length > 0.3f;
			V3 ax = P3(n->world.rotate * RE::NiPoint3{ sc.axis[0], sc.axis[1], sc.axis[2] });
			ax = len(ax) > 1e-3f ? norm(ax) : V3{ 1, 0, 0 };
			const float half = line ? std::min(sc.length, 24.f) * 0.5f * n->world.scale : 0.f;
			a = c - ax * half;
			b = c + ax * half;
			return true;
		}
		// how far from its centre line a scar's mark reaches (ScarPaint.h)
		float ScarRadius(const RealBloodAPI::Scar& sc)
		{
			const float w = std::clamp(sc.width, 0.1f, 14.f);
			return sc.kind == RealBloodAPI::kHole ? w * 1.25f : sc.kind == RealBloodAPI::kBurn ? w * 0.75f : w;
		}
		float ScarArea(const RealBloodAPI::Scar& sc)
		{
			const float r = ScarRadius(sc);
			const bool line = (sc.kind == RealBloodAPI::kCut || sc.kind == RealBloodAPI::kSplit) && sc.length > 0.3f;
			return r * (2.f * r + (line ? std::min(sc.length, 24.f) : 0.f));
		}

		// Room for a new scar sc (just made, at tri on b, posed this frame) beside the person's scars and fresh wounds.
		// 0: it fits (it may have been moved; covered lists the fresh wounds inside it), 1: it joins the bigger fresh
		// wound fresh[joined], 2: no room.
		struct Fit { int verdict = 0; std::size_t joined = 0; std::vector<std::size_t> covered; float moved = 0.f; };
		Fit FitScar(RE::NiAVObject* root, Body& b, std::int32_t tri, RealBloodAPI::Scar& sc, const std::vector<const RealBloodAPI::Scar*>& fresh,
			const std::vector<const RealBloodAPI::Scar*>& scars)
		{
			Fit fit;
			V3 a, c;
			if (!ScarSegment(root, sc, a, c)) return fit;
			auto* bone = root->GetObjectByName(RE::BSFixedString(sc.bone));
			const float mine = ScarRadius(sc), area = ScarArea(sc);
			// fresh wounds (the same fight): one wound
			for (std::size_t i = 0; i < fresh.size(); ++i) {
				V3 x, y, p, q;
				if (!ScarSegment(root, *fresh[i], p, q)) continue;
				if (SegSeg(a, c, p, q, x, y) >= mine + ScarRadius(*fresh[i]) + s.scarSpacing) continue;
				if (ScarArea(*fresh[i]) >= area) { fit.verdict = 1; fit.joined = i; return fit; }
				fit.covered.push_back(i);
			}
			// scars: along the skin, away from each one it touches
			V3 n{ 0, 0, 1 };
			if (tri >= 0 && std::size_t(tri) * 3 + 2 < b.mesh.idx.size()) {
				const auto j0 = b.mesh.idx[tri * 3], j1 = b.mesh.idx[tri * 3 + 1], j2 = b.mesh.idx[tri * 3 + 2];
				n = norm(cross(b.mesh.pos[j1] - b.mesh.pos[j0], b.mesh.pos[j2] - b.mesh.pos[j0]));
				if (dot(n, b.mesh.nrm[j0] + b.mesh.nrm[j1] + b.mesh.nrm[j2]) < 0.f) n = n * -1.f;
			}
			std::vector<std::array<V3, 2>> seg;
			std::vector<float>             rad;
			for (auto* o : scars) {
				V3 p, q;
				if (ScarSegment(root, *o, p, q)) { seg.push_back({ p, q }); rad.push_back(ScarRadius(*o)); }
			}
			for (int pass = 0; pass < 8; ++pass) {
				float worst = 0.f;
				V3    push{};
				for (std::size_t i = 0; i < seg.size(); ++i) {
					V3 x, y;
					const float need = mine + rad[i] + s.scarSpacing, g = SegSeg(a, c, seg[i][0], seg[i][1], x, y);
					if (g >= need || need - g <= worst) continue;
					worst = need - g;
					V3 away = x - y;
					away = away - n * dot(away, n);
					if (len(away) < 1e-3f) {
						away = cross(n, len(c - a) > 1e-3f ? c - a : V3{ 1, 0, 0 });
						if (len(away) < 1e-3f) away = cross(n, V3{ 0, 1, 0 });
					}
					push = norm(away);
				}
				if (worst <= 0.f) {
					if (fit.moved > 0.f && bone) {
						const V3 mid = (a + c) * 0.5f;
						const V3 lp = P3(bone->world.Invert() * N3(mid));
						sc.pos[0] = lp.x; sc.pos[1] = lp.y; sc.pos[2] = lp.z;
					}
					return fit;
				}
				const float step = worst + 0.15f;
				if (fit.moved + step > s.scarNudge || !bone) break;
				std::int32_t ti; V3 bi;
				const V3 mid = (a + c) * 0.5f;
				if (NearestNear(b, mid + push * step, 3.f, ti, bi) > 3.f || ti < 0) break;   // (off the edge of the piece)
				const V3 to = b.mesh.Point(ti, bi) - mid;
				a = a + to;
				c = c + to;
				fit.moved += step;
			}
			fit.verdict = 2;
			return fit;
		}

		// ScarSet's scars of this person that are not fresh lasting wounds (rivals' scars, healed lasting scars)
		std::vector<const RealBloodAPI::Scar*> CarriedScars(std::uint32_t a_id)
		{
			std::vector<const RealBloodAPI::Scar*> v;
			if (auto it = g_scars.find(a_id); it != g_scars.end())
				for (auto& sc : it->second.scars) v.push_back(&sc);
			if (auto it = g_lasting.find(a_id); it != g_lasting.end())
				for (auto& m : it->second.marks)
					if (m.healed && std::none_of(v.begin(), v.end(), [&](const RealBloodAPI::Scar* o) { return o->seed == m.sc.seed; })) v.push_back(&m.sc);
			return v;
		}

		// a wound on the player or a companion (sc made as NoteTaken makes it)
		void NoteLasting(RE::Actor* a, Body& b, std::int32_t tri, RealBloodAPI::Scar sc, bool heavy)
		{
			if (!LastingActor(a)) return;
			auto* root = a->Get3D(false);
			if (!root) return;
			auto& set = g_lasting[a->GetFormID()];
			const auto healedN = std::count_if(set.marks.begin(), set.marks.end(), [](const Lasting& m) { return m.healed; });
			if (std::size_t(healedN) >= s.maxScars) { Dbg("scars: {:08X} has {} lasting scars (uMaxScars) - no more", a->GetFormID(), healedN); return; }
			std::vector<const RealBloodAPI::Scar*> fresh;
			std::vector<std::size_t>               freshAt;
			for (std::size_t i = 0; i < set.marks.size(); ++i)
				if (!set.marks[i].healed) { fresh.push_back(&set.marks[i].sc); freshAt.push_back(i); }
			const auto fit = FitScar(root, b, tri, sc, fresh, CarriedScars(a->GetFormID()));
			if (fit.verdict == 1) {
				auto& m = set.marks[freshAt[fit.joined]];
				m.heavy = m.heavy || heavy;
				Dbg("scars: a wound on {:08X} joins the fresh wound under it", a->GetFormID());
				return;
			}
			if (fit.verdict == 2) { Dbg("scars: a wound on {:08X} has no room beside the scars there - it will leave none", a->GetFormID()); return; }
			for (auto it = fit.covered.rbegin(); it != fit.covered.rend(); ++it) set.marks.erase(set.marks.begin() + std::ptrdiff_t(freshAt[*it]));
			if (set.marks.size() - std::size_t(healedN) >= 64) return;   // (a long fight: enough fresh wounds)
			set.marks.push_back({ sc, false, heavy, GameDays() });
			Dbg("scars: wound on {:08X} at '{}' noted (kind {}, {:.1f} long{}{})", a->GetFormID(), sc.bone, int(sc.kind), sc.length,
				heavy ? ", heavy" : "", fit.moved > 0.f ? ", moved off a scar" : "");
		}

		// the scar a wound would leave, as NoteTaken makes it (false: no bone every body has)
		bool MakeScar(Body& b, std::int32_t tri, const V3& bc, const V3& a_axisWorld, int kind, float length, float width, RealBloodAPI::Scar& sc)
		{
			auto* si = b.geom ? b.geom->GetGeometryRuntimeData().skinInstance.get() : nullptr;
			if (!si || !si->skinData || !si->bones || tri < 0) return false;
			const std::uint32_t v[3] = { b.mesh.idx[tri * 3], b.mesh.idx[tri * 3 + 1], b.mesh.idx[tri * 3 + 2] };
			const float wt[3] = { bc.x, bc.y, bc.z };
			std::unordered_map<std::uint32_t, float> sum;
			for (int c = 0; c < 3; ++c)
				for (int k = 0; k < 4; ++k)
					if (b.w[v[c]][k] > 0.f) sum[b.bone[v[c]][k]] += b.w[v[c]][k] * wt[c];
			int bone = -1;
			float best = 0.05f;
			for (auto& [i, w] : sum)
				if (i < b.nBones && si->bones[i] && w > best && ScarBone(si->bones[i]->name.c_str())) { best = w; bone = int(i); }
			if (bone < 0) return false;
			const V3 rest = b.rest[v[0]] * bc.x + b.rest[v[1]] * bc.y + b.rest[v[2]] * bc.z;
			sc = {};
			sc.kind = std::uint8_t(kind);
			const V3 p = P3(si->skinData->boneData[bone].skinToBone * N3(rest));
			const V3 ax = P3(si->bones[bone]->world.rotate.Transpose() * N3(a_axisWorld));
			std::memcpy(sc.pos, &p, 12);
			std::memcpy(sc.axis, &ax, 12);
			sc.length = length;
			sc.width = width;
			sc.seed = std::uint32_t(b.rng() * 1e6f) * 2654435761u | 1u;
			std::strncpy(sc.bone, si->bones[bone]->name.c_str(), sizeof(sc.bone) - 1);
			return true;
		}

		// twice a second: wounds that healed, and the healed scars on the list Scars.inl paints (another plugin's
		// SetScars or ClearScars replaces that list: they are put back at its end)
		void StepLasting()
		{
			if (!s.scars || g_lasting.empty() || g_time < g_lastingNext) return;
			g_lastingNext = g_time + 0.5f;
			const float days = GameDays();
			for (auto& [id, set] : g_lasting) {
				for (auto it = set.marks.begin(); it != set.marks.end();) {
					if (it->healed || days - it->born < s.scarHealHours / 24.f) { ++it; continue; }
					Rng r;
					r.s = it->sc.seed | 1u;
					r();
					const auto k = it->sc.kind;
					const float chance = k == RealBloodAPI::kCut ? s.scarChanceCut + (it->heavy ? 0.4f : 0.f) : k == RealBloodAPI::kHole ? s.scarChanceHole : s.scarChanceBlunt;
					if (r() < chance) {
						it->healed = true;
						spdlog::info("scars: a wound on {:08X} at '{}' healed into a scar", id, it->sc.bone);
						++it;
					} else {
						Dbg("scars: a wound on {:08X} healed clean", id);
						it = set.marks.erase(it);
					}
				}
				if (std::none_of(set.marks.begin(), set.marks.end(), [](const Lasting& m) { return m.healed; })) continue;
				auto& ss = g_scars[id];
				std::size_t added = 0;
				for (auto& m : set.marks)
					if (m.healed && std::none_of(ss.scars.begin(), ss.scars.end(), [&](const RealBloodAPI::Scar& o) { return o.seed == m.sc.seed; })) {
						ss.scars.push_back(m.sc);
						++added;
					}
				if (added) { ss.next = 0.f; Dbg("scars: {} lasting scars of {:08X} on its list ({} in all)", added, id, ss.scars.size()); }
			}
		}

		// ---- the co-save: record 'SCAR', version 2 (RealBloodAPI::Scar as it is, then healed, heavy, born)
		constexpr std::uint32_t kLastingRecord = 'SCAR', kLastingVersion = 2;

		void SaveLasting(SKSE::SerializationInterface* a_intfc)
		{
			std::scoped_lock l(g_lock);
			if (!a_intfc->OpenRecord(kLastingRecord, kLastingVersion)) { spdlog::warn("scars: could not write them to the co-save"); return; }
			std::uint32_t n = 0;
			for (auto& [id, set] : g_lasting) if (!set.marks.empty()) ++n;
			a_intfc->WriteRecordData(n);
			std::size_t total = 0;
			for (auto& [id, set] : g_lasting) {
				if (set.marks.empty()) continue;
				const std::uint32_t fid = id, cnt = std::uint32_t(set.marks.size());
				a_intfc->WriteRecordData(fid);
				a_intfc->WriteRecordData(cnt);
				for (auto& m : set.marks) {
					a_intfc->WriteRecordData(m.sc);
					const std::uint8_t fl[4] = { std::uint8_t(m.healed), std::uint8_t(m.heavy), 0, 0 };
					a_intfc->WriteRecordData(fl);
					a_intfc->WriteRecordData(m.born);
					++total;
				}
			}
			spdlog::info("scars: {} lasting scars and wounds of {} people saved", total, n);
		}

		void ForgetLasting()
		{
			// (take them off Scars.inl's lists too: without Skyrim Never Forgets nobody clears those on a load)
			for (auto& [id, set] : g_lasting)
				if (auto it = g_scars.find(id); it != g_scars.end()) {
					std::erase_if(it->second.scars, [&](const RealBloodAPI::Scar& o) {
						return std::any_of(set.marks.begin(), set.marks.end(), [&](const Lasting& m) { return m.sc.seed == o.seed; });
					});
					if (it->second.scars.empty()) g_scars.erase(it);
				}
			g_lasting.clear();
		}

		void LoadLasting(SKSE::SerializationInterface* a_intfc)
		{
			std::scoped_lock l(g_lock);
			ForgetLasting();
			std::uint32_t type, version, length;
			while (a_intfc->GetNextRecordInfo(type, version, length)) {
				if (type != kLastingRecord) continue;
				if (version != kLastingVersion) { spdlog::warn("scars: co-save record version {} not known - skipped", version); continue; }
				std::uint32_t n = 0;
				if (!a_intfc->ReadRecordData(n)) break;
				std::size_t total = 0;
				for (std::uint32_t i = 0; i < n; ++i) {
					std::uint32_t fid = 0, cnt = 0;
					if (!a_intfc->ReadRecordData(fid) || !a_intfc->ReadRecordData(cnt) || cnt > 4096) return;
					RE::FormID now = 0;
					const bool keep = a_intfc->ResolveFormID(fid, now);
					LastingSet set;
					for (std::uint32_t j = 0; j < cnt; ++j) {
						Lasting m;
						std::uint8_t fl[4]{};
						if (!a_intfc->ReadRecordData(m.sc) || !a_intfc->ReadRecordData(fl) || !a_intfc->ReadRecordData(m.born)) return;
						m.sc.bone[sizeof(m.sc.bone) - 1] = 0;
						for (float* f : { &m.sc.pos[0], &m.sc.pos[1], &m.sc.pos[2], &m.sc.axis[0], &m.sc.axis[1], &m.sc.axis[2], &m.sc.length, &m.sc.width })
							if (!std::isfinite(*f)) *f = 0.f;
						m.healed = fl[0] != 0;
						m.heavy = fl[1] != 0;
						set.marks.push_back(m);
					}
					if (keep && !set.marks.empty()) {
						total += set.marks.size();
						g_lasting[now] = std::move(set);
					}
				}
				spdlog::info("scars: {} lasting scars and wounds of {} people loaded", total, g_lasting.size());
			}
			g_lastingNext = 0.f;
		}

		void RevertLasting(SKSE::SerializationInterface*)
		{
			std::scoped_lock l(g_lock);
			ForgetLasting();
		}

		// Scars.inl's wounds-taken list (what other plugins turn into rivals' scars): the same room rules, so those
		// scars don't overlap either. False: leave this wound out.
		bool FitTaken(RE::Actor* a, Body& b, std::int32_t tri, RealBloodAPI::Scar& sc, std::vector<TakenWound>& list)
		{
			auto* root = a ? a->Get3D(false) : nullptr;
			if (!root) return true;
			std::vector<const RealBloodAPI::Scar*> fresh;
			for (auto& w : list) fresh.push_back(&w.scar);
			const auto fit = FitScar(root, b, tri, sc, fresh, CarriedScars(a->GetFormID()));
			if (fit.verdict == 1) { Dbg("scars: wound on {:08X} is part of one taken a moment ago", a->GetFormID()); return false; }
			if (fit.verdict == 2) { Dbg("scars: wound on {:08X} lies on a scar with no room beside it - not handed on", a->GetFormID()); return false; }
			for (auto it = fit.covered.rbegin(); it != fit.covered.rend(); ++it) list.erase(list.begin() + std::ptrdiff_t(*it));
			return true;
		}
