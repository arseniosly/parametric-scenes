// Implementation of PSLayers.h (anti z-fighting of horizontal faces, docs/ue-port/spec.md section 9).
#include "Adapter/PSLayers.h"

#include "Adapter/PSConvert.h"
#include "Algo/Reverse.h"

namespace
{
	// Passes of the settling loop: a lift can create a new close pair with a third face. The scene needs 1; 4 is a safe cap. Manually changeable.
	constexpr int32 kMaxPasses = 4;

	// Tolerance (cm) of "higher than": a face must exceed the pair by more than this to cover it. No tuning.
	constexpr double kCoverEps = 1e-3;

	// "Group/shape" label of a part for reports; '*' marks decor. No tuning.
	FString KindOf(const FPSPrimitive& P)
	{
		return P.Group + TEXT("/") + FString(PSShapeToString(P.Shape)) + (P.bDecor ? TEXT("*") : TEXT(""));
	}

	// Makes a polygon counter-clockwise. No tuning.
	void MakeCCW(TArray<FVector2D>& P)
	{
		if (PSLayers::PolyArea(P) < 0.0) Algo::Reverse(P);
	}
}

// Signed polygon area (shoelace). No tuning.
double PSLayers::PolyArea(const TArray<FVector2D>& P)
{
	double A = 0.0;
	for (int32 I = 0; I < P.Num(); I++)
	{
		const FVector2D& a = P[I];
		const FVector2D& b = P[(I + 1) % P.Num()];
		A += a.X * b.Y - b.X * a.Y;
	}
	return A * 0.5;
}

// Sutherland-Hodgman clipping of a convex polygon by a convex one (both counter-clockwise). No tuning.
TArray<FVector2D> PSLayers::ClipConvex(const TArray<FVector2D>& Subject, const TArray<FVector2D>& ClipP)
{
	TArray<FVector2D> Out = Subject;
	for (int32 I = 0; I < ClipP.Num() && Out.Num() > 0; I++)
	{
		const FVector2D A = ClipP[I], B = ClipP[(I + 1) % ClipP.Num()];
		auto Side = [&](const FVector2D& P) { return (B.X - A.X) * (P.Y - A.Y) - (B.Y - A.Y) * (P.X - A.X); };
		const TArray<FVector2D> In = Out;
		Out.Reset();
		for (int32 J = 0; J < In.Num(); J++)
		{
			const FVector2D P = In[J], Q = In[(J + 1) % In.Num()];
			const double Sp = Side(P), Sq = Side(Q);
			if ((Sp >= 0.0) != (Sq >= 0.0)) Out.Add(P + (Q - P) * (Sp / (Sp - Sq)));
			if (Sq >= 0.0) Out.Add(Q);
		}
	}
	return Out;
}

// Point in a convex counter-clockwise polygon (left of every edge). No tuning.
bool PSLayers::PointInPoly(const TArray<FVector2D>& P, const FVector2D& X)
{
	for (int32 I = 0; I < P.Num(); I++)
	{
		const FVector2D& A = P[I];
		const FVector2D& B = P[(I + 1) % P.Num()];
		if ((B.X - A.X) * (X.Y - A.Y) - (B.Y - A.Y) * (X.X - A.X) < 0.0) return false;
	}
	return true;
}

// Plan polygons and heights of the horizontal tops of blocks and vertical cylinders from their world transforms. Changeable: kVerticalDot, kCylinderSides.
void PSLayers::CollectFlatFaces(const FPSSceneOutput& Out, const TArray<FTransform>& Xf, TArray<FFlatFace>& OutFaces)
{
	for (int32 I = 0; I < Out.Prims.Num(); I++)
	{
		const FPSPrimitive& P = Out.Prims[I];
		const FTransform& T = Xf[I];
		const FVector C = T.GetLocation();
		FFlatFace F;
		F.Idx = I;
		if (P.Shape == EPSShape::Block)
		{
			const FVector Ax[3] = { T.GetUnitAxis(EAxis::X), T.GetUnitAxis(EAxis::Y), T.GetUnitAxis(EAxis::Z) };
			const FVector E = T.GetScale3D() * (PSConvert::kUnitMeshCm * 0.5);
			int32 V = INDEX_NONE;
			for (int32 K = 0; K < 3; K++) if (FMath::Abs(Ax[K].Z) > kVerticalDot) V = K;
			if (V == INDEX_NONE) continue;
			const int32 A = (V + 1) % 3, B = (V + 2) % 3;
			const FVector2D a(Ax[A].X, Ax[A].Y), b(Ax[B].X, Ax[B].Y), c(C.X, C.Y);
			F.Poly = { c + a * E[A] + b * E[B], c - a * E[A] + b * E[B], c - a * E[A] - b * E[B], c + a * E[A] - b * E[B] };
			F.Top = C.Z + E[V];
			F.Bottom = C.Z - E[V];
		}
		else if (P.Shape == EPSShape::Cylinder)
		{
			if (FMath::Abs(T.GetUnitAxis(EAxis::Y).Z) < kVerticalDot) continue; // the cylinder axis is the local Y (PSConvert.h)
			const double Len = T.GetScale3D().Y * PSConvert::kUnitMeshCm, Rad = T.GetScale3D().X * PSConvert::kUnitMeshCm * 0.5;
			for (int32 K = 0; K < kCylinderSides; K++)
			{
				const double Th = 2.0 * PI * K / kCylinderSides;
				F.Poly.Add(FVector2D(C.X + Rad * FMath::Cos(Th), C.Y + Rad * FMath::Sin(Th)));
			}
			F.Top = C.Z + Len * 0.5;
			F.Bottom = C.Z - Len * 0.5;
		}
		else continue;
		F.Kind = KindOf(P);
		MakeCCW(F.Poly);
		F.Box = FBox2D(F.Poly);
		OutFaces.Add(MoveTemp(F));
	}
}

