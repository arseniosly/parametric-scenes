// Implementation of PSFixups.h: finds the hanging wooden beams of the generator output by their features and appends short support parts (docs/ue-port/spec.md section 11).
// Roblox space only (studs, Y up). The geometry, why these supports and the numbers are explained at every constant.
#include "Adapter/PSFixups.h"

#include "Adapter/PSConvert.h"
#include "Scenes/PSWellSanctuary.h"

namespace PSFixups
{
	namespace
	{
		// ---- what is looked for (features of a hanging beam). Manually changeable.

		// Groups of the generator that hold the beams (PSWellSanctuary.cpp: E.Use("Hoist"), E.Use("Walkway")) and the group the Walkway ties lean on. Fixed by the scene.
		const TCHAR* const kGroupHoist = TEXT("Hoist");
		const TCHAR* const kGroupWalkway = TEXT("Walkway");
		const TCHAR* const kGroupWalls = TEXT("Walls");

		// A beam: at least this long (studs) and at least this many times longer than its next side (rods 8.7 x 0.6, planks 6.8 x 1.2: ratio 5.7).
		constexpr double kBeamMinLen = 3.0;
		constexpr double kBeamAspect = 3.0;
		// Inclined = |axis.Y| between these (sin 20 deg = 0.34, sin 76 deg = 0.97): vertical posts (1) and horizontal planks (0..0.1) are left out. Rods 0.82, planks 0.87.
		constexpr double kTiltMin = 0.34, kTiltMax = 0.97;

		// ---- supports. All sizes in studs.

		// Hoist bar (lower end of a rod -> post): square section 0.6 (the rod is 0.6 thick), starts a rod radius behind the end so it wraps the end cap, and goes this far INTO the post.
		constexpr double kBarThick = 0.6;
		constexpr double kBarEmbed = 0.12;
		// A post must be at least this long (studs) and the rod end must be this far (studs) from both of its ends, so the bar is not at the very tip.
		constexpr double kPostMinLen = 5.0;
		constexpr double kPostMargin = 0.5;

		// Hoist clamp plate (upper end of a rod -> beam): only a beam within this distance (studs) of the end gets a plate (the rods graze it at 0.3).
		constexpr double kCleatReach = 0.6;
		// Plate size: along the beam, across it (up), how far it goes INTO the beam, and how far it covers the rod on the side away from the beam.
		constexpr double kCleatLength = 1.3, kCleatHeight = 0.7, kCleatEmbed = 0.05, kCleatMargin = 0.1;

		// Walkway tie (top end of a plank -> wall): section height x width, starts this far behind the plank end (covers the cap), goes this far INTO the wall,
		// and is not longer than kTieMaxLen (the wall is 3.7 studs behind the plank end at every D; farther means the ray found something else).
		constexpr double kTieHeight = 0.5, kTieWidth = 0.6;
		constexpr double kTieBack = 0.35, kTieEmbed = 0.3;
		constexpr double kTieMaxLen = 10.0;

		// Numbers below this are zero (degenerate direction, parallel slab). Fixed.
		constexpr double kEps = 1.0e-9;

		// Styles of the added parts: palette names (no jitter: the layer must not touch the generator's random stream). Manually changeable.
		const char* const kStyleBar = "woodDark";
		const char* const kStyleCleat = "wood";
		const char* const kStyleTie = "woodDark";

		// Names of the added parts (after kNamePrefix).
		const TCHAR* const kNameBar = TEXT("FixupHoistBar");
		const TCHAR* const kNameCleat = TEXT("FixupHoistCleat");
		const TCHAR* const kNameFoot = TEXT("FixupWalkwayFoot");
		const TCHAR* const kNameTie = TEXT("FixupWalkwayTie");

		// Ends of the long axis of a beam candidate (see FindHangingEnds). bOk = false for anything that is not an inclined wooden beam of the groups. Nothing to tune.
		struct FBeam
		{
			bool bOk = false;
			FVector Lo = FVector::ZeroVector, Hi = FVector::ZeroVector;
			/** Radius of the thin section (half of the next side / the diameter), studs. */
			double Radius = 0.0;
		};

