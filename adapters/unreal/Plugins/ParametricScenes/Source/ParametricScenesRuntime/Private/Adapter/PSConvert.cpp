// Implementation of PSConvert.h (Roblox -> Unreal conversion, docs/ue-port/spec.md section 3).
#include "Adapter/PSConvert.h"
#include "Adapter/PSPatches.h"

namespace PSConvert
{
	// Roblox point (studs) -> UE (cm). Nothing to tune except K in the header.
	FVector ToUE(const FVector& P)
	{
		return FVector(-P.Z, P.X, P.Y) * K;
	}

	// Roblox direction -> UE direction (M * v). Nothing to tune.
	FVector ToUEDir(const FVector& D)
	{
		return FVector(-D.Z, D.X, D.Y);
	}

	// Ring location: the ground height through ToUE, then down by kGroundSinkCm (z-fighting of the forest slabs with the ring top). Changeable: kGroundSinkCm in the header.
	FVector ToUEGroundRing(double GroundY)
	{
		return ToUE(FVector(0.0, GroundY, 0.0)) - FVector(0.0, 0.0, kGroundSinkCm);
	}

	// UE point (cm) -> Roblox (studs). Inverse of ToUE.
	FVector FromUE(const FVector& P)
	{
		return FVector(P.Y, P.Z, -P.X) / K;
	}

	// UE direction -> Roblox direction. Inverse of ToUEDir.
	FVector FromUEDir(const FVector& D)
	{
		return FVector(D.Y, D.Z, -D.X);
	}

	// Frame rotation -> UE quaternion: X_ue = M(-c2), Y_ue = M c0, Z_ue = M c1 (columns c of the row-major R). Nothing to tune.
	FQuat ToUERotation(const FPSCFrame& Cf)
	{
		const FVector C0 = Cf.RightVector(), C1 = Cf.UpVector(), C2 = Cf.BackVector();
		const FVector X = ToUEDir(-C2), Y = ToUEDir(C0), Z = ToUEDir(C1);
		return FQuat(FMatrix(X, Y, Z, FVector::ZeroVector));
	}

	// Frame + size + shape -> transform of a unit 100 cm mesh (size clamped to MinPartSize). Changeable: MinPartSize in the header (the cylinder axis rule is fixed, see header).
	FTransform ToUETransform(const FPSCFrame& Cf, const FVector& RawSize, EPSShape Shape)
	{
		// Like adapter.ts: every axis is at least MinPartSize (0.05 stud), so no zero scale reaches the engine.
		const FVector Size(FMath::Max(RawSize.X, MinPartSize), FMath::Max(RawSize.Y, MinPartSize), FMath::Max(RawSize.Z, MinPartSize));
		FVector Scale;
		switch (Shape)
		{
		case EPSShape::Template:
			// Vertices are already in cm in the part frame: scale stays 1.
			Scale = FVector::OneVector;
			break;
		case EPSShape::Cylinder:
		{
			// Axis = Roblox local X = UE local Y: length on Y, diameter min(y, z) on X and Z.
			const double Len = Size.X, Dia = FMath::Min(Size.Y, Size.Z);
			Scale = FVector(Dia, Len, Dia) * (K / kUnitMeshCm);
			break;
		}
		default: // Block, Ball
			Scale = FVector(Size.Z, Size.X, Size.Y) * (K / kUnitMeshCm);
			break;
		}
		return FTransform(ToUERotation(Cf), ToUE(Cf.P), Scale);
	}

	// Primitive -> transform; unpacks the 12-number frame. A unit template (PSPatches rocks / tufts) is scaled like a block. Nothing to tune.
	FTransform ToUETransform(const FPSPrimitive& Prim)
	{
		const bool bUnit = Prim.Shape == EPSShape::Template && IsUnitTemplate(Prim.Template);
		return ToUETransform(FPSCFrame::FromArray(Prim.Cf), Prim.Size, bUnit ? EPSShape::Block : Prim.Shape);
	}

	// The unit-mesh template ids (see the header): the names live in PSPatches (kRockTemplates / kTuftTemplate). Nothing to tune here.
	bool IsUnitTemplate(const FString& TemplateId)
	{
		return TemplateId == PSPatches::kRockTemplates[0] || TemplateId == PSPatches::kRockTemplates[1] || TemplateId == PSPatches::kTuftTemplate;
	}

