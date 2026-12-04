// Port of packages/core/src/emitter.ts - keep in sync.
#include "Core/PSEmitter.h"

DEFINE_LOG_CATEGORY(LogParametricScenes);

namespace PS
{
	// "#rrggbb" -> sRGB 0..1. Skips the first character, parses hex digits (parseInt(..., 16)). Nothing to tune.
	FVector Hex(const FString& H)
	{
		int64 N = 0;
		for (int32 I = 1; I < H.Len(); I++)
		{
			const TCHAR Ch = H[I];
			int32 V;
			if (Ch >= '0' && Ch <= '9') V = Ch - '0';
			else if (Ch >= 'a' && Ch <= 'f') V = 10 + (Ch - 'a');
			else if (Ch >= 'A' && Ch <= 'F') V = 10 + (Ch - 'A');
			else break;
			N = N * 16 + V;
		}
		return FVector(static_cast<double>((N >> 16) & 255) / 255.0, static_cast<double>((N >> 8) & 255) / 255.0, static_cast<double>(N & 255) / 255.0);
	}

	// Polar -> Cartesian in the Roblox XZ plane with height Y. Nothing to tune.
	FVector Polar(double A, double R, double Y)
	{
		return FVector(R * FMath::Cos(A), Y, R * FMath::Sin(A));
	}

	// Wraps an angle into [0, 2*Pi) using fmod like JS `%`. Nothing to tune.
	double Ang(double A)
	{
		return FMath::Fmod(FMath::Fmod(A, TAU) + TAU, TAU);
	}

	// Signed angular difference in (-Pi, Pi]. Nothing to tune.
	double Adiff(double A, double B)
	{
		double D = Ang(A - B);
		if (D > UE_DOUBLE_PI) D -= TAU;
		return D;
	}
}

// Stores the palette and dimming table. Tunable: DimFor values (per-material brightness factor).
FPSEmitter::FPSEmitter(const TMap<FString, FPSStyle>& InPalette, const TMap<EPSMaterial, double>& InDimFor)
	: Palette(InPalette), DimFor(InDimFor)
{
}

// Sets the current group and reseeds the stream from the group name. Nothing to tune.
void FPSEmitter::Use(const FString& InGroup)
{
	Group = InGroup;
	Reseed({ FPSKey(InGroup) });
}

// Replaces the stream with one seeded by the keys. Nothing to tune.
void FPSEmitter::Reseed(std::initializer_list<FPSKey> Keys)
{
	Rng = FPSRng(PSHashKeys(Keys));
}

// Random number in [a, b) from the current stream (one Next()). Nothing to tune.
double FPSEmitter::Rr(double A, double B)
{
	return Rng.Range(A, B);
}

// Raw uniform number in [0, 1) (one Next()). Nothing to tune.
double FPSEmitter::Chance()
{
	return Rng.Next();
}

// Palette colour with brightness jitter. Tunable: default J = 0.07 and the 0.6 factor (changing breaks parity).
FPSStyle FPSEmitter::S(const FString& Name, double J)
{
	const FPSStyle* Base = Palette.Find(Name);
	if (!Base)
	{
		UE_LOG(LogParametricScenes, Error, TEXT("Unknown style %s"), *Name);
		return FPSStyle();
	}
	J *= 0.6;
	double F = 1.0 + (Rng.Next() - 0.5) * 2.0 * J; // Next() is consumed even when J = 0
	const double* Dim = DimFor.Find(Base->M);
	F *= Dim ? *Dim : 1.0;
	FPSStyle Out;
	Out.C = FVector(FMath::Min(1.0, FMath::Max(0.0, Base->C.X * F)), FMath::Min(1.0, FMath::Max(0.0, Base->C.Y * F)), FMath::Min(1.0, FMath::Max(0.0, Base->C.Z * F)));
	Out.M = Base->M;
	return Out;
}

// Lerps colour toward palette entry `Name`; material kept. Nothing to tune.
FPSStyle FPSEmitter::Mix(const FPSStyle& St, const FString& Name, double T) const
{
	const FPSStyle* Other = Palette.Find(Name);
	if (!Other)
	{
		UE_LOG(LogParametricScenes, Error, TEXT("Unknown style %s"), *Name);
		return St;
	}
	FPSStyle Out;
	Out.C = PSV3::Lerp(St.C, Other->C, T);
	Out.M = St.M;
	return Out;
}

// Multiplies colour by F^(1/2.2) (linear darkening). Nothing to tune.
FPSStyle FPSEmitter::Dim(const FPSStyle& St, double F) const
{
	const double G = FMath::Pow(F, 1.0 / 2.2);
	FPSStyle Out;
	Out.C = FVector(St.C.X * G, St.C.Y * G, St.C.Z * G);
	Out.M = St.M;
	return Out;
}

