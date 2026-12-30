// ================= the player's own blood: where it comes from and how it goes away =================
// Part of Bodies.cpp, included after LastingScars.inl.
//
// Until 0.9.40 the blood on the player stayed until the player's 3D was rebuilt (a new worldspace, a reload), which
// is never on a walk from room to room. Every wound of their own added runs, pulsing gushes and, at 15-25% of the
// hits, an artery that sprayed for seconds over their own legs; players spent most of the game red. Now:
// - someone else's blood lands on the player and companions only from fSplashRange (from where it left that body)
// - their arteries open fArteryChancePlayer as often
// - their blood layers fade: fBloodFadeDelay seconds after the last fresh blood, over fBloodFadeTime seconds; rain
//   outdoors washes fRainWash times faster, wading 8 times, swimming at once. Scars are kept (their texels are marked
//   in Sheet::keep and never faded); once a layer has faded, it is dropped, and Scars.inl paints the scars on a new one
// - iCleanKey washes the player (and companions) now; Shift + iCleanKey keeps the player clean, or not (bPlayerBlood)
// - a load door or another worldspace washes them (bCleanOnNewArea)

		std::atomic<bool> g_askClean{ false }, g_askToggle{ false };

		RE::Actor* ActorOfPiece(RE::NiAVObject* a_piece)
		{
			for (auto* o = a_piece; o; o = o->parent)
				if (auto* ref = o->GetUserData()) return ref->As<RE::Actor>();
			return nullptr;
		}

		bool KeptClean(RE::BSTriShape* tri)
		{
			if (!g_keepClean || !tri) return false;
			auto* a = ActorOfPiece(tri);
			return a && a->IsPlayerRef();
		}

		bool SplashTooFar(RE::BSTriShape* a_piece, std::uint32_t a_owner, const V3& a_from, const V3& a_at)
		{
			if (len(a_at - a_from) <= s.splashRange) return false;
			auto* a = ActorOfPiece(a_piece);
			return a && a->GetFormID() != a_owner && BloodFades(a);
		}

		// one piece: its blood layer and its simulation go (its scars come back on a new layer within a second)
		bool CleanPiece(RE::BSTriShape* t)
		{
			bool any = false;
			if (auto it = g_bodies.find(t); it != g_bodies.end()) {
				KeepRestGrid(*it->second);
				g_bodies.erase(it);
				any = true;
			}
			if (auto f = g_frozen.find(t); f != g_frozen.end()) {
				g_frozen.erase(f);
				any = true;
			}
			if (any) std::erase_if(g_pulses, [&](const Pulse& p) { return p.geom == t; });
			return any;
		}

		int CleanActor(RE::Actor* a, const char* a_why)
		{
			if (!a) return 0;
			std::vector<RE::BSTriShape*> mine;
			for (auto& [k, b] : g_bodies) if (k && ActorOfPiece(k) == a) mine.push_back(k);
			for (auto& [k, f] : g_frozen) if (k && ActorOfPiece(k) == a) mine.push_back(k);
			int n = 0;
			for (auto* t : mine) n += CleanPiece(t) ? 1 : 0;
			if (n) spdlog::info("player blood: {} washed ({} blood layers, {})", a->GetName(), n, a_why);
			return n;
		}

		// the player, and with bFadeCompanions the companions near them
		void CleanParty(RE::PlayerCharacter* pc, const char* a_why)
		{
			CleanActor(pc, a_why);
			if (!s.fadeCompanions) return;
			if (auto* pl = RE::ProcessLists::GetSingleton())
				for (auto& h : pl->highActorHandles)
					if (auto a = h.get(); a && BloodFades(a.get()) && !a->IsPlayerRef()) CleanActor(a.get(), a_why);
		}

		// a pass of a fade over some rows of a layer: blood (and wound depth) multiplied down, scars left alone
		void FadeRows(Sheet& sh, int a_rows)
		{
			if (sh.passRow < 0 || sh.ux1 < sh.ux0) { sh.passRow = -1; return; }
			const int y0 = std::max(sh.passRow, sh.uy0), y1 = std::min(sh.uy1, y0 + a_rows - 1);
			const int x0 = sh.ux0, x1 = sh.ux1;
			const int m = std::clamp(int(sh.passM * 256.f + 0.5f), 0, 256);
			const bool hasN = !sh.nrm.empty(), hasW = !sh.wnd.empty(), hasK = !sh.keep.empty();
			auto toward = [m](std::uint8_t v, int d) { return std::uint8_t(d + (((int(v) - d) * m) >> 8)); };
			for (int y = y0; y <= y1; ++y)
				for (int x = x0; x <= x1; ++x) {
					const std::size_t i = std::size_t(y) * kSheetN + x;
					if (hasK && sh.keep[i]) continue;
					auto* q = &sh.rgba[i * 4];
					q[3] = std::uint8_t((int(q[3]) * m) >> 8);
					if (hasN) {
						auto* n = &sh.nrm[i * 4];
						n[0] = toward(n[0], 128); n[1] = toward(n[1], 128); n[2] = toward(n[2], 255); n[3] = toward(n[3], 110);
					}
					if (hasW) { auto* w = &sh.wnd[i * 4]; w[3] = std::uint8_t((int(w[3]) * m) >> 8); }
				}
			// (fresh blood this frame already made the layer dirty: then the upload still counts as fresh)
			if (sh.dx1 < sh.dx0 && sh.wx1 < sh.wx0 && sh.nx1 < sh.nx0) sh.fadeDirty = true;
			sh.dx0 = std::min(sh.dx0, x0); sh.dy0 = std::min(sh.dy0, y0); sh.dx1 = std::max(sh.dx1, x1); sh.dy1 = std::max(sh.dy1, y1);
			if (hasN) { sh.nx0 = std::min(sh.nx0, x0); sh.ny0 = std::min(sh.ny0, y0); sh.nx1 = std::max(sh.nx1, x1); sh.ny1 = std::max(sh.ny1, y1); }
			if (hasW && sh.wtex) { sh.wx0 = std::min(sh.wx0, x0); sh.wy0 = std::min(sh.wy0, y0); sh.wx1 = std::max(sh.wx1, x1); sh.wy1 = std::max(sh.wy1, y1); }
			sh.passRow = y1 + 1 > sh.uy1 ? -1 : y1 + 1;
			UploadSheetOf(&sh);
		}

		void StepPlayerBlood(float a_dt)
		{
			auto* pc = RE::PlayerCharacter::GetSingleton();
			if (!pc || !pc->Get3D(false)) return;

			// ---- the key ----
			if (g_askToggle.exchange(false)) {
				g_keepClean = !g_keepClean;
				if (g_keepClean) CleanActor(pc, "kept clean from now on");
				spdlog::info("player blood: the player is {}", g_keepClean ? "kept clean (Shift + clean key again: blood lands on them again)" : "bloodied again");
				RE::DebugNotification(g_keepClean ? "Real Blood: you stay clean" : "Real Blood: blood lands on you again");
			}
			if (g_askClean.exchange(false)) {
				CleanParty(pc, "clean key");
				RE::DebugNotification("Real Blood: blood washed off");
			}

			// ---- a new area: through a load door (interiors are a cell each) or into another worldspace ----
			{
				static const void* lastArea = nullptr;
				auto* cell = pc->GetParentCell();
				const void* area = cell ? (cell->IsInteriorCell() ? static_cast<const void*>(cell) : static_cast<const void*>(pc->GetWorldspace())) : nullptr;
				if (area && area != lastArea) {
					if (lastArea && s.cleanOnNewArea) CleanParty(pc, "a new area");
					lastArea = area;
				}
			}

			// ---- fading: looked at twice a second ----
			static float acc = 0.f, next = 0.f;
			acc += a_dt;
			if (g_time >= next || g_time + 1.f < next) {
				const float step = std::min(acc, 2.f);
				acc = 0.f;
				next = g_time + 0.5f;
				auto* sky = RE::Sky::GetSingleton();
				auto* cell = pc->GetParentCell();
				const bool rain = s.rainWash > 1.f && sky && cell && !cell->IsInteriorCell() && sky->IsRaining();
				struct Wet { float mult = 1.f; bool swim = false; };
				std::unordered_map<RE::Actor*, Wet> wet;
				auto wetOf = [&](RE::Actor* a) -> Wet& {
					auto [it, fresh] = wet.try_emplace(a);
					if (fresh) {
						Wet& w = it->second;
						if (rain) w.mult = s.rainWash;
						if (s.washInWater) {
							const float depth = a->GetWaterHeight() - a->GetPositionZ();
							w.swim = depth > 90.f || (a->AsActorState() && a->AsActorState()->IsSwimming());
							if (depth > 15.f) w.mult = std::max(w.mult, 8.f);
						}
					}
					return it->second;
				};
				std::vector<RE::BSTriShape*> drop;
				std::vector<RE::Actor*>      swim;
				auto look = [&](RE::BSTriShape* g, Sheet* sh) {
					if (!g || !sh || sh->bloodAt < 0.f) return;   // (a layer of scars only: nothing to fade)
					auto* a = ActorOfPiece(g);
					if (!BloodFades(a)) return;
					const Wet& w = wetOf(a);
					if (w.swim) { if (std::find(swim.begin(), swim.end(), a) == swim.end()) swim.push_back(a); return; }
					const bool washing = w.mult > 1.f;
					if (!washing && (s.fadeTime <= 0.f || g_time - sh->bloodAt < s.fadeDelay)) return;
					const float T = s.fadeTime > 0.f ? s.fadeTime : 240.f;
					sh->faded = std::min(1.f, sh->faded + step * w.mult / std::max(T, 1.f));
					if (sh->passRow >= 0) return;
					if (sh->faded >= 0.95f) drop.push_back(g);   // all but gone: the layer goes (its scars come back on a new one)
					else if (sh->faded - sh->applied >= 1.f / 16.f) {
						sh->passM = (1.f - sh->faded) / std::max(1e-3f, 1.f - sh->applied);
						sh->applied = sh->faded;
						sh->passRow = sh->uy0;
					}
				};
				for (auto& [k, b] : g_bodies) look(k, b->sheet.get());
				for (auto& [k, f] : g_frozen) look(k, f.sheet.get());
				for (auto* g : drop) CleanPiece(g);
				if (!drop.empty()) Dbg("player blood: {} faded blood layer(s) dropped", drop.size());
				for (auto* a : swim) CleanActor(a, "swimming");
			}

			// ---- the passes under way: some rows a frame ----
			int rows = FrameLeft() > 1.0 ? 64 : 16;
			auto work = [&](Sheet* sh) {
				if (!sh || sh->passRow < 0 || rows <= 0) return;
				const int r = std::min(rows, sh->uy1 - sh->passRow + 1);
				FadeRows(*sh, r);
				rows -= std::max(r, 1);
			};
			for (auto& [k, b] : g_bodies) work(b->sheet.get());
			for (auto& [k, f] : g_frozen) work(f.sheet.get());
		}

		struct CleanKeySink : RE::BSTEventSink<RE::InputEvent*>
		{
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_ev, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				static bool shift = false;
				if (!a_ev || !s.cleanKey) return RE::BSEventNotifyControl::kContinue;
				for (auto* e = *a_ev; e; e = e->next) {
					auto* b = e->AsButtonEvent();
					if (!b || b->GetDevice() != RE::INPUT_DEVICE::kKeyboard) continue;
					const auto id = b->GetIDCode();
					if (id == 0x2A || id == 0x36) { shift = b->IsPressed(); continue; }
					if (id != s.cleanKey || !b->IsDown()) continue;
					auto* ui = RE::UI::GetSingleton();
					if (ui && (ui->GameIsPaused() || ui->IsMenuOpen(RE::Console::MENU_NAME))) continue;
					(shift ? g_askToggle : g_askClean) = true;
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		void InstallCleanKey()
		{
			static CleanKeySink sink;
			static bool done = false;
			if (done) return;
			if (auto* m = RE::BSInputDeviceManager::GetSingleton()) {
				m->AddEventSink<RE::InputEvent*>(&sink);
				done = true;
				spdlog::info("player blood: key {} washes the blood off, Shift + it keeps the player clean (now {}); fades after {:.0f} s over {:.0f} s; "
							 "others' blood lands from {:.0f} units; a new area cleans: {}",
					s.cleanKey, g_keepClean ? "on" : "off", s.fadeDelay, s.fadeTime, s.splashRange, s.cleanOnNewArea ? "yes" : "no");
			}
		}
