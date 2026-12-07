// Support parts ("fixups") of the Unreal adapter. NOT part of the generator (packages/scene-well) and NOT in the Roblox adapter: the generator builds a few
// wooden parts whose free end hangs in the air (the two Hoist rods, the two inclined planks of the Walkway, see docs/ue-port/parity.md). The adapter finds them
// by their features (group, shape, material, size, tilt), never by an index, and appends a few short wooden parts of the same group so that every free end rests on something:
//   Hoist rod, lower end   -> a horizontal bar from the end of the rod to the nearest vertical post (woodDark, like the rod);
//   Hoist rod, upper end   -> a clamp plate on the beam the rod only grazes (wood, like the beam);
//   Walkway plank, top end -> a horizontal tie beam from the end of the plank to the first wall block behind it (woodDark, like the joists).
//   Walkway plank, foot    -> a small plate (as the clamp plate) between the foot and the nearest part it hangs 0.3 stud above.
// Everything works in Roblox space (studs, Y up), on the generator output, before PSConvert / PSLayers, so the ISM buckets, Bake and the tests all see the same extra
// primitives (Bake == ISM). The parity tests compare the generator only and never see them. APSSceneActor::bAddFixups = false gives exactly the Roblox scene.
#pragma once

#include "CoreMinimal.h"
#include "Core/PSScene.h"
#include "Adapter/PSPatches.h"

namespace PSFixups
{
	/** Name given to every added primitive (FPSPrimitive::Name starts with this); IsFixup() looks for it. Manually changeable (tests use IsFixup). */
	inline const TCHAR* const kNamePrefix = TEXT("Fixup");

	/** Number of parts added at the default and on the 27-set grid of the test (the hanging shapes do not depend on the sliders; a plank foot that happens to rest within 0.01 of a joist at another D needs no plate, so the Walkway number can be 3 there, never less than the 2 ties): 2 rods x (bar + clamp plate) on the Hoist; on the Walkway 2 tie beams and 2 foot plates. Test ParametricScenes.Fixups checks it on 30 parameter sets. */
	constexpr int32 kHoistCount = 4, kTieCount = 2, kWalkwayCount = kTieCount + 2, kTotalCount = kHoistCount + kWalkwayCount;

	/** Largest distance (studs) from an end point to another part's box at which the end still counts as resting on it (the tests' touch distance). Manually changeable. */
	constexpr double kSeatTol = 0.01;

	/** What a fixup is. */
	enum class EKind : uint8
	{
		HoistBar,
		HoistCleat,
		WalkwayTie,
		WalkwayFoot
	};

	/** An inclined wooden beam end that rests on nothing (distance to every other part's box > kSeatTol). */
	struct FHangingEnd
	{
		/** Index of the beam in FPSSceneOutput::Prims. */
		int32 Prim = INDEX_NONE;
		/** The end point of the long axis (studs, Roblox space) and whether it is the higher of the two. */
		FVector Point = FVector::ZeroVector;
		bool bUpper = false;
		/** Index of the nearest other part (INDEX_NONE if none). */
		int32 Nearest = INDEX_NONE;
		/** Distance from Point to the nearest other part's box (studs). */
		double Gap = 0.0;
	};

	/** One added part: what it is, whom it supports, what it rests on, and the gap that was there before. */
	struct FItem
	{
		EKind Kind = EKind::HoistBar;
		/** The hanging beam (index in Prims) and its end point. */
		int32 Owner = INDEX_NONE;
		FVector End = FVector::ZeroVector;
		/** Index of the added primitive. */
		int32 Fixup = INDEX_NONE;
		/** The part the fixup rests on: post / beam of the Hoist, the wall block of the Walkway (index in Prims). */
		int32 Support = INDEX_NONE;
		/** Distance from End to the nearest part before the fixup existed (studs). */
		double GapBefore = 0.0;
	};

	/** Result of Apply: what was found, what was added, what could not be supported. */
	struct FReport
	{
		/** Hanging ends of Hoist / Walkway beams found by the detector (before adding anything). */
		int32 FoundHoist = 0, FoundWalkway = 0;
		/** Parts appended to the output. */
		int32 Added = 0;
		/** Hanging ends the detector found but no rule could support (must be 0 at every legal H / D / W). */
		int32 Unsupported = 0;
		TArray<FItem> Items;
	};

	/** Oriented box in Roblox space (studs): centre, three unit axes (Right, Up, Back of the frame), half sizes. A cylinder is its (length, d, d) box, like in the Touch test. */
	struct FObb
	{
		FVector C = FVector::ZeroVector;
		FVector Ax[3] = { FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector };
		FVector E = FVector::ZeroVector;
	};

	/** True for the parts this layer added (Name starts with kNamePrefix). */
	PARAMETRICSCENESRUNTIME_API bool IsFixup(const FPSPrimitive& Prim);

	/** Box of a Block or Cylinder primitive (sizes clamped to the adapter minimum). Balls and templates are not boxes: the caller skips them. */
	PARAMETRICSCENESRUNTIME_API FObb ObbOf(const FPSPrimitive& Prim);

	/** Lower bound of the distance between two boxes (largest gap over the 15 separating axes; negative = they overlap). The measure of the Touch test. */
	PARAMETRICSCENESRUNTIME_API double ObbGap(const FObb& A, const FObb& B);

	/** Depth (studs) by which two boxes interpenetrate along the best separating axis; 0 if they are apart or only touch. */
	PARAMETRICSCENESRUNTIME_API double ObbPenetration(const FObb& A, const FObb& B);

	/** Distance from a point to the solid box (0 inside). */
	PARAMETRICSCENESRUNTIME_API double PointGap(const FObb& B, const FVector& P);

	/**
	 * The detector: ends of inclined wooden beams of the groups Hoist (cylinders or blocks) and Walkway (blocks) that rest on nothing. A beam = a block / cylinder
	 * whose long side is at least 3 studs and at least 3x the next one; inclined = the long axis is between 20 and 76 degrees from the horizontal; wood material.
	 * No index is used, so it works at every H / D / W. Fills OutEnds (all hanging ends, both ends of a beam) and returns their number. Manually changeable: the constants in PSFixups.cpp.
	 */
	PARAMETRICSCENESRUNTIME_API int32 FindHangingEnds(const FPSSceneOutput& Out, TArray<FHangingEnd>& OutEnds);

	/**
	 * Appends the support parts to Out.Prims (same Group as the beam, Name starts with kNamePrefix) and returns how many were added. Does nothing (0) if Out already holds
	 * fixups. The generator parts are not changed. Report (optional) receives the details. Manually changeable: the sizes in PSFixups.cpp.
	 */
	PARAMETRICSCENESRUNTIME_API int32 Apply(FPSSceneOutput& Out, FReport* Report = nullptr);

	/**
	 * Def.Build(Params), then (bReplacePatches) PSPatches::Apply (forest-floor patches -> rocks / tufts), then (bAddFixups) Apply. Params must be constrained already.
	 * Used by APSSceneActor::Rebuild, Bake and the tests (one place for the rule). bReplacePatches defaults to false here so the old callers keep the generator patches;
	 * everything that mirrors the actor passes APSSceneActor::bReplacePatches.
	 */
	PARAMETRICSCENESRUNTIME_API FPSSceneOutput BuildScene(const FPSSceneDef& Def, const FPSParams& Params, bool bAddFixups, FReport* Report = nullptr,
		bool bReplacePatches = false, PSPatches::FReport* PatchReport = nullptr);
}
