// Draws healed scars (src/ScarPaint.h) on a dumped body (bDumpGore) and renders it to PPM files, without the game.
//   scar_offline <dump.bin> <out prefix> [skin tone 0-1]
#include "../../src/ScarPaint.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
using namespace RB::Scars;
int main(int argc, char** argv)
{
	if (argc < 3) return 1;
	std::ifstream f(argv[1], std::ios::binary);
	std::vector<char> d((std::istreambuf_iterator<char>(f)), {});
	const float tone = argc > 3 ? std::stof(argv[3]) : 0.6f;
	std::uint32_t h[5];
	if (d.size() < 20) return 1;
	std::memcpy(h, d.data(), 20);
	const std::size_t nv = h[2], nt = h[3];
	std::vector<V3> rest(nv);
	std::vector<std::uint32_t> idx(nt * 3), weld(nv);
	std::memcpy(rest.data(), d.data() + 20, nv * 12);
	std::memcpy(idx.data(), d.data() + 20 + nv * (12 + 12 + 8 + 16), nt * 12);
	std::unordered_map<std::uint64_t, std::uint32_t> wm;
	for (std::uint32_t v = 0; v < nv; ++v) {
		auto q = [](float x) { return std::uint64_t(std::int64_t(std::lround(x * 200.f)) & 0x1FFFFF); };
		weld[v] = wm.try_emplace(q(rest[v].x) | q(rest[v].y) << 21 | q(rest[v].z) << 42, v).first->second;
	}
	auto nrm = SmoothNormals(rest, idx, weld);
	// the dump has no texture coordinates: a flat projection of the front
	V3 lo{ 1e9f, 1e9f, 1e9f }, hi{ -1e9f, -1e9f, -1e9f };
	for (auto& p : rest) { lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) }; hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) }; }
	Canvas cv;
	const float S = 34.f, X0 = -17.f, Z0 = std::max(lo.z, hi.z - 33.f);   // (the head and the chest, 30 texels a unit)
	std::vector<std::array<float, 2>> uv(nv);
	for (std::size_t v = 0; v < nv; ++v) uv[v] = { (rest[v].x - X0) / S, 1.f - (rest[v].z - Z0) / S };
	// only the triangles facing us
	std::vector<std::uint32_t> front;
	for (std::size_t t = 0; t < idx.size(); t += 3) {
		const V3 n = cross(rest[idx[t + 1]] - rest[idx[t]], rest[idx[t + 2]] - rest[idx[t]]);
		bool in = true;
		for (int k = 0; k < 3; ++k) in = in && uv[idx[t + k]][0] > 0.f && uv[idx[t + k]][0] < 1.f && uv[idx[t + k]][1] > 0.f && uv[idx[t + k]][1] < 1.f;
		if (n.y > 0.f && in) front.insert(front.end(), { idx[t], idx[t + 1], idx[t + 2] });
	}
	std::vector<std::uint8_t> rgba(1024 * 1024 * 4, 0), nm(1024 * 1024 * 4, 128);
	cv.rgba = rgba.data(); cv.nm = nm.data();
	const Skin sk{ rest, front, uv, nrm };
	const V3   tint{ tone, tone * 0.93f, tone * 0.88f };
	const Look lk = LookFor(tint, 1.f);
	// the head joint (the bones follow the triangles)
	V3 head{};
	std::size_t bo = 20 + nv * (12 + 12 + 8 + 16) + nt * 12;
	for (std::uint32_t i = 0; i < h[4]; ++i, bo += 80)
		if (std::strncmp(d.data() + bo, "NPC Head", 8) == 0) std::memcpy(&head, d.data() + bo + 64, 12);
	std::printf("head joint %.1f %.1f %.1f, top of the head %.1f\n", head.x, head.y, head.z, hi.z);
	struct S2 { int kind; std::uint32_t seed; float x, z, ang, L, w; };   // from the head joint, as RealBloodAPI::kFace scars
	const int set = argc > 4 ? std::atoi(argv[4]) : 0;
	const std::vector<S2> sets[] = {
		{ { 0, 9, -2.6f, 2.6f, 1.75f, 6.5f, 0.42f }, { 2, 6, 2.6f, 5.4f, 0.35f, 2.2f, 0.5f }, { 1, 5, 3.6f, 0.2f, 0, 0, 1.1f }, { 0, 24, 0, -16, 0.5f, 12, 0.6f } },
		{ { 3, 4, 3.4f, 0.6f, 0, 0, 5.5f }, { 0, 77, -2.8f, -0.4f, 0.55f, 4.5f, 0.38f }, { 0, 31, 0.f, 2.4f, 0.12f, 5.5f, 0.38f }, { 1, 9, 2, -18, 0, 0, 1.5f } },
		{ { 0, 13, 1.7f, -2.9f, 1.35f, 3.4f, 0.4f }, { 3, 11, -3.4f, 3.6f, 0, 0, 6.f }, { 0, 48, 3.2f, 3.0f, 1.4f, 6.f, 0.4f }, { 3, 12, 2, -18, 0, 0, 6.f } } };
	for (auto& c : sets[set % 3]) {
		Shape sh;
		sh.kind = c.kind; sh.seed = c.seed; sh.width = c.w;
		const int n = c.L > 0 ? 17 : 1;
		for (int i = 0; i < n; ++i) {
			const float t = n > 1 ? (float(i) / (n - 1) - 0.5f) * c.L : 0.f;
			V3 p, q;
			if (FrontPoint(sk, head.x + c.x + std::cos(c.ang) * t, head.z + c.z + std::sin(c.ang) * t, p, q)) { sh.line.push_back(p); sh.lineN.push_back(q); }
		}
		std::printf("kind %d: %zu points, %zu texels\n", c.kind, sh.line.size(), Paint(sk, sh, lk, cv));
	}
	// render: the flat projection itself, lit from the upper left
	std::vector<float> zb(1024 * 1024, -1e9f);
	std::vector<std::uint8_t> img(1024 * 1024 * 3, 40);
	auto soft = [](float raw, float t) { return raw * raw + 2.f * t * raw - 2.f * t * raw * raw; };
	const V3 skin{ soft(0.8f, tint.x), soft(0.62f, tint.y), soft(0.53f, tint.z) }, L = norm(V3{ -0.6f, 0.65f, 0.45f });
	for (std::size_t t = 0; t < front.size(); t += 3) {
		const auto i0 = front[t], i1 = front[t + 1], i2 = front[t + 2];
		const float ax = uv[i0][0] * 1024, ay = uv[i0][1] * 1024, bx = uv[i1][0] * 1024, by = uv[i1][1] * 1024, cx = uv[i2][0] * 1024, cy = uv[i2][1] * 1024;
		const float det = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
		if (std::fabs(det) < 1e-6f) continue;
		for (int y = std::max(0, int(std::min({ ay, by, cy }))); y <= std::min(1023, int(std::max({ ay, by, cy })) + 1); ++y)
			for (int x = std::max(0, int(std::min({ ax, bx, cx }))); x <= std::min(1023, int(std::max({ ax, bx, cx })) + 1); ++x) {
				const float px = x + .5f - ax, py = y + .5f - ay, wb = (px * (cy - ay) - (cx - ax) * py) / det, wc = ((bx - ax) * py - px * (by - ay)) / det, wa = 1 - wb - wc;
				if (wa < -1e-4f || wb < -1e-4f || wc < -1e-4f) continue;
				const float dep = rest[i0].y * wa + rest[i1].y * wb + rest[i2].y * wc;
				const std::size_t k = std::size_t(y) * 1024 + x;
				if (dep < zb[k]) continue;
				zb[k] = dep;
				const V3 n = norm(nrm[i0] * wa + nrm[i1] * wb + nrm[i2] * wc);
				auto lit = [&](const V3& m) { return 0.35f + 0.75f * std::max(0.f, dot(m, L)); };
				const float a = rgba[k * 4 + 3] / 255.f, l0 = lit(n);
				const V3 sn = norm(V3{ nm[k * 4] / 127.5f - 1, nm[k * 4 + 2] / 127.5f - 1, nm[k * 4 + 1] / 127.5f - 1 });
				const float l1 = a > 0.f ? lit(sn) : l0;
				const float s3[3] = { skin.x, skin.y, skin.z };
				for (int c = 0; c < 3; ++c) img[k * 3 + c] = std::uint8_t(std::clamp((s3[c] * l0 * (1 - a) + rgba[k * 4 + c] / 255.f * l1 * a) * 255.f, 0.f, 255.f));
			}
	}
	std::ofstream o(std::string(argv[2]) + ".ppm", std::ios::binary);
	o << "P6\n1024 1024\n255\n";
	o.write(reinterpret_cast<const char*>(img.data()), std::streamsize(img.size()));
	return 0;
}
