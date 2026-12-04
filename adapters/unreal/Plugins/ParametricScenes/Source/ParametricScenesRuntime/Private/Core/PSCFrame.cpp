// Port of packages/core/src/cframe.ts - keep in sync.
// Same formulas and operation order as the TS file, so results match V8 to ~1e-15.
#include "Core/PSCFrame.h"

namespace PSV3
{
	// a + b. Nothing to tune.
	FVector Add(const FVector& A, const FVector& B) { return FVector(A.X + B.X, A.Y + B.Y, A.Z + B.Z); }

	// a - b. Nothing to tune.
	FVector Sub(const FVector& A, const FVector& B) { return FVector(A.X - B.X, A.Y - B.Y, A.Z - B.Z); }

	// a * s. Nothing to tune.
	FVector Mul(const FVector& A, double S) { return FVector(A.X * S, A.Y * S, A.Z * S); }

	// Dot product. Nothing to tune.
	double Dot(const FVector& A, const FVector& B) { return A.X * B.X + A.Y * B.Y + A.Z * B.Z; }

	// Cross product, component order as in cframe.ts. Nothing to tune.
	FVector Cross(const FVector& A, const FVector& B)
	{
		return FVector(A.Y * B.Z - A.Z * B.Y, A.Z * B.X - A.X * B.Z, A.X * B.Y - A.Y * B.X);
	}

	// Length of the vector. Nothing to tune.
	double Len(const FVector& A) { return FMath::Sqrt(A.X * A.X + A.Y * A.Y + A.Z * A.Z); }

	// Normalise; zero length is replaced by 1 (TS: `|| 1`). Nothing to tune.
	FVector Unit(const FVector& A)
	{
		double L = FMath::Sqrt(A.X * A.X + A.Y * A.Y + A.Z * A.Z);
		if (L == 0.0) L = 1.0;
		return FVector(A.X / L, A.Y / L, A.Z / L);
	}

	// Linear interpolation a + (b - a) * t. Nothing to tune.
	FVector Lerp(const FVector& A, const FVector& B, double T)
	{
		return FVector(A.X + (B.X - A.X) * T, A.Y + (B.Y - A.Y) * T, A.Z + (B.Z - A.Z) * T);
	}
}

