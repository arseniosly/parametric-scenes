// Port of packages/core/src/cframe.ts - keep in sync.
//
// Minimal coordinate frame (position + 3x3 rotation) with Roblox CFrame conventions: columns of the
// rotation are Right (X), Up (Y) and Back (Z); LookVector = -Back. Units are studs, Y is up.
// All math is double precision (UE5 FVector is double). NOTE: this is the Roblox/core frame; the
// conversion to Unreal axes lives only in PSConvert (see docs/ue-port/spec.md section 3).
#pragma once

#include "CoreMinimal.h"

/** Vector helpers, 1:1 with `v3` in cframe.ts. FVector is used purely as a {X,Y,Z} double triple. */
namespace PSV3
{
	/** a + b. */
	PARAMETRICSCENESRUNTIME_API FVector Add(const FVector& A, const FVector& B);
	/** a - b. */
	PARAMETRICSCENESRUNTIME_API FVector Sub(const FVector& A, const FVector& B);
	/** a * s. */
	PARAMETRICSCENESRUNTIME_API FVector Mul(const FVector& A, double S);
	/** Dot product. */
	PARAMETRICSCENESRUNTIME_API double Dot(const FVector& A, const FVector& B);
	/** Cross product (right-handed formula, same as TS). */
	PARAMETRICSCENESRUNTIME_API FVector Cross(const FVector& A, const FVector& B);
	/** Euclidean length. */
	PARAMETRICSCENESRUNTIME_API double Len(const FVector& A);
	/** Normalised vector; a zero vector divides by 1 (like `|| 1` in TS). */
	PARAMETRICSCENESRUNTIME_API FVector Unit(const FVector& A);
	/** a + (b - a) * t, per component. */
	PARAMETRICSCENESRUNTIME_API FVector Lerp(const FVector& A, const FVector& B, double T);
}

/** Rotation stored row-major: R[row * 3 + col]. Mirrors class `CF`. */
struct PARAMETRICSCENESRUNTIME_API FPSCFrame
{
	FVector P = FVector(0.0, 0.0, 0.0);
	double R[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };

	/** Identity frame at the origin. */
	FPSCFrame() = default;

	/** Frame from a position and an explicit row-major rotation (9 numbers). */
	FPSCFrame(const FVector& InP, const double (&InR)[9]);

	/** Pure translation. */
	static FPSCFrame At(double X, double Y, double Z);

	/** Frame from position and basis vectors (right, up, back = right x up). Roblox CFrame.fromMatrix. */
	static FPSCFrame FromMatrix(const FVector& P, const FVector& Vx, const FVector& Vy);

	/** Same, with an explicit back vector. */
	static FPSCFrame FromMatrix(const FVector& P, const FVector& Vx, const FVector& Vy, const FVector& Vz);

	/** Roblox CFrame.Angles(rx, ry, rz): R = Rx * Ry * Rz (radians). */
	static FPSCFrame Angles(double Rx, double Ry, double Rz);

	/** Frame at `Eye` looking at `Target` (Roblox CFrame.lookAt). Up defaults to world +Y; change it for non-vertical rigs. */
	static FPSCFrame LookAt(const FVector& Eye, const FVector& Target, const FVector& Up = FVector(0.0, 1.0, 0.0));

	/** this * other (apply `O` in this frame's local space). */
	FPSCFrame Mul(const FPSCFrame& O) const;

	/** Rotate a local direction into world space. */
	FVector Vec(const FVector& D) const;

	/** Local point -> world point. */
	FVector Point(const FVector& D) const;

	/** Translate in local space. */
	FPSCFrame Offset(double X, double Y, double Z) const;

	/** Column 0 of the rotation. */
	FVector RightVector() const;
	/** Column 1 of the rotation. */
	FVector UpVector() const;
	/** Column 2 of the rotation. */
	FVector BackVector() const;

	/** 12 numbers in Roblox CFrame.new(x, y, z, R00..R22) order. */
	TArray<double> ToArray() const;

	/** Rebuild a frame from the 12-number array (inverse of ToArray). Array must hold 12 values. */
	static FPSCFrame FromArray(const TArray<double>& A);
};

namespace PSCFrameInternal
{
	/** 3x3 row-major product a * b (same loop order and sums as mul3 in cframe.ts). */
	PARAMETRICSCENESRUNTIME_API void Mul3(const double (&A)[9], const double (&B)[9], double (&Out)[9]);
}