// Appends a primitive (size clamped to 0.05 minimum); returns its index. Tunable: the 0.05 minimum size.
int32 FPSEmitter::Part(const FPSCFrame& Cf, const FVector& Size, const FPSStyle& St, EPSShape Shape, bool bDecor, const FString& Name)
{
	FPSPrimitive P;
	P.Shape = Shape;
	P.Cf = Cf.ToArray();
	P.Size = FVector(FMath::Max(Size.X, 0.05), FMath::Max(Size.Y, 0.05), FMath::Max(Size.Z, 0.05));
	P.Color = St.C;
	P.Material = St.M;
	P.Group = Group;
	P.bDecor = bDecor;
	P.Name = Name;
	return Prims.Add(MoveTemp(P));
}

// Block centred at cf. Nothing to tune.
int32 FPSEmitter::Box(const FPSCFrame& Cf, double Sx, double Sy, double Sz, const FPSStyle& St, bool bDecor)
{
	return Part(Cf, FVector(Sx, Sy, Sz), St, EPSShape::Block, bDecor);
}

// Vertical cylinder from the base at cf, rotated so the Roblox X axis points up. Nothing to tune.
int32 FPSEmitter::Cyl(const FPSCFrame& Cf, double Rb, double Rt, double H, const FPSStyle& St, bool bDecor)
{
	const double R = (Rb + Rt) / 2.0;
	const FPSCFrame F = Cf.Mul(FPSCFrame::At(0.0, H / 2.0, 0.0)).Mul(FPSCFrame::Angles(0.0, 0.0, UE_DOUBLE_PI / 2.0));
	return Part(F, FVector(H, 2.0 * R, 2.0 * R), St, EPSShape::Cylinder, bDecor);
}

// Sphere of diameter D at P. Nothing to tune.
int32 FPSEmitter::Ball(const FVector& P, double D, const FPSStyle& St, bool bDecor)
{
	FPSCFrame F;
	F.P = P;
	return Part(F, FVector(D, D, D), St, EPSShape::Ball, bDecor);
}

// Cylinder between two points. Tunable: min length 1e-3, vertical test 0.95, min radius 0.12.
int32 FPSEmitter::Seg(const FVector& P, const FVector& Q, double R0, double R1, const FPSStyle& St, double Ext, bool bDecor)
{
	const FVector D = PSV3::Sub(Q, P);
	const double L = PSV3::Len(D);
	if (L < 1e-3) return INDEX_NONE;
	const FVector U = PSV3::Mul(D, 1.0 / L);
	const FVector Mid = PSV3::Mul(PSV3::Add(P, Q), 0.5);
	const FVector Up = FMath::Abs(U.Y) > 0.95 ? FVector(1.0, 0.0, 0.0) : FVector(0.0, 1.0, 0.0);
	const FPSCFrame Cf = FPSCFrame::LookAt(Mid, PSV3::Add(Mid, U), Up).Mul(FPSCFrame::Angles(0.0, UE_DOUBLE_PI / 2.0, 0.0));
	const double R = FMath::Max((R0 + R1) / 2.0, 0.12);
	return Part(Cf, FVector(L + 2.0 * Ext, 2.0 * R, 2.0 * R), St, EPSShape::Cylinder, bDecor);
}

// Ring piece as one block (chord width at the outer radius). Nothing to tune.
int32 FPSEmitter::Sector(double R0, double R1, double A0, double A1, double Y0, double Y1, const FPSStyle& St, const FPSCFrame* Frame, bool bDecor)
{
	if (A1 < A0) Swap(A0, A1);
	if (Y1 < Y0) Swap(Y0, Y1);
	const double Am = (A0 + A1) / 2.0, Da = A1 - A0;
	const double W = 2.0 * R1 * FMath::Sin(Da / 2.0);
	const double Rm = (R0 + R1) / 2.0;
	const double C = FMath::Cos(Am), Sn = FMath::Sin(Am);
	FPSCFrame Cf = FPSCFrame::FromMatrix(FVector(Rm * C, (Y0 + Y1) / 2.0, Rm * Sn), FVector(-Sn, 0.0, C), FVector(0.0, 1.0, 0.0));
	if (Frame) Cf = Frame->Mul(Cf);
	return Part(Cf, FVector(W, Y1 - Y0, R1 - R0), St, EPSShape::Block, bDecor);
}

// Adapter-provided mesh placed at cf with size 1. Nothing to tune.
int32 FPSEmitter::Template(const FString& Id, const FPSCFrame& Cf, const FPSStyle& St)
{
	const int32 Index = Part(Cf, FVector(1.0, 1.0, 1.0), St, EPSShape::Template, false);
	Prims[Index].Template = Id;
	return Index;
}
