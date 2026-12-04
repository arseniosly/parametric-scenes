// Port of packages/scene-well/src/index.ts - keep in sync.
//
// Well Sanctuary: a sunken courtyard with a well, ruined walls, three gates, roots, a broken timber
// walkway and a forest around it. 1 unit = 1 Roblox stud. Parameters: H (wall height), D (courtyard
// diameter), W (well diameter). Pure function: params in, primitives out.
//
// Complete port (tasks T3 + T4): gate constants, palette, GroundHeight, Build, Constrain, the scene definition.
#pragma once

#include "CoreMinimal.h"
#include "Core/PSScene.h"
#include "Core/PSEmitter.h"

namespace PSWell
{
	// ---- fixed gate dimensions (do not depend on the sliders). Changing them breaks parity with TS.
	/** Gate opening width. */
	constexpr double OpenW = 14.0;
	/** Arch springing height. */
	constexpr double Spring = 15.0;
	/** Arch radius. */
	constexpr double ArchR = 7.0;
	/** Arch apex height. */
	constexpr double Apex = Spring + ArchR;
	/** Gate block width. */
	constexpr double GateW = 24.0;
	/** Wall thickness (TS: T). */
	constexpr double T = 5.0;
	/** Gate block height. */
	constexpr double GateH = Apex + 5.0;
	/** Gate block depth (sticks 1.5 into the courtyard). */
	constexpr double GD = 1.5 + T;
	/** Door plane. */
	constexpr double ZC = GD - 1.5;
	/** Gate directions, degrees; the main entrance faces +Z (90). */
	constexpr double GateDeg[3] = { 90.0, 210.0, 330.0 };

	/** Gate dimensions bundle (TS: `Gate`), for the adapter's templates (arch-block, transom). */
	namespace Gate
	{
		constexpr double OpenW = PSWell::OpenW, Spring = PSWell::Spring, ArchR = PSWell::ArchR, Apex = PSWell::Apex;
		constexpr double GateW = PSWell::GateW, GateH = PSWell::GateH, GD = PSWell::GD, ZC = PSWell::ZC, T = PSWell::T;
		/** Transom (apps/web/src/main.ts transomGeometry): radius = ArchR - TransomInset, extrusion depth TransomDepth, starts TransomBack behind the door plane (z = ZC - TransomBack). Mesh asset constants only; Build does not use them. */
		constexpr double TransomInset = 0.06, TransomDepth = 0.6, TransomBack = 0.3;
	}

	/** Slider limits (TS: `Limits`). */
	namespace Limits
	{
		constexpr double HMin = 36.0, HMax = 64.0;
		constexpr double DMin = 90.0, DMax = 180.0;
		constexpr double WMin = 12.0, WMax = 36.0;
	}

	/** Grass ring around the scene (see Build: Ground.Inner = max(R, DMax/2) + T + 2.5 = 97.5 for every legal D, Ground.Outer = DMax/2 + 168 = 258), depth of the SM_PS_GroundRing mesh (studs). Used by the asset commandlet and its test. */
	namespace GroundRing
	{
		constexpr double Inner = Limits::DMax / 2.0 + T + 2.5, Outer = Limits::DMax / 2.0 + 168.0, Depth = 12.0;
	}

	/** Palette (TS: PALETTE built from HEX): style name -> sRGB colour + material. Built once, on first use. */
	PARAMETRICSCENESRUNTIME_API const TMap<FString, FPSStyle>& GetPalette();

	/** Height of the forest floor outside for wall height H (the courtyard is sunken below it). */
	PARAMETRICSCENESRUNTIME_API double GroundHeight(double H);

	/** Builds the whole scene: all prim groups, the 2 lights, the beam, the ground ring and `Info`. Params: H, D, W (call Constrain first). */
	PARAMETRICSCENESRUNTIME_API FPSSceneOutput Build(const FPSParams& Params);

	/** Slider constraint (TS: `constrain`): clamps W so the well fits inside the courtyard. Modifies Params in place. */
	PARAMETRICSCENESRUNTIME_API void Constrain(FPSParams& Params);

	/** The scene definition (TS: `wellSanctuary`): id "well-sanctuary", params H/D/W, constrain, build, 9 views, preview script. Built once. */
	PARAMETRICSCENESRUNTIME_API const FPSSceneDef& GetSceneDef();
}