		// The beam features of a primitive (group, material, shape, length, aspect, tilt). Manually changeable: the constants above.
		FBeam BeamOf(const FPSPrimitive& P)
		{
			FBeam R;
			const bool bHoist = P.Group == kGroupHoist, bWalkway = P.Group == kGroupWalkway;
			if ((!bHoist && !bWalkway) || P.Material != EPSMaterial::Wood || IsFixup(P)) return R;
			if (P.Shape != EPSShape::Block && !(P.Shape == EPSShape::Cylinder && bHoist)) return R; // the Walkway braces under the deck are cylinders: not planks, left alone
			const FPSCFrame Cf = FPSCFrame::FromArray(P.Cf);
			const FVector Axes[3] = { Cf.RightVector(), Cf.UpVector(), Cf.BackVector() };
			const FVector S(FMath::Max(P.Size.X, PSConvert::MinPartSize), FMath::Max(P.Size.Y, PSConvert::MinPartSize), FMath::Max(P.Size.Z, PSConvert::MinPartSize));
			int32 K = 0;
			double Next = 0.0, Len = S.X;
			if (P.Shape == EPSShape::Cylinder) { K = 0; Next = FMath::Min(S.Y, S.Z); Len = S.X; }
			else
			{
				for (int32 I = 1; I < 3; I++) if (S[I] > S[K]) K = I;
				Len = S[K];
				for (int32 I = 0; I < 3; I++) if (I != K) Next = FMath::Max(Next, S[I]);
			}
			const double Tilt = FMath::Abs(Axes[K].Y);
			if (Len < kBeamMinLen || Len < kBeamAspect * Next || Tilt < kTiltMin || Tilt > kTiltMax) return R;
			R.bOk = true;
			R.Radius = Next * 0.5; // cylinder: the diameter; block: the thicker of the two short sides
			const FVector A = Cf.P - Axes[K] * (Len * 0.5), B = Cf.P + Axes[K] * (Len * 0.5);
			R.Lo = A.Y < B.Y ? A : B;
			R.Hi = A.Y < B.Y ? B : A;
			return R;
		}

		// Boxes of all primitives (Block / Cylinder; Valid[i] = false for balls and templates). Nothing to tune.
		void CollectBoxes(const FPSSceneOutput& Out, TArray<FObb>& Boxes, TArray<bool>& Valid)
		{
			Boxes.SetNum(Out.Prims.Num());
			Valid.SetNum(Out.Prims.Num());
			for (int32 I = 0; I < Out.Prims.Num(); I++)
			{
				const EPSShape Sh = Out.Prims[I].Shape;
				Valid[I] = Sh == EPSShape::Block || Sh == EPSShape::Cylinder;
				if (Valid[I]) Boxes[I] = ObbOf(Out.Prims[I]);
			}
		}

		// Nearest other part to a point: its index (INDEX_NONE if none) and the distance. Nothing to tune.
		int32 NearestPart(const TArray<FObb>& Boxes, const TArray<bool>& Valid, int32 Self, const FVector& P, double& OutGap)
		{
			int32 Best = INDEX_NONE;
			OutGap = TNumericLimits<double>::Max();
			for (int32 J = 0; J < Boxes.Num(); J++)
			{
				if (J == Self || !Valid[J]) continue;
				const double D = PointGap(Boxes[J], P);
				if (D < OutGap) { OutGap = D; Best = J; }
			}
			return Best;
		}

		// Nearest point of the solid box to P (P itself inside). Nothing to tune.
		FVector ClosestPoint(const FObb& B, const FVector& P)
		{
			const FVector D = P - B.C;
			FVector Q = B.C;
			for (int32 K = 0; K < 3; K++) Q += B.Ax[K] * FMath::Clamp(FVector::DotProduct(D, B.Ax[K]), -B.E[K], B.E[K]);
			return Q;
		}

