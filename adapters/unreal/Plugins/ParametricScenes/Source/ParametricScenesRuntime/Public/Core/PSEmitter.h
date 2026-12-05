// Port of packages/core/src/emitter.ts - keep in sync.
//
// Emitter: the drawing kit a scene uses to produce primitives (box, cyl, seg, sector...), outputting
// plain data. Order of RNG calls is part of the contract: S() always calls Next() once, etc.
#pragma once

#include "CoreMinimal.h"
#include "Core/PSCFrame.h"
#include "Core/PSRng.h"
#include "Core/PSScene.h"

PARAMETRICSCENESRUNTIME_API DECLARE_LOG_CATEGORY_EXTERN(LogParametricScenes, Log, All);

/** Colour (sRGB 0..1) + material. Mirrors `Style`. */
struct PARAMETRICSCENESRUNTIME_API FPSStyle
{
	FVector C = FVector(1.0, 1.0, 1.0);
	EPSMaterial M = EPSMaterial::Plastic;
};

/** Namespace for the free helpers of emitter.ts. */
namespace PS
{
	/** Pi * 2. */
	constexpr double TAU = 6.283185307179586476925286766559;
	/** Degrees -> radians factor (Pi / 180). */
	constexpr double D2R = 3.1415926535897932384626433832795 / 180.0;

	/** "#rrggbb" -> sRGB 0..1 (TS: hex). The leading char is skipped, like h.slice(1). */
	PARAMETRICSCENESRUNTIME_API FVector Hex(const FString& H);

	/** Point in polar coordinates: angle a (rad), radius r, height y -> (r cos a, y, r sin a). */
	PARAMETRICSCENESRUNTIME_API FVector Polar(double A, double R, double Y);

	/** Angle in [0, 2*Pi). */
	PARAMETRICSCENESRUNTIME_API double Ang(double A);

	/** Signed difference a - b in (-Pi, Pi]. */
	PARAMETRICSCENESRUNTIME_API double Adiff(double A, double B);
}

/** Drawing kit. Mirrors class `Emitter`. Primitive-returning functions return the INDEX in Prims (INDEX_NONE if none), since TArray storage moves. */
struct PARAMETRICSCENESRUNTIME_API FPSEmitter
{
	TArray<FPSPrimitive> Prims;
	FString Group = TEXT("Scene");
	FPSRng Rng = FPSRng(1);

	/** Named palette: colour + material per style name. */
	TMap<FString, FPSStyle> Palette;
	/** Some materials read lighter in engines; dim their colour by this factor (absent = 1). */
	TMap<EPSMaterial, double> DimFor;

	FPSEmitter() = default;
	/** Palette and optional per-material dimming factors (tweak to taste per engine). */
	FPSEmitter(const TMap<FString, FPSStyle>& InPalette, const TMap<EPSMaterial, double>& InDimFor = TMap<EPSMaterial, double>());

	/** Starts a new group with its own random stream (decor stays stable when sizes change). */
	void Use(const FString& InGroup);

	/** Fresh random stream for stable keys (an item index, an angle...). */
	void Reseed(std::initializer_list<FPSKey> Keys);

	/** Uniform number in [a, b) from the current stream. */
	double Rr(double A, double B);

	/** One raw uniform number in [0, 1) (TS: `chance()`, returns the number, not a bool). */
	double Chance();

	/** Palette style with a small random brightness jitter J (default 0.07; effective 0.6*J). Always consumes one Next(). */
	FPSStyle S(const FString& Name, double J = 0.07);

	/** Blends a style's colour toward palette colour `Name` by T (material stays). */
	FPSStyle Mix(const FPSStyle& St, const FString& Name, double T) const;

	/** Darkens in linear space (F = linear multiplier; colour *= F^(1/2.2)). */
	FPSStyle Dim(const FPSStyle& St, double F) const;

	/** Adds a primitive (size clamped to >= 0.05). Returns its index. */
	int32 Part(const FPSCFrame& Cf, const FVector& Size, const FPSStyle& St, EPSShape Shape = EPSShape::Block, bool bDecor = false, const FString& Name = FString());

	/** Block sx * sy * sz centred at cf. */
	int32 Box(const FPSCFrame& Cf, double Sx, double Sy, double Sz, const FPSStyle& St, bool bDecor = false);

	/** Vertical cylinder: base at cf, height h up, radius = mean of rb and rt. */
	int32 Cyl(const FPSCFrame& Cf, double Rb, double Rt, double H, const FPSStyle& St, bool bDecor = false);

	/** Sphere of diameter d centred at p. */
	int32 Ball(const FVector& P, double D, const FPSStyle& St, bool bDecor = false);

	/** Cylinder from p to q (radius = mean of r0, r1, min 0.12), extended by Ext at both ends. INDEX_NONE if shorter than 1e-3. */
	int32 Seg(const FVector& P, const FVector& Q, double R0, double R1, const FPSStyle& St, double Ext = 0.0, bool bDecor = false);

	/** Piece of a ring (wall module / floor slab): radii r0..r1, angles a0..a1, heights y0..y1; one block, width = chord at outer radius. Frame is an optional parent frame (nullptr = none). */
	int32 Sector(double R0, double R1, double A0, double A1, double Y0, double Y1, const FPSStyle& St, const FPSCFrame* Frame = nullptr, bool bDecor = false);

	/** A mesh the adapter provides (e.g. "arch-block"), placed in frame cf, size 1. */
	int32 Template(const FString& Id, const FPSCFrame& Cf, const FPSStyle& St);
};
