#pragma once
// The two CommonLib versions Real Blood builds against name a few engine members differently: the vendored 3.7.0 (Skyrim
// 1.6) and the 8.x used for Skyrim VR (RB_VR in CMakeLists.txt). Everything that differs is wrapped here.
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

// (windows.h, which some headers bring in)
#undef near
#undef far

namespace RB::Compat
{
#ifdef RB_VR
	inline constexpr bool kVR = true;
#else
	inline constexpr bool kVR = false;
#endif

	// the games the hooks and addresses below are known for
	inline bool Supported()
	{
#ifdef RB_VR
		return REL::Module::get().version() == REL::Version{ 1, 4, 15, 0 };
#else
		return REL::Module::IsAE();
#endif
	}
	// an address: its 1.6 address library ID, and its offset in SkyrimVR.exe 1.4.15 (the VR address library has no 1.6 IDs)
	inline std::uintptr_t At([[maybe_unused]] std::uint64_t a_ae, [[maybe_unused]] std::uintptr_t a_vr)
	{
#ifdef RB_VR
		return REL::Module::get().base() + a_vr;
#else
		return REL::ID(a_ae).address();
#endif
	}
	constexpr std::size_t Pick(std::size_t a_ae, std::size_t a_vr) { return kVR ? a_vr : a_ae; }

	inline bool InCombat(RE::Actor* a_actor)
	{
#ifdef RB_VR
		// VR has two more virtuals before this one (0xE3 in 1.6). CommonLib's VR-only Actor declares just one of them, so a
		// plain call of any Actor virtual from 0xA5 up may land one slot short: call by slot
		using fn_t = bool (*)(const RE::Actor*);
		return (*reinterpret_cast<fn_t* const*>(a_actor))[0xE5](a_actor);
#else
		return a_actor->IsInCombat();
#endif
	}

	// does the player fight with the first person arms? In VR they always do (the weapon in their hand), and the camera is
	// in a state of its own there, never in "first person"; only VR's rare third person views are not
	inline bool FirstPerson(RE::PlayerCamera* a_cam)
	{
#ifdef RB_VR
		return a_cam && !a_cam->IsInThirdPerson();
#else
		return a_cam && a_cam->IsInFirstPerson();
#endif
	}

	// the piece's shader and alpha properties
	template <class RD>
	RE::NiProperty* ShaderProp(RD& a_rd)
	{
		if constexpr (requires { a_rd.shaderProperty; }) return a_rd.shaderProperty.get();
		else return a_rd.properties[RE::BSGeometry::States::kEffect].get();
	}
	template <class RD>
	RE::NiAlphaProperty* AlphaProp(RD& a_rd)
	{
		if constexpr (requires { a_rd.alphaProperty; }) return a_rd.alphaProperty.get();
		else return netimmerse_cast<RE::NiAlphaProperty*>(a_rd.properties[RE::BSGeometry::States::kProperty].get());
	}
	template <class RD>
	void SetAlphaProp(RD& a_rd, RE::NiAlphaProperty* a_prop)
	{
		if constexpr (requires { a_rd.alphaProperty; }) a_rd.alphaProperty = RE::NiPointer<RE::NiAlphaProperty>(a_prop);
		else a_rd.properties[RE::BSGeometry::States::kProperty] = RE::NiPointer<RE::NiProperty>(a_prop);
	}

	// a body part's "shown" switch
	template <class D>
	auto& PartVisible(D& a_part)
	{
		if constexpr (requires { a_part.visible; }) return a_part.visible;
		else return a_part.editorVisible;
	}

	template <class R = RE::BSGraphics::Renderer>
	auto* RendererData()
	{
		if constexpr (requires { R::GetRendererDataSingleton(); }) return R::GetRendererDataSingleton();
		else return R::GetRendererData();
	}

	template <class F>
	void SetFilter(F& a_filter, std::uint32_t a_value)
	{
		if constexpr (requires { a_filter.filter; }) a_filter.filter = a_value;
		else a_filter = a_value;
	}
}