		// Ray against a box (slab test): true with the entry distance OutT >= 0 (0 when the origin is inside). Nothing to tune.
		bool RayObb(const FObb& B, const FVector& O, const FVector& Dir, double& OutT)
		{
			double TMin = 0.0, TMax = TNumericLimits<double>::Max();
			const FVector Rel = O - B.C;
			for (int32 K = 0; K < 3; K++)
			{
				const double Ox = FVector::DotProduct(Rel, B.Ax[K]), Dx = FVector::DotProduct(Dir, B.Ax[K]);
				if (FMath::Abs(Dx) < kEps)
				{
					if (FMath::Abs(Ox) > B.E[K]) return false;
					continue;
				}
				double T1 = (-B.E[K] - Ox) / Dx, T2 = (B.E[K] - Ox) / Dx;
				if (T1 > T2) Swap(T1, T2);
				TMin = FMath::Max(TMin, T1);
				TMax = FMath::Min(TMax, T2);
				if (TMin > TMax) return false;
			}
			OutT = TMin;
			return true;
		}

		// Palette style by name (no jitter, no random numbers). Nothing to tune.
		FPSStyle StyleOf(const char* Name)
		{
			const FPSStyle* S = PSWell::GetPalette().Find(FString(UTF8_TO_TCHAR(Name)));
			return S ? *S : FPSStyle();
		}

		// A block primitive in the group of the beam it supports. Nothing to tune.
		FPSPrimitive MakeBlock(const FPSCFrame& Cf, const FVector& Size, const FPSStyle& St, const FString& Group, const TCHAR* Name)
		{
			FPSPrimitive P;
			P.Shape = EPSShape::Block;
			P.Cf = Cf.ToArray();
			P.Size = FVector(FMath::Max(Size.X, PSConvert::MinPartSize), FMath::Max(Size.Y, PSConvert::MinPartSize), FMath::Max(Size.Z, PSConvert::MinPartSize));
			P.Color = St.C;
			P.Material = St.M;
			P.Group = Group;
			P.Name = Name;
			P.bDecor = false;
			return P;
		}

		// Hoist, lower end of a rod: a horizontal bar from behind the end of the rod to the nearest vertical wooden post (Support = the post).
		// Why a bar to the post and not a stay down to the drum: the post is 1.25 studs away (the drum 6.5), the bar is short, stays out of the rope and the bucket, and is the usual
		// foot of a diagonal brace. Manually changeable: kBarThick, kBarEmbed, kPostMinLen, kPostMargin, kStyleBar.
		bool MakeHoistBar(const FPSSceneOutput& Out, const TArray<FObb>& Boxes, const TArray<bool>& Valid, const FHangingEnd& End, const FBeam& Beam, FPSPrimitive& OutPart, int32& OutSupport)
		{
			int32 Best = INDEX_NONE;
			double BestGap = TNumericLimits<double>::Max();
			for (int32 J = 0; J < Out.Prims.Num(); J++)
			{
				const FPSPrimitive& Post = Out.Prims[J];
				if (J == End.Prim || !Valid[J] || Post.Shape != EPSShape::Block || Post.Group != Out.Prims[End.Prim].Group || Post.Material != EPSMaterial::Wood || IsFixup(Post)) continue;
				const FObb& B = Boxes[J];
				int32 K = 0; // long axis; the post is vertical and long enough, and the end is inside its height range
				for (int32 I = 1; I < 3; I++) if (B.E[I] > B.E[K]) K = I;
				if (FMath::Abs(B.Ax[K].Y) < 0.99 || B.E[K] * 2.0 < kPostMinLen) continue;
				if (End.Point.Y < B.C.Y - B.E[K] + kPostMargin || End.Point.Y > B.C.Y + B.E[K] - kPostMargin) continue;
				const double G = PointGap(B, End.Point);
				if (G < BestGap) { BestGap = G; Best = J; }
			}
			if (Best == INDEX_NONE) return false;
			const FVector Q = ClosestPoint(Boxes[Best], End.Point);
			FVector Dir = Q - End.Point;
			Dir.Y = 0.0;
			if (Dir.SizeSquared() < kEps) return false;
			Dir.Normalize();
			const FVector From = End.Point - Dir * Beam.Radius, To = FVector(Q.X, End.Point.Y, Q.Z) + Dir * kBarEmbed;
			const FVector Mid = (From + To) * 0.5;
			const double Len = FVector::DotProduct(To - From, Dir);
			OutPart = MakeBlock(FPSCFrame::FromMatrix(Mid, Dir, FVector(0.0, 1.0, 0.0)), FVector(Len, kBarThick, kBarThick), StyleOf(kStyleBar), Out.Prims[End.Prim].Group, kNameBar);
			OutSupport = Best;
			return true;
		}

