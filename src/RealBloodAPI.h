// Real Blood for other SKSE plugins: read the wounds a person has just taken, and give a person healed scars.
//
// Copy this file into your plugin. The functions are plain exports of RealBlood.dll (GetModuleHandle +
// GetProcAddress); call them on the main thread. Everything is by value, nothing is kept.
// Who has which scars is yours to remember (in your own co-save): Real Blood forgets when the game closes.
#pragma once
#include <cstdint>

namespace RealBloodAPI
{
	constexpr std::uint32_t kVersion = 1;

	enum Kind : std::uint8_t
	{
		kCut = 0,    // a healed slash: a raised pale line
		kHole = 1,   // an arrow or a stab: a small puckered ring
		kSplit = 2,  // split skin (a blunt hit, a punch): short and thick
		kBurn = 3,   // a patch of burned skin
	};
	enum Flags : std::uint8_t
	{
		kFace = 1,   // placed on the front of the face: pos = (right, up, unused) in game units from the head joint,
		             // axis = (right, up, unused); bone is not used
	};

	// Where: a point and a direction in the space of a skeleton bone, so it fits any body on that skeleton.
	struct Scar
	{
		std::uint8_t  kind = kCut;
		std::uint8_t  flags = 0;
		std::uint16_t pad = 0;
		std::uint32_t seed = 1;     // its exact shape: the same seed always gives the same scar
		float         pos[3]{};
		float         axis[3]{};    // the way a cut runs
		float         length = 0.f; // game units (a unit is 1.43 cm)
		float         width = 0.f;
		char          bone[48]{};   // "NPC Spine2 [Spn2]"
	};
	static_assert(sizeof(Scar) == 88);

	// "RealBlood_ApiVersion"
	using ApiVersion_t = std::uint32_t (*)();
	// "RealBlood_GetWounds": the wounds this actor (form ID) took in the last ten minutes, as the scars they would
	// leave, newest first. Returns how many were written.
	using GetWounds_t = std::uint32_t (*)(std::uint32_t a_actor, Scar* a_out, std::uint32_t a_max);
	// "RealBlood_SetScars": from now on this actor shows these scars (0 = none are added any more). Scars added at
	// the end of the list are painted on at once; ones already painted stay until the actor's body is loaded again.
	using SetScars_t = void (*)(std::uint32_t a_actor, const Scar* a_scars, std::uint32_t a_count);
	// "RealBlood_ClearScars": forget everybody's scars and wounds (a save is being loaded)
	using ClearScars_t = void (*)();
}