	// UE transform -> Roblox frame and size (inverse of ToUETransform, for tests). Nothing to tune.
	void FromUETransform(const FTransform& T, EPSShape Shape, FPSCFrame& OutCf, FVector& OutSize)
	{
		const FQuat Q = T.GetRotation();
		const FVector C0 = FromUEDir(Q.GetAxisY());
		const FVector C1 = FromUEDir(Q.GetAxisZ());
		const FVector C2 = -FromUEDir(Q.GetAxisX());
		// Row-major R[row*3+col]: columns are c0, c1, c2.
		const double R[9] = { C0.X, C1.X, C2.X, C0.Y, C1.Y, C2.Y, C0.Z, C1.Z, C2.Z };
		OutCf = FPSCFrame(FromUE(T.GetLocation()), R);
		const FVector S = T.GetScale3D() * (kUnitMeshCm / K);
		switch (Shape)
		{
		case EPSShape::Template: OutSize = FVector::OneVector; break;
		case EPSShape::Cylinder: OutSize = FVector(S.Y, S.X, S.X); break; // length, d, d
		default: OutSize = FVector(S.Y, S.Z, S.X); break;
		}
	}

	// Template vertex: Roblox part-local (studs) -> UE mesh-local (cm). The triangle order is kept (bFlipTriangleWinding = false).
	FVector ToUEMeshVertex(const FVector& V)
	{
		return ToUEDir(V) * K;
	}

	// Standard sRGB -> linear curve. Nothing to tune.
	double SRGBToLinear(double C)
	{
		return C <= 0.04045 ? C / 12.92 : FMath::Pow((C + 0.055) / 1.055, 2.4);
	}

	// Light conversion with adapter.ts defaults for missing fields. Changeable: KSpot / KPoint arguments, Default* constants in the header.
	FPSUELight ToUELight(const FPSLight& L, double KSpot, double KPoint)
	{
		FPSUELight Out;
		Out.Location = ToUE(L.Pos);
		Out.Color = FLinearColor(SRGBToLinear(L.Color.X), SRGBToLinear(L.Color.Y), SRGBToLinear(L.Color.Z));
		Out.bIsSpot = (L.Kind == EPSLightKind::Spot);
		// Missing range (<= 0) -> adapter.ts defaults (60 spot, 30 point).
		const double Range = L.Range > 0.0 ? L.Range : (Out.bIsSpot ? DefaultSpotRange : DefaultPointRange);
		Out.AttenuationRadius = Range * K;
		Out.Intensity = L.Brightness * (Out.bIsSpot ? KSpot : KPoint);
		if (Out.bIsSpot)
		{
			if (L.Dir.IsSet()) Out.Rotation = FRotationMatrix::MakeFromX(ToUEDir(L.Dir.GetValue())).Rotator();
			Out.OuterConeAngle = (L.Angle.IsSet() ? L.Angle.GetValue() : DefaultSpotAngleDeg) * 0.5;
		}
		return Out;
	}

	// Vertical fov -> focal length on the 16:9 sensor. Changeable: sensor size in the header.
	double FocalLengthFromFov(double FovDeg)
	{
		return SensorHeightMm / (2.0 * FMath::Tan(FMath::DegreesToRadians(FovDeg) * 0.5));
	}

	// Camera conversion: location, look (+X) and up (+Z) from Roblox eye/target/up. Changeable: nothing.
	FPSUECamera ToUECamera(const FVector& Eye, const FVector& Target, const FVector& Up, double FovDeg)
	{
		FPSUECamera Cam;
		const FVector Fwd = ToUEDir(Target - Eye).GetSafeNormal();
		Cam.Transform = FTransform(FRotationMatrix::MakeFromXZ(Fwd, ToUEDir(Up)).ToQuat(), ToUE(Eye), FVector::OneVector);
		Cam.FocalLength = FocalLengthFromFov(FovDeg);
		return Cam;
	}

	// Up vector like shotOf in main.client.ts. Changeable: 0.99 (how vertical a view must be to use up = (0,0,-1)).
	FVector PickCameraUp(const FVector& Eye, const FVector& Target)
	{
		const FVector Dir = (Target - Eye).GetSafeNormal();
		return FMath::Abs(Dir.Y) > 0.99 ? FVector(0.0, 0.0, -1.0) : FVector(0.0, 1.0, 0.0);
	}
}