		// Hoist, upper end of a rod; Walkway, foot of a plank: a plate on the nearest part (any box within kCleatReach), which the end only grazes or hangs next to. The plate is aligned with the beam's axes, its thin side is perpendicular to
		// the beam face the rod comes closest to; it goes kCleatEmbed into the beam and covers the rod end with kCleatMargin to spare (Support = the beam). Manually changeable: kCleat*, kStyleCleat.
		bool MakeCleat(const FPSSceneOutput& Out, const TArray<FObb>& Boxes, const TArray<bool>& Valid, const FHangingEnd& End, const FBeam& Beam, FPSPrimitive& OutPart, int32& OutSupport)
		{
			int32 Best = INDEX_NONE;
			double BestGap = TNumericLimits<double>::Max();
			for (int32 J = 0; J < Out.Prims.Num(); J++)
			{
				const FPSPrimitive& Cand = Out.Prims[J];
				if (J == End.Prim || !Valid[J] || IsFixup(Cand)) continue;
				const double G = PointGap(Boxes[J], End.Point);
				if (G < BestGap) { BestGap = G; Best = J; }
			}
			if (Best == INDEX_NONE || BestGap > kCleatReach) return false;
			const FObb& N = Boxes[Best];
			const FVector Toward = ClosestPoint(N, End.Point) - End.Point;
			int32 I = 0; // the beam axis that points to the rod
			for (int32 K = 1; K < 3; K++) if (FMath::Abs(FVector::DotProduct(Toward, N.Ax[K])) > FMath::Abs(FVector::DotProduct(Toward, N.Ax[I]))) I = K;
			const double Sign = FVector::DotProduct(Toward, N.Ax[I]) < 0.0 ? -1.0 : 1.0;
			const FVector W = N.Ax[I] * Sign;                      // thin side, towards the beam
			const FVector V = N.Ax[(I + 2) % 3];                   // across
			const FVector U = N.Ax[(I + 1) % 3] * Sign;            // along (flipped with W so the frame stays right-handed)
			const double Gap = FVector::DotProduct(Toward, W);     // from the rod end to the beam face, along W
			const double Thick = Beam.Radius + kCleatMargin + Gap + kCleatEmbed;
			const FVector Centre = End.Point + W * ((Gap + kCleatEmbed - (Beam.Radius + kCleatMargin)) * 0.5);
			OutPart = MakeBlock(FPSCFrame::FromMatrix(Centre, U, V, W), FVector(kCleatLength, kCleatHeight, Thick), StyleOf(kStyleCleat), Out.Prims[End.Prim].Group, Out.Prims[End.Prim].Group == kGroupHoist ? kNameCleat : kNameFoot);
			OutSupport = Best;
			return true;
		}

		// Walkway, top end of an inclined plank: a horizontal tie beam in the vertical plane of the plank, from behind the end of the plank AWAY from where the plank leans,
		// to the first Walls block the ray hits (Support = that block). A tie in line with the lean of the plank is how such a board would be held; it stays more than a player's height above
		// the deck. Manually changeable: kTie*, kStyleTie.
		bool MakeWalkwayTie(const FPSSceneOutput& Out, const TArray<FObb>& Boxes, const TArray<bool>& Valid, const FHangingEnd& End, const FBeam& Beam, FPSPrimitive& OutPart, int32& OutSupport)
		{
			FVector Lean = Beam.Hi - Beam.Lo; // horizontal direction in which the plank leans away from its foot
			Lean.Y = 0.0;
			if (Lean.SizeSquared() < kEps) return false;
			const FVector Dir = -Lean.GetSafeNormal();
			int32 Hit = INDEX_NONE;
			double HitT = kTieMaxLen;
			for (int32 J = 0; J < Out.Prims.Num(); J++)
			{
				if (!Valid[J] || Out.Prims[J].Group != kGroupWalls || Out.Prims[J].Shape != EPSShape::Block) continue;
				double T = 0.0;
				if (RayObb(Boxes[J], End.Point, Dir, T) && T < HitT) { HitT = T; Hit = J; }
			}
			if (Hit == INDEX_NONE) return false;
			const FVector From = End.Point - Dir * kTieBack, To = End.Point + Dir * (HitT + kTieEmbed);
			OutPart = MakeBlock(FPSCFrame::FromMatrix((From + To) * 0.5, Dir, FVector(0.0, 1.0, 0.0)), FVector((To - From).Size(), kTieHeight, kTieWidth), StyleOf(kStyleTie), Out.Prims[End.Prim].Group, kNameTie);
			OutSupport = Hit;
			return true;
		}
	}