namespace PSCFrameInternal
{
	// 3x3 row-major product, o[i*3+j] = a[i*3]*b[j] + a[i*3+1]*b[3+j] + a[i*3+2]*b[6+j]. Nothing to tune.
	void Mul3(const double (&A)[9], const double (&B)[9], double (&Out)[9])
	{
		double O[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
		for (int32 I = 0; I < 3; I++)
		{
			for (int32 J = 0; J < 3; J++)
			{
				O[I * 3 + J] = A[I * 3] * B[J] + A[I * 3 + 1] * B[3 + J] + A[I * 3 + 2] * B[6 + J];
			}
		}
		for (int32 K = 0; K < 9; K++) Out[K] = O[K];
	}
}

// Constructs a frame from a position and a 9-number row-major rotation. Nothing to tune.
FPSCFrame::FPSCFrame(const FVector& InP, const double (&InR)[9]) : P(InP)
{
	for (int32 I = 0; I < 9; I++) R[I] = InR[I];
}

// Pure translation (identity rotation). Nothing to tune.
FPSCFrame FPSCFrame::At(double X, double Y, double Z)
{
	FPSCFrame F;
	F.P = FVector(X, Y, Z);
	return F;
}

// fromMatrix with back = right x up (TS: `vz ?? cross(vx, vy)`). Nothing to tune.
FPSCFrame FPSCFrame::FromMatrix(const FVector& P, const FVector& Vx, const FVector& Vy)
{
	return FromMatrix(P, Vx, Vy, PSV3::Cross(Vx, Vy));
}

// fromMatrix with explicit back vector; basis vectors become the rotation columns. Nothing to tune.
FPSCFrame FPSCFrame::FromMatrix(const FVector& P, const FVector& Vx, const FVector& Vy, const FVector& Vz)
{
	const double Rot[9] = { Vx.X, Vy.X, Vz.X, Vx.Y, Vy.Y, Vz.Y, Vx.Z, Vy.Z, Vz.Z };
	FPSCFrame F;
	F.P = P;
	for (int32 I = 0; I < 9; I++) F.R[I] = Rot[I];
	return F;
}

// CFrame.Angles: R = Rx * Ry * Rz, angles in radians. Nothing to tune.
FPSCFrame FPSCFrame::Angles(double Rx, double Ry, double Rz)
{
	const double Cx = FMath::Cos(Rx), Sx = FMath::Sin(Rx);
	const double Cy = FMath::Cos(Ry), Sy = FMath::Sin(Ry);
	const double Cz = FMath::Cos(Rz), Sz = FMath::Sin(Rz);
	const double X[9] = { 1, 0, 0, 0, Cx, -Sx, 0, Sx, Cx };
	const double Y[9] = { Cy, 0, Sy, 0, 1, 0, -Sy, 0, Cy };
	const double Z[9] = { Cz, -Sz, 0, Sz, Cz, 0, 0, 0, 1 };
	double XY[9], XYZ[9];
	PSCFrameInternal::Mul3(X, Y, XY);
	PSCFrameInternal::Mul3(XY, Z, XYZ);
	FPSCFrame F;
	for (int32 I = 0; I < 9; I++) F.R[I] = XYZ[I];
	return F;
}

// lookAt: right = look x up (falls back to look x +X when nearly parallel, threshold 1e-6). Tunable: the 1e-6 threshold.
FPSCFrame FPSCFrame::LookAt(const FVector& Eye, const FVector& Target, const FVector& Up)
{
	const FVector Look = PSV3::Unit(PSV3::Sub(Target, Eye));
	FVector Right = PSV3::Cross(Look, Up);
	if (PSV3::Len(Right) < 1e-6) Right = PSV3::Cross(Look, FVector(1.0, 0.0, 0.0));
	Right = PSV3::Unit(Right);
	const FVector U = PSV3::Cross(Right, Look);
	return FromMatrix(Eye, Right, U, PSV3::Mul(Look, -1.0));
}

// this * o: position = p + this.vec(o.p), rotation = this.r * o.r. Nothing to tune.
FPSCFrame FPSCFrame::Mul(const FPSCFrame& O) const
{
	FPSCFrame F;
	F.P = PSV3::Add(P, Vec(O.P));
	PSCFrameInternal::Mul3(R, O.R, F.R);
	return F;
}

// Rotates a local direction into world space (row dot product, same order as TS). Nothing to tune.
FVector FPSCFrame::Vec(const FVector& D) const
{
	return FVector(
		R[0] * D.X + R[1] * D.Y + R[2] * D.Z,
		R[3] * D.X + R[4] * D.Y + R[5] * D.Z,
		R[6] * D.X + R[7] * D.Y + R[8] * D.Z);
}

// Local point -> world point. Nothing to tune.
FVector FPSCFrame::Point(const FVector& D) const
{
	return PSV3::Add(P, Vec(D));
}

// Translates in local space: this * At(x, y, z). Nothing to tune.
FPSCFrame FPSCFrame::Offset(double X, double Y, double Z) const
{
	return Mul(At(X, Y, Z));
}

// Right column (r0, r3, r6). Nothing to tune.
FVector FPSCFrame::RightVector() const { return FVector(R[0], R[3], R[6]); }

// Up column (r1, r4, r7). Nothing to tune.
FVector FPSCFrame::UpVector() const { return FVector(R[1], R[4], R[7]); }

// Back column (r2, r5, r8). Nothing to tune.
FVector FPSCFrame::BackVector() const { return FVector(R[2], R[5], R[8]); }

// 12 numbers: position then row-major rotation (Roblox CFrame.new order). Nothing to tune.
TArray<double> FPSCFrame::ToArray() const
{
	TArray<double> Out;
	Out.Reserve(12);
	Out.Add(P.X);
	Out.Add(P.Y);
	Out.Add(P.Z);
	for (int32 I = 0; I < 9; I++) Out.Add(R[I]);
	return Out;
}

// Inverse of ToArray; missing values are treated as identity. Nothing to tune.
FPSCFrame FPSCFrame::FromArray(const TArray<double>& A)
{
	FPSCFrame F;
	if (A.Num() < 12) return F;
	F.P = FVector(A[0], A[1], A[2]);
	for (int32 I = 0; I < 9; I++) F.R[I] = A[3 + I];
	return F;
}