// True if some other part's top face is above Above at the point. Linear in the number of faces; it runs only for the few close pairs. No tuning.
bool PSLayers::IsCovered(const TArray<FFlatFace>& Faces, const FVector2D& Pt, int32 Skip1, int32 Skip2, double Above)
{
	for (const FFlatFace& O : Faces)
		if (O.Idx != Skip1 && O.Idx != Skip2 && O.Top > Above + kCoverEps && O.Box.IsInside(Pt) && PointInPoly(O.Poly, Pt)) return true;
	return false;
}

// Finds the visible pairs of top faces closer than kMinGapCm and returns the lift (cm) of the higher face of each. Changeable: kMinGapCm, kLayerStepCm,
// kMinOverlapAreaCm2 (header), kMaxPasses (above).
TArray<double> PSLayers::ComputeTopRaise(const FPSSceneOutput& Out, const TArray<FTransform>& Xf)
{
	TArray<double> Raise;
	Raise.SetNumZeroed(Out.Prims.Num());
	TArray<FFlatFace> Faces;
	CollectFlatFaces(Out, Xf, Faces);

	for (int32 Pass = 0; Pass < kMaxPasses; Pass++)
	{
		// Faces by their current top (original + lift): neighbours in height are the only candidates.
		TArray<int32> Order;
		Order.Reserve(Faces.Num());
		for (int32 I = 0; I < Faces.Num(); I++) Order.Add(I);
		auto Eff = [&](int32 F) { return Faces[F].Top + Raise[Faces[F].Idx]; };
		Order.Sort([&](int32 A, int32 B) { const double Ta = Eff(A), Tb = Eff(B); return Ta != Tb ? Ta < Tb : Faces[A].Idx < Faces[B].Idx; });

		bool bChanged = false;
		for (int32 OI = 0; OI < Order.Num(); OI++)
			for (int32 OJ = OI + 1; OJ < Order.Num(); OJ++)
			{
				const FFlatFace& Lo = Faces[Order[OI]];
				const FFlatFace& Hi = Faces[Order[OJ]];
				const double TopLo = Eff(Order[OI]), TopHi = Eff(Order[OJ]);
				if (TopHi - TopLo >= kMinGapCm) break; // sorted: every later face is higher still
				if (!Lo.Box.Intersect(Hi.Box)) continue;
				const TArray<FVector2D> X = ClipConvex(Lo.Poly, Hi.Poly);
				if (X.Num() < 3 || PolyArea(X) < kMinOverlapAreaCm2) continue;
				FVector2D Cn(0.0, 0.0);
				for (const FVector2D& V : X) Cn += V;
				Cn /= X.Num();
				// Covered pairs are not seen from above (a wall under a roof, the inside of the well): leave them as the generator made them.
				bool bCovered = false;
				for (const FFlatFace& O : Faces)
					if (O.Idx != Lo.Idx && O.Idx != Hi.Idx && O.Top + Raise[O.Idx] > TopHi + kCoverEps && O.Box.IsInside(Cn) && PointInPoly(O.Poly, Cn)) { bCovered = true; break; }
				if (bCovered) continue;
				Raise[Hi.Idx] += TopLo + kLayerStepCm - TopHi;
				bChanged = true;
				break; // the lift changed the order: continue the sweep from the next face of the next pass
			}
		if (!bChanged) break;
	}
	return Raise;
}

// Block / vertical cylinder: size along the vertical local axis + RaiseCm, centre RaiseCm / 2 up, so the top rises by RaiseCm and the bottom stays. No tuning.
FTransform PSLayers::ApplyTopRaise(const FTransform& T, EPSShape Shape, double RaiseCm)
{
	if (RaiseCm == 0.0) return T;
	int32 V = INDEX_NONE;
	if (Shape == EPSShape::Block)
	{
		const EAxis::Type Axes[3] = { EAxis::X, EAxis::Y, EAxis::Z };
		for (int32 K = 0; K < 3; K++) if (FMath::Abs(T.GetUnitAxis(Axes[K]).Z) > kVerticalDot) V = K;
	}
	else if (Shape == EPSShape::Cylinder && FMath::Abs(T.GetUnitAxis(EAxis::Y).Z) > kVerticalDot) V = 1;
	if (V == INDEX_NONE) return T;
	FTransform R = T;
	FVector S = R.GetScale3D();
	S[V] += RaiseCm / PSConvert::kUnitMeshCm;
	R.SetScale3D(S);
	R.AddToTranslation(FVector(0.0, 0.0, RaiseCm * 0.5));
	return R;
}

// Plain transforms, lifts, final transforms. The one function the buckets and Bake call. Nothing to tune.
TArray<FTransform> PSLayers::ToUETransforms(const FPSSceneOutput& Out, int32* OutRaised)
{
	TArray<FTransform> Xf;
	Xf.Reserve(Out.Prims.Num());
	for (const FPSPrimitive& P : Out.Prims) Xf.Add(PSConvert::ToUETransform(P));
	const TArray<double> Raise = ComputeTopRaise(Out, Xf);
	int32 N = 0;
	for (int32 I = 0; I < Xf.Num(); I++)
		if (Raise[I] != 0.0) { Xf[I] = ApplyTopRaise(Xf[I], Out.Prims[I].Shape, Raise[I]); N++; }
	if (OutRaised) *OutRaised = N;
	return Xf;
}