	// True if the primitive was added by this layer. Nothing to tune.
	bool IsFixup(const FPSPrimitive& Prim)
	{
		return Prim.Name.StartsWith(kNamePrefix);
	}

	// Box of a block / cylinder in Roblox space: frame axes, half sizes (a cylinder is (length, d, d) with d = min(y, z)). Nothing to tune.
	FObb ObbOf(const FPSPrimitive& Prim)
	{
		const FPSCFrame Cf = FPSCFrame::FromArray(Prim.Cf);
		FVector S(FMath::Max(Prim.Size.X, PSConvert::MinPartSize), FMath::Max(Prim.Size.Y, PSConvert::MinPartSize), FMath::Max(Prim.Size.Z, PSConvert::MinPartSize));
		if (Prim.Shape == EPSShape::Cylinder) { const double D = FMath::Min(S.Y, S.Z); S = FVector(S.X, D, D); }
		FObb B;
		B.C = Cf.P;
		B.Ax[0] = Cf.RightVector(); B.Ax[1] = Cf.UpVector(); B.Ax[2] = Cf.BackVector();
		B.E = S * 0.5;
		return B;
	}

	// Separating-axis scan shared by ObbGap / ObbPenetration: the largest gap (positive = apart) and the smallest overlap depth over the 15 axes. Nothing to tune.
	static void SatScan(const FObb& A, const FObb& B, double& OutMaxGap, double& OutMinPen)
	{
		const FVector D = B.C - A.C;
		OutMaxGap = -TNumericLimits<double>::Max();
		OutMinPen = TNumericLimits<double>::Max();
		for (int32 K = 0; K < 15; K++)
		{
			FVector L = K < 3 ? A.Ax[K] : (K < 6 ? B.Ax[K - 3] : FVector::CrossProduct(A.Ax[(K - 6) / 3], B.Ax[(K - 6) % 3]));
			if (L.SizeSquared() < 1e-12) continue;
			L.Normalize();
			double Ra = 0.0, Rb = 0.0;
			for (int32 M = 0; M < 3; M++) { Ra += A.E[M] * FMath::Abs(FVector::DotProduct(A.Ax[M], L)); Rb += B.E[M] * FMath::Abs(FVector::DotProduct(B.Ax[M], L)); }
			const double Gap = FMath::Abs(FVector::DotProduct(D, L)) - Ra - Rb;
			OutMaxGap = FMath::Max(OutMaxGap, Gap);
			if (Gap < 0.0) OutMinPen = FMath::Min(OutMinPen, -Gap);
		}
	}

	// Largest gap over the separating axes (the Touch test measure). Nothing to tune.
	double ObbGap(const FObb& A, const FObb& B)
	{
		double Gap, Pen;
		SatScan(A, B, Gap, Pen);
		return Gap;
	}

	// Overlap depth along the best axis; 0 if apart or touching. Nothing to tune.
	double ObbPenetration(const FObb& A, const FObb& B)
	{
		double Gap, Pen;
		SatScan(A, B, Gap, Pen);
		return Gap >= 0.0 ? 0.0 : Pen;
	}

	// Distance from a point to the solid box (0 inside). Nothing to tune.
	double PointGap(const FObb& B, const FVector& P)
	{
		const FVector D = P - B.C;
		double Sq = 0.0;
		for (int32 K = 0; K < 3; K++) Sq += FMath::Square(FMath::Max(0.0, FMath::Abs(FVector::DotProduct(D, B.Ax[K])) - B.E[K]));
		return FMath::Sqrt(Sq);
	}

