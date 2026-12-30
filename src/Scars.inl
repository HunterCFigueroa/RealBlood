// ================= healed scars =================
// Part of Bodies.cpp. Two things, both asked for by other plugins (RealBloodAPI.h):
// - the wounds a person took lately, remembered as the scars they would leave;
// - scars a person carries, painted (ScarPaint.h) into the same layer as the blood, under it, whenever a skin piece
//   of theirs shows up without them (a new body, an armour taken off, a layer that gave its slot up).
// Points are kept in a bone's own space and go straight into each piece's rest pose, so no pose is needed.

		struct TakenWound { RealBloodAPI::Scar scar; float t; };
		std::unordered_map<std::uint32_t, std::vector<TakenWound>> g_taken;   // by actor, oldest first
		struct ScarSet
		{
			std::vector<RealBloodAPI::Scar>                  scars;
			std::unordered_map<const void*, std::uint32_t>   none;   // pieces none of the first n scars lies on
			float                                            next = 0.f;
			bool                                             told = false;
		};
		std::unordered_map<std::uint32_t, ScarSet> g_scars;
		// no overlaps: room for a new wound beside the person's scars and fresh wounds (LastingScars.inl)
		bool FitTaken(RE::Actor* a, Body& b, std::int32_t tri, RealBloodAPI::Scar& sc, std::vector<TakenWound>& list);

		// the bones every body has: a scar on any other (cloth, hair, the soft parts of one body mod) could be lost
		// with a change of clothes
		bool ScarBone(const char* a_name)
		{
			if (!a_name || !std::string_view(a_name).starts_with("NPC ") || std::strlen(a_name) >= sizeof(RealBloodAPI::Scar::bone)) return false;
			for (auto* no : { "breast", "butt", "belly", "genital", "pussy", "clit", "anus", "pelvis", "rearthigh", "frontthigh", "finger", "toe" })
				if (HasText(a_name, no)) return false;
			return true;
		}

		// a wound just made at (tri, bc) on a piece of this person
		void NoteTaken(RE::Actor* a, Body& b, std::int32_t tri, const V3& bc, const V3& a_axisWorld, int kind, float length, float width)
		{
			auto* si = a && b.geom ? b.geom->GetGeometryRuntimeData().skinInstance.get() : nullptr;
			if (!s.scars || !si || !si->skinData || !si->bones || tri < 0 || a->IsPlayerRef()) return;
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
			if (bone < 0) return;
			const V3 rest = b.rest[v[0]] * bc.x + b.rest[v[1]] * bc.y + b.rest[v[2]] * bc.z;
			RealBloodAPI::Scar sc;
			sc.kind = std::uint8_t(kind);
			const V3 p = P3(si->skinData->boneData[bone].skinToBone * N3(rest));
			const V3 ax = P3(si->bones[bone]->world.rotate.Transpose() * N3(a_axisWorld));
			std::memcpy(sc.pos, &p, 12);
			std::memcpy(sc.axis, &ax, 12);
			sc.length = length;
			sc.width = width;
			sc.seed = std::uint32_t(b.rng() * 1e6f) * 2654435761u | 1u;
			std::strncpy(sc.bone, si->bones[bone]->name.c_str(), sizeof(sc.bone) - 1);
			if (g_taken.size() > 256)
				std::erase_if(g_taken, [](auto& e) { return e.second.empty() || g_time - e.second.back().t > 600.f; });
			auto& list = g_taken[a->GetFormID()];
			std::erase_if(list, [](const TakenWound& w) { return g_time - w.t > 600.f; });
			if (!FitTaken(a, b, tri, sc, list)) return;
			if (list.size() >= 24) list.erase(list.begin());
			list.push_back({ sc, g_time });
		}

		// one scar on one piece: its line walked along the rest pose. False: this piece doesn't have that spot.
		bool PlaceScar(Body& b, const std::vector<V3>& nrm, const RealBloodAPI::Scar& sc, Scars::Shape& out)
		{
			auto* si = b.geom->GetGeometryRuntimeData().skinInstance.get();
			if (!si || !si->skinData || !si->bones) return false;
			const bool face = (sc.flags & RealBloodAPI::kFace) != 0;
			std::int32_t bone = -1;
			for (std::uint32_t i = 0; i < b.nBones && bone < 0; ++i)
				if (auto* n = si->bones[i]; n && n->name.c_str() && std::string_view(n->name.c_str()) == (face ? "NPC Head [Head]" : sc.bone)) bone = std::int32_t(i);
			if (bone < 0) return false;
			const RE::NiTransform toRest = si->skinData->boneData[bone].skinToBone.Invert();
			const Scars::Skin sk{ b.rest, b.mesh.idx, b.uv, nrm };
			out.kind = sc.kind;
			out.seed = sc.seed;
			out.width = std::clamp(sc.width, 0.1f, 14.f);
			const bool line = (sc.kind == RealBloodAPI::kCut || sc.kind == RealBloodAPI::kSplit) && sc.length > 0.3f;
			const float half = std::min(sc.length, 24.f) * 0.5f;
			const int   steps = line ? std::clamp(int(half / 0.5f), 4, 16) : 0;
			if (face) {
				const V3 j = P3(toRest.translate);
				V3 ax{ sc.axis[0], 0.f, sc.axis[1] };
				ax = len(ax) > 1e-3f ? norm(ax) : V3{ 0, 0, 1 };
				for (int i = -steps; i <= steps; ++i) {
					const V3 at = j + V3{ sc.pos[0], 0.f, sc.pos[1] } + ax * (steps ? half * float(i) / float(steps) : 0.f);
					V3 p, n;
					if (Scars::FrontPoint(sk, at.x, at.z, p, n)) { out.line.push_back(p); out.lineN.push_back(n); }
				}
				return !out.line.empty();
			}
			const V3 at = P3(toRest * RE::NiPoint3{ sc.pos[0], sc.pos[1], sc.pos[2] });
			std::int32_t t0; V3 b0;
			if (NearestRest(b, at, 4.f, t0, b0) > 4.f || t0 < 0) return false;   // (a wound through an armour lies a little off the skin)
			auto point = [&](std::int32_t t, const V3& bc) { return b.rest[b.mesh.idx[t * 3]] * bc.x + b.rest[b.mesh.idx[t * 3 + 1]] * bc.y + b.rest[b.mesh.idx[t * 3 + 2]] * bc.z; };
			auto normal = [&](std::int32_t t, const V3& bc) { return norm(nrm[b.mesh.idx[t * 3]] * bc.x + nrm[b.mesh.idx[t * 3 + 1]] * bc.y + nrm[b.mesh.idx[t * 3 + 2]] * bc.z); };
			// the skin under or over that point, not the rim of the piece next to it (a hand's scar at the body's wrist)
			if (const V3 off = at - point(t0, b0); len(off) > 0.6f && std::fabs(dot(norm(off), normal(t0, b0))) < 0.75f) return false;
			std::vector<V3> P[2], N[2];
			V3 axis = P3(toRest.rotate * RE::NiPoint3{ sc.axis[0], sc.axis[1], sc.axis[2] });
			if (len(axis) < 1e-3f) axis = V3{ 1, 0, 0 };
			Rng rng;
			rng.s = sc.seed | 1u;
			const float bend = (rng() < 0.5f ? -1.f : 1.f) * (0.01f + rng() * 0.02f);
			for (int side = 0; side < 2; ++side) {
				V3 p = point(t0, b0), n = normal(t0, b0), head = axis * (side ? -1.f : 1.f);
				for (int i = 0; i < steps; ++i) {
					head = Rodrigues(head, n, side ? -bend : bend);
					V3 dir = head - n * dot(head, n);
					if (len(dir) < 1e-3f) break;
					head = norm(dir);
					std::int32_t t; V3 bc;
					const float st = half / float(steps);
					if (NearestRest(b, p + head * st, st + 1.f, t, bc) > st + 1.f || t < 0) break;   // the piece ends here
					const V3 q = point(t, bc);
					if (len(q - p) < st * 0.2f) break;
					p = q;
					n = normal(t, bc);
					P[side].push_back(p);
					N[side].push_back(n);
				}
			}
			out.line.assign(P[1].rbegin(), P[1].rend());
			out.lineN.assign(N[1].rbegin(), N[1].rend());
			out.line.push_back(point(t0, b0));
			out.lineN.push_back(normal(t0, b0));
			out.line.insert(out.line.end(), P[0].begin(), P[0].end());
			out.lineN.insert(out.lineN.end(), N[0].begin(), N[0].end());
			return true;
		}

		// into the piece's layer (called once it has one)
		void PaintScars(Body& b)
		{
			auto* sh = b.sheet.get();
			if (!sh || b.pendingScars.empty()) return;
			const auto t0 = std::chrono::steady_clock::now();
			auto* prop = netimmerse_cast<RE::BSLightingShaderProperty*>(b.geom->GetGeometryRuntimeData().properties[RE::BSGeometry::States::kEffect].get());
			const auto nrm = Scars::SmoothNormals(b.rest, b.mesh.idx, b.mesh.weld);
			const Scars::Skin sk{ b.rest, b.mesh.idx, b.uv, nrm };
			V3 tint{ 0.55f, 0.51f, 0.48f };
			auto* ref = b.geom->GetUserData();
			auto* a = ref ? ref->As<RE::Actor>() : nullptr;
			if (auto* base = a ? a->GetActorBase() : nullptr) {
				const auto& c = base->bodyTintColor;
				if (int(c.red) + c.green + c.blue > 30) tint = { c.red / 255.f, c.green / 255.f, c.blue / 255.f };
			}
			const auto look = Scars::LookFor(tint, s.scarStrength);
			Scars::Canvas cv;
			cv.n = kSheetN;
			cv.rgba = sh->rgba.data();
			cv.nm = sh->nrm.empty() ? nullptr : sh->nrm.data();
			cv.modelSpace = prop && prop->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kModelSpaceNormals);
			cv.flipGreen = s.flipGreen;
			// (the player's and companions' layers fade: their scars' texels are marked to be left alone)
			if (BloodFades(a)) {
				if (sh->keep.empty()) sh->keep.assign(std::size_t(kSheetN) * kSheetN, 0);
				cv.keep = sh->keep.data();
			}
			// (an upload that only carries scars is not fresh blood: it starts no fade)
			const bool wasClean = sh->dx1 < sh->dx0 && sh->wx1 < sh->wx0 && sh->nx1 < sh->nx0;
			std::size_t texels = 0;
			for (auto& sc : b.pendingScars) texels += Scars::Paint(sk, sc, look, cv);
			if (wasClean && cv.x1 >= cv.x0) sh->scarDirty = true;
			if (cv.x1 >= cv.x0) {
				sh->dx0 = std::min(sh->dx0, cv.x0); sh->dy0 = std::min(sh->dy0, cv.y0);
				sh->dx1 = std::max(sh->dx1, cv.x1); sh->dy1 = std::max(sh->dy1, cv.y1);
				if (cv.nm) {
					sh->nx0 = std::min(sh->nx0, cv.x0); sh->ny0 = std::min(sh->ny0, cv.y0);
					sh->nx1 = std::max(sh->nx1, cv.x1); sh->ny1 = std::max(sh->ny1, cv.y1);
				}
			}
			spdlog::info("scars: {} on '{}' of {} ({} texels, {:.1f} ms, skin tone {:.2f} {:.2f} {:.2f}, {} normals)", b.pendingScars.size(), b.geom->name.c_str(),
				a ? a->GetName() : "?", texels, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
				tint.x, tint.y, tint.z, cv.modelSpace ? "model space" : "tangent space");
			sh->scarsDone = b.scarsWanted;
			b.pendingScars.clear();
		}

		// skin that can carry a scar: the face, body, hands and feet of any body mod (some keep their skin textures
		// outside actors\character, so the skin shaders count too), never the mouth, eyes or hair
		bool ScarSkin(RE::BSTriShape* t, int feat)
		{
			for (auto* no : { "mouth", "eye", "brow", "lash", "teeth", "tongue", "hair", "beard" })
				if (HasText(t->name.c_str(), no)) return false;
			if (IsSkinPiece(t)) return true;
			if (feat != 4 && feat != 5) return false;
			auto* lsp = netimmerse_cast<RE::BSLightingShaderProperty*>(t->GetGeometryRuntimeData().properties[RE::BSGeometry::States::kEffect].get());
			auto* mat = lsp ? static_cast<RE::BSLightingShaderMaterialBase*>(lsp->material) : nullptr;
			const char* d = mat && mat->textureSet ? mat->textureSet->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse) : nullptr;
			for (auto* no : { "mouth", "eye", "brow", "lash", "teeth", "tongue", "hair", "beard" })
				if (HasText(d, no)) return false;
			return true;
		}

		// one piece of one person at a time: does it need its scars?
		void StepScars()
		{
			if (!s.scars || !s.redSheet || g_scars.empty() || FrameLeft() < 2.5) return;
			// (fresh blood comes first: scars leave some layer slots free)
			// (or can take one from a quiet piece without scars)
			if (std::count(g_slotUsed.begin(), g_slotUsed.end(), true) + 6 > std::ptrdiff_t(g_slotUsed.size()) &&
				std::none_of(g_frozen.begin(), g_frozen.end(), [](auto& f) { return f.second.sheet && f.second.sheet->scarsDone == 0; })) {
				static float said = -100.f;
				if (g_time - said > 30.f) { said = g_time; Dbg("scars: few layer slots left - waiting"); }
				return;
			}
			auto* pc = RE::PlayerCharacter::GetSingleton();
			for (auto& [id, set] : g_scars) {
				if (g_time < set.next || set.scars.empty()) continue;
				set.next = g_time + 0.5f;
				auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
				auto* root = a && !a->IsDisabled() && !a->IsDeleted() ? a->Get3D(false) : nullptr;
				if (!root || !pc || len(P3(a->GetPosition()) - P3(pc->GetPosition())) > 4000.f) continue;
				const auto want = std::uint32_t(set.scars.size());
				std::unordered_set<const void*> seen;
				bool worked = false;
				for (auto& pcs : std::vector<Piece>(PiecesOf(root))) {
					auto* t = pcs.t.get();
					if (!t->parent || !ScarSkin(t, pcs.feat)) continue;
					seen.insert(t);
					if (worked) continue;
					const Sheet* sh = nullptr;
					auto it = g_bodies.find(t);
					if (it != g_bodies.end()) {
						if (!it->second->pendingScars.empty() || it->second->sheetFailed) continue;
						sh = it->second->sheet.get();
					} else if (auto fz = g_frozen.find(t); fz != g_frozen.end())
						sh = fz->second.sheet.get();
					if (sh && sh->scarsDone >= want) continue;
					const std::uint32_t from = sh ? sh->scarsDone : 0;
					if (auto n = set.none.find(t); n != set.none.end() && n->second >= want && from == 0) continue;
					g_scarRead = true;
					Body* b = GetBody(t, false, true);
					g_scarRead = false;
					if (!b || !b->uvOK || b->rest.empty()) continue;
					worked = true;
					const auto nrm = Scars::SmoothNormals(b->rest, b->mesh.idx, b->mesh.weld);
					const bool head = pcs.feat == 4;
					for (std::uint32_t i = from; i < want; ++i) {
						const auto& sc = set.scars[i];
						if ((sc.flags & RealBloodAPI::kFace) && !head) continue;
						Scars::Shape shape;
						if (PlaceScar(*b, nrm, sc, shape)) b->pendingScars.push_back(std::move(shape));
					}
					if (b->pendingScars.empty()) {
						set.none[t] = want;
						if (b->sheet) b->sheet->scarsDone = want;
					} else {
						b->scarsWanted = want;
						b->wantSheet = true;
						b->idle = 0.f;
						set.told = true;
					}
				}
				std::erase_if(set.none, [&](auto& e) { return !seen.contains(e.first); });
				if (worked) { set.next = g_time + 0.05f; return; }
			}
		}