	// The detector: every end of an inclined wooden beam (BeamOf) of Hoist / Walkway whose point is farther than kSeatTol from every other part. Boxes are built once and only
	// when a candidate exists. Manually changeable: kSeatTol and the feature constants at the top.
	int32 FindHangingEnds(const FPSSceneOutput& Out, TArray<FHangingEnd>& OutEnds)
	{
		OutEnds.Reset();
		TArray<FObb> Boxes;
		TArray<bool> Valid;
		for (int32 I = 0; I < Out.Prims.Num(); I++)
		{
			const FBeam Beam = BeamOf(Out.Prims[I]);
			if (!Beam.bOk) continue;
			if (Boxes.Num() == 0) CollectBoxes(Out, Boxes, Valid);
			for (const bool bUpper : { false, true })
			{
				FHangingEnd E;
				E.Prim = I;
				E.Point = bUpper ? Beam.Hi : Beam.Lo;
				E.bUpper = bUpper;
				E.Nearest = NearestPart(Boxes, Valid, I, E.Point, E.Gap);
				if (E.Gap > kSeatTol) OutEnds.Add(E);
			}
		}
		return OutEnds.Num();
	}

	// Finds the hanging ends and appends one support per end (rules above). Idempotent: a scene that already has fixups is left alone. Manually changeable: the constants at the top.
	int32 Apply(FPSSceneOutput& Out, FReport* Report)
	{
		FReport Local;
		FReport& R = Report ? *Report : Local;
		R = FReport();
		for (const FPSPrimitive& P : Out.Prims) if (IsFixup(P)) return 0;
		TArray<FHangingEnd> Ends;
		if (FindHangingEnds(Out, Ends) == 0) return 0;
		TArray<FObb> Boxes;
		TArray<bool> Valid;
		CollectBoxes(Out, Boxes, Valid);

		const int32 First = Out.Prims.Num();
		TArray<FPSPrimitive> Added;
		for (const FHangingEnd& E : Ends)
		{
			const FPSPrimitive& Beam = Out.Prims[E.Prim];
			const bool bHoist = Beam.Group == kGroupHoist;
			(bHoist ? R.FoundHoist : R.FoundWalkway)++;
			const FBeam Feat = BeamOf(Beam);
			FPSPrimitive Part;
			int32 Support = INDEX_NONE;
			bool bOk = false;
			EKind Kind = EKind::WalkwayTie;
			if (bHoist && !E.bUpper) { Kind = EKind::HoistBar; bOk = MakeHoistBar(Out, Boxes, Valid, E, Feat, Part, Support); }
			else if (bHoist) { Kind = EKind::HoistCleat; bOk = MakeCleat(Out, Boxes, Valid, E, Feat, Part, Support); }
			else if (E.bUpper) { Kind = EKind::WalkwayTie; bOk = MakeWalkwayTie(Out, Boxes, Valid, E, Feat, Part, Support); }
			else { Kind = EKind::WalkwayFoot; bOk = MakeCleat(Out, Boxes, Valid, E, Feat, Part, Support); }
			if (!bOk) { R.Unsupported++; continue; }
			FItem It;
			It.Kind = Kind;
			It.Owner = E.Prim;
			It.End = E.Point;
			It.Fixup = First + Added.Num();
			It.Support = Support;
			It.GapBefore = E.Gap;
			R.Items.Add(It);
			Added.Add(MoveTemp(Part));
		}
		Out.Prims.Append(MoveTemp(Added));
		R.Added = Out.Prims.Num() - First;
		return R.Added;
	}

	// Def.Build + PSPatches::Apply (when bReplacePatches) + Apply (when bAddFixups). The ONE place that decides what the adapter draws. The patches go first: they remove
	// parts, and the fixup report holds indices into the final Prims. Nothing to tune.
	FPSSceneOutput BuildScene(const FPSSceneDef& Def, const FPSParams& Params, bool bAddFixups, FReport* Report, bool bReplacePatches, PSPatches::FReport* PatchReport)
	{
		FPSSceneOutput Out = Def.Build(Params);
		if (Report) *Report = FReport();
		if (PatchReport) *PatchReport = PSPatches::FReport();
		if (bReplacePatches) PSPatches::Apply(Out, PatchReport);
		if (bAddFixups) Apply(Out, Report);
		return Out;
	}
}
